#include "initial_conditions.hh"
#include "fftw3f_allocator.hh"
#include "lambdaCDM.hh"
#include "parallel_utils.hh"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdlib>
#include <fftw3.h>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>

namespace {

constexpr double SPECTRAL_INDEX = 0.965;
constexpr double SIGMA8 = 0.811;
constexpr double SHAPE_GAMMA = CDM::omega_m * CDM::H0 / 100.0;
constexpr float RANDOM_VELOCITY_LIMIT = 10000.0f;
constexpr float JITTER_RADIUS_SPACINGS = 0.5f;
constexpr std::size_t CANCEL_CHECK_INTERVAL = std::size_t{1} << 18;

bool is_cancelled(const std::atomic<bool> *cancelled) {
  return cancelled && cancelled->load(std::memory_order_relaxed);
}

double transfer_bbks(double k) {
  const double q = k / SHAPE_GAMMA;
  return std::log(1.0 + 2.34 * q) / (2.34 * q) *
         std::pow(1.0 + 3.89 * q + std::pow(16.1 * q, 2) +
                      std::pow(5.46 * q, 3) + std::pow(6.71 * q, 4),
                  -0.25);
}

double unnormalized_power(double k) {
  const double t = transfer_bbks(k);
  return std::pow(k, SPECTRAL_INDEX) * t * t;
}

double power_normalization() {
  constexpr double RADIUS = 8.0;
  constexpr int STEPS = 4096;
  const double lnk_min = std::log(1e-5);
  const double lnk_max = std::log(1e2);
  const double dlnk = (lnk_max - lnk_min) / STEPS;
  double variance = 0.0;
  for (int s = 0; s < STEPS; ++s) {
    const double k = std::exp(lnk_min + (s + 0.5) * dlnk);
    const double x = k * RADIUS;
    const double window = 3.0 * (std::sin(x) - x * std::cos(x)) / (x * x * x);
    variance += unnormalized_power(k) * window * window * k * k * k * dlnk;
  }
  variance /= 2.0 * std::numbers::pi * std::numbers::pi;
  return SIGMA8 * SIGMA8 / variance;
}

struct Growth {
  double factor;
  double rate;
};

Growth solve_growth(double a) {
  constexpr double A_START = 1e-4;
  constexpr int STEPS = 2000;
  const double start = std::log(A_START);
  const double h = (std::log(a) - start) / STEPS;

  const auto accel = [](double lna, double d, double dd) {
    const double s = std::exp(lna);
    const double H = compute_H(static_cast<float>(s));
    const double source = G() / (s * s * s * H * H);
    return -(2.0 + compute_dlnH_dlna(static_cast<float>(s))) * dd + source * d;
  };

  double d = A_START;
  double dd = A_START;
  for (int i = 0; i < STEPS; ++i) {
    const double t = start + i * h;
    const double k1 = dd;
    const double l1 = accel(t, d, dd);
    const double k2 = dd + 0.5 * h * l1;
    const double l2 = accel(t + 0.5 * h, d + 0.5 * h * k1, k2);
    const double k3 = dd + 0.5 * h * l2;
    const double l3 = accel(t + 0.5 * h, d + 0.5 * h * k2, k3);
    const double k4 = dd + h * l3;
    const double l4 = accel(t + h, d + h * k3, k4);
    d += h * (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0;
    dd += h * (l1 + 2.0 * l2 + 2.0 * l3 + l4) / 6.0;
  }
  return {d, dd / d};
}

std::uint64_t mix(std::uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

std::complex<double> gaussian_mode(std::uint32_t seed, int kx, int ky, int kz) {
  const bool mirrored = kz == 0 && (kx < 0 || (kx == 0 && ky < 0));
  if (mirrored) {
    kx = -kx;
    ky = -ky;
  }
  std::uint64_t state = mix(seed);
  for (const int k : {kx, ky, kz}) {
    state = mix(state ^ static_cast<std::uint32_t>(k));
  }
  const double u1 = ((state >> 11) + 1) * 0x1.0p-53;
  const double u2 = (mix(state) >> 11) * 0x1.0p-53;
  const auto mode = std::polar(std::sqrt(-std::log(u1)),
                               2.0 * std::numbers::pi * u2);
  return mirrored ? std::conj(mode) : mode;
}

bool fft_friendly(int n) {
  for (const int f : {2, 3, 5, 7}) {
    while (n % f == 0) n /= f;
  }
  return n == 1;
}

int lattice_side(std::size_t nbods) {
  const auto cube = [](int n) { return static_cast<double>(n) * n * n; };
  const double target = static_cast<double>(nbods);
  int below = std::max(2, static_cast<int>(std::cbrt(target)));
  while (below > 2 && !fft_friendly(below)) --below;
  int above = below + 1;
  while (!fft_friendly(above)) ++above;
  if (cube(above) > std::numeric_limits<int>::max()) return below;
  return std::abs(cube(above) - target) < std::abs(cube(below) - target) ? above : below;
}


void initialize_random(std::vector<std::array<float, 3>> &Vec,
                       const float min_value, const float max_value,
                       const std::uint32_t seed, const std::uint32_t stream,
                       const std::atomic<bool> *cancelled) {
  std::seed_seq sequence{seed, stream};
  std::mt19937 generator(sequence);
  std::uniform_real_distribution<float> distribution(min_value, max_value);
  for (std::size_t p = 0; p < Vec.size(); ++p) {
    if (p % CANCEL_CHECK_INTERVAL == 0 && is_cancelled(cancelled)) return;
    auto &elem = Vec[p];
    elem[0] = distribution(generator);
    elem[1] = distribution(generator);
    elem[2] = distribution(generator);
  }
}

void initialize_zeldovich(std::vector<std::array<float, 3>> &pPos,
                          std::vector<std::array<float, 3>> &pVel,
                          const float box_length, const float a,
                          const std::uint32_t seed, const bool jitter,
                          const std::atomic<bool> *cancelled) {
  const int n = lattice_side(pPos.size());
  const int nh = n / 2 + 1;
  const std::size_t nreal = static_cast<std::size_t>(n) * n * n;
  const std::size_t ncomplex = static_cast<std::size_t>(n) * n * nh;
  if (pPos.size() != nreal) {
    throw std::invalid_argument("Zel'dovich needs a cubic number of particles.");
  }

  std::vector<float, fftwf_allocator<float>> psi(nreal);
  std::vector<std::complex<float>, fftwf_allocator<std::complex<float>>> work(ncomplex);
  std::vector<std::complex<float>> delta(ncomplex);

  char *wisdom = fftwf_export_wisdom_to_string();
  fftwf_forget_wisdom();
  const std::unique_ptr<fftwf_plan_s, decltype(&fftwf_destroy_plan)> plan(fftwf_plan_dft_c2r_3d(
      n, n, n, reinterpret_cast<fftwf_complex *>(work.data()), psi.data(),
      FFTW_ESTIMATE), &fftwf_destroy_plan);
  fftwf_forget_wisdom();
  if (wisdom) {
    fftwf_import_wisdom_from_string(wisdom);
    std::free(wisdom);
  }
  if (!plan) {
    throw std::runtime_error("Failed to initialize FFTW displacement plan.");
  }

  const double k_fundamental = 2.0 * std::numbers::pi / box_length;
  const double volume = std::pow(static_cast<double>(box_length), 3);
  const Growth growth = solve_growth(a);
  const double amplitude = std::sqrt(power_normalization() / volume) *
                           growth.factor /
                           solve_growth(1.0).factor;
  const auto wave = [n](int i) { return i < (n + 1) / 2 ? i : i - n; };
  const auto is_nyquist = [n](int k) { return 2 * std::abs(k) >= n; };

  for (int i = 0; i < n; ++i) {
    if (is_cancelled(cancelled)) return;
    for (int j = 0; j < n; ++j) {
      for (int k = 0; k < nh; ++k) {
        const int kx = wave(i);
        const int ky = wave(j);
        const std::size_t idx = (static_cast<std::size_t>(i) * n + j) * nh + k;
        if ((kx == 0 && ky == 0 && k == 0) || is_nyquist(kx) ||
            is_nyquist(ky) || is_nyquist(k)) {
          continue;
        }
        const double kmag =
            k_fundamental * std::sqrt(double(kx) * kx + double(ky) * ky + double(k) * k);
        const auto cell_center = std::polar(1.0, std::numbers::pi * (kx + ky + k) / n);
        delta[idx] = std::complex<float>(
            amplitude * std::sqrt(unnormalized_power(kmag)) * cell_center *
            gaussian_mode(seed, kx, ky, k));
      }
    }
  }

  for (int axis = 0; axis < 3; ++axis) {
    for (int i = 0; i < n; ++i) {
      if (is_cancelled(cancelled)) return;
      for (int j = 0; j < n; ++j) {
        for (int k = 0; k < nh; ++k) {
          const std::array<int, 3> wv = {wave(i), wave(j), k};
          const std::size_t idx = (static_cast<std::size_t>(i) * n + j) * nh + k;
          const double k2 = double(wv[0]) * wv[0] + double(wv[1]) * wv[1] +
                            double(wv[2]) * wv[2];
          const float factor =
              k2 > 0.0 ? static_cast<float>(wv[axis] / (k2 * k_fundamental)) : 0.0f;
          work[idx] = std::complex<float>(-delta[idx].imag() * factor,
                                          delta[idx].real() * factor);
        }
      }
    }
    fftwf_execute(plan.get());
    for (std::size_t p = 0; p < nreal; ++p) {
      if (p % CANCEL_CHECK_INTERVAL == 0 && is_cancelled(cancelled)) return;
      pVel[p][axis] = psi[p];
    }
  }

  const float velocity_factor = static_cast<float>(
      double(a) * a * compute_H(a) * growth.rate);
  const float spacing = box_length / n;
  std::seed_seq sequence{seed, 2u};
  std::mt19937 generator(sequence);
  const float radius = JITTER_RADIUS_SPACINGS * spacing;
  std::uniform_real_distribution<float> offset(-radius, radius);
  std::size_t p = 0;
  for (int i = 0; i < n; ++i) {
    if (is_cancelled(cancelled)) return;
    for (int j = 0; j < n; ++j) {
      for (int k = 0; k < n; ++k, ++p) {
        const std::array<int, 3> cell = {i, j, k};
        for (int axis = 0; axis < 3; ++axis) {
          const float x = (cell[axis] + 0.5f) * spacing +
                          (jitter ? offset(generator) : 0.0f) +
                          pVel[p][axis];
          pPos[p][axis] = x - box_length * std::floor(x / box_length);
          pVel[p][axis] *= velocity_factor;
        }
      }
    }
  }
}

}

int particle_count(int requested, InitMethod method) {
  if (method != InitMethod::Zeldovich) return requested;
  const int n = lattice_side(requested);
  return n * n * n;
}

int adjacent_lattice_count(int requested, int direction) {
  const int current = lattice_side(static_cast<std::size_t>(std::max(requested, 1)));
  int side = current;
  do {
    side += direction < 0 ? -1 : 1;
  } while (side > 2 && !fft_friendly(side));
  if (side < 2) return current * current * current;
  if (static_cast<double>(side) * side * side > std::numeric_limits<int>::max()) {
    return current * current * current;
  }
  return side * side * side;
}

std::size_t estimate_init_bytes(int particles, int ngrid) {
  constexpr std::size_t BYTES_PER_PARTICLE = 3 * 12 + 3 * 12 + 4 + 8 + 2 * 8;
  constexpr std::size_t BYTES_PER_CELL = 12 + 4 + 4 + 4 + 4 + 4 + 4;
  const std::size_t p = static_cast<std::size_t>(std::max(particles, 0));
  const std::size_t ng = static_cast<std::size_t>(std::max(ngrid, 0));
  const std::size_t complex_cells = ng * ng * (ng / 2 + 1);
  return p * BYTES_PER_PARTICLE + ng * ng * ng * BYTES_PER_CELL +
         complex_cells * 2 * sizeof(float);
}

int max_particle_count(std::size_t budget_bytes, int ngrid) {
  const std::size_t grid_bytes = estimate_init_bytes(0, ngrid);
  if (budget_bytes <= grid_bytes) return 0;
  return largest_lattice_count((budget_bytes - grid_bytes) / estimate_init_bytes(1, 0));
}

std::size_t estimate_generation_bytes(int particles) {
  constexpr std::size_t BYTES_PER_PARTICLE = 4 * 12 + 4;
  return static_cast<std::size_t>(std::max(particles, 0)) * BYTES_PER_PARTICLE;
}

int largest_lattice_count(std::size_t count_limit) {
  const int limit = static_cast<int>(std::min<std::size_t>(count_limit, std::numeric_limits<int>::max()));
  const auto cube = [](int s) { return static_cast<long long>(s) * s * s; };
  int side = static_cast<int>(std::cbrt(static_cast<double>(limit)));
  while (cube(side + 1) <= limit) ++side;
  while (side > 0 && cube(side) > limit) --side;
  while (side > 2 && !fft_friendly(side)) --side;
  return side >= 2 ? side * side * side : 0;
}

void initialize_particles(std::vector<std::array<float, 3>> &pPos,
                          std::vector<std::array<float, 3>> &pVel,
                          const float box_length, const float a,
                          const InitOptions &options,
                          const std::atomic<bool> *cancelled) {
  if (options.method == InitMethod::Zeldovich) {
    initialize_zeldovich(pPos, pVel, box_length, a, options.seed,
                         options.add_noise, cancelled);
    return;
  }
  initialize_random(pPos, 0.0f, box_length, options.seed, 0, cancelled);
  initialize_random(pVel, -RANDOM_VELOCITY_LIMIT, RANDOM_VELOCITY_LIMIT,
                    options.seed, 1, cancelled);
  if (is_cancelled(cancelled)) return;
  mult_vec3(pVel, a * a);
}
