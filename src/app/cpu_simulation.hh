#pragma once

#include "simulation.hh"
#include "simulation_worker.hh"

#include <cstdint>

class CPUSimulation : public Simulation {
public:
  void initialize(const SimulationParams &params) override;
  void reset() override;
  void set_backward(bool backward) override;
  void update(const SimulationControls &controls, WebGPURenderer &renderer) override;
  SimulationStatus status() const override;

private:
  SimulationStatus current;
  std::uint64_t generation{0};
  SimulationWorker worker;
};
