#pragma once

#include "simulator.hh"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class WebGPURenderer;

struct DensityLimits {
  float log_min;
  float log_max;
  float linear_min;
  float linear_max;
};

struct SimulationParams {
  double redshift;
  int nsteps;
  int nbods;
  int ngrid;
  float gmax;
  InitOptions init_options;
};

using PackedPosition = std::array<std::uint16_t, 4>;

struct SimulationSnapshot {
  std::uint64_t generation{0};
  std::vector<PackedPosition> positions;
  std::vector<float> density;
  DensityLimits limits{};
  double redshift{0.0};
  bool backward{false};
  bool at_start{false};
  bool at_end{false};
  int ngrid{0};
  float gridlen{0.0f};
};

struct FrameTarget {
  PackedPosition *positions;
  std::size_t position_count;
  float *density;
  std::size_t density_count;
};

struct SimulationControls {
  bool running;
  float evolution_speed;
  bool reverse_time;
};

struct SimulationStatus {
  bool preparing{false};
  bool initialized{false};
  bool new_frame{false};
  bool finished{false};
  double redshift{0.0};
  bool backward{false};
  bool at_start{false};
  bool at_end{false};
};

class Simulation {
public:
  virtual ~Simulation() = default;
  virtual void initialize(const SimulationParams &params) = 0;
  virtual void reset() = 0;
  virtual void set_backward(bool backward) = 0;
  virtual void update(const SimulationControls &controls, WebGPURenderer &renderer) = 0;
  virtual SimulationStatus status() const = 0;
};
