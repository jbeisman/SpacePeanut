
#include "acceleration_kernels.hh"
#include "acceleration_par.hh"
#include "parallel_utils.hh"
#include <algorithm>
#include <array>
#include <execution>
#include <numeric>
#include <vector>

void compute_grid_mass_distribution_par(
    const float CVOL_INV, const std::vector<std::array<float, 3>> &pPos,
    float *gMD) {
  const auto *pP = pPos.data();
  parallel_for_chunks(pPos.size(), [CVOL_INV, pP, gMD](std::size_t b,
                                                       std::size_t e) {
    for (std::size_t p = b; p < e; ++p) {
      kernel_grid_mass_CIC(CVOL_INV, pP[p], gMD);
    }
  });
}

void compute_grid_potential_par(
    const int NG, const int NGH, const float kfac,
    fftwf_complex *fMass) {
  std::vector<int> rows(NG * NG);
  std::iota(rows.begin(), rows.end(), 0);
  std::for_each(std::execution::par_unseq, rows.begin(), rows.end(),
                [NG, NGH, kfac, fMass](int ij) {
                  const int i = ij / NG;
                  const int j = ij % NG;
                  for (int k = 0; k < NGH; ++k) {
                    kernel_grid_potential(NG, NGH, kfac, i, j, k, fMass);
                  }
                });
}

void compute_grid_acceleration_par(
    const int NG, const float CLEN,
    const std::vector<float, fftwf_allocator<float>> &gPot,
    std::vector<std::array<float, 3>> &gAcc) {
  const auto *gP = gPot.data();
  auto *gA = gAcc.data();
  const float dnom = 1.0 / (CLEN * 12.0);

  std::vector<int> rows(NG * NG);
  std::iota(rows.begin(), rows.end(), 0);
  std::for_each(std::execution::par_unseq, rows.begin(), rows.end(),
                [NG, dnom, gP, gA](int ij) {
                  kernel_grid_accel_row(NG, ij / NG, ij % NG, dnom, gP, gA);
                });
}

void compute_particle_acceleration_par(
    const std::vector<std::array<float, 3>> &pPos,
    const std::vector<std::array<float, 3>> &gAcc,
    std::vector<std::array<float, 3>> &pAcc) {
  const auto *gA = gAcc.data();
  const auto *pP = pPos.data();
  auto *pA = pAcc.data();
  parallel_for_chunks(pPos.size(), [gA, pP, pA](std::size_t b, std::size_t e) {
    for (std::size_t p = b; p < e; ++p) {
      kernel_part_accel_CIC(pP[p], gA, pA[p]);
    }
  });
}
