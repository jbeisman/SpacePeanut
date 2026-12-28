
#include "acceleration.hh"
#include "acceleration_kernels.hh"
#include "parallel_utils.hh"
#include "lambdaCDM.hh"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <numbers>
#include <utility>
#if __has_include(<sys/mman.h>)
#include <sys/mman.h>
#include <unistd.h>
#endif

ZeroedBuffer::ZeroedBuffer(ZeroedBuffer &&other) noexcept
    : ptr(std::exchange(other.ptr, nullptr)),
      bytes(std::exchange(other.bytes, 0)) {}

ZeroedBuffer &ZeroedBuffer::operator=(ZeroedBuffer &&other) noexcept {
  if (this != &other) {
    reset();
    ptr = std::exchange(other.ptr, nullptr);
    bytes = std::exchange(other.bytes, 0);
  }
  return *this;
}

void ZeroedBuffer::allocate(std::size_t count) {
  reset();
  const std::size_t nbytes = count * sizeof(float);
#if defined(MAP_ANONYMOUS) || defined(MAP_ANON)
#if defined(MAP_ANONYMOUS)
  int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#else
  int flags = MAP_PRIVATE | MAP_ANON;
#endif
#if defined(MAP_NORESERVE)
  flags |= MAP_NORESERVE;
#endif
  void *p = mmap(nullptr, nbytes, PROT_READ | PROT_WRITE, flags, -1, 0);
  if (p == MAP_FAILED) throw std::bad_alloc();
#else
  void *p = std::calloc(count, sizeof(float));
  if (!p) throw std::bad_alloc();
#endif
  ptr = static_cast<float *>(p);
  bytes = nbytes;
}

void ZeroedBuffer::reset() {
  if (!ptr) return;
#if defined(MAP_ANONYMOUS) || defined(MAP_ANON)
  munmap(ptr, bytes);
#else
  std::free(ptr);
#endif
  ptr = nullptr;
  bytes = 0;
}

namespace {

void advise_pages([[maybe_unused]] float *b, [[maybe_unused]] float *e,
                  [[maybe_unused]] int advice) {
#if defined(MADV_FREE)
  static const std::uintptr_t page =
      static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
  const std::uintptr_t lo =
      (reinterpret_cast<std::uintptr_t>(b) + page - 1) & ~(page - 1);
  const std::uintptr_t hi = reinterpret_cast<std::uintptr_t>(e) & ~(page - 1);
  if (lo < hi) madvise(reinterpret_cast<void *>(lo), hi - lo, advice);
#endif
}

void release_zeroed_pages(float *b, float *e) {
#if defined(MADV_FREE_REUSABLE)
  advise_pages(b, e, MADV_FREE_REUSABLE);
#elif defined(MADV_FREE)
  advise_pages(b, e, MADV_FREE);
#endif
}

void reuse_pages([[maybe_unused]] float *b, [[maybe_unused]] float *e) {
#if defined(MADV_FREE_REUSE)
  advise_pages(b, e, MADV_FREE_REUSE);
#endif
}

int deposit_mass_private(const int NG, const float PARTICLE_WEIGHT,
                         const std::vector<std::array<float, 3>> &pPos,
                         float *gMD, PrivateGrids &grids) {
  const std::size_t n = pPos.size();
  const int nchunks = worker_count();
  const std::size_t plane = static_cast<std::size_t>(NG) * NG;
  const std::size_t ncell = plane * NG;

  if (grids.ng != NG || grids.nchunks != nchunks) {
    grids.ng = 0;
    grids.nchunks = 0;
    grids.data.allocate(ncell * nchunks);
    grids.released.assign(static_cast<std::size_t>(NG) * nchunks, 1);
    grids.ng = NG;
    grids.nchunks = nchunks;
  }
  grids.span.resize(nchunks);
  grids.summed.assign(nchunks, 0);

  float *const pr = grids.data.get();
  std::array<int, 2> *const span = grids.span.data();
  unsigned char *const released = grids.released.data();
  int *const summed = grids.summed.data();
  const auto covers = [NG](const std::array<int, 2> &r, int x) {
    const auto [lo, hi] = r;
    return lo <= hi &&
           (hi - lo + 1 >= NG || ((x - lo) % NG + NG) % NG <= hi - lo);
  };
  const auto *pP = pPos.data();

  parallel_for_index(nchunks, [=](int c) {
    float *const g = pr + ncell * c;
    const std::size_t pe = n * (c + 1) / nchunks;
    unsigned char *const rel = released + static_cast<std::size_t>(NG) * c;
    const auto claim = [=](int x) {
      x = x < 0 ? x + NG : (x >= NG ? x - NG : x);
      if (static_cast<unsigned>(x) >= static_cast<unsigned>(NG)) {
        x = (x % NG + NG) % NG;
      }
      if (rel[x]) {
        reuse_pages(g + plane * x, g + plane * (x + 1));
        rel[x] = 0;
      }
    };
    const int half = NG / 2;
    int lo = NG;
    int hi = -NG;
    int slo = NG;
    int shi = -NG;
    for (std::size_t p = n * c / nchunks; p < pe; ++p) {
      const int ix = GridCIC::get_lower_index(pP[p][0]);
      if (static_cast<unsigned>(ix + 1) > static_cast<unsigned>(NG)) {
        claim(ix);
        claim(ix + 1);
      } else {
        const int a = ix < 0 ? ix + NG : ix;
        const int b = ix + 1 == NG ? 0 : ix + 1;
        if (rel[a] | rel[b]) {
          claim(a);
          claim(b);
        }
      }
      const int sx = ix + half >= NG ? ix + half - NG : ix + half;
      lo = std::min(lo, ix);
      hi = std::max(hi, ix);
      slo = std::min(slo, sx);
      shi = std::max(shi, sx);
      kernel_grid_mass_CIC(PARTICLE_WEIGHT, pP[p], ix, g);
    }
    span[c] = shi - slo < hi - lo
                  ? std::array<int, 2>{slo - half, shi - half + 1}
                  : std::array<int, 2>{lo, hi + 1};
  });

  parallel_for_index(nchunks, [=](int t) {
    const int xe = NG * (t + 1) / nchunks;
    int count = 0;
    for (int x = NG * t / nchunks; x < xe; ++x) {
      float *const dp = gMD + plane * x;
      bool first = true;
      for (int s = 0; s < nchunks; ++s) {
        float *const sp = pr + ncell * s + plane * x;
        unsigned char &r = released[static_cast<std::size_t>(NG) * s + x];
        if (r) continue;
        if (!covers(span[s], x)) {
          release_zeroed_pages(sp, sp + plane);
          r = 1;
          continue;
        }
        ++count;
        if (first) {
          for (std::size_t i = 0; i < plane; ++i) {
            dp[i] = sp[i];
            sp[i] = 0.0f;
          }
          first = false;
        } else {
          for (std::size_t i = 0; i < plane; ++i) {
            dp[i] += sp[i];
            sp[i] = 0.0f;
          }
        }
      }
      if (first) std::fill(dp, dp + plane, 0.0f);
    }
    summed[t] = count;
  });

  int total = 0;
  for (int t = 0; t < nchunks; ++t) total += summed[t];
  return total;
}

}

