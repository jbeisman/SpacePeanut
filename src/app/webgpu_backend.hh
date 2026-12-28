#pragma once

#include "gpu_memory.hh"
#include "simulation.hh"
#include "webgpu_context.hh"

#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <memory>

class WebGPURenderer;

class WebGPUBackend {
public:
  WebGPUBackend() = default;
  ~WebGPUBackend();
  WebGPUBackend(const WebGPUBackend &) = delete;
  WebGPUBackend &operator=(const WebGPUBackend &) = delete;

  bool create_window(const char *title, int width, int height);
  bool init_imgui();
  void shutdown_imgui();
  std::unique_ptr<WebGPURenderer> create_renderer();
  std::unique_ptr<Simulation> create_gpu_simulation();
  GPUMemoryLimits gpu_memory_limits() const;

  void new_imgui_frame();
  void begin_frame(int width, int height, const glm::vec4 &clear_color);
  void draw_imgui();
  void end_frame();

  bool device_lost() const { return lost; }
  bool recover_device();
  SDL_Window *window() const { return window_ptr; }

private:
  double refresh_ms() const;
  bool create_surface();
  bool create_device();
  bool choose_surface_format();
  void configure_surface(int width, int height);
  bool acquire_frame(int width, int height);
  bool init_imgui_renderer();
  void shutdown_imgui_renderer();

  SDL_Window *window_ptr{nullptr};
  WebGPUContext context;
  wgpu::Adapter adapter;
  wgpu::Surface surface;
  SDL_MetalView metal_view{nullptr};
  wgpu::PresentMode present_mode{wgpu::PresentMode::Fifo};
  wgpu::CompositeAlphaMode alpha_mode{wgpu::CompositeAlphaMode::Auto};
  int surface_width{0};
  int surface_height{0};
  bool lost{false};

  bool imgui_platform_ready{false};
  bool imgui_renderer_ready{false};
};
