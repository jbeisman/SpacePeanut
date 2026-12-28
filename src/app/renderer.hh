#pragma once

#include "camera.hh"
#include "color_palette.hh"
#include "simulation.hh"

#include <optional>

struct DisplaySettings {
  bool glow{true};
  bool soft{false};
  bool log_scale{true};
  float exposure{50.0f};
};

class Renderer {
public:
  virtual ~Renderer() = default;
  virtual void init(const SimulationSnapshot &snapshot) = 0;
  virtual bool upload(const SimulationSnapshot &snapshot) = 0;
  virtual std::optional<FrameTarget> map_frame_target() = 0;
  virtual void clear() {}
  virtual void change_color(Color::ColorType color) = 0;
  virtual void display(int width, int height, const DisplaySettings &settings) = 0;
  virtual bool drew_particles() const { return true; }
  Camera camera;

protected:
  void reset_camera(float gridlen) {
    this->camera = Camera(glm::vec3(1.1f * gridlen, gridlen, -1.5f * gridlen),
                          glm::vec3(gridlen / 2, gridlen / 2, gridlen / 2),
                          glm::vec3(0.0f, 1.0f, 0.0f));
  }
};
