#pragma once

#include <array>
#include <vector>

void sort_particles_by_cell(const float GMAX, const int NGRID,
                            std::vector<std::array<float, 3>> &pPos,
                            std::vector<std::array<float, 3>> &pVel,
                            std::vector<std::array<float, 3>> &pAcc);
