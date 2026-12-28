#pragma once

#include "webgpu_context.hh"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

void check_errors(const WebGPUContext &context, const char *out_of_memory_message, const std::function<void()> &work);
std::vector<wgpu::FeatureName> choose_features(const wgpu::Adapter &adapter, WebGPUContext &context);
wgpu::Limits choose_limits(const wgpu::Adapter &adapter, WebGPUContext &context);
wgpu::ShaderModule create_shader(const wgpu::Device &device, const char *name);
wgpu::Buffer create_buffer(const WebGPUContext &context, const void *data, std::uint64_t size, wgpu::BufferUsage usage);
wgpu::BindGroupLayout create_layout(const wgpu::Device &device, std::span<const wgpu::BindGroupLayoutEntry> entries);
wgpu::BindGroup create_group(const wgpu::Device &device, const wgpu::BindGroupLayout &layout, std::span<const wgpu::BindGroupEntry> entries);
