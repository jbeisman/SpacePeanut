#pragma once

#include <webgpu/webgpu_cpp.h>

#include <cstdint>
#include <utility>

struct DrawCost {
  double image_ms{0.0};
  double other_ms{0.0};
  bool view_changed{false};
};

struct WebGPUContext {
  wgpu::Instance instance;
  wgpu::Device device;
  wgpu::Queue queue;
  wgpu::TextureFormat surface_format{wgpu::TextureFormat::Undefined};
  bool float32_filterable{false};
  bool float32_blendable{false};
  bool has_timestamps{false};
  wgpu::Limits limits{};
  std::uint64_t memory_bytes{0};

  wgpu::CommandEncoder encoder;
  wgpu::TextureView frame_view;
  wgpu::Color clear_color{};
  bool frame_cleared{false};
  float pixel_density{1.0f};
  double refresh_ms{1000.0 / 60.0};
  DrawCost draw_cost;

  wgpu::RenderPassColorAttachment frame_attachment() {
    wgpu::RenderPassColorAttachment color{};
    color.view = this->frame_view;
    color.loadOp = std::exchange(this->frame_cleared, true) ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = this->clear_color;
    return color;
  }
};
