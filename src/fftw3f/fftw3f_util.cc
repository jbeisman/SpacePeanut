
#include "fftw3f_util.hh"
#include <algorithm>
#include <csignal>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>

#if defined(USE_STD_PARALLEL)
#include <thread>
#elif defined(USE_OPENMP)
#include <omp.h>
#endif

int fft_util::plan_thread_count() {
#if defined(USE_STD_PARALLEL)
  return static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
#elif defined(USE_OPENMP)
  return omp_get_max_threads();
#endif
}

std::filesystem::path fft_util::wisdom_file_name() {
  return "fftwf_wisdom_" + std::to_string(plan_thread_count()) + "_threads";
}

namespace {
std::filesystem::path wisdom_file;
}

void fft_util::init_fftw3f(const std::filesystem::path &wisdom_path,
                           const std::filesystem::path &bundled_wisdom_path) {
  fftwf_init_threads();
  fftwf_plan_with_nthreads(plan_thread_count());
  if (!bundled_wisdom_path.empty()) {
    fftwf_import_wisdom_from_filename(bundled_wisdom_path.c_str());
  }
  wisdom_file = wisdom_path;
  if (!wisdom_file.empty()) {
    fftwf_import_wisdom_from_filename(wisdom_file.c_str());
  }
}

void fft_util::cleanup_fftw3f() {
  // fftwf_init_threads must be called before fftwf_cleanup_threads
  // fftwf_init_threads can be called multiple times without error
  // call it now to prevent memory errors if application terminates before simulator initialization
  fftwf_init_threads();
  fftwf_cleanup_threads();
}

std::unique_ptr<fft_util::Plans>
fft_util::create_plans(const int NGRID, float *mass, float *potential,
                       fftwf_complex *mass_fft) {

  fftwf_plan r2c_plan =
      fftwf_plan_dft_r2c_3d(NGRID, NGRID, NGRID, mass, mass_fft, FFTW_MEASURE);

  if (!r2c_plan) {
    throw std::runtime_error("Failed to initialize FFTW float R2C plan.");
  }

  fftwf_plan c2r_plan =
      fftwf_plan_dft_c2r_3d(NGRID, NGRID, NGRID, mass_fft, potential, FFTW_MEASURE);

  if (!c2r_plan) {
    fftwf_destroy_plan(r2c_plan);
    throw std::runtime_error("Failed to initialize FFTW float C2R plan.");
  }

  if (!wisdom_file.empty()) {
    fftwf_export_wisdom_to_filename(wisdom_file.c_str());
  }

  return std::make_unique<fft_util::Plans>(r2c_plan, c2r_plan);
}

fft_util::Plans::Plans(fftwf_plan r2c, fftwf_plan c2r)
  : r2c_plan(r2c), c2r_plan(c2r) {}

fft_util::Plans::~Plans() {
  if (this->r2c_plan) fftwf_destroy_plan(this->r2c_plan);
  if (this->c2r_plan) fftwf_destroy_plan(this->c2r_plan);
}

namespace {
char attempt_marker[4096];

void stop_measuring(int signal) {
  unlink(attempt_marker);
  _exit(128 + signal);
}
}

void fft_util::measure_wisdom(const std::filesystem::path &output) {
  std::filesystem::path partial = output;
  partial += ".partial";
  std::filesystem::path marker = output;
  marker += ".attempt";

  int unfinished_size = 0;
  if (std::ifstream in(marker); in) {
    in >> unfinished_size;
  }

  const std::string marker_name = marker.string();
  if (marker_name.size() < sizeof(attempt_marker)) {
    std::copy(marker_name.begin(), marker_name.end(), attempt_marker);
    attempt_marker[marker_name.size()] = '\0';
  }
  std::signal(SIGINT, stop_measuring);
  std::signal(SIGTERM, stop_measuring);

  init_fftw3f(partial);
  for (const int n : GRID_SIZES) {
    if (unfinished_size > 0 && n >= unfinished_size) {
      std::cerr << "Skipping the " << n << "^3 grid because measuring a "
                << unfinished_size << "^3 grid did not finish last time; it will be "
                << "measured when first used." << std::endl;
      continue;
    }
    {
      std::ofstream out(marker, std::ios::trunc);
      out << n << std::endl;
    }
    std::cout << "Measuring FFTW plans for a " << n << "^3 grid on "
              << plan_thread_count() << " threads..." << std::endl;
    const std::size_t ng = static_cast<std::size_t>(n);
    const std::size_t nreal = ng * ng * ng;
    const std::size_t ncomplex = ng * ng * (ng / 2 + 1);
    float *mass = fftwf_alloc_real(nreal);
    float *potential = fftwf_alloc_real(nreal);
    fftwf_complex *mass_fft = fftwf_alloc_complex(ncomplex);
    if (mass && potential && mass_fft) {
      create_plans(n, mass, potential, mass_fft).reset();
    } else {
      std::cerr << "Not enough memory to measure a " << n
                << "^3 grid; it will be measured when first used." << std::endl;
    }
    fftwf_free(mass);
    fftwf_free(potential);
    fftwf_free(mass_fft);
  }
  fftwf_export_wisdom_to_filename(partial.c_str());
  cleanup_fftw3f();
  std::filesystem::rename(partial, output);
  std::error_code ec;
  std::filesystem::remove(marker, ec);
}
