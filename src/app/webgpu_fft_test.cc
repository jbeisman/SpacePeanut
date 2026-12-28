#include "fftw3f_allocator.hh"
#include "fftw3f_util.hh"
#include "webgpu_fft.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>

namespace {
constexpr double RMS_TOLERANCE = 1e-6;
constexpr double MAX_TOLERANCE = 1e-5;
constexpr int TIMING_RUNS = 11;

using Complex = std::complex<float>;

struct TestDevice {
  WebGPUContext context;
  wgpu::Limits limits{};
  bool has_timestamps{false};
};

struct Difference {
  double rms{0.0};
  double max{0.0};
};

struct Timing {
  double forward{0.0};
  double inverse{0.0};
};

TestDevice create_device() {
  TestDevice test;
  WebGPUContext &context = test.context;
  const wgpu::InstanceFeatureName instance_features[] = {wgpu::InstanceFeatureName::TimedWaitAny};
  wgpu::InstanceDescriptor instance{};
  instance.requiredFeatureCount = std::size(instance_features);
  instance.requiredFeatures = instance_features;
  context.instance = wgpu::CreateInstance(&instance);
  if (!context.instance) {
    throw std::runtime_error("Could not create a WebGPU instance.");
  }

  wgpu::Adapter adapter;
  wgpu::RequestAdapterOptions options{};
  options.powerPreference = wgpu::PowerPreference::HighPerformance;
  context.instance.WaitAny(
      context.instance.RequestAdapter(
          &options, wgpu::CallbackMode::WaitAnyOnly,
          [&](wgpu::RequestAdapterStatus, wgpu::Adapter result, wgpu::StringView) { adapter = std::move(result); }),
      UINT64_MAX);
  if (!adapter) {
    throw std::runtime_error("Could not find a WebGPU adapter.");
  }

  wgpu::Limits supported{};
  wgpu::Limits required{};
  adapter.GetLimits(&supported);
  required.maxBufferSize = supported.maxBufferSize;
  required.maxStorageBufferBindingSize = supported.maxStorageBufferBindingSize;

  const char *disabled[] = {"timestamp_quantization"};
  wgpu::DawnTogglesDescriptor toggles{};
  toggles.disabledToggleCount = std::size(disabled);
  toggles.disabledToggles = disabled;
  const wgpu::FeatureName timestamps = wgpu::FeatureName::TimestampQuery;
  test.has_timestamps = adapter.HasFeature(timestamps);

  wgpu::DeviceDescriptor descriptor{};
  descriptor.nextInChain = &toggles;
  descriptor.requiredLimits = &required;
  descriptor.requiredFeatureCount = test.has_timestamps ? 1 : 0;
  descriptor.requiredFeatures = &timestamps;
  descriptor.SetUncapturedErrorCallback(
      [](const wgpu::Device &, wgpu::ErrorType, wgpu::StringView message) {
        const std::string_view text(message);
        std::fprintf(stderr, "WebGPU error: %.*s\n", static_cast<int>(text.size()), text.data());
        std::exit(EXIT_FAILURE);
      });
  context.instance.WaitAny(
      adapter.RequestDevice(
          &descriptor, wgpu::CallbackMode::WaitAnyOnly,
          [&](wgpu::RequestDeviceStatus, wgpu::Device result, wgpu::StringView) { context.device = std::move(result); }),
      UINT64_MAX);
  if (!context.device) {
    throw std::runtime_error("Could not create a WebGPU device.");
  }
  context.queue = context.device.GetQueue();
  context.device.GetLimits(&test.limits);

  wgpu::AdapterInfo info{};
  adapter.GetInfo(&info);
  const std::string_view name(info.device);
  std::printf("%.*s\n", static_cast<int>(name.size()), name.data());
  return test;
}

void submit(const WebGPUContext &context, const wgpu::CommandEncoder &encoder) {
  const wgpu::CommandBuffer commands = encoder.Finish();
  context.queue.Submit(1, &commands);
}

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

template <typename Read>
void read_buffer(const WebGPUContext &context, const wgpu::Buffer &source, std::uint64_t size, const Read &read) {
  wgpu::BufferDescriptor descriptor{};
  descriptor.size = size;
  descriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
  const wgpu::Buffer staging = context.device.CreateBuffer(&descriptor);
  const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
  encoder.CopyBufferToBuffer(source, 0, staging, 0, size);
  submit(context, encoder);
  bool mapped = false;
  context.instance.WaitAny(
      staging.MapAsync(wgpu::MapMode::Read, 0, size, wgpu::CallbackMode::WaitAnyOnly,
                       [&](wgpu::MapAsyncStatus status, wgpu::StringView) { mapped = status == wgpu::MapAsyncStatus::Success; }),
      UINT64_MAX);
  if (!mapped) {
    throw std::runtime_error("Could not read back a GPU buffer.");
  }
  read(staging.GetConstMappedRange());
}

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

double median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return values[values.size() / 2];
}

