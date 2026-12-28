#include "webgpu_util.hh"

#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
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

  std::string error;
  for (int i = 0; i < 3; ++i) {
    context.instance.WaitAny(
        device.PopErrorScope(
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::PopErrorScopeStatus, wgpu::ErrorType type, wgpu::StringView message) {
              if (type == wgpu::ErrorType::NoError || !error.empty()) {
                return;
              }
              error = type == wgpu::ErrorType::OutOfMemory
                          ? std::string(out_of_memory_message)
                          : "WebGPU error: " + std::string(std::string_view(message));
            }),
        UINT64_MAX);
  }
  if (failure) {
    std::rethrow_exception(failure);
  }
  if (!error.empty()) {
    throw std::runtime_error(error);
  }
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
