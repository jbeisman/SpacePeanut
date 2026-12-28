#pragma once

#include "gpu_memory.hh"
#include "renderer.hh"

#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <memory>
#include <optional>

class GraphicsBackend {
public:
  virtual ~GraphicsBackend() = default;

  virtual bool create_window(const char *title, int width, int height) = 0;
  virtual bool init_imgui() = 0;
  virtual void shutdown_imgui() = 0;
  virtual std::unique_ptr<Renderer> create_renderer() = 0;
  virtual std::unique_ptr<Simulation> create_gpu_simulation() { return nullptr; }
  virtual std::optional<GPUMemoryLimits> gpu_memory_limits() const { return std::nullopt; }

  virtual void new_imgui_frame() = 0;
  virtual void begin_frame(int width, int height, const glm::vec4 &clear_color) = 0;
  virtual void draw_imgui() = 0;
  virtual void end_frame() = 0;

  virtual bool device_lost() const { return false; }
  virtual bool recover_device() { return true; }

  double refresh_ms() const {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(this->window_ptr));
    return 1000.0 / (mode && mode->refresh_rate > 0.0f ? mode->refresh_rate : 60.0f);
  }

  SDL_Window *window() const { return window_ptr; }

protected:
  SDL_Window *window_ptr{nullptr};
};
