
#pragma once

#include <fstream>
#include <memory>
#include <vector>

#include "color_palette.hh"
#include "camera.hh"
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

struct DensityLimits {
  float log_min;
  float log_max;
  float linear_min;
  float linear_max;
};

class Renderer {
public:
  Renderer();
  ~Renderer();
  void init(double RSHIFT, int NSTEPS, int NBODS, int NGRID, float GMAX,
            const InitOptions &init_options);
  void change_color(Color::ColorType color);
  void update(float evolution_speed, bool reverse_time);
  void display(float aspect_ratio, float mass_clip_factor, bool log_scale);
  void reset_simulator();
  Camera camera;
  double current_redshift;
  int num_particles() const { return numbods; }
private:
  void release_gl();
  void generate_triad(float gmax);
  void display_triad();
  GLuint compile_shader(GLenum type, const char *path);
  GLuint create_shader_program(const char *vertexPath, const char *fragmentPath);
  static DensityUniforms get_density_uniforms(GLuint program);
  std::unique_ptr<ParticleMeshSimulator> simulator;
  int numbods;
  int numgrid;
  float gridlen;
  DensityLimits density_limits;
  std::vector<glm::vec3> color_map;
  GLuint shader_program_log;
  GLuint shader_program_lin;
  GLuint shader_program_triad;
  GLuint texture_3D;
  GLuint texture_color;
  GLuint VAO;
  GLuint VBO;
  GLuint UBO;
  GLuint triad_VAO;
  GLuint triad_VBO;
  DensityUniforms uniforms_log;
  DensityUniforms uniforms_lin;
  glm::mat4 triad_view_matrix;
};
