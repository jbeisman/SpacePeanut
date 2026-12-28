#include "fft_util.hh"
#include "webgpu_fft.hh"
#include "webgpu_test_util.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr double RMS_TOLERANCE = 1e-6;
constexpr double MAX_TOLERANCE = 1e-5;
constexpr int TIMING_RUNS = 11;

using Complex = std::complex<float>;

struct Timing {
  double forward{0.0};
  double inverse{0.0};
};

wgpu::Buffer upload_grid(const WebGPUContext &context, std::uint64_t size, const std::function<void(float *)> &fill) {
  wgpu::BufferDescriptor descriptor{};
  descriptor.size = size;
  descriptor.usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
  descriptor.mappedAtCreation = true;
  const wgpu::Buffer buffer = context.device.CreateBuffer(&descriptor);
  fill(static_cast<float *>(buffer.GetMappedRange()));
  buffer.Unmap();
  return buffer;
}

Timing time_gpu(const TestDevice &test, const WebGPUFFT &fft, const wgpu::Buffer &input, const wgpu::Buffer &grid) {
  const WebGPUContext &context = test.context;
  wgpu::QuerySetDescriptor query_descriptor{};
  query_descriptor.type = wgpu::QueryType::Timestamp;
  query_descriptor.count = 4 * TIMING_RUNS;
  const wgpu::QuerySet queries = context.device.CreateQuerySet(&query_descriptor);
  const std::uint64_t size = query_descriptor.count * sizeof(std::uint64_t);
  const wgpu::Buffer results = create_buffer(context, nullptr, size, wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc);

  for (std::uint32_t run = 0; run < TIMING_RUNS; ++run) {
    const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
    encoder.CopyBufferToBuffer(input, 0, grid, 0, input.GetSize());
    for (const bool inverse : {false, true}) {
      wgpu::PassTimestampWrites writes{};
      writes.querySet = queries;
      writes.beginningOfPassWriteIndex = 4 * run + (inverse ? 2 : 0);
      writes.endOfPassWriteIndex = writes.beginningOfPassWriteIndex + 1;
      wgpu::ComputePassDescriptor descriptor{};
      descriptor.timestampWrites = &writes;
      const wgpu::ComputePassEncoder pass = encoder.BeginComputePass(&descriptor);
      inverse ? fft.inverse(pass) : fft.forward(pass);
      pass.End();
    }
    submit(context, encoder);
  }
  const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
  encoder.ResolveQuerySet(queries, 0, query_descriptor.count, results, 0);
  submit(context, encoder);

  std::vector<double> forward;
  std::vector<double> inverse;
  read_buffer(context, results, size, [&](const void *data) {
    const auto *ticks = static_cast<const std::uint64_t *>(data);
    for (int run = 0; run < TIMING_RUNS; ++run) {
      forward.push_back(static_cast<double>(ticks[4 * run + 1] - ticks[4 * run]) * 1e-6);
      inverse.push_back(static_cast<double>(ticks[4 * run + 3] - ticks[4 * run + 2]) * 1e-6);
    }
  });
  return {median(forward), median(inverse)};
}

bool report(const char *name, const Difference &difference) {
  const bool passed = difference.rms <= RMS_TOLERANCE && difference.max <= MAX_TOLERANCE;
  std::printf("  %-10s rms %.1e  max %.1e  %s\n", name, difference.rms, difference.max, passed ? "ok" : "FAILED");
  return passed;
}