int compute_grid_mass_distribution(
    const GridConst &grid, const std::vector<std::array<float, 3>> &pPos,
    std::vector<float, fftwf_allocator<float>> &gMass, PrivateGrids &grids) {
  const double NG = grid.NGRID;
  const float PARTICLE_WEIGHT =
      static_cast<float>(NG * NG * NG / static_cast<double>(pPos.size()));

  // Distribute particle mass onto grid
  return deposit_mass_private(grid.NGRID, PARTICLE_WEIGHT, pPos, gMass.data(),
                              grids);
}

float compute_potential_factor(const GridConst &grid, const float time_scale) {
  float kfac = G() / time_scale;
  kfac /= std::numbers::pi_v<float> * std::numbers::pi_v<float> * 4.0f / (grid.GMAX * grid.GMAX);
  return kfac;
}

void compute_grid_potential(
    const GridConst &grid, const fft_util::Plans *fft_plans,
    const float time_scale,
    std::vector<std::complex<float>, fftwf_allocator<std::complex<float>>> &fMass,
    std::vector<float, fftwf_allocator<float>> &gPot) {
  const int NG = grid.NGRID;
  const int NGH = grid.NGRID_HALF;

  // Transform density field to Fourier space with forward DFT
  fftwf_execute(fft_plans->r2c_plan);

  // Compute potential field by solving Poisson's equation in Fourier space
  const float kfac = compute_potential_factor(grid, time_scale);
  auto *fM = reinterpret_cast<fftwf_complex *>(fMass.data());
  parallel_for_chunks(static_cast<std::size_t>(NG) * NG,
                      [NG, NGH, kfac, fM](std::size_t b, std::size_t e) {
                        for (std::size_t ij = b; ij < e; ++ij) {
                          const int i = static_cast<int>(ij / NG);
                          const int j = static_cast<int>(ij % NG);
                          for (int k = 0; k < NGH; ++k) {
                            kernel_grid_potential(NG, NGH, kfac, i, j, k, fM);
                          }
                        }
                      });

  // Transform potential field to real space with inverse DFT
  fftwf_execute(fft_plans->c2r_plan);

  // Normalize the potential field after inverse DFT
  const float normfactor =
      static_cast<float>(1.0 / (static_cast<double>(NG) * NG * NG));
  mult_vec(gPot, normfactor);
}

void compute_grid_acceleration(
    const GridConst &grid,
    const std::vector<float, fftwf_allocator<float>> &gPot,
    std::vector<std::array<float, 3>> &gAcc) {
  const int NG = grid.NGRID;
  const auto *gP = gPot.data();
  auto *gA = gAcc.data();
  const float dnom = 1.0 / (grid.CLEN * 12.0);

  // Calculate grid acceleration from gradient of grid potential
  parallel_for_chunks(static_cast<std::size_t>(NG) * NG,
                      [NG, dnom, gP, gA](std::size_t b, std::size_t e) {
                        for (std::size_t ij = b; ij < e; ++ij) {
                          kernel_grid_accel_row(NG, static_cast<int>(ij / NG),
                                                static_cast<int>(ij % NG), dnom,
                                                gP, gA);
                        }
                      });
}

void compute_particle_acceleration(
    const std::vector<std::array<float, 3>> &pPos,
    const std::vector<std::array<float, 3>> &gAcc,
    std::vector<std::array<float, 3>> &pAcc) {
  const auto *gA = gAcc.data();
  const auto *pP = pPos.data();
  auto *pA = pAcc.data();

  // Interpolate acceleration onto particles
  parallel_for_chunks(pPos.size(), [gA, pP, pA](std::size_t b, std::size_t e) {
    for (std::size_t p = b; p < e; ++p) {
      kernel_part_accel_CIC(pP[p], gA, pA[p]);
    }
  });
}
