#pragma once

#include "simulator.hh"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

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

std::size_t memory_budget_bytes();
std::size_t system_ram_bytes();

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
  void set_controls(bool running, float evolution_speed, bool reverse_time);
  void set_backward(bool backward);
  void provide_frame_target(std::uint64_t generation, const FrameTarget &target);
  std::optional<SimulationError> take_error();
  std::optional<SimulationSnapshot> take_snapshot(std::uint64_t generation);
  bool measuring_fft_plans() const;
  bool finished();

private:
  struct PendingTarget {
    std::uint64_t generation;
    FrameTarget buffers;
  };

  void run();
  void measure_fft_wisdom();
  void publish_error(std::uint64_t generation, std::string message);
  void fill_metadata(SimulationSnapshot &snapshot, std::uint64_t generation);
  void pack_positions(PackedPosition *out);
  void copy_density(float *out);
  bool target_available() const;
  void release_target(std::unique_lock<std::mutex> &lock);

  std::filesystem::path wisdom_file;
  std::filesystem::path bundled_wisdom_file;
  std::atomic<bool> measuring_fft{false};
  std::unique_ptr<ParticleMeshSimulator> simulator;

  std::mutex mutex;
  std::condition_variable cv;
  std::uint64_t generation{0};
  std::optional<SimulationParams> pending_init;
  bool pending_reset{false};
  bool stop{false};
  bool initializing{false};
  bool running{false};
  float evolution_speed{1.0f};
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
