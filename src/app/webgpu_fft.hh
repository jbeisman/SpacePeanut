#pragma once

#include "webgpu_context.hh"

#include <array>
#include <cstdint>

class WebGPUFFT {
public:
  WebGPUFFT(const WebGPUContext &context, std::uint32_t ngrid, const wgpu::Buffer &grid);
  static std::uint64_t buffer_size(std::uint32_t ngrid);
  static constexpr std::uint32_t AXES = 3;
  void forward_axis(const wgpu::ComputePassEncoder &pass, std::uint32_t order) const;
  void inverse_axis(const wgpu::ComputePassEncoder &pass, std::uint32_t order) const;
  void forward(const wgpu::ComputePassEncoder &pass) const;
  void inverse(const wgpu::ComputePassEncoder &pass) const;

private:
  struct AxisPass {
    wgpu::ComputePipeline pipeline;
    std::uint32_t groups{0};
  };
  void dispatch(const wgpu::ComputePassEncoder &pass, const AxisPass &axis) const;

  wgpu::BindGroup group;
  std::array<AxisPass, AXES> forward_axes;
  std::array<AxisPass, AXES> inverse_axes;
};
