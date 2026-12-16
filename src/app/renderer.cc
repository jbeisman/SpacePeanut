
#include "renderer.hh"
#include "parallel_utils.hh"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <filesystem>
#include <sstream>
#include <stdexcept>

#include <SDL3/SDL.h>

namespace {
std::filesystem::path fft_wisdom_file() {
  char *pref_path = SDL_GetPrefPath("SpacePeanut", "SpacePeanut");
  if (!pref_path) {
    return {};
  }
  std::filesystem::path wisdom_file = std::filesystem::path(pref_path) / "fftwf_wisdom";
  SDL_free(pref_path);
  return wisdom_file;
}

DensityLimits compute_density_limits(
    const std::vector<float, fftwf_allocator<float>> &density) {
  constexpr std::size_t BIN_COUNT = 4096;
  constexpr int BIN_SHIFT = 19;
  constexpr std::size_t TARGET_SAMPLES = 262144;
  constexpr float DENSITY_FLOOR = 0.0001f;
  constexpr double LOG_LOW_FRACTION = 0.01;
  constexpr double LOG_HIGH_FRACTION = 0.995;
  constexpr double LINEAR_HIGH_FRACTION = 0.95;

  auto [minimum, maximum] = minmax_vec_elems(density);

  std::array<double, BIN_COUNT> histogram{};
  double total = 0.0;
  const std::size_t stride = (density.size() / TARGET_SAMPLES) | 1;
  for (std::size_t i = 0; i < density.size(); i += stride) {
    const float value = std::max(density[i], DENSITY_FLOOR);
    histogram[std::bit_cast<std::uint32_t>(value) >> BIN_SHIFT] += density[i];
    total += density[i];
  }

  if (total <= 0.0) {
    return {minimum, maximum, minimum, maximum};
  }

  const auto percentile = [&histogram, total, maximum](double fraction) {
    const auto bin_edge = [](std::uint32_t bin) {
      return std::bit_cast<float>(bin << BIN_SHIFT);
    };
    const double target = fraction * total;
    double cumulative = 0.0;
    for (std::uint32_t bin = 0; bin < BIN_COUNT; bin++) {
      if (histogram[bin] > 0.0 && cumulative + histogram[bin] >= target) {
        const float position =
            static_cast<float>((target - cumulative) / histogram[bin]);
        return std::lerp(bin_edge(bin), bin_edge(bin + 1), position);
      }
      cumulative += histogram[bin];
    }
    return maximum;
  };

  return {percentile(LOG_LOW_FRACTION),
          percentile(LOG_HIGH_FRACTION),
          minimum,
          std::min(percentile(LINEAR_HIGH_FRACTION), maximum)};
}
}

Renderer::Renderer()
  : camera(),
    current_redshift(0.0),
    simulator(std::make_unique<ParticleMeshSimulator>(fft_wisdom_file())),
    numbods(0),
    numgrid(0),
    gridlen(0.0f),
    density_limits{},
    shader_program_log(0),
    shader_program_lin(0),
    shader_program_triad(0),
    texture_3D(0),
    texture_color(0),
    VAO(0),
    VBO(0),
    UBO(0),
    triad_VAO(0),
    triad_VBO(0)
{
}

