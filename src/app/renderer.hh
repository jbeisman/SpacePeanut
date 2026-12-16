
#pragma once

#include <fstream>
#include <memory>
#include <vector>

#include "color_palette.hh"
#include "camera.hh"
#include "gl_handle.hh"
#include "simulator.hh"

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

struct DensityUniforms {
  GLint grid_origin;
  GLint grid_size;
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
  GLVertexArray VAO;
  GLBuffer VBO;
  GLBuffer UBO;
  GLVertexArray triad_VAO;
  GLBuffer triad_VBO;
};

struct DensityLimits {
  float log_min;
  float log_max;
  float linear_min;
  float linear_max;
};

class Renderer {
public:
  Renderer();
  void init(double RSHIFT, int NSTEPS, int NBODS, int NGRID, float GMAX,
            const InitOptions &init_options);
  void change_color(Color::ColorType color);
  void update(float evolution_speed, bool reverse_time);
  void display(float aspect_ratio, float mass_clip_factor, bool log_scale);
  void reset_simulator();
  Camera camera;
  double current_redshift;
private:
  void generate_triad(GLResources &res, float gmax);
  void display_triad();
  static GLShader compile_shader(GLenum type, const char *path);
  static GLProgram create_shader_program(const char *vertexPath,
                                         const char *fragmentPath);
  static DensityUniforms get_density_uniforms(GLuint program);
  std::unique_ptr<ParticleMeshSimulator> simulator;
  int numbods;
  int numgrid;
  float gridlen;
  DensityLimits density_limits;
  std::vector<glm::vec3> color_map;
  GLResources gl;
  DensityUniforms uniforms_log;
  DensityUniforms uniforms_lin;
  glm::mat4 triad_view_matrix;
};
