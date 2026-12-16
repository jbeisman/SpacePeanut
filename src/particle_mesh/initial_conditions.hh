#pragma once

#include <array>
#include <cstdint>
#include <vector>

enum class InitMethod { Zeldovich, UniformRandom };

struct InitOptions {
  InitMethod method = InitMethod::Zeldovich;
  std::uint32_t seed = 1;
  bool add_noise = true;
};

int particle_count(int requested, InitMethod method);

void initialize_particles(std::vector<std::array<float, 3>> &pPos,
                          std::vector<std::array<float, 3>> &pVel,
                          const float box_length, const float a,
                          const InitOptions &options);
