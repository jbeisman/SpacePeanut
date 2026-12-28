#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

struct TriadVertex {
  glm::vec3 position;
  glm::vec3 color;
};

inline constexpr std::uint32_t TRIAD_VERTEX_COUNT = 108;

std::vector<TriadVertex> triad_vertices(float gridlen);
glm::mat4 triad_view_matrix(float gridlen);
