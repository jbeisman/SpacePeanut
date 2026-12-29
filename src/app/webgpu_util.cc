#include "webgpu_util.hh"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

#include <SDL3/SDL.h>

namespace {
std::string read_shader(const char *name) {
  const char *base_path = SDL_GetBasePath();
  if (!base_path) {
    throw std::runtime_error(std::string("Could not locate shader directory: ") + SDL_GetError());
  }
  const std::filesystem::path path = std::filesystem::path(base_path) / "shaders" / name;
  std::ifstream file(path);
  if (!file.is_open()) {
    throw std::runtime_error("Failed to open shader file: " + path.string());
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}
}

void check_errors(const WebGPUContext &context, const char *out_of_memory_message, const std::function<void()> &work) {
  const wgpu::Device &device = context.device;
  device.PushErrorScope(wgpu::ErrorFilter::Validation);
  device.PushErrorScope(wgpu::ErrorFilter::Internal);
  device.PushErrorScope(wgpu::ErrorFilter::OutOfMemory);

  std::exception_ptr failure;
  try {
    work();
  } catch (...) {
    failure = std::current_exception();
  }

  const std::shared_ptr<std::string> error = IS_WEB ? context.late_error : std::make_shared<std::string>();
  for (int i = 0; i < 3; ++i) {
    const wgpu::Future popped = device.PopErrorScope(
        IS_WEB ? wgpu::CallbackMode::AllowProcessEvents : wgpu::CallbackMode::WaitAnyOnly,
        [error, out_of_memory_message](wgpu::PopErrorScopeStatus, wgpu::ErrorType type, wgpu::StringView message) {
          if (type == wgpu::ErrorType::NoError || !error->empty()) {
            return;
          }
          *error = type == wgpu::ErrorType::OutOfMemory
                       ? std::string(out_of_memory_message)
                       : "WebGPU error: " + std::string(std::string_view(message));
        });
    if (!IS_WEB) {
      context.instance.WaitAny(popped, UINT64_MAX);
    }
  }
  if (failure) {
    std::rethrow_exception(failure);
  }
  if (!IS_WEB && !error->empty()) {
    throw std::runtime_error(*error);
  }
}

std::vector<wgpu::FeatureName> choose_features(const wgpu::Adapter &adapter, WebGPUContext &context) {
  std::vector<wgpu::FeatureName> features;
  const auto request = [&](wgpu::FeatureName feature) {
    const bool supported = adapter.HasFeature(feature);
    if (supported) {
      features.push_back(feature);
    }
    return supported;
  };
  context.float32_filterable = request(wgpu::FeatureName::Float32Filterable);
  context.float32_blendable = request(wgpu::FeatureName::Float32Blendable);
  context.has_timestamps = request(wgpu::FeatureName::TimestampQuery);
  return features;
}

wgpu::Limits choose_limits(const wgpu::Adapter &adapter, WebGPUContext &context) {
  wgpu::Limits supported{};
  wgpu::Limits required{};
  if (adapter.GetLimits(&supported) == wgpu::Status::Success) {
    required.maxBufferSize = supported.maxBufferSize;
    required.maxStorageBufferBindingSize = supported.maxStorageBufferBindingSize;
    required.maxTextureDimension2D = supported.maxTextureDimension2D;
  }
  context.limits = supported;

  context.memory_bytes = 0;
#ifndef __EMSCRIPTEN__
  if (adapter.HasFeature(wgpu::FeatureName::AdapterPropertiesMemoryHeaps)) {
    wgpu::AdapterPropertiesMemoryHeaps heaps{};
    wgpu::AdapterInfo info{};
    info.nextInChain = &heaps;
    if (adapter.GetInfo(&info) == wgpu::Status::Success) {
      for (std::size_t i = 0; i < heaps.heapCount; ++i) {
        const wgpu::MemoryHeapInfo &heap = heaps.heapInfo[i];
        if (heap.properties & wgpu::HeapProperty::DeviceLocal) {
          context.memory_bytes = std::max<std::uint64_t>(context.memory_bytes, heap.size);
        }
      }
    }
  }
#endif
  return required;
}

wgpu::ShaderModule create_shader(const wgpu::Device &device, const char *name) {
  const std::string source = read_shader(name);
  wgpu::ShaderSourceWGSL wgsl{};
  wgsl.code = std::string_view(source);
  wgpu::ShaderModuleDescriptor descriptor{};
  descriptor.nextInChain = &wgsl;
  return device.CreateShaderModule(&descriptor);
}

wgpu::Buffer create_buffer(const WebGPUContext &context, const void *data, std::uint64_t size, wgpu::BufferUsage usage) {
  wgpu::BufferDescriptor descriptor{};
  descriptor.size = size;
  descriptor.usage = usage | wgpu::BufferUsage::CopyDst;
  wgpu::Buffer buffer = context.device.CreateBuffer(&descriptor);
  if (data) {
    context.queue.WriteBuffer(buffer, 0, data, size);
  }
  return buffer;
}

wgpu::BindGroupLayout create_layout(const wgpu::Device &device, std::span<const wgpu::BindGroupLayoutEntry> entries) {
  wgpu::BindGroupLayoutDescriptor descriptor{};
  descriptor.entryCount = entries.size();
  descriptor.entries = entries.data();
  return device.CreateBindGroupLayout(&descriptor);
}

wgpu::BindGroup create_group(const wgpu::Device &device, const wgpu::BindGroupLayout &layout, std::span<const wgpu::BindGroupEntry> entries) {
  wgpu::BindGroupDescriptor descriptor{};
  descriptor.layout = layout;
  descriptor.entryCount = entries.size();
  descriptor.entries = entries.data();
  return device.CreateBindGroup(&descriptor);
}
