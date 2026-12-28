
#pragma once

#include <array>
#include <fftw3.h>
#include <filesystem>
#include <memory>
#include <mutex>

namespace fft_util {

inline constexpr std::array<int, 5> GRID_SIZES{32, 64, 128, 256, 512};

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

std::timed_mutex &planner_mutex();
void init_threads();
void init_fftw3f(const std::filesystem::path &wisdom_path = {},
                 const std::filesystem::path &bundled_wisdom_path = {});
void cleanup_fftw3f();
std::filesystem::path wisdom_file_name();
void measure_wisdom(const std::filesystem::path &output);
std::unique_ptr<Plans> create_plans(const int NGRID, float *mass,
                                    float *potential, fftwf_complex *mass_fft);
} // namespace fft_util
