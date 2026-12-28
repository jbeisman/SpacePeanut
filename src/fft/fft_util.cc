#include "fft_util.hh"
#include "parallel_utils.hh"

#include "ducc0/fft/fftnd_impl.h"

#include <cstddef>

namespace {
using Complex = std::complex<float>;
using Shape = ducc0::fmav_info::shape_t;

const Shape AXES{0, 1, 2};

Shape grid_shape(std::size_t n) { return {n, n, n}; }
Shape spectrum_shape(std::size_t n) { return {n, n, n / 2 + 1}; }
}

void fft_util::forward(const int n, const float *grid, std::complex<float> *spectrum) {
  ducc0::r2c(ducc0::cfmav<float>(grid, grid_shape(n)),
             ducc0::vfmav<Complex>(spectrum, spectrum_shape(n)),
             AXES, true, 1.0f, worker_count());
}

void fft_util::inverse_in_place(const int n, std::complex<float> *spectrum, float *grid) {
  ducc0::c2r_mut(ducc0::vfmav<Complex>(spectrum, spectrum_shape(n)),
                 ducc0::vfmav<float>(grid, grid_shape(n)),
                 AXES, false, 1.0f, worker_count());
}
