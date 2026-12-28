#include "cpu_simulation.hh"
#include "webgpu_renderer.hh"

#include <optional>
#include <stdexcept>

void CPUSimulation::initialize(const SimulationParams &params) {
  this->current.initialized = false;
  this->current.new_frame = false;
  this->generation = this->worker.initialize(params);
}

void CPUSimulation::reset() {
  this->current.initialized = false;
  this->current.new_frame = false;
  this->generation = this->worker.reset();
}

void CPUSimulation::set_backward(bool backward) {
  this->current.backward = backward;
  this->worker.set_backward(backward);
}

void CPUSimulation::update(const SimulationControls &controls, WebGPURenderer &renderer) {
  this->current.new_frame = false;
  if (const auto error = this->worker.take_error(); error && error->generation == this->generation) {
    throw std::runtime_error(error->message);
  }

  this->worker.set_controls(controls.running, controls.evolution_speed, controls.reverse_time);

  const std::optional<SimulationSnapshot> snapshot = this->worker.take_snapshot(this->generation);
  if (!snapshot) {
    return;
  }
  if (this->current.initialized) {
    this->current.new_frame = renderer.upload(*snapshot);
  } else {
    renderer.init(*snapshot);
    this->current.new_frame = true;
    this->current.initialized = true;
  }
  this->current.redshift = snapshot->redshift;
  this->current.backward = snapshot->backward;
  this->current.at_start = snapshot->at_start;
  this->current.at_end = snapshot->at_end;
  if (const std::optional<FrameTarget> target = renderer.map_frame_target()) {
    this->worker.provide_frame_target(this->generation, *target);
  }
}

SimulationStatus CPUSimulation::status() const {
  SimulationStatus status = this->current;
  status.preparing = this->worker.measuring_fft_plans();
  status.finished = this->worker.finished();
  return status;
}
