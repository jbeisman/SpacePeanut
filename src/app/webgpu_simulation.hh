#pragma once

#include "gpu_memory.hh"
#include "particle_generator.hh"
#include "simulation.hh"
#include "space_time.hh"
#include "webgpu_context.hh"
#include "webgpu_frame_output.hh"
#include "webgpu_physics.hh"
#include "webgpu_timer.hh"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class WebGPUSimulation final : public Simulation {
public:
  explicit WebGPUSimulation(WebGPUContext &context);
  static GPUMemoryLimits memory_limits(const WebGPUContext &context);
  void initialize(const SimulationParams &params) override;
  void reset() override;
  void set_backward(bool backward) override;
  void update(const SimulationControls &controls, WebGPURenderer &renderer) override;
  SimulationStatus status() const override { return this->current; }

private:
  enum class PieceKind { Physics, CountDensity, WriteFrame };
  struct Piece {
    PieceKind kind;
    StepPiece physics;
    std::uint32_t cost;
  };
  struct FinishedWork {
    std::vector<std::uint32_t> costs;
    double milliseconds;
  };
  struct Run {
    Run(const WebGPUContext &context, const PhysicsParams &params);
    WebGPUPhysics physics;
    WebGPUFrameOutput output;
    std::vector<Piece> pieces;
    std::size_t first_force_piece{0};
    std::size_t next_piece{0};
  };

  void create_run();
  void upload_particles();
  bool begin_step(const SimulationControls &controls);
  void run_pieces(const SimulationControls &controls, WebGPURenderer &renderer);
  void record(const wgpu::CommandEncoder &encoder, const Piece &piece);
  void submit(wgpu::CommandEncoder &encoder);
  void show_frame(WebGPURenderer &renderer);
  void update_costs();
  void update_cost(std::uint32_t index, double milliseconds);
  double frame_budget() const;

  WebGPUContext &context;
  ParticleGenerator generator;
  WebGPUTimer timer;
  std::array<std::optional<double>, 16> costs;
  std::vector<std::uint32_t> recorded_costs;
  std::shared_ptr<std::vector<FinishedWork>> finished_work{std::make_shared<std::vector<FinishedWork>>()};
  std::shared_ptr<int> submits_in_flight{std::make_shared<int>(0)};

  SimulationParams params{};
  SpaceTime time;
  std::optional<bool> pending_backward;
  std::string error;
  ParticleSet particles;
  std::size_t uploaded{0};
  std::unique_ptr<Run> run;
  SimulationStatus current;
};
