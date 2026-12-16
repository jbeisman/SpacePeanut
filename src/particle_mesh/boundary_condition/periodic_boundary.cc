
#include "periodic_boundary.hh"
#include "parallel_utils.hh"
#include <cmath>

namespace {
inline float boundary_condition(float GMAX, float pX) {
  return (pX < 0.0f || pX >= GMAX) ? pX - GMAX * std::floor(pX / GMAX) : pX;
}
}

void enforce_periodic_boundary_conditions(
    const float &GMAX, std::vector<std::array<float, 3>> &pPos) {
  const float G = GMAX;
  auto *pos = pPos.data();
  parallel_for_chunks(pPos.size(), [G, pos](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      pos[i][0] = boundary_condition(G, pos[i][0]);
      pos[i][1] = boundary_condition(G, pos[i][1]);
      pos[i][2] = boundary_condition(G, pos[i][2]);
    }
  });
}
