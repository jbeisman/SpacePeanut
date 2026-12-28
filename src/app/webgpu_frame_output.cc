#include "webgpu_frame_output.hh"
#include "gpu_memory.hh"
#include "simulation.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <array>

namespace {
constexpr std::uint32_t RANGE_WORKGROUP = 8;
constexpr std::uint32_t WORKGROUP_SIZE = 256;
constexpr std::uint32_t MAX_WORKGROUPS = 65535;
constexpr std::uint32_t TARGET_SAMPLES = 262144;
constexpr std::uint64_t HISTOGRAM_BYTES = (3 + 2 * 4096) * sizeof(std::uint32_t);
constexpr wgpu::BufferUsage STORAGE = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;

std::uint32_t sample_stride(std::uint32_t ngrid) { return (ngrid * ngrid * ngrid / TARGET_SAMPLES) | 1; }

std::uint32_t sample_count(std::uint32_t ngrid) {
  return (ngrid * ngrid * ngrid - 1) / sample_stride(ngrid) + 1;
}

wgpu::BindGroupEntry bind(std::uint32_t binding, const wgpu::Buffer &buffer) {
  wgpu::BindGroupEntry entry{};
  entry.binding = binding;
  entry.buffer = buffer;
  return entry;
}
}

WebGPUFrameOutput::WebGPUFrameOutput(const WebGPUContext &context, const PhysicsParams &params, const WebGPUPhysics &physics)
    : ngrid(params.ngrid),
      particle_count(params.particle_count),
      particles(create_buffer(context, nullptr, gpu_frame_bytes(params.particle_count), STORAGE | wgpu::BufferUsage::Vertex)),
      limits(create_buffer(context, nullptr, sizeof(DensityLimits), STORAGE | wgpu::BufferUsage::Uniform)),
      histogram(create_buffer(context, nullptr, HISTOGRAM_BYTES, STORAGE)) {
  const wgpu::Device &device = context.device;
  const wgpu::ShaderModule shader = create_shader(device, "frame.wgsl");
  const wgpu::ConstantEntry grid{.key = "GRID", .value = static_cast<double>(params.ngrid)};
  const wgpu::ConstantEntry length{.key = "GRID_LENGTH", .value = params.grid_length};
  const wgpu::ConstantEntry stride{.key = "SAMPLE_STRIDE", .value = static_cast<double>(sample_stride(params.ngrid))};
  const wgpu::ConstantEntry count{.key = "SAMPLE_COUNT", .value = static_cast<double>(sample_count(params.ngrid))};
  const wgpu::BindGroupEntry density = bind(0, physics.grid_buffer());
  const wgpu::BindGroupEntry histogram = bind(1, this->histogram);
  const wgpu::BindGroupEntry limits = bind(2, this->limits);
  const wgpu::BindGroupEntry positions = bind(3, physics.position_buffer());
  const wgpu::BindGroupEntry particles = bind(4, this->particles);
  this->range_stage = this->create_stage(device, shader, "find_range", std::array{grid}, std::array{density, histogram});
  this->count_stage = this->create_stage(device, shader, "count_density", std::array{grid, stride, count}, std::array{density, histogram});
  this->limits_stage = this->create_stage(device, shader, "find_limits", {}, std::array{histogram, limits});
  this->pack_stage = this->create_stage(device, shader, "pack_particles", std::array{grid, length}, std::array{density, positions, particles});
}

WebGPUFrameOutput::Stage WebGPUFrameOutput::create_stage(const wgpu::Device &device, const wgpu::ShaderModule &shader, const char *entry_point,
                                                         std::span<const wgpu::ConstantEntry> constants, std::span<const wgpu::BindGroupEntry> entries) const {
  wgpu::ComputePipelineDescriptor descriptor{};
  descriptor.compute.module = shader;
  descriptor.compute.entryPoint = entry_point;
  descriptor.compute.constantCount = constants.size();
  descriptor.compute.constants = constants.data();
  Stage stage;
  stage.pipeline = device.CreateComputePipeline(&descriptor);
  stage.group = create_group(device, stage.pipeline.GetBindGroupLayout(0), entries);
  return stage;
}

void WebGPUFrameOutput::clear(const wgpu::CommandEncoder &encoder) const {
  encoder.ClearBuffer(this->histogram, 0, this->histogram.GetSize());
}

void WebGPUFrameOutput::count_density(const wgpu::ComputePassEncoder &pass) const {
  pass.SetPipeline(this->range_stage.pipeline);
  pass.SetBindGroup(0, this->range_stage.group);
  pass.DispatchWorkgroups(this->ngrid / RANGE_WORKGROUP, this->ngrid / RANGE_WORKGROUP);
  pass.SetPipeline(this->count_stage.pipeline);
  pass.SetBindGroup(0, this->count_stage.group);
  pass.DispatchWorkgroups((sample_count(this->ngrid) + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE);
}

void WebGPUFrameOutput::write_frame(const wgpu::ComputePassEncoder &pass) const {
  pass.SetPipeline(this->limits_stage.pipeline);
  pass.SetBindGroup(0, this->limits_stage.group);
  pass.DispatchWorkgroups(1);
  const std::uint32_t groups = (this->particle_count + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE;
  pass.SetPipeline(this->pack_stage.pipeline);
  pass.SetBindGroup(0, this->pack_stage.group);
  pass.DispatchWorkgroups(std::min(groups, MAX_WORKGROUPS), (groups + MAX_WORKGROUPS - 1) / MAX_WORKGROUPS);
}
