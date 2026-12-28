#include "triad_mesh.hh"

#include <glm/gtc/matrix_transform.hpp>

std::vector<TriadVertex> triad_vertices(float gridlen) {
  const float arm_length = 0.1f * gridlen;
  const float half_width = 0.0025f * gridlen;
  const glm::vec3 tips[3] = {
      {-arm_length, 0.f, 0.f}, {0.f, arm_length, 0.f}, {0.f, 0.f, -arm_length}};
  const int box_corners[36] = {
      0, 1, 3, 0, 3, 2,  4, 5, 7, 4, 7, 6,  0, 1, 5, 0, 5, 4,
      2, 3, 7, 2, 7, 6,  0, 2, 6, 0, 6, 4,  1, 3, 7, 1, 7, 5};

  std::vector<TriadVertex> vertices;
  vertices.reserve(TRIAD_VERTEX_COUNT);
  for (int axis = 0; axis < 3; axis++) {
    const glm::vec3 low = glm::min(tips[axis], glm::vec3(-half_width));
    const glm::vec3 high = glm::max(tips[axis], glm::vec3(half_width));
    for (int corner : box_corners) {
      TriadVertex vertex{};
      for (int i = 0; i < 3; i++) {
        vertex.position[i] = (corner >> i) & 1 ? high[i] : low[i];
        vertex.color[i] = i == axis ? 1.f : 0.f;
      }
      vertices.push_back(vertex);
    }
  }
  return vertices;
}

glm::mat4 triad_view_matrix(float gridlen) {
  return glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, -0.2f * gridlen));
}