void Renderer::init(double RSHIFT, int NSTEPS, int NBODS, int NGRID,
                    float GMAX, const InitOptions &init_options) {
  this->release_gl();

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);

  this->numgrid = NGRID;
  this->gridlen = GMAX;
  this->current_redshift = RSHIFT;
  this->camera = Camera(glm::vec3(1.1f * GMAX, GMAX, -1.5f * GMAX),
                        glm::vec3(GMAX / 2, GMAX / 2, GMAX / 2),
                        glm::vec3(0.0f, 1.0f, 0.0f));

  this->simulator->initialize_simulation(RSHIFT, NSTEPS, NBODS, NGRID, GMAX,
                                         init_options);
  this->numbods = this->simulator->get_num_particles();

  this->density_limits =
      compute_density_limits(this->simulator->get_mass_density_ref());

  // Generate buffers
  glGenVertexArrays(1, &this->VAO);
  glGenBuffers(1, &this->VBO);
  glGenBuffers(1, &this->UBO);

  // Bind vertex array
  glBindVertexArray(this->VAO);
  glEnableVertexAttribArray(0);

  // Bind vertex buffer and setup data
  glBindBuffer(GL_ARRAY_BUFFER, this->VBO);
  glBufferData(GL_ARRAY_BUFFER, sizeof(GLfloat) * this->numbods * 3,
    this->simulator->get_positions(), GL_DYNAMIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(GLfloat),
                        nullptr);

  // Generate texture for mass density
  glGenTextures(1, &this->texture_3D);
  glBindTexture(GL_TEXTURE_3D, this->texture_3D);

  // Set texture parameters
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

  // Upload data to the texture
  glTexImage3D(GL_TEXTURE_3D, 0, GL_R32F, this->numgrid, this->numgrid,
               this->numgrid, 0, GL_RED, GL_FLOAT,
               this->simulator->get_mass_density());

  // Color texture
  glGenTextures(1, &this->texture_color);
  glBindTexture(GL_TEXTURE_1D, this->texture_color);
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

  // Setup uniform buffer
  glBindBuffer(GL_UNIFORM_BUFFER, this->UBO);
  glBufferData(GL_UNIFORM_BUFFER, 2 * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  // Bind UBO to binding point 0
  glBindBufferBase(GL_UNIFORM_BUFFER, 0, this->UBO);

  // Unbind
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindVertexArray(0);

  this->generate_triad(GMAX);

  // Load and compile shaders
  std::filesystem::path base_path = SDL_GetBasePath();
  std::filesystem::path vs_name = base_path / "shaders/vert.glsl";
  std::filesystem::path fs_lin_name = base_path / "shaders/frag_linear.glsl";
  std::filesystem::path fs_log_name = base_path / "shaders/frag_log.glsl";
  std::filesystem::path vs_triad_name = base_path / "shaders/vert_triad.glsl";
  std::filesystem::path fs_triad_name = base_path / "shaders/frag_triad.glsl";

  this->shader_program_lin =
    this->create_shader_program(vs_name.c_str(), fs_lin_name.c_str());
  glUseProgram(this->shader_program_lin);
  GLuint blockIndexLin = glGetUniformBlockIndex(this->shader_program_lin, "UBO");
  glUniformBlockBinding(this->shader_program_lin, blockIndexLin,
                        0);

  this->shader_program_log =
    this->create_shader_program(vs_name.c_str(), fs_log_name.c_str());
  glUseProgram(this->shader_program_log);
  GLuint blockIndexLog = glGetUniformBlockIndex(this->shader_program_log, "UBO");
  glUniformBlockBinding(this->shader_program_log, blockIndexLog,
                        0);

  this->shader_program_triad =
    this->create_shader_program(vs_triad_name.c_str(), fs_triad_name.c_str());
  glUseProgram(this->shader_program_triad);
  GLuint blockIndexTriad = glGetUniformBlockIndex(this->shader_program_triad, "UBO");
  glUniformBlockBinding(this->shader_program_triad, blockIndexTriad,
                        0);

  // Get uniform locations and store them for later
  this->uniforms_log = get_density_uniforms(this->shader_program_log);
  this->uniforms_lin = get_density_uniforms(this->shader_program_lin);

}

DensityUniforms Renderer::get_density_uniforms(GLuint program) {
  DensityUniforms u;
  u.grid_origin = glGetUniformLocation(program, "grid_origin");
  u.grid_size = glGetUniformLocation(program, "grid_size");
  u.density_min = glGetUniformLocation(program, "density_min");
  u.density_max = glGetUniformLocation(program, "density_max");
  u.density_texture = glGetUniformLocation(program, "densityTexture");
  u.color_texture = glGetUniformLocation(program, "colorMapTexture");
  return u;
}

void Renderer::update(float evolution_speed, bool reverse_time) {

    // Run a timestep
    this->simulator->advance_single_timestep(evolution_speed, reverse_time);

    // Get redshift at current time
    this->current_redshift = this->simulator->get_redshift();

    // Get density color scale limits
    this->density_limits =
      compute_density_limits(this->simulator->get_mass_density_ref());

    // Bind new density data to texture buffer
    glBindTexture(GL_TEXTURE_3D, this->texture_3D);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, this->numgrid, this->numgrid,
                    this->numgrid, GL_RED, GL_FLOAT,
                    this->simulator->get_mass_density());

    // Bind new position data to VBO
    glBindBuffer(GL_ARRAY_BUFFER, this->VBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(GLfloat) * this->numbods * 3,
                    this->simulator->get_positions());
}

void Renderer::change_color(Color::ColorType color) {
  this->color_map = getColormap(color);
  glBindTexture(GL_TEXTURE_1D, this->texture_color);
  glTexImage1D(GL_TEXTURE_1D, 0, GL_RGB, this->color_map.size(), 0, GL_RGB,
                 GL_FLOAT, this->color_map.data());
}

