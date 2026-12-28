#include "webgpu_fft.hh"
#include "gpu_memory.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr std::uint32_t MIN_GRID = 32;
constexpr std::uint32_t MAX_GRID = 512;
constexpr std::uint32_t VALUES_PER_INVOCATION = 8;
constexpr std::uint32_t MAX_WORKGROUP_SIZE = 256;

std::vector<std::array<float, 2>> unit_roots(std::uint32_t count) {
  std::vector<std::array<float, 2>> roots(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    const double angle = -2.0 * std::numbers::pi * i / count;
    roots[i] = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
  }
  return roots;
}

std::uint32_t first_radix(std::uint32_t length) {
  const int remainder = std::countr_zero(length) % 3;
  return remainder == 0 ? 8 : 1u << remainder;
}
}

WebGPUFFT::WebGPUFFT(const WebGPUContext &context, std::uint32_t ngrid, const wgpu::Buffer &grid) {
  if (!std::has_single_bit(ngrid) || ngrid < MIN_GRID || ngrid > MAX_GRID) {
    throw std::invalid_argument("The GPU FFT does not support a grid size of " + std::to_string(ngrid) + ".");
  }
  const wgpu::Device &device = context.device;
  const auto roots = unit_roots(ngrid);

  wgpu::BindGroupLayoutEntry layout_entries[2]{};
  layout_entries[0].binding = 0;
  layout_entries[0].visibility = wgpu::ShaderStage::Compute;
  layout_entries[0].buffer.type = wgpu::BufferBindingType::Storage;
  layout_entries[1].binding = 1;
  layout_entries[1].visibility = wgpu::ShaderStage::Compute;
  layout_entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
  const wgpu::BindGroupLayout layout = create_layout(device, layout_entries);

  wgpu::BindGroupEntry entries[2]{};
  entries[0].binding = 0;
  entries[0].buffer = grid;
  entries[0].size = buffer_size(ngrid);
  entries[1].binding = 1;
  entries[1].buffer = create_buffer(context, roots.data(), roots.size() * sizeof(roots[0]), wgpu::BufferUsage::Storage);
  this->group = create_group(device, layout, entries);

  wgpu::PipelineLayoutDescriptor pipeline_layout{};
  pipeline_layout.bindGroupLayoutCount = 1;
  pipeline_layout.bindGroupLayouts = &layout;
  wgpu::ComputePipelineDescriptor descriptor{};
  descriptor.layout = device.CreatePipelineLayout(&pipeline_layout);
  descriptor.compute.module = create_shader(device, "fft.wgsl");
  descriptor.compute.entryPoint = "transform";

  for (std::uint32_t axis = 0; axis < 3; ++axis) {
    const bool real_axis = axis == 2;
    const std::uint32_t length = real_axis ? ngrid / 2 : ngrid;
    const std::uint32_t line_count = ngrid * (real_axis ? ngrid : ngrid / 2 + 1);
    const std::uint32_t invocations_per_line = length / VALUES_PER_INVOCATION;
    const std::uint32_t lines = std::min(ngrid, MAX_WORKGROUP_SIZE / invocations_per_line);
    for (const bool inverse : {false, true}) {
      const wgpu::ConstantEntry constants[] = {
          {.key = "GRID", .value = static_cast<double>(ngrid)},
          {.key = "AXIS", .value = static_cast<double>(axis)},
          {.key = "INVERSE", .value = inverse ? 1.0 : 0.0},
          {.key = "LENGTH", .value = static_cast<double>(length)},
          {.key = "LINES", .value = static_cast<double>(lines)},
          {.key = "FIRST_RADIX", .value = static_cast<double>(first_radix(length))},
          {.key = "WORKGROUP_SIZE", .value = static_cast<double>(lines * invocations_per_line)},
      };
      descriptor.compute.constantCount = std::size(constants);
      descriptor.compute.constants = constants;
      AxisPass &pass = (inverse ? this->inverse_axes : this->forward_axes)[axis];
      pass.pipeline = device.CreateComputePipeline(&descriptor);
      pass.groups = line_count / lines;
    }
  }
}

std::uint64_t WebGPUFFT::buffer_size(std::uint32_t ngrid) {
  return gpu_grid_bytes(ngrid);
}

void WebGPUFFT::forward(const wgpu::ComputePassEncoder &pass) const {
  for (std::uint32_t order = 0; order < AXES; ++order) {
    this->forward_axis(pass, order);
  }
}

void WebGPUFFT::inverse(const wgpu::ComputePassEncoder &pass) const {
  for (std::uint32_t order = 0; order < AXES; ++order) {
    this->inverse_axis(pass, order);
  }
}

void WebGPUFFT::forward_axis(const wgpu::ComputePassEncoder &pass, std::uint32_t order) const {
  this->dispatch(pass, this->forward_axes[AXES - 1 - order]);
}

void WebGPUFFT::inverse_axis(const wgpu::ComputePassEncoder &pass, std::uint32_t order) const {
  this->dispatch(pass, this->inverse_axes[order]);
}

void WebGPUFFT::dispatch(const wgpu::ComputePassEncoder &pass, const AxisPass &axis) const {
  pass.SetPipeline(axis.pipeline);
  pass.SetBindGroup(0, this->group);
  pass.DispatchWorkgroups(axis.groups);
}
