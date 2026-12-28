
#include "gl_renderer.hh"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

void GLRenderer::generate_triad(GLResources &res, float GMAX) {

	// Generate and store view matrix for triad viewport
  this->triad_view_matrix = glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, -0.2f * GMAX));

  // Pack triad vertex position and color together
  // x is red, y is green, z is blue
  const float arm_length = 0.1f * GMAX;
  const float half_width = 0.0025f * GMAX;
  const glm::vec3 tips[3] = {
      {-arm_length, 0.f, 0.f}, {0.f, arm_length, 0.f}, {0.f, 0.f, -arm_length}};
  const int box_corners[36] = {
      0, 1, 3, 0, 3, 2,  4, 5, 7, 4, 7, 6,  0, 1, 5, 0, 5, 4,
      2, 3, 7, 2, 7, 6,  0, 2, 6, 0, 6, 4,  1, 3, 7, 1, 7, 5};

  std::vector<float> triad_data;
  for (int axis = 0; axis < 3; axis++) {
    const glm::vec3 low = glm::min(tips[axis], glm::vec3(-half_width));
    const glm::vec3 high = glm::max(tips[axis], glm::vec3(half_width));
    for (int corner : box_corners) {
      for (int i = 0; i < 3; i++) {
        triad_data.push_back((corner >> i) & 1 ? high[i] : low[i]);
      }
      for (int i = 0; i < 3; i++) {
        triad_data.push_back(i == axis ? 1.f : 0.f);
      }
    }
  }

  res.triad_VAO = make_gl_vertex_array();
  res.triad_VBO = make_gl_buffer();

  glBindVertexArray(res.triad_VAO.get());
  glBindBuffer(GL_ARRAY_BUFFER, res.triad_VBO.get());
  glBufferData(GL_ARRAY_BUFFER,
               triad_data.size()*sizeof(float),
               triad_data.data(),
               GL_STATIC_DRAW);

  // Position
  glVertexAttribPointer(
  	0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(0));
  glEnableVertexAttribArray(0);

  // Color
  glVertexAttribPointer(
  	1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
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
  glm::mat4x4 triad_view_rotation_matrix = triad_view_matrix * this->camera.get_rotation_matrix();
  
  // Update UBO data
  glBindBuffer(GL_UNIFORM_BUFFER, this->gl.UBO.get());
  glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(glm::mat4),
    glm::value_ptr(triad_view_rotation_matrix));
  glBufferSubData(GL_UNIFORM_BUFFER, sizeof(glm::mat4), sizeof(glm::mat4),
    glm::value_ptr(this->camera.get_projection_matrix(1.0f)));
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  // Draw triad
  glBindVertexArray(this->gl.triad_VAO.get());
  glDrawArrays(GL_TRIANGLES, 0, 108);
  glBindVertexArray(0);
}

