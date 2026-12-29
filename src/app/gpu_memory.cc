#include "gpu_memory.hh"
#include "initial_conditions.hh"
#include "platform.hh"

#include <algorithm>
#include <cstdio>

namespace {
const std::string CPU_HINT = IS_WEB ? "." : " or CPU compute.";
}

std::string gigabytes(std::uint64_t bytes) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  return text;
}

std::uint64_t gpu_simulation_bytes(int particles, int ngrid) {
  const std::uint64_t count = static_cast<std::uint64_t>(std::max(particles, 0));
  const std::uint64_t n = static_cast<std::uint64_t>(std::max(ngrid, 0));
  return 2 * gpu_vector_bytes(count) + gpu_frame_bytes(count) + gpu_grid_bytes(n) + gpu_vector_bytes(n * n * n);
}

int max_gpu_particle_count(const GPUMemoryLimits &limits, std::size_t system_budget, int ngrid) {
  const std::uint64_t n = static_cast<std::uint64_t>(std::max(ngrid, 0));
  const std::uint64_t grid_bytes = gpu_simulation_bytes(0, ngrid);
  if (gpu_vector_bytes(n * n * n) > limits.buffer_bytes || grid_bytes >= limits.total_bytes) {
    return 0;
  }
  return largest_lattice_count(static_cast<std::size_t>(std::min({
      (limits.total_bytes - grid_bytes) / gpu_simulation_bytes(1, 0),
      limits.buffer_bytes / gpu_vector_bytes(1),
      static_cast<std::uint64_t>(system_budget / estimate_generation_bytes(1))})));
}

std::string gpu_memory_problem(const GPUMemoryLimits &limits, std::size_t system_budget, int particles, int ngrid) {
  const std::uint64_t n = static_cast<std::uint64_t>(std::max(ngrid, 0));
  const std::uint64_t needed = gpu_simulation_bytes(particles, ngrid);
  const std::uint64_t grid_buffer = gpu_vector_bytes(n * n * n);
  const std::uint64_t particle_buffer = gpu_vector_bytes(static_cast<std::uint64_t>(std::max(particles, 0)));
  if (grid_buffer > limits.buffer_bytes) {
    return "This grid needs a " + gigabytes(grid_buffer) + " GPU buffer, but this GPU allows at most " +
           gigabytes(limits.buffer_bytes) + ". Use a smaller grid" + CPU_HINT;
  }
  if (particle_buffer > limits.buffer_bytes) {
    return "This many particles need a " + gigabytes(particle_buffer) + " GPU buffer, but this GPU allows at most " +
           gigabytes(limits.buffer_bytes) + ". Use fewer particles" + CPU_HINT;
  }
  if (needed > limits.total_bytes) {
    return "This needs about " + gigabytes(needed) + " of GPU memory, but the limit on this GPU is " +
           gigabytes(limits.total_bytes) + ". Use fewer particles or a smaller grid" + CPU_HINT;
  }
  if (const std::size_t generation = estimate_generation_bytes(particles); generation > system_budget) {
    return "Creating the particles needs about " + gigabytes(generation) + " of memory, but the limit on this machine is " +
           gigabytes(system_budget) + " (75% of RAM). Use fewer particles.";
  }
  return {};
}