template <typename Work>
double milliseconds(const Work &work) {
  const auto start = std::chrono::steady_clock::now();
  work();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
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
  std::vector<float, fftwf_allocator<float>> input(real_count);
  std::vector<float, fftwf_allocator<float>> output(real_count);
  std::vector<Complex, fftwf_allocator<Complex>> spectrum(complex_count);
  auto *fftw_spectrum = reinterpret_cast<fftwf_complex *>(spectrum.data());
  const auto plans = fft_util::create_plans(ngrid, input.data(), output.data(), fftw_spectrum);

  std::mt19937 generator(ngrid);
  std::uniform_real_distribution<float> distribution(0.0f, 2.0f);
  std::generate(input.begin(), input.end(), [&] { return distribution(generator); });

  std::vector<double> cpu_forward;
  std::vector<double> cpu_inverse;
  std::vector<Complex> expected;
  for (int run = 0; run < TIMING_RUNS; ++run) {
    cpu_forward.push_back(milliseconds([&] { fftwf_execute(plans->r2c_plan); }));
    if (run == 0) {
      expected.assign(spectrum.begin(), spectrum.end());
    }
    cpu_inverse.push_back(milliseconds([&] { fftwf_execute(plans->c2r_plan); }));
  }

  const auto padded_index = [n](std::size_t i) { return i / n * (n + 2) + i % n; };
  const wgpu::Buffer real_input = upload_grid(context, size, [&](float *data) {
    std::fill_n(data, complex_count * 2, 1e6f);
    for (std::size_t i = 0; i < real_count; ++i) {
      data[padded_index(i)] = input[i];
    }
  });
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
  for (std::size_t i = 1; i < complex_count; ++i) {
    power += std::norm(std::complex<double>(expected[i]));
  }
  const double spectrum_scale = std::sqrt(power / static_cast<double>(complex_count - 1));
  const double cells = static_cast<double>(real_count);
  const auto original = [&](std::size_t i) { return static_cast<double>(input[i]); };
  bool passed = true;

  run(&real_input, false);
  read_buffer(context, grid, size, [&](const void *data) {
    const auto *values = static_cast<const Complex *>(data);
    passed &= report("forward", compare(complex_count - 1, [&](std::size_t i) { return values[i + 1]; },
                                        [&](std::size_t i) { return expected[i + 1]; }, spectrum_scale));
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
  std::printf("  FFTW round trip alone: rms %.1e  max %.1e\n", baseline.rms, baseline.max);

  std::printf("  FFTW  forward %8.3f ms  inverse %8.3f ms\n", median(cpu_forward), median(cpu_inverse));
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
    const char *base_path = SDL_GetBasePath();
    fft_util::init_fftw3f({}, std::filesystem::path(base_path ? base_path : "") / fft_util::wisdom_file_name());

    const TestDevice test = create_device();
    bool passed = true;
    for (const int ngrid : sizes) {
      check_errors(test.context, "Not enough GPU memory for this grid size.", [&] { passed &= test_grid(test, ngrid); });
    }
    std::printf(passed ? "All grids match FFTW.\n" : "Some grids do not match FFTW.\n");
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return EXIT_FAILURE;
  }
}
