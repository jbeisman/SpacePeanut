#pragma once

#include "initial_conditions.hh"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct ParticleRequest {
  int count;
  int ngrid;
  float grid_length;
  float time_scale;
  InitOptions options;
};

struct ParticleSet {
  std::vector<std::array<float, 3>> positions;
  std::vector<std::array<float, 3>> velocities;
};

class ParticleGenerator {
public:
  ParticleGenerator() = default;
  ~ParticleGenerator();
  ParticleGenerator(const ParticleGenerator &) = delete;
  ParticleGenerator &operator=(const ParticleGenerator &) = delete;
  void start(const ParticleRequest &request);
  void cancel();
  std::optional<ParticleSet> take();

private:
  struct Job {
    ParticleRequest request;
    int frames_to_wait{2};
    std::thread thread;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> done{false};
    ParticleSet particles;
    std::string error;
  };
  void generate(Job &job);
  void join_cancelled(bool wait);

  std::timed_mutex generation_mutex;
  std::unique_ptr<Job> current;
  std::vector<std::unique_ptr<Job>> cancelled;
};
