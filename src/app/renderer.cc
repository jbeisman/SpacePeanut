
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

#include <numbers>

#include <SDL3/SDL.h>

namespace {
constexpr float SPRITE_FALLOFF = 4.0f;
constexpr float SPRITE_RADIUS_IN_SPACINGS = 0.35f;
constexpr float MIN_SPRITE_SIZE = 3.0f;
constexpr float POINT_SIZE_LIMIT = 48.0f;
}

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

  glEnable(GL_PROGRAM_POINT_SIZE);

  GLfloat point_size_range[2] = {1.0f, 1.0f};
  glGetFloatv(GL_POINT_SIZE_RANGE, point_size_range);
  this->max_point_size = std::clamp(point_size_range[1], MIN_SPRITE_SIZE, POINT_SIZE_LIMIT);
  this->accum_width = 0;
  this->accum_height = 0;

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

  res.texture_accum = make_gl_texture();
  res.accum_FBO = make_gl_framebuffer();
  res.fullscreen_VAO = make_gl_vertex_array();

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
  std::filesystem::path fs_name = base_path / "shaders/frag_density.glsl";
  std::filesystem::path fs_sharp_name = base_path / "shaders/frag_sharp.glsl";
  std::filesystem::path vs_points_name = base_path / "shaders/vert_points.glsl";
  std::filesystem::path fs_points_name = base_path / "shaders/frag_points.glsl";
  std::filesystem::path vs_fullscreen_name = base_path / "shaders/vert_fullscreen.glsl";
  std::filesystem::path fs_tonemap_name = base_path / "shaders/frag_tonemap.glsl";
  std::filesystem::path vs_triad_name = base_path / "shaders/vert_triad.glsl";
  std::filesystem::path fs_triad_name = base_path / "shaders/frag_triad.glsl";

  res.program_density = create_shader_program(vs_name.c_str(), fs_name.c_str());
  res.program_sharp =
      create_shader_program(vs_name.c_str(), fs_sharp_name.c_str());
  res.program_points =
      create_shader_program(vs_points_name.c_str(), fs_points_name.c_str());
  res.program_tonemap =
      create_shader_program(vs_fullscreen_name.c_str(), fs_tonemap_name.c_str());
  res.program_triad =
      create_shader_program(vs_triad_name.c_str(), fs_triad_name.c_str());

  for (const GLProgram *program :
       {&res.program_density, &res.program_sharp, &res.program_points,
        &res.program_triad}) {
    glUniformBlockBinding(program->get(),
                          glGetUniformBlockIndex(program->get(), "UBO"), 0);
  }

  this->uniforms = get_density_uniforms(res.program_density.get());
  this->sharp_uniforms = get_density_uniforms(res.program_sharp.get());
  this->point_uniforms = get_point_uniforms(res.program_points.get());
  this->tonemap_uniforms = get_tonemap_uniforms(res.program_tonemap.get());
  this->gl = std::move(res);
}

DensityUniforms Renderer::get_density_uniforms(GLuint program) {
  DensityUniforms u;
  u.position_scale = glGetUniformLocation(program, "position_scale");
  u.density_texture = glGetUniformLocation(program, "densityTexture");
  u.sprite_radius = glGetUniformLocation(program, "sprite_radius");
  u.sprite_falloff = glGetUniformLocation(program, "sprite_falloff");
  u.viewport_height = glGetUniformLocation(program, "viewport_height");
  u.min_point_size = glGetUniformLocation(program, "min_point_size");
  u.max_point_size = glGetUniformLocation(program, "max_point_size");
  u.max_weight = glGetUniformLocation(program, "max_weight");
  return u;
}

PointUniforms Renderer::get_point_uniforms(GLuint program) {
  PointUniforms u;
  u.grid_origin = glGetUniformLocation(program, "grid_origin");
  u.grid_size = glGetUniformLocation(program, "grid_size");
  u.position_scale = glGetUniformLocation(program, "position_scale");
  u.density_min = glGetUniformLocation(program, "density_min");
  u.density_max = glGetUniformLocation(program, "density_max");
  u.density_texture = glGetUniformLocation(program, "densityTexture");
  u.color_texture = glGetUniformLocation(program, "colorMapTexture");
  u.log_scale = glGetUniformLocation(program, "log_scale");
  return u;
}

TonemapUniforms Renderer::get_tonemap_uniforms(GLuint program) {
  TonemapUniforms u;
  u.accum_texture = glGetUniformLocation(program, "accumTexture");
  u.color_texture = glGetUniformLocation(program, "colorMapTexture");
  u.density_min = glGetUniformLocation(program, "density_min");
  u.density_max = glGetUniformLocation(program, "density_max");
  u.log_scale = glGetUniformLocation(program, "log_scale");
  u.column_scale = glGetUniformLocation(program, "column_scale");
  u.exposure = glGetUniformLocation(program, "exposure");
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

void Renderer::resize_accumulation(int width, int height) {
  if (width == this->accum_width && height == this->accum_height) {
    return;
  }
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, this->gl.texture_accum.get());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32F, width, height, 0, GL_RG, GL_FLOAT,
               nullptr);

  glBindFramebuffer(GL_FRAMEBUFFER, this->gl.accum_FBO.get());
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         this->gl.texture_accum.get(), 0);
  const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    throw std::runtime_error(
        "Could not create the floating-point particle framebuffer.");
  }
  this->accum_width = width;
  this->accum_height = height;
}