void Renderer::display(float aspect_ratio, float mass_clip_factor, bool log_scale) {

  const DensityUniforms &u = log_scale ? this->uniforms_log : this->uniforms_lin;
  glUseProgram(log_scale ? this->shader_program_log : this->shader_program_lin);

  // Clipping factor
  const float density_min = log_scale ? this->density_limits.log_min
                                      : this->density_limits.linear_min;
  const float density_max = log_scale ? this->density_limits.log_max
                                      : this->density_limits.linear_max;
  float clipped_mass_max = density_max * mass_clip_factor;

  // Update UBO data
  glBindBuffer(GL_UNIFORM_BUFFER, this->UBO);
  glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_view_matrix()));
  glBufferSubData(GL_UNIFORM_BUFFER, sizeof(glm::mat4), sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_projection_matrix(aspect_ratio)));
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  // Grid parameters
  glm::vec3 grid_origin(0.0f, 0.0f, 0.0f);
  glm::vec3 grid_size(this->gridlen, this->gridlen, this->gridlen);
  glUniform3fv(u.grid_origin, 1, glm::value_ptr(grid_origin));
  glUniform3fv(u.grid_size, 1, glm::value_ptr(grid_size));
  glUniform1f(u.density_min, density_min);
  glUniform1f(u.density_max, clipped_mass_max);

  // Bind textures
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_3D, this->texture_3D);
  glUniform1i(u.density_texture, 0);

  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_1D, this->texture_color);
  glUniform1i(u.color_texture, 1);

  // Bind VAO and draw
  glBindVertexArray(this->VAO);
  glDrawArrays(GL_POINTS, 0, this->numbods);
  glBindVertexArray(0);

  this->display_triad();
}

void Renderer::reset_simulator() {
  this->simulator.reset();
  this->simulator = std::make_unique<ParticleMeshSimulator>(fft_wisdom_file());
}

Renderer::~Renderer() {
  this->release_gl();
}

void Renderer::release_gl() {
  if (glDeleteVertexArrays == nullptr) {
    return;
  }
  if (glIsVertexArray(this->VAO)) {
    glBindVertexArray(this->VAO);
    glDisableVertexAttribArray(0);
    glDeleteVertexArrays(1, &this->VAO);
  }
  if (glIsVertexArray(this->triad_VAO)) {
    glBindVertexArray(this->triad_VAO);
    glDisableVertexAttribArray(0);
    glDeleteVertexArrays(1, &this->triad_VAO);
  }
  if (glIsTexture(this->texture_3D)) {
    glBindTexture(GL_TEXTURE_3D, 0);
    glDeleteTextures(1, &this->texture_3D);
  }
  if (glIsTexture(this->texture_color)) {
    glBindTexture(GL_TEXTURE_1D, 0);
    glDeleteTextures(1, &this->texture_color);
  }
  if (glIsProgram(this->shader_program_lin)) {
    glUseProgram(0);
    glDeleteProgram(this->shader_program_lin);
  }
  if (glIsProgram(this->shader_program_log)) {
    glUseProgram(0);
    glDeleteProgram(this->shader_program_log);
  }
  if (glIsProgram(this->shader_program_triad)) {
    glUseProgram(0);
    glDeleteProgram(this->shader_program_triad);
  }
  if (glIsBuffer(this->VBO)) { glDeleteBuffers(1, &this->VBO); }
  if (glIsBuffer(this->UBO)) { glDeleteBuffers(1, &this->UBO); }
  if (glIsBuffer(this->triad_VBO)) { glDeleteBuffers(1, &this->triad_VBO); }

  this->VAO = 0;
  this->triad_VAO = 0;
  this->texture_3D = 0;
  this->texture_color = 0;
  this->shader_program_lin = 0;
  this->shader_program_log = 0;
  this->shader_program_triad = 0;
  this->VBO = 0;
  this->UBO = 0;
  this->triad_VBO = 0;
}

GLuint Renderer::compile_shader(GLenum type, const char *path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    throw std::runtime_error("Failed to open shader file: " + std::string(path));
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  std::string srcStr = buffer.str();
  const char *src = srcStr.c_str();

  GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &src, nullptr);
  glCompileShader(shader);

  // Error checking
  GLint success;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
  if (!success) {
    constexpr size_t LOG_SIZE = 512;
    char info[LOG_SIZE];
    glGetShaderInfoLog(shader, LOG_SIZE, nullptr, info);
    glDeleteShader(shader);
    throw std::runtime_error("Shader compile error in " + std::string(path) + ": " + info);
  }

  return shader;
}

GLuint Renderer::create_shader_program(const char *vertexPath,
                                     const char *fragmentPath) {
  GLuint vs = this->compile_shader(GL_VERTEX_SHADER, vertexPath);
  GLuint fs = 0;
  try {
    fs = this->compile_shader(GL_FRAGMENT_SHADER, fragmentPath);
  } catch (...) {
    glDeleteShader(vs);
    throw;
  }

  GLuint program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);

  // Error checking
  GLint success;
  glGetProgramiv(program, GL_LINK_STATUS, &success);
  if (!success) {
    constexpr size_t LOG_SIZE = 512;
    char info[LOG_SIZE];
    glGetProgramInfoLog(program, LOG_SIZE, nullptr, info);
    glDeleteProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    throw std::runtime_error(std::string("Shader link error: ") + info);
  }

  glDeleteShader(vs);
  glDeleteShader(fs);
  return program;
}

