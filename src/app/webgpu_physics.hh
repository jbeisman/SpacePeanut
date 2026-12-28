#pragma once

#include "particle_mesh_system.hh"
#include "webgpu_context.hh"
#include "webgpu_fft.hh"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

struct PhysicsParams {
  std::uint32_t ngrid;
  float grid_length;
  std::uint32_t particle_count;
  std::uint32_t particle_workgroup{64};
};

enum class StepStage { Move, Deposit, Convert, ForwardFFT, Poisson, InverseFFT, Force };

struct StepPiece {
  StepStage stage;
  std::uint32_t index;
};

class WebGPUPhysics {
public:
  WebGPUPhysics(const WebGPUContext &context, const PhysicsParams &params);
  static std::uint64_t particle_buffer_size(std::uint32_t particle_count);
  static std::uint64_t force_buffer_size(std::uint32_t ngrid);

  void upload(std::span<const std::array<float, 3>> positions, std::span<const std::array<float, 3>> velocities);
  void upload_range(std::size_t first, std::span<const std::array<float, 3>> positions, std::span<const std::array<float, 3>> velocities);
  std::vector<StepPiece> step_pieces() const;
  void prepare_force(float time_scale);
  void prepare_step(const StepFactors &factors);
  void prepare_velocity_sync();

  void record_force(const wgpu::CommandEncoder &encoder) const;
  void record_step(const wgpu::CommandEncoder &encoder) const;

  void record_piece(const wgpu::ComputePassEncoder &pass, const StepPiece &piece) const;
  void kick_drift(const wgpu::ComputePassEncoder &pass) const;
  void clear_mass(const wgpu::CommandEncoder &encoder) const;
  void deposit(const wgpu::ComputePassEncoder &pass) const;
  void convert_mass(const wgpu::ComputePassEncoder &pass) const;
  void solve_potential(const wgpu::ComputePassEncoder &pass) const;
  void compute_force(const wgpu::ComputePassEncoder &pass) const;

  const wgpu::Buffer &position_buffer() const { return this->positions; }
  const wgpu::Buffer &velocity_buffer() const { return this->velocities; }
  const wgpu::Buffer &grid_buffer() const { return this->grid; }
  const wgpu::Buffer &force_buffer() const { return this->force; }

private:
  struct Settings {
    float grid_length;
    float cell_half;
    float cells_per_length;
    float particle_weight;
    float gradient_scale;
    float potential_factor;
    float kick;
    float drift;
  };
  struct Stage {
    wgpu::ComputePipeline pipeline;
    wgpu::BindGroup group;
  };
  struct Binding {
    const wgpu::Buffer &buffer;
    bool writable;
  };
  Stage create_stage(const wgpu::ShaderModule &shader, const char *entry_point, std::span<const Binding> bindings) const;
  void upload_particles(const wgpu::Buffer &buffer, std::span<const std::array<float, 3>> values) const;
  void write_settings() const;
  void dispatch_particles(const wgpu::ComputePassEncoder &pass, const Stage &stage) const;
  void dispatch_range(const wgpu::ComputePassEncoder &pass, const Stage &stage, std::uint32_t index) const;
  void dispatch_grid(const wgpu::ComputePassEncoder &pass, const Stage &stage) const;

  const WebGPUContext &context;
  PhysicsParams params;
  GridConst grid_constants;
  Settings settings{};
  float pending_kick{0.0f};
  std::vector<std::uint32_t> range_counts;

  wgpu::Buffer settings_buffer;
  wgpu::Buffer range_buffer;
  wgpu::Buffer positions;
  wgpu::Buffer velocities;
  wgpu::Buffer grid;
  wgpu::Buffer force;
  WebGPUFFT fft;

  Stage kick_drift_stage;
  Stage deposit_stage;
  Stage convert_stage;
  Stage poisson_stage;
  Stage force_stage;
};
