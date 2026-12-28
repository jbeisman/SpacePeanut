#include "webgpu_test_util.hh"

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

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

void read_buffer(const WebGPUContext &context, const wgpu::Buffer &source, std::uint64_t size, const std::function<void(const void *)> &read) {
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

double median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return values[values.size() / 2];
}
