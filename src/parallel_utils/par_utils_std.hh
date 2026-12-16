
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <execution>
#include <limits>
#include <numeric>
#include <thread>
#include <utility>
#include <vector>

template <typename F> void parallel_for_chunks(const std::size_t n, F &&fn) {
  const std::size_t nthreads = std::max(1u, std::thread::hardware_concurrency());
  const std::size_t nchunks = std::min(n, 4 * nthreads);
  if (nchunks == 0) return;
  std::atomic<std::size_t> next{0};
  auto work = [&]() {
    for (std::size_t c = next++; c < nchunks; c = next++) {
      fn(n * c / nchunks, n * (c + 1) / nchunks);
    }
  };
  std::vector<std::thread> threads;
  const std::size_t nspawn = std::min(nchunks, nthreads) - 1;
  threads.reserve(nspawn);
  for (std::size_t t = 0; t < nspawn; ++t) {
    threads.emplace_back(work);
  }
  work();
  for (auto &t : threads) {
    t.join();
  }
}

template <typename T> void assign_vec_par(T &vec, const float val) {
  auto *v = vec.data();
  parallel_for_chunks(vec.size(), [v, val](std::size_t b, std::size_t e) {
    std::fill(v + b, v + e, val);
  });
}

template <typename T> void mult_vec_par(T &vec, const float val) {
  auto *v = vec.data();
  parallel_for_chunks(vec.size(), [v, val](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      v[i] *= val;
    }
  });
}

template <typename T> void mult_vec3_par(T &vec3, const float val) {
  auto *v = vec3.data();
  parallel_for_chunks(vec3.size(), [v, val](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      v[i][0] *= val;
      v[i][1] *= val;
      v[i][2] *= val;
    }
  });
}

template <typename T>
void update_particle_par(const float const_factor, const T &inVec3,
                         T &outVec3) {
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

template <typename T, typename U>
void magnitude_vec3_par(const float time_scale, const T &inVec3, U &outVec) {
  const float ts2_inv = 1.0f / (time_scale * time_scale);
  const auto *in = inVec3.data();
  auto *out = outVec.data();
  parallel_for_chunks(inVec3.size(), [in, out, ts2_inv](std::size_t b,
                                                        std::size_t e) {
    for (std::size_t i = b; i < e; ++i) {
      out[i] = sqrtf((in[i][0] * in[i][0] + in[i][1] * in[i][1] +
                      in[i][2] * in[i][2]) *
                     ts2_inv);
    }
  });
}

template <typename T>
std::pair<float, float> minmax_vec_elems_par(const T &inVec) {
  using MinMax = std::pair<float, float>;
  return std::transform_reduce(
      std::execution::par_unseq, inVec.begin(), inVec.end(),
      MinMax{std::numeric_limits<float>::max(),
             std::numeric_limits<float>::lowest()},
      [](const MinMax &a, const MinMax &b) {
        return MinMax{std::min(a.first, b.first), std::max(a.second, b.second)};
      },
      [](float v) { return MinMax{v, v}; });
}
