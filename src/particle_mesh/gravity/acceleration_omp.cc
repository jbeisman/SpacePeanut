
#include "acceleration_kernels.hh"
#include "acceleration_par.hh"
#include "private_grid_deposit.hh"
#include <array>
#include <omp.h>
#include <vector>

namespace {
PrivateGrids private_grids;
}

int compute_grid_mass_distribution_par(
    const int NG, const float PARTICLE_WEIGHT,
    const std::vector<std::array<float, 3>> &pPos, float *gMD) {
  return deposit_mass_private(
      NG, PARTICLE_WEIGHT, pPos, gMD, omp_get_max_threads(), private_grids,
      [](const int n, const auto &fn) {
#pragma omp parallel for schedule(static, 1)
        for (int c = 0; c < n; ++c) {
          fn(c);
        }
      });
}

void compute_grid_potential_par(
    const int NG, const int NGH, const float kfac,
    fftwf_complex *fMass) {
#pragma omp parallel for
  for (int i = 0; i < NG; ++i) {
    for (int j = 0; j < NG; ++j) {
      for (int k = 0; k < NGH; ++k) {
        kernel_grid_potential(NG, NGH, kfac, i, j, k, fMass);
      }
    }
  }
}

void compute_grid_acceleration_par(
    const int NG, const float CLEN,
    const std::vector<float, fftwf_allocator<float>> &gPot,
    std::vector<std::array<float, 3>> &gAcc) {
  const auto *gP = gPot.data();
  auto *gA = gAcc.data();
  const float dnom = 1.0 / (CLEN * 12.0);

#pragma omp parallel for
  for (int i = 0; i < NG; ++i) {
    for (int j = 0; j < NG; ++j) {
      kernel_grid_accel_row(NG, i, j, dnom, gP, gA);
    }
  }
}

void compute_particle_acceleration_par(
    const std::vector<std::array<float, 3>> &pPos,
    const std::vector<std::array<float, 3>> &gAcc,
    std::vector<std::array<float, 3>> &pAcc) {
  const auto *gA = gAcc.data();
  auto *pA = pAcc.data();

#pragma omp parallel for
  for (std::size_t i = 0; i < pPos.size(); i++) {
    kernel_part_accel_CIC(pPos[i], gA, pA[i]);
  }
}
