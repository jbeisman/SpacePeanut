#pragma once

#include "simulation.hh"

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

std::size_t memory_budget_bytes();
std::size_t system_ram_bytes();

struct SimulationError {
  std::uint64_t generation;
  std::string message;
};

class SimulationWorker {
public:
  SimulationWorker();
  ~SimulationWorker();
  SimulationWorker(const SimulationWorker &) = delete;
  SimulationWorker &operator=(const SimulationWorker &) = delete;

  std::uint64_t initialize(const SimulationParams &params);
  std::uint64_t reset();
  void set_controls(bool running, bool reverse_time);
  void set_backward(bool backward);
  void provide_frame_target(std::uint64_t generation, const FrameTarget &target);
  std::optional<SimulationError> take_error();
  std::optional<SimulationSnapshot> take_snapshot(std::uint64_t generation);
  bool finished() const;

private:
  struct PendingTarget {
    std::uint64_t generation;
    FrameTarget buffers;
  };

  void run();
  void publish_error(std::uint64_t generation, std::string message);
  void fill_metadata(SimulationSnapshot &snapshot, std::uint64_t generation);
  void pack_positions(PackedPosition *out);
  void copy_density(float *out);
  bool target_available() const;
  void release_target(std::unique_lock<std::mutex> &lock);

  std::unique_ptr<ParticleMeshSimulator> simulator;

  mutable std::mutex mutex;
  std::condition_variable cv;
  std::uint64_t generation{0};
  std::optional<SimulationParams> pending_init;
  bool pending_reset{false};
  bool stop{false};
  bool initializing{false};
  bool running{false};
  bool reverse_time{false};
  std::optional<bool> pending_backward;
  bool at_boundary{false};
  bool sim_ready{false};
  std::uint64_t sim_generation{0};
  int sim_ngrid{0};
  float sim_gridlen{0.0f};
  SimulationSnapshot front;
  SimulationSnapshot back;
  bool front_fresh{false};
  bool stepped{false};
  std::optional<PendingTarget> target;
  bool target_in_use{false};
  std::optional<SimulationError> error;

  std::thread thread;
};
