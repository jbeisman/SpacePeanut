#pragma once

#include <array>
#include <complex>

namespace fft_util {

inline constexpr std::array<int, 5> GRID_SIZES{32, 64, 128, 256, 512};

void forward(int n, const float *grid, std::complex<float> *spectrum);
void inverse_in_place(int n, std::complex<float> *spectrum, float *grid);

} // namespace fft_util
