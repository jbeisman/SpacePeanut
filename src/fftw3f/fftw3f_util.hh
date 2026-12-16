
#pragma once

#include <fftw3.h>
#include <filesystem>
#include <memory>

namespace fft_util {

class Plans {
public:
  Plans() = default;
  Plans(fftwf_plan r2c, fftwf_plan c2r);
  Plans(const Plans &) = delete;
  Plans &operator=(const Plans &) = delete;
  ~Plans();
  fftwf_plan r2c_plan = nullptr;
  fftwf_plan c2r_plan = nullptr;
};

void init_fftw3f(const std::filesystem::path &wisdom_path = {});
void cleanup_fftw3f();
std::unique_ptr<Plans> create_plans(const int NGRID, float *mass,
                                    float *potential, fftwf_complex *mass_fft);
} // namespace fft_util
