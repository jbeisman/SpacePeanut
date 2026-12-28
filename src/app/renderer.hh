
#pragma once

#include <array>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>

#include "color_palette.hh"
#include "camera.hh"
#include "gl_handle.hh"
#include "simulation_worker.hh"

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

struct DisplaySettings {
  bool glow{true};
  bool soft{false};
  bool log_scale{true};
  float exposure{50.0f};
};

struct DensityUniforms {
  GLint position_scale;
  GLint density_texture;
  GLint sprite_radius;
  GLint sprite_falloff;
  GLint viewport_height;
  GLint min_point_size;
  GLint max_point_size;
  GLint max_weight;
};

struct PointUniforms {
  GLint grid_origin;
  GLint grid_size;
  GLint position_scale;
  GLint density_min;
  GLint density_max;
  GLint density_texture;
  GLint color_texture;
  GLint log_scale;
};

struct SpriteShape {
  float radius;
  float falloff;
  float min_point_size;
  float max_point_size;
  float max_weight;
  float mean_column;
};

struct TonemapUniforms {
  GLint accum_texture;
  GLint color_texture;
  GLint density_min;
  GLint density_max;
  GLint log_scale;
  GLint column_scale;
  GLint exposure;
};

struct GLResources {
  GLProgram program_density;
  GLProgram program_sharp;
  GLProgram program_points;
  GLProgram program_tonemap;
  GLProgram program_triad;
  GLTexture texture_3D;
  GLTexture texture_color;
  GLTexture texture_accum;
  GLFramebuffer accum_FBO;
  GLVertexArray fullscreen_VAO;
  std::array<GLVertexArray, 2> VAO;
  std::array<GLBuffer, 2> VBO;
  GLBuffer density_PBO;
  GLBuffer UBO;
  GLVertexArray triad_VAO;
  GLBuffer triad_VBO;
};

class Renderer {
public:
  Renderer();
  void init(const SimulationSnapshot &snapshot);
  bool upload(const SimulationSnapshot &snapshot);
  std::optional<FrameTarget> map_frame_target();
  void change_color(Color::ColorType color);
  void display(int width, int height, const DisplaySettings &settings);
  Camera camera;
private:
  void resize_accumulation(int width, int height);
  void update_camera(int width, int height);
  SpriteShape sprite_shape(bool soft) const;
  void accumulate_particles(int height, const GLProgram &program, const DensityUniforms &u, const SpriteShape &shape);
  void display_glow(int width, int height, const DisplaySettings &settings);
  void display_points(const DisplaySettings &settings);
  void tonemap(const DisplaySettings &settings, float mean_column);
  void generate_triad(GLResources &res, float gmax);
  void display_triad();
  static GLShader compile_shader(GLenum type, const char *path);
  static GLProgram create_shader_program(const char *vertexPath,
                                         const char *fragmentPath);
  static DensityUniforms get_density_uniforms(GLuint program);
  static PointUniforms get_point_uniforms(GLuint program);
  static TonemapUniforms get_tonemap_uniforms(GLuint program);
  std::size_t density_count() const;
  int numbods;
  int draw_index{0};
  bool target_mapped{false};
  int numgrid;
  int accum_width{0};
  int accum_height{0};
  float max_point_size{1.0f};
  float gridlen;
  DensityLimits density_limits;
  std::vector<glm::vec3> color_map;
  GLResources gl;
  DensityUniforms uniforms;
  DensityUniforms sharp_uniforms;
  PointUniforms point_uniforms;
  TonemapUniforms tonemap_uniforms;
  glm::mat4 triad_view_matrix;
};
