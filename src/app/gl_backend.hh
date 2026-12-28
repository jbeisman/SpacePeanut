#pragma once

#include "graphics_backend.hh"

class GLBackend final : public GraphicsBackend {
public:
  GLBackend() = default;
  ~GLBackend() override;
  GLBackend(const GLBackend &) = delete;
  GLBackend &operator=(const GLBackend &) = delete;

  bool create_window(const char *title, int width, int height) override;
  bool init_imgui() override;
  void shutdown_imgui() override;
  std::unique_ptr<Renderer> create_renderer() override;

  void new_imgui_frame() override;
  void begin_frame(int width, int height, const glm::vec4 &clear_color) override;
  void draw_imgui() override;
  void end_frame() override;

private:
  SDL_GLContext context{nullptr};
  const char *glsl_version{nullptr};
  bool imgui_platform_ready{false};
  bool imgui_renderer_ready{false};
};
