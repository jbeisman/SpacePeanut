
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

#if defined(USE_OPENMP)
#include <omp.h>
#elif defined(USE_TBB)
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <tbb/task_arena.h>
#endif

inline int worker_count() {
#if defined(USE_OPENMP)
  return std::max(1, omp_get_max_threads());
#elif defined(USE_TBB)
  return std::max(1, tbb::this_task_arena::max_concurrency());
#else
  return 1;
#endif
}

template <typename F> void parallel_for_chunks(const std::size_t n, F &&fn) {
  if (n == 0) return;
#if defined(USE_OPENMP)
  const std::size_t m = 8 * static_cast<std::size_t>(omp_get_max_threads());
#pragma omp parallel for schedule(dynamic, 1)
  for (std::size_t c = 0; c < m; ++c) {
    const std::size_t b = n * c / m;
    const std::size_t e = n * (c + 1) / m;
    if (b < e) fn(b, e);
  }
#elif defined(USE_TBB)
  tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n),
                    [&fn](const tbb::blocked_range<std::size_t> &r) {
                      fn(r.begin(), r.end());
                    });
#else
  fn(std::size_t{0}, n);
#endif
}

template <typename F> void parallel_for_index(const int n, F &&fn) {
#if defined(USE_OPENMP)
#pragma omp parallel for schedule(static, 1)
  for (int c = 0; c < n; ++c) {
    fn(c);
  }
#elif defined(USE_TBB)
  if (n <= 0) return;
  tbb::parallel_for(0, n, [&fn](int c) { fn(c); });
#else
  for (int c = 0; c < n; ++c) {
    fn(c);
  }
#endif
}

// Multiply every element in vec with val
template <typename T> void mult_vec(T &vec, const float val) {
  auto *v = vec.data();
  parallel_for_chunks(vec.size(), [v, val](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      v[i] *= val;
    }
  });
}

// Multiply every element in vec with val
// hardcoded for std::vector<array[3]> types
template <typename T> void mult_vec3(T &vec3, const float val) {
  auto *v = vec3.data();
  parallel_for_chunks(vec3.size(), [v, val](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      v[i][0] *= val;
      v[i][1] *= val;
      v[i][2] *= val;
    }
  });
}

// Particle update
// For every element invec += outvec * const_factor
template <typename T>
void update_particle(const float const_factor, const T &inVec3, T &outVec3) {
  const auto *in = inVec3.data();
  auto *out = outVec3.data();
  parallel_for_chunks(inVec3.size(), [in, out, const_factor](std::size_t b,
                                                             std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      out[i][0] += in[i][0] * const_factor;
      out[i][1] += in[i][1] * const_factor;
      out[i][2] += in[i][2] * const_factor;
    }
  });
}

// Get min and max of vector
template <typename T> std::pair<float, float> minmax_vec_elems(const T &inVec) {
  using MinMax = std::pair<float, float>;
  constexpr MinMax empty{std::numeric_limits<float>::max(),
                         std::numeric_limits<float>::lowest()};
  const std::size_t n = inVec.size();
  const int nchunks = worker_count();
  std::vector<MinMax> partial(nchunks, empty);
  const auto *v = inVec.data();
  MinMax *const out = partial.data();
  parallel_for_index(nchunks, [=](int c) {
    MinMax r = empty;
    const std::size_t e = n * (c + 1) / nchunks;
    for (std::size_t i = n * c / nchunks; i < e; ++i) {
      if (v[i] < r.first) r.first = v[i];
      if (v[i] > r.second) r.second = v[i];
    }
    out[c] = r;
  });
  MinMax result = empty;
  for (const MinMax &r : partial) {
    result.first = std::min(result.first, r.first);
    result.second = std::max(result.second, r.second);
  }
  return result;
}
