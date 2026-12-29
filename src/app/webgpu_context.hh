#pragma once

#include <webgpu/webgpu_cpp.h>

#include "platform.hh"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

inline constexpr wgpu::CallbackMode WORK_DONE_MODE = IS_WEB ? wgpu::CallbackMode::AllowSpontaneous : wgpu::CallbackMode::AllowProcessEvents;

struct DrawCost {
  double image_ms{0.0};
  double other_ms{0.0};
  bool view_changed{false};
};

class WorkClock {
public:
  using Time = std::chrono::steady_clock::time_point;
  static Time now() { return std::chrono::steady_clock::now(); }
  double finish(Time submitted) {
    const Time finished = now();
    const std::chrono::duration<double, std::milli> busy = finished - std::max(submitted, this->last_finished);
    this->last_finished = finished;
    return busy.count();
  }

private:
  Time last_finished;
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
  std::shared_ptr<WorkClock> work_clock{std::make_shared<WorkClock>()};
  std::shared_ptr<std::string> late_error{std::make_shared<std::string>()};

  wgpu::RenderPassColorAttachment frame_attachment() {
    wgpu::RenderPassColorAttachment color{};
    color.view = this->frame_view;
    color.loadOp = std::exchange(this->frame_cleared, true) ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = this->clear_color;
    return color;
  }
};
