
#include "renderer.hh"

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

Renderer::Renderer()
  : camera(),
    numbods(0),
    numgrid(0),
    gridlen(0.0f),
    density_limits{}
{
}

void Renderer::init(const SimulationSnapshot &snapshot) {
  this->gl = GLResources{};
  GLResources res;
  for (int i = 0; i < 32 && glGetError() != GL_NO_ERROR; ++i) {
  }

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);

  const float GMAX = snapshot.gridlen;
  this->numgrid = snapshot.ngrid;
  this->gridlen = GMAX;
  this->numbods = static_cast<int>(snapshot.positions.size());
  this->density_limits = snapshot.limits;
  this->camera = Camera(glm::vec3(1.1f * GMAX, GMAX, -1.5f * GMAX),
                        glm::vec3(GMAX / 2, GMAX / 2, GMAX / 2),
                        glm::vec3(0.0f, 1.0f, 0.0f));

  const GLsizeiptr positions_bytes =
      static_cast<GLsizeiptr>(sizeof(PackedPosition)) * this->numbods;
  for (std::size_t i = 0; i < res.VBO.size(); ++i) {
    res.VAO[i] = make_gl_vertex_array();
    res.VBO[i] = make_gl_buffer();
    glBindVertexArray(res.VAO[i].get());
    glBindBuffer(GL_ARRAY_BUFFER, res.VBO[i].get());
    glBufferData(GL_ARRAY_BUFFER, positions_bytes,
                 i == 0 ? snapshot.positions.data() : nullptr, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_UNSIGNED_SHORT, GL_TRUE,
                          sizeof(PackedPosition), nullptr);
  }
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  this->draw_index = 0;
  this->target_mapped = false;
  res.density_PBO = make_gl_buffer();
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, res.density_PBO.get());
  glBufferData(GL_PIXEL_UNPACK_BUFFER,
               static_cast<GLsizeiptr>(sizeof(float) * this->density_count()),
               nullptr, GL_STREAM_DRAW);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  res.UBO = make_gl_buffer();

  // Generate texture for mass density
  res.texture_3D = make_gl_texture();
  glBindTexture(GL_TEXTURE_3D, res.texture_3D.get());

  // Set texture parameters
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

  // Upload data to the texture
  glTexImage3D(GL_TEXTURE_3D, 0, GL_R32F, this->numgrid, this->numgrid,
               this->numgrid, 0, GL_RED, GL_FLOAT,
               snapshot.density.data());

  bool out_of_memory = false;
  for (int i = 0; i < 32; ++i) {
    const GLenum error = glGetError();
    if (error == GL_NO_ERROR) break;
    out_of_memory |= error == GL_OUT_OF_MEMORY;
  }
  if (out_of_memory) {
    throw std::runtime_error(
        "Not enough GPU memory for this many particles or this grid size.");
  }

  // Color texture
  res.texture_color = make_gl_texture();
  glBindTexture(GL_TEXTURE_1D, res.texture_color.get());
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

  // Setup uniform buffer
  glBindBuffer(GL_UNIFORM_BUFFER, res.UBO.get());
  glBufferData(GL_UNIFORM_BUFFER, 2 * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  // Bind UBO to binding point 0
  glBindBufferBase(GL_UNIFORM_BUFFER, 0, res.UBO.get());

  this->generate_triad(res, GMAX);

  // Load and compile shaders
  const char *sdl_base_path = SDL_GetBasePath();
  if (!sdl_base_path) {
    throw std::runtime_error(std::string("Could not locate shader directory: ") +
                             SDL_GetError());
  }
  std::filesystem::path base_path = sdl_base_path;
  std::filesystem::path vs_name = base_path / "shaders/vert.glsl";
  std::filesystem::path fs_lin_name = base_path / "shaders/frag_linear.glsl";
  std::filesystem::path fs_log_name = base_path / "shaders/frag_log.glsl";
  std::filesystem::path vs_triad_name = base_path / "shaders/vert_triad.glsl";
  std::filesystem::path fs_triad_name = base_path / "shaders/frag_triad.glsl";

  res.program_lin = create_shader_program(vs_name.c_str(), fs_lin_name.c_str());
  res.program_log = create_shader_program(vs_name.c_str(), fs_log_name.c_str());
  res.program_triad =
      create_shader_program(vs_triad_name.c_str(), fs_triad_name.c_str());

  for (const GLProgram *program :
       {&res.program_lin, &res.program_log, &res.program_triad}) {
    glUniformBlockBinding(program->get(),
                          glGetUniformBlockIndex(program->get(), "UBO"), 0);
  }

  this->uniforms_log = get_density_uniforms(res.program_log.get());
  this->uniforms_lin = get_density_uniforms(res.program_lin.get());
  this->gl = std::move(res);
}

DensityUniforms Renderer::get_density_uniforms(GLuint program) {
  DensityUniforms u;
  u.grid_origin = glGetUniformLocation(program, "grid_origin");
  u.grid_size = glGetUniformLocation(program, "grid_size");
  u.position_scale = glGetUniformLocation(program, "position_scale");
  u.density_min = glGetUniformLocation(program, "density_min");
  u.density_max = glGetUniformLocation(program, "density_max");
  u.density_texture = glGetUniformLocation(program, "densityTexture");
  u.color_texture = glGetUniformLocation(program, "colorMapTexture");
  return u;
}

std::size_t Renderer::density_count() const {
  const std::size_t n = static_cast<std::size_t>(this->numgrid);
  return n * n * n;
}

