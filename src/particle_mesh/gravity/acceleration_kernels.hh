
#pragma once

#include "fftw3f_util.hh"
#include "grid_utils.hh"
#include <array>
#include <cstddef>
#include <limits>
#include <utility>

/*
Acceleration kernel code that gets called from inner loops.
*/

// Cloud-in-cell mass density distribution
inline void kernel_grid_mass_CIC(float PARTICLE_WEIGHT,
                                 const std::array<float, 3> &pos, int iXlo,
                                 float *gMD) {
  // Get cloud-in-cell weights (6 float) and indices (3 int)
  auto [fX, fY, fZ, fXX, fYY, fZZ, iX, iY, iZ] =
      GridCIC::get_weights_and_indices(pos, iXlo);
  // Distribute particle mass to 8 grid cells in stencil
  gMD[GridIDX::flatten(iX  , iY  , iZ  )] += (fX  * fY  * fZ  * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX+1, iY  , iZ  )] += (fXX * fY  * fZ  * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX  , iY+1, iZ  )] += (fX  * fYY * fZ  * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX  , iY  , iZ+1)] += (fX  * fY  * fZZ * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX+1, iY+1, iZ  )] += (fXX * fYY * fZ  * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX+1, iY  , iZ+1)] += (fXX * fY  * fZZ * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX  , iY+1, iZ+1)] += (fX  * fYY * fZZ * PARTICLE_WEIGHT);
  gMD[GridIDX::flatten(iX+1, iY+1, iZ+1)] += (fXX * fYY * fZZ * PARTICLE_WEIGHT);
}

// Solve Poisson's equation for gravitational potential in Fourier Space
inline void kernel_grid_potential(int NG, int NGH, float kfac, int i, int j,
                                  int k, fftwf_complex *fMass) {
  // Frequency domain aliasing
  int wX = (i < NGH) ? i : i - NG;
  int wY = (j < NGH) ? j : j - NG;
  int wZ = k;

  // Compute wave numbers
  float k_squared = static_cast<float>(wX * wX + wY * wY + wZ * wZ);
  float k_squared_inv = 
    (k_squared < std::numeric_limits<float>::epsilon()) ? 0.0f : kfac / k_squared;

  // Compute potential in Fourier space
  const std::size_t fft_idx =
      (static_cast<std::size_t>(i) * NG + j) * NGH + k;
  fMass[fft_idx][0] *= k_squared_inv;
  fMass[fft_idx][1] *= k_squared_inv;
}

// Calculate grid acceleration from gradient of potential via 4th-order central finite difference
inline void kernel_grid_accel_row(int NG, int i, int j, float dnom,
                                  const float *gP, std::array<float, 3> *gA) {
  const auto plane = [NG](int i) {
    return static_cast<std::size_t>((i + NG) % NG) * NG * NG;
  };
  const auto line = [NG](int j) {
    return static_cast<std::size_t>((j + NG) % NG) * NG;
  };
  const auto wrap = [NG](int k) { return (k + NG) % NG; };

  const std::size_t i0 = plane(i);
  const std::size_t j0 = line(j);
  const float *xm2 = gP + plane(i-2) + j0;
  const float *xm1 = gP + plane(i-1) + j0;
  const float *xp1 = gP + plane(i+1) + j0;
  const float *xp2 = gP + plane(i+2) + j0;
  const float *ym2 = gP + i0 + line(j-2);
  const float *ym1 = gP + i0 + line(j-1);
  const float *yp1 = gP + i0 + line(j+1);
  const float *yp2 = gP + i0 + line(j+2);
  const float *row = gP + i0 + j0;
  std::array<float, 3> *out = gA + i0 + j0;

  for (int k = 0; k < NG; ++k) {
    out[k][0] = dnom * (xm2[k] - 8*xm1[k] + 8*xp1[k] - xp2[k]);
    out[k][1] = dnom * (ym2[k] - 8*ym1[k] + 8*yp1[k] - yp2[k]);
  }
  for (int k : {0, 1, NG-2, NG-1}) {
    out[k][2] = dnom * (row[wrap(k-2)] - 8*row[wrap(k-1)] + 8*row[wrap(k+1)] - row[wrap(k+2)]);
  }
  for (int k = 2; k < NG-2; ++k) {
    out[k][2] = dnom * (row[k-2] - 8*row[k-1] + 8*row[k+1] - row[k+2]);
  }
}

// Cloud-in-cell interpolation of acceleration onto particles
inline void kernel_part_accel_CIC(const std::array<float, 3> &pos,
                                  const std::array<float, 3> *gA,
                                  std::array<float, 3> &pA) {
  // Get cloud-in-cell weights (6 float) and indices (3 int)
  auto [fX, fY, fZ, fXX, fYY, fZZ, iX, iY, iZ] =
      GridCIC::get_weights_and_indices(pos);
  // Collect accelerations from 8 grid cells in stencil
  const std::size_t idx[8] = {
      GridIDX::flatten(iX,   iY,   iZ  ),
      GridIDX::flatten(iX+1, iY,   iZ  ),
      GridIDX::flatten(iX,   iY+1, iZ  ),
      GridIDX::flatten(iX,   iY,   iZ+1),
      GridIDX::flatten(iX+1, iY+1, iZ  ),
      GridIDX::flatten(iX+1, iY,   iZ+1),
      GridIDX::flatten(iX,   iY+1, iZ+1),
      GridIDX::flatten(iX+1, iY+1, iZ+1)};
  const float w[8] = {
      fX  * fY  * fZ,
      fXX * fY  * fZ,
      fX  * fYY * fZ,
      fX  * fY  * fZZ,
      fXX * fYY * fZ,
      fXX * fY  * fZZ,
      fX  * fYY * fZZ,
      fXX * fYY * fZZ};
  float aX = 0.0f, aY = 0.0f, aZ = 0.0f;
  for (int c = 0; c < 8; c++) {
    const auto &g = gA[idx[c]];
    aX += w[c] * g[0];
    aY += w[c] * g[1];
    aZ += w[c] * g[2];
  }
  pA = {aX, aY, aZ};
}
