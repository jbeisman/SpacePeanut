#pragma once

#include "webgpu_context.hh"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

struct TestDevice {
  WebGPUContext context;
  wgpu::Limits limits{};
  bool has_timestamps{false};
};

struct Difference {
  double rms{0.0};
  double max{0.0};
};

TestDevice create_device();
void submit(const WebGPUContext &context, const wgpu::CommandEncoder &encoder);
void read_buffer(const WebGPUContext &context, const wgpu::Buffer &source, std::uint64_t size, const std::function<void(const void *)> &read);
double median(std::vector<double> values);

template <typename Actual, typename Expected>
Difference compare(std::size_t count, const Actual &actual, const Expected &expected, double scale) {
  double sum = 0.0;
  double worst = 0.0;
  for (std::size_t i = 0; i < count; ++i) {
    const double error = std::norm(std::complex<double>(actual(i)) - std::complex<double>(expected(i)));
    sum += error;
    worst = std::max(worst, error);
  }
  return {std::sqrt(sum / static_cast<double>(count)) / scale, std::sqrt(worst) / scale};
}

template <typename Work>
double milliseconds(const Work &work) {
  const auto start = std::chrono::steady_clock::now();
  work();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
