#pragma once

#include "graphics_backend.hh"
#include "webgpu_context.hh"

class WebGPUBackend final : public GraphicsBackend {
public:
  WebGPUBackend() = default;
  ~WebGPUBackend() override;
  WebGPUBackend(const WebGPUBackend &) = delete;
  WebGPUBackend &operator=(const WebGPUBackend &) = delete;

  bool create_window(const char *title, int width, int height) override;
  bool init_imgui() override;
  void shutdown_imgui() override;
  std::unique_ptr<Renderer> create_renderer() override;
  std::unique_ptr<Simulation> create_gpu_simulation() override;
  std::optional<GPUMemoryLimits> gpu_memory_limits() const override;

  void new_imgui_frame() override;
  void begin_frame(int width, int height, const glm::vec4 &clear_color) override;
  void draw_imgui() override;
  void end_frame() override;

  bool device_lost() const override { return lost; }
  bool recover_device() override;

private:
  bool create_surface();
  bool create_device();
  bool choose_surface_format();
  void configure_surface(int width, int height);
  bool acquire_frame(int width, int height);
  bool init_imgui_renderer();
  void shutdown_imgui_renderer();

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
