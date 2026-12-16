#pragma once

#include "acceleration_kernels.hh"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>
#if __has_include(<sys/mman.h>)
#include <sys/mman.h>
#include <unistd.h>
#endif

class ZeroedBuffer {
public:
  ZeroedBuffer() = default;
  ZeroedBuffer(const ZeroedBuffer &) = delete;
  ZeroedBuffer &operator=(const ZeroedBuffer &) = delete;
  ~ZeroedBuffer() { reset(); }

  float *get() const { return ptr; }

  void allocate(std::size_t count) {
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

  void reset() {
    if (!ptr) return;
#if defined(MAP_ANONYMOUS) || defined(MAP_ANON)
    munmap(ptr, bytes);
#else
    std::free(ptr);
#endif
    ptr = nullptr;
    bytes = 0;
  }

private:
  float *ptr = nullptr;
  std::size_t bytes = 0;
};

struct PrivateGrids {
  ZeroedBuffer data;
  int ng = 0;
  int nchunks = 0;
  std::vector<std::array<int, 2>> span;
  std::vector<unsigned char> released;
  std::vector<int> summed;
};

inline void advise_pages([[maybe_unused]] float *b, [[maybe_unused]] float *e,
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

inline void release_zeroed_pages(float *b, float *e) {
#if defined(MADV_FREE_REUSABLE)
  advise_pages(b, e, MADV_FREE_REUSABLE);
#elif defined(MADV_FREE)
  advise_pages(b, e, MADV_FREE);
#endif
}

inline void reuse_pages([[maybe_unused]] float *b, [[maybe_unused]] float *e) {
#if defined(MADV_FREE_REUSE)
  advise_pages(b, e, MADV_FREE_REUSE);
#endif
}

template <typename ParFor>
int deposit_mass_private(const int NG, const float PARTICLE_WEIGHT,
                          const std::vector<std::array<float, 3>> &pPos,
                          float *gMD, const int nthreads, PrivateGrids &grids,
                          ParFor &&par_for) {
  const std::size_t n = pPos.size();
  const int nchunks = std::max(1, nthreads);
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

  par_for(nchunks, [=](int c) {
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

  par_for(nchunks, [=](int t) {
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
