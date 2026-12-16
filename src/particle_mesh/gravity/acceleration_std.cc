
#include "acceleration_kernels.hh"
#include "acceleration_par.hh"
#include <algorithm>
#include <array>
#include <execution>
#include <numeric>
#include <vector>

void compute_grid_mass_distribution_par(
    const float CVOL_INV, const std::vector<std::array<float, 3>> &pPos,
    float *gMD) {
  std::for_each(std::execution::par_unseq, pPos.begin(), pPos.end(),
                [CVOL_INV, gMD](const auto &pos) {
                  kernel_grid_mass_CIC(CVOL_INV, pos, gMD);
                });
}

void compute_grid_potential_par(
    const int NG, const int NGH, const float kfac,
    const std::vector<std::array<short int, 3>> &fft_i, fftwf_complex *fMass) {
  std::for_each(std::execution::par_unseq, fft_i.begin(), fft_i.end(),
                [NG, NGH, kfac, fMass](const auto &ijk) {
                  auto [i, j, k] = ijk;
                  kernel_grid_potential(NG, NGH, kfac, static_cast<int>(i),
                                        static_cast<int>(j),
                                        static_cast<int>(k), fMass);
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
  std::transform(std::execution::par_unseq, pPos.begin(), pPos.end(),
                 pAcc.begin(), pAcc.begin(), [gA](const auto &pos, auto &pA) {
                   kernel_part_accel_CIC(pos, gA, pA);
                   return pA;
                 });
}