void Renderer::update_camera(int width, int height) {
  const float aspect_ratio = static_cast<float>(width) / static_cast<float>(height);

  glBindBuffer(GL_UNIFORM_BUFFER, this->gl.UBO.get());
  glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_view_matrix()));
  glBufferSubData(GL_UNIFORM_BUFFER, sizeof(glm::mat4), sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_projection_matrix(aspect_ratio)));
  glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

SpriteShape Renderer::sprite_shape(bool soft) const {
  const float spacing = this->gridlen / std::cbrt(static_cast<float>(this->numbods));
  const float columns = static_cast<float>(this->numbods) / (this->gridlen * this->gridlen);
  const float radius = SPRITE_RADIUS_IN_SPACINGS * spacing;

  if (!soft) {
    const float mean_column = columns * 4.0f * radius * radius;
    return {radius, 0.0f, 1.0f, 1.0f, mean_column, mean_column};
  }

  const float area = std::numbers::pi_v<float> * radius * radius *
                     (1.0f - std::exp(-SPRITE_FALLOFF)) / SPRITE_FALLOFF;
  return {radius, SPRITE_FALLOFF, MIN_SPRITE_SIZE, this->max_point_size, 1.0f,
          columns * area};
}

void Renderer::accumulate_particles(int height, const GLProgram &program,
                                    const DensityUniforms &u,
                                    const SpriteShape &shape) {
  glUseProgram(program.get());
  glUniform1f(u.position_scale, this->gridlen);
  glUniform1f(u.sprite_radius, shape.radius);
  glUniform1f(u.sprite_falloff, shape.falloff);
  glUniform1f(u.viewport_height, static_cast<float>(height));
  glUniform1f(u.min_point_size, shape.min_point_size);
  glUniform1f(u.max_point_size, shape.max_point_size);
  glUniform1f(u.max_weight, shape.max_weight);

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_3D, this->gl.texture_3D.get());
  glUniform1i(u.density_texture, 0);

  glBindFramebuffer(GL_FRAMEBUFFER, this->gl.accum_FBO.get());
  const GLfloat empty[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  glClearBufferfv(GL_COLOR, 0, empty);
  glBlendFunc(GL_ONE, GL_ONE);
  glBindVertexArray(this->gl.VAO[this->draw_index].get());
  glDrawArrays(GL_POINTS, 0, this->numbods);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::tonemap(const DisplaySettings &settings, float mean_column) {
  const DensityLimits &limits = this->density_limits;
  const float density_min = settings.log_scale ? limits.log_min : limits.linear_min;
  const float density_max = settings.log_scale ? limits.log_max : limits.linear_max;

  const TonemapUniforms &u = this->tonemap_uniforms;
  glUseProgram(this->gl.program_tonemap.get());
  glUniform1f(u.density_min, density_min);
  glUniform1f(u.density_max, density_max);
  glUniform1i(u.log_scale, settings.log_scale);
  glUniform1f(u.column_scale, 1.0f / mean_column);
  glUniform1f(u.exposure, settings.exposure);

  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_1D, this->gl.texture_color.get());
  glUniform1i(u.color_texture, 1);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, this->gl.texture_accum.get());
  glUniform1i(u.accum_texture, 0);

  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(this->gl.fullscreen_VAO.get());
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBindVertexArray(0);
}

void Renderer::display_glow(int width, int height,
                            const DisplaySettings &settings) {
  this->resize_accumulation(width, height);
  const SpriteShape shape = this->sprite_shape(settings.soft);

  glDisable(GL_DEPTH_TEST);
  this->accumulate_particles(
      height, settings.soft ? this->gl.program_density : this->gl.program_sharp,
      settings.soft ? this->uniforms : this->sharp_uniforms, shape);
  this->tonemap(settings, shape.mean_column);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_DEPTH_TEST);
}

void Renderer::display_points(const DisplaySettings &settings) {
  const DensityLimits &limits = this->density_limits;
  const float density_min = settings.log_scale ? limits.log_min : limits.linear_min;
  const float density_max = settings.log_scale ? limits.log_max : limits.linear_max;

  const PointUniforms &u = this->point_uniforms;
  glUseProgram(this->gl.program_points.get());
  glUniform3f(u.grid_origin, 0.0f, 0.0f, 0.0f);
  glUniform3f(u.grid_size, this->gridlen, this->gridlen, this->gridlen);
  glUniform1f(u.position_scale, this->gridlen);
  glUniform1f(u.density_min, density_min);
  glUniform1f(u.density_max, density_max);
  glUniform1i(u.log_scale, settings.log_scale);

  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_1D, this->gl.texture_color.get());
  glUniform1i(u.color_texture, 1);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_3D, this->gl.texture_3D.get());
  glUniform1i(u.density_texture, 0);

  glDisable(GL_BLEND);
  glBindVertexArray(this->gl.VAO[this->draw_index].get());
  glDrawArrays(GL_POINTS, 0, this->numbods);
  glBindVertexArray(0);
  glEnable(GL_BLEND);
}

void Renderer::display(int width, int height, const DisplaySettings &settings) {
  if (width <= 0 || height <= 0) {
    return;
  }
  glViewport(0, 0, width, height);
  this->update_camera(width, height);
  if (settings.glow) {
    this->display_glow(width, height, settings);
  } else {
    this->display_points(settings);
  }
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
