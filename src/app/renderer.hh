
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

struct DensityUniforms {
  GLint grid_origin;
  GLint grid_size;
  GLint position_scale;
  GLint density_min;
  GLint density_max;
  GLint density_texture;
  GLint color_texture;
};

struct GLResources {
  GLProgram program_log;
  GLProgram program_lin;
  GLProgram program_triad;
  GLTexture texture_3D;
  GLTexture texture_color;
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
  void display(float aspect_ratio, float mass_clip_factor, bool log_scale);
  Camera camera;
private:
  void generate_triad(GLResources &res, float gmax);
  void display_triad();
  static GLShader compile_shader(GLenum type, const char *path);
  static GLProgram create_shader_program(const char *vertexPath,
                                         const char *fragmentPath);
  static DensityUniforms get_density_uniforms(GLuint program);
  std::size_t density_count() const;
  int numbods;
  int draw_index{0};
  bool target_mapped{false};
  int numgrid;
  float gridlen;
  DensityLimits density_limits;
  std::vector<glm::vec3> color_map;
  GLResources gl;
  DensityUniforms uniforms_log;
  DensityUniforms uniforms_lin;
  glm::mat4 triad_view_matrix;
};
