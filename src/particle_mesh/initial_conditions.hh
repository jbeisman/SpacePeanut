#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

enum class InitMethod { Zeldovich, UniformRandom };

struct InitOptions {
  InitMethod method = InitMethod::Zeldovich;
  std::uint32_t seed = 1;
  bool add_noise = true;
};

int particle_count(int requested, InitMethod method);
int adjacent_lattice_count(int requested, int direction);
std::size_t estimate_init_bytes(int particles, int ngrid);
std::size_t estimate_generation_bytes(int particles);
int largest_lattice_count(std::size_t limit);
int max_particle_count(std::size_t budget_bytes, int ngrid);

void initialize_particles(std::vector<std::array<float, 3>> &pPos,
                          std::vector<std::array<float, 3>> &pVel,
                          const float box_length, const float a,
                          const InitOptions &options,
                          const std::atomic<bool> *cancelled = nullptr);