bool Renderer::upload(const SimulationSnapshot &snapshot) {
  if (!this->target_mapped) {
    return false;
  }
  const int write_index = 1 - this->draw_index;
  glBindBuffer(GL_ARRAY_BUFFER, this->gl.VBO[write_index].get());
  const bool positions_intact = glUnmapBuffer(GL_ARRAY_BUFFER) == GL_TRUE;
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, this->gl.density_PBO.get());
  const bool density_intact = glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER) == GL_TRUE;
  this->target_mapped = false;

  if (positions_intact && density_intact) {
    glBindTexture(GL_TEXTURE_3D, this->gl.texture_3D.get());
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, this->numgrid, this->numgrid,
                    this->numgrid, GL_RED, GL_FLOAT, nullptr);
    this->density_limits = snapshot.limits;
    this->draw_index = write_index;
  } else {
    SDL_Log("Dropped a simulation frame: GPU buffer contents were lost.");
  }
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  return positions_intact && density_intact;
}

std::optional<FrameTarget> Renderer::map_frame_target() {
  if (this->target_mapped) {
    return std::nullopt;
  }
  const std::size_t position_count = static_cast<std::size_t>(this->numbods);
  glBindBuffer(GL_ARRAY_BUFFER, this->gl.VBO[1 - this->draw_index].get());
  void *positions = glMapBufferRange(
      GL_ARRAY_BUFFER, 0,
      static_cast<GLsizeiptr>(sizeof(PackedPosition) * position_count),
      GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
  if (!positions) {
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    throw std::runtime_error("Could not map the particle buffer for writing.");
  }

  const std::size_t density_count = this->density_count();
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, this->gl.density_PBO.get());
  void *density = glMapBufferRange(
      GL_PIXEL_UNPACK_BUFFER, 0,
      static_cast<GLsizeiptr>(sizeof(float) * density_count),
      GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
  if (!density) {
    glUnmapBuffer(GL_ARRAY_BUFFER);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    throw std::runtime_error("Could not map the density buffer for writing.");
  }
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);

  this->target_mapped = true;
  return FrameTarget{static_cast<PackedPosition *>(positions), position_count,
                     static_cast<float *>(density), density_count};
}

void Renderer::change_color(Color::ColorType color) {
  this->color_map = getColormap(color);
  glBindTexture(GL_TEXTURE_1D, this->gl.texture_color.get());
  glTexImage1D(GL_TEXTURE_1D, 0, GL_RGB, this->color_map.size(), 0, GL_RGB,
                 GL_FLOAT, this->color_map.data());
}

void Renderer::display(float aspect_ratio, float mass_clip_factor, bool log_scale) {

  const DensityUniforms &u = log_scale ? this->uniforms_log : this->uniforms_lin;
  glUseProgram(log_scale ? this->gl.program_log.get() : this->gl.program_lin.get());

  // Clipping factor
  const float density_min = log_scale ? this->density_limits.log_min
                                      : this->density_limits.linear_min;
  const float density_max = log_scale ? this->density_limits.log_max
                                      : this->density_limits.linear_max;
  float clipped_mass_max = density_max * mass_clip_factor;

  // Update UBO data
  glBindBuffer(GL_UNIFORM_BUFFER, this->gl.UBO.get());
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
  glUniform1f(u.position_scale, this->gridlen);
  glUniform1f(u.density_min, density_min);
  glUniform1f(u.density_max, clipped_mass_max);

  // Bind textures
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_3D, this->gl.texture_3D.get());
  glUniform1i(u.density_texture, 0);

  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_1D, this->gl.texture_color.get());
  glUniform1i(u.color_texture, 1);

  // Bind VAO and draw
  glBindVertexArray(this->gl.VAO[this->draw_index].get());
  glDrawArrays(GL_POINTS, 0, this->numbods);
  glBindVertexArray(0);

  this->display_triad();
}

GLShader Renderer::compile_shader(GLenum type, const char *path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    throw std::runtime_error("Failed to open shader file: " + std::string(path));
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  std::string srcStr = buffer.str();
  const char *src = srcStr.c_str();

  GLShader shader(glCreateShader(type));
  glShaderSource(shader.get(), 1, &src, nullptr);
  glCompileShader(shader.get());

  GLint success;
  glGetShaderiv(shader.get(), GL_COMPILE_STATUS, &success);
  if (!success) {
    constexpr size_t LOG_SIZE = 512;
    char info[LOG_SIZE];
    glGetShaderInfoLog(shader.get(), LOG_SIZE, nullptr, info);
    throw std::runtime_error("Shader compile error in " + std::string(path) + ": " + info);
  }

  return shader;
}

GLProgram Renderer::create_shader_program(const char *vertexPath,
                                          const char *fragmentPath) {
  GLShader vs = compile_shader(GL_VERTEX_SHADER, vertexPath);
  GLShader fs = compile_shader(GL_FRAGMENT_SHADER, fragmentPath);

  GLProgram program(glCreateProgram());
  glAttachShader(program.get(), vs.get());
  glAttachShader(program.get(), fs.get());
  glLinkProgram(program.get());

  GLint success;
  glGetProgramiv(program.get(), GL_LINK_STATUS, &success);
  if (!success) {
    constexpr size_t LOG_SIZE = 512;
    char info[LOG_SIZE];
    glGetProgramInfoLog(program.get(), LOG_SIZE, nullptr, info);
    throw std::runtime_error(std::string("Shader link error: ") + info);
  }

  return program;
}
