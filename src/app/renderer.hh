#pragma once

#include "camera.hh"
#include "color_palette.hh"
#include "simulation_worker.hh"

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
  virtual void change_color(Color::ColorType color) = 0;
  virtual void display(int width, int height, const DisplaySettings &settings) = 0;
  Camera camera;
};
