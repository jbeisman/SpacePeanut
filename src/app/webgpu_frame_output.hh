#pragma once

#include "webgpu_context.hh"
#include "webgpu_physics.hh"

#include <cstdint>
#include <span>

class WebGPUFrameOutput {
public:
  WebGPUFrameOutput(const WebGPUContext &context, const PhysicsParams &params, const WebGPUPhysics &physics);
  void clear(const wgpu::CommandEncoder &encoder) const;
  void count_density(const wgpu::ComputePassEncoder &pass) const;
  void write_frame(const wgpu::ComputePassEncoder &pass) const;
  const wgpu::Buffer &particle_buffer() const { return this->particles; }
  const wgpu::Buffer &limits_buffer() const { return this->limits; }

private:
  struct Stage {
    wgpu::ComputePipeline pipeline;
    wgpu::BindGroup group;
  };
  Stage create_stage(const wgpu::Device &device, const wgpu::ShaderModule &shader, const char *entry_point,
                     std::span<const wgpu::ConstantEntry> constants, std::span<const wgpu::BindGroupEntry> entries) const;

  std::uint32_t ngrid;
  std::uint32_t particle_count;
  wgpu::Buffer particles;
  wgpu::Buffer limits;
  wgpu::Buffer histogram;
  Stage range_stage;
  Stage count_stage;
  Stage limits_stage;
  Stage pack_stage;
};