bool test_grid(const TestDevice &test, int ngrid) {
  const WebGPUContext &context = test.context;
  const std::uint64_t size = WebGPUFFT::buffer_size(ngrid);
  std::printf("%d^3\n", ngrid);
  if (size > test.limits.maxBufferSize || size > test.limits.maxStorageBufferBindingSize) {
    std::printf("  FAILED: this GPU's buffer limit is too small\n");
    return false;
  }

  const std::size_t n = ngrid;
  const std::size_t row = n / 2 + 1;
  const std::size_t real_count = n * n * n;
  const std::size_t complex_count = n * n * row;
  std::vector<float> input(real_count);
  std::vector<float> output(real_count);
  std::vector<Complex> spectrum(complex_count);

  std::mt19937 generator(ngrid);
  std::uniform_real_distribution<float> distribution(0.0f, 2.0f);
  std::generate(input.begin(), input.end(), [&] { return distribution(generator); });

  std::vector<double> cpu_forward;
  std::vector<double> cpu_inverse;
  std::vector<Complex> expected;
  for (int run = 0; run < TIMING_RUNS; ++run) {
    cpu_forward.push_back(milliseconds([&] { fft_util::forward(ngrid, input.data(), spectrum.data()); }));
    if (run == 0) {
      expected.assign(spectrum.begin(), spectrum.end());
    }
    cpu_inverse.push_back(milliseconds([&] { fft_util::inverse_in_place(ngrid, spectrum.data(), output.data()); }));
  }

  std::vector<float> centered(real_count);
  std::transform(input.begin(), input.end(), centered.begin(), [](float value) { return value - 1.0f; });
  std::vector<Complex> centered_spectrum(complex_count);
  fft_util::forward(ngrid, centered.data(), centered_spectrum.data());

  const auto padded_index = [n](std::size_t i) { return i / n * (n + 2) + i % n; };
  const auto upload_real = [&](const std::vector<float> &values) {
    return upload_grid(context, size, [&](float *data) {
      std::fill_n(data, complex_count * 2, 1e6f);
      for (std::size_t i = 0; i < real_count; ++i) {
        data[padded_index(i)] = values[i];
      }
    });
  };
  const wgpu::Buffer real_input = upload_real(input);
  const wgpu::Buffer centered_input = upload_real(centered);
  const wgpu::Buffer complex_input = upload_grid(context, size, [&](float *data) {
    std::memcpy(data, expected.data(), size);
  });

  const wgpu::Buffer grid = create_buffer(context, nullptr, size, wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);
  const WebGPUFFT fft(context, ngrid, grid);
  const auto run = [&](const wgpu::Buffer *source, bool inverse) {
    const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
    if (source) {
      encoder.CopyBufferToBuffer(*source, 0, grid, 0, size);
    }
    const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    inverse ? fft.inverse(pass) : fft.forward(pass);
    pass.End();
    submit(context, encoder);
  };

  double power = 0.0;
  for (const Complex &value : centered_spectrum) {
    power += std::norm(std::complex<double>(value));
  }
  const double spectrum_scale = std::sqrt(power / static_cast<double>(complex_count));
  const double cells = static_cast<double>(real_count);
  const auto original = [&](std::size_t i) { return static_cast<double>(input[i]); };
  bool passed = true;

  run(&centered_input, false);
  read_buffer(context, grid, size, [&](const void *data) {
    const auto *values = static_cast<const Complex *>(data);
    passed &= report("forward", compare(complex_count, [&](std::size_t i) { return values[i]; },
                                        [&](std::size_t i) { return centered_spectrum[i]; }, spectrum_scale));
  });

  run(&real_input, false);
  read_buffer(context, grid, size, [&](const void *data) {
    const auto *values = static_cast<const Complex *>(data);
    const double mean_error = std::abs(std::complex<double>(values[0]) - std::complex<double>(expected[0])) / std::abs(expected[0]);
    passed &= report("mean", {mean_error, mean_error});
  });

  const auto check_real = [&](const char *name, const auto &reference, double scale) {
    read_buffer(context, grid, size, [&](const void *data) {
      const auto *values = static_cast<const float *>(data);
      passed &= report(name, compare(real_count, [&](std::size_t i) { return values[padded_index(i)] / cells; }, reference, scale));
    });
  };
  run(nullptr, true);
  check_real("round trip", original, 1.0);
  run(&complex_input, true);
  check_real("inverse", [&](std::size_t i) { return output[i] / cells; }, 1.0);
  const Difference baseline = compare(real_count, [&](std::size_t i) { return output[i] / cells; }, original, 1.0);
  std::printf("  CPU round trip alone: rms %.1e  max %.1e\n", baseline.rms, baseline.max);

  std::printf("  CPU   forward %8.3f ms  inverse %8.3f ms\n", median(cpu_forward), median(cpu_inverse));
  if (test.has_timestamps) {
    const Timing gpu = time_gpu(test, fft, real_input, grid);
    std::printf("  GPU   forward %8.3f ms  inverse %8.3f ms\n", gpu.forward, gpu.inverse);
  } else {
    std::printf("  GPU timings need timestamp queries, which this device does not support\n");
  }
  return passed;
}
}

int main(int argc, char **argv) {
  try {
    std::vector<int> sizes;
    for (int i = 1; i < argc; ++i) {
      sizes.push_back(std::stoi(argv[i]));
    }
    if (sizes.empty()) {
      sizes.assign(fft_util::GRID_SIZES.begin(), fft_util::GRID_SIZES.end());
    }
    const TestDevice test = create_device();
    bool passed = true;
    for (const int ngrid : sizes) {
      check_errors(test.context, "Not enough GPU memory for this grid size.", [&] { passed &= test_grid(test, ngrid); });
    }
    std::printf(passed ? "All grids match the CPU.\n" : "Some grids do not match the CPU.\n");
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return EXIT_FAILURE;
  }
}
