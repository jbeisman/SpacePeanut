#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

struct GPUMemoryLimits {
  std::uint64_t total_bytes;
  std::uint64_t buffer_bytes;
};

inline std::uint64_t gpu_vector_bytes(std::uint64_t count) { return count * 3 * sizeof(float); }

inline std::uint64_t gpu_grid_bytes(std::uint64_t ngrid) {
  return ngrid * ngrid * (ngrid / 2 + 1) * 2 * sizeof(float);
}

inline std::uint64_t gpu_frame_bytes(std::uint64_t particles) { return particles * 4 * sizeof(std::uint16_t); }

std::uint64_t gpu_simulation_bytes(int particles, int ngrid);
int max_gpu_particle_count(const GPUMemoryLimits &limits, std::size_t system_budget, int ngrid);
std::string gpu_memory_problem(const GPUMemoryLimits &limits, std::size_t system_budget, int particles, int ngrid);
std::string gigabytes(std::uint64_t bytes);
