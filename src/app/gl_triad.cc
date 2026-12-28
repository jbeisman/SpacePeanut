
#include "gl_renderer.hh"
#include "triad_mesh.hh"

#include <SDL3/SDL.h>
#include <glm/gtc/type_ptr.hpp>

void GLRenderer::generate_triad(GLResources &res, float GMAX) {

  this->triad_view = triad_view_matrix(GMAX);
  const std::vector<TriadVertex> vertices = triad_vertices(GMAX);

  res.triad_VAO = make_gl_vertex_array();
  res.triad_VBO = make_gl_buffer();

  glBindVertexArray(res.triad_VAO.get());
  glBindBuffer(GL_ARRAY_BUFFER, res.triad_VBO.get());
  glBufferData(GL_ARRAY_BUFFER,
               vertices.size() * sizeof(TriadVertex),
               vertices.data(),
               GL_STATIC_DRAW);

  // Position
  glVertexAttribPointer(
  	0, 3, GL_FLOAT, GL_FALSE, sizeof(TriadVertex), reinterpret_cast<void*>(0));
  glEnableVertexAttribArray(0);

  // Color
  glVertexAttribPointer(
  	1, 3, GL_FLOAT, GL_FALSE, sizeof(TriadVertex), reinterpret_cast<void*>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // Unbind vertex array
  glBindVertexArray(0);
}


void GLRenderer::display_triad() {
  
  // Small viewport in corner
  const int size = static_cast<int>(
      100.0f * SDL_GetWindowPixelDensity(SDL_GL_GetCurrentWindow()));
  glViewport(0, 0, size, size);

  // Use triad shader
  glUseProgram(this->gl.program_triad.get());

  // Draw triad over the simulation data
  glClear(GL_DEPTH_BUFFER_BIT);

  // Get view matrix with camera rotation data
  glm::mat4x4 triad_view_rotation_matrix = this->triad_view * this->camera.get_rotation_matrix();
  
  // Update UBO data
  glBindBuffer(GL_UNIFORM_BUFFER, this->gl.UBO.get());
  glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(glm::mat4),
    glm::value_ptr(triad_view_rotation_matrix));
  glBufferSubData(GL_UNIFORM_BUFFER, sizeof(glm::mat4), sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_projection_matrix(1.0f)));
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  // Draw triad
  glBindVertexArray(this->gl.triad_VAO.get());
  glDrawArrays(GL_TRIANGLES, 0, TRIAD_VERTEX_COUNT);
  glBindVertexArray(0);
}

