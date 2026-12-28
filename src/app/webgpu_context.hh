#pragma once

#include <webgpu/webgpu_cpp.h>

#include <utility>

struct WebGPUContext {
  wgpu::Instance instance;
  wgpu::Device device;
  wgpu::Queue queue;
  wgpu::TextureFormat surface_format{wgpu::TextureFormat::Undefined};
  bool float32_filterable{false};
  bool float32_blendable{false};

  wgpu::CommandEncoder encoder;
  wgpu::TextureView frame_view;
  wgpu::Color clear_color{};
  bool frame_cleared{false};
  float pixel_density{1.0f};

  wgpu::RenderPassColorAttachment frame_attachment() {
    wgpu::RenderPassColorAttachment color{};
    color.view = this->frame_view;
    color.loadOp = std::exchange(this->frame_cleared, true) ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = this->clear_color;
    return color;
  }
};
