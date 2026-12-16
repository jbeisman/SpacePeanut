#pragma once

#include <array>
#include <cstdint>
#include <vector>

struct SortBuffers {
  std::vector<std::uint32_t> key;
  std::vector<std::uint32_t> hist;
  std::vector<std::uint32_t> range_total;
  std::vector<std::array<float, 3>> pos;
  std::vector<std::array<float, 3>> vel;
  std::vector<std::array<float, 3>> acc;
};

void sort_particles_by_cell(const float GMAX, const int NGRID,
                            std::vector<std::array<float, 3>> &pPos,
                            std::vector<std::array<float, 3>> &pVel,
                            std::vector<std::array<float, 3>> &pAcc,
                            SortBuffers &buf);
