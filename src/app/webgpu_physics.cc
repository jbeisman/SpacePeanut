#include "webgpu_physics.hh"
#include "acceleration.hh"
#include "gpu_memory.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {
constexpr std::uint32_t PARTICLES_PER_RANGE = 1u << 21;
constexpr std::uint32_t RANGE_STRIDE = 256;
constexpr std::uint32_t RANGE_SIZE = 2 * sizeof(std::uint32_t);
constexpr std::uint32_t GRID_WORKGROUP_X = 32;
constexpr std::uint32_t GRID_WORKGROUP_Y = 2;
constexpr std::size_t UPLOAD_PARTICLES = std::size_t{1} << 22;
constexpr wgpu::BufferUsage STORAGE = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;

std::uint32_t divide_up(std::uint32_t value, std::uint32_t divisor) {
  return value / divisor + (value % divisor != 0);
}

template <typename Work>
void in_pass(const wgpu::CommandEncoder &encoder, const Work &work) {
  const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
  work(pass);
  pass.End();
}
}

WebGPUPhysics::WebGPUPhysics(const WebGPUContext &context, const PhysicsParams &params)
    : context(context),
      params(params),
      grid_constants(static_cast<int>(params.ngrid), params.grid_length),
      settings_buffer(create_buffer(context, nullptr, sizeof(Settings), wgpu::BufferUsage::Uniform)),
      positions(create_buffer(context, nullptr, particle_buffer_size(params.particle_count), STORAGE | wgpu::BufferUsage::Vertex)),
      velocities(create_buffer(context, nullptr, particle_buffer_size(params.particle_count), STORAGE)),
      grid(create_buffer(context, nullptr, WebGPUFFT::buffer_size(params.ngrid), STORAGE)),
      force(create_buffer(context, nullptr, force_buffer_size(params.ngrid), STORAGE)),
      fft(context, params.ngrid, this->grid) {
  if (params.particle_count == 0) {
    throw std::invalid_argument("GPU physics needs at least one particle.");
  }

  std::vector<std::uint32_t> ranges;
  for (std::uint32_t first = 0; first < params.particle_count;) {
    const std::uint32_t count = std::min(PARTICLES_PER_RANGE, params.particle_count - first);
    ranges.resize(this->range_counts.size() * RANGE_STRIDE / sizeof(std::uint32_t));
    ranges.push_back(first);
    ranges.push_back(count);
    this->range_counts.push_back(count);
    first += count;
  }
  this->range_buffer = create_buffer(context, ranges.data(), ranges.size() * sizeof(ranges[0]), wgpu::BufferUsage::Uniform);

  const double cells = static_cast<double>(params.ngrid) * params.ngrid * params.ngrid;
  this->settings.grid_length = this->grid_constants.GMAX;
  this->settings.cell_half = this->grid_constants.CLEN / 2.0f;
  this->settings.cells_per_length = 1.0f / this->grid_constants.CLEN;
  this->settings.particle_weight = static_cast<float>(cells / params.particle_count);
  this->settings.gradient_scale = static_cast<float>(1.0 / (this->grid_constants.CLEN * 12.0));

  this->write_settings();

  const wgpu::ShaderModule shader = create_shader(context.device, "physics.wgsl");
  this->kick_drift_stage = this->create_stage(shader, "kick_drift", std::array<Binding, 3>{{{this->positions, true}, {this->velocities, true}, {this->force, false}}});
  this->deposit_stage = this->create_stage(shader, "deposit", std::array<Binding, 3>{{{this->positions, false}, {this->grid, true}, {this->force, true}}});
  this->convert_stage = this->create_stage(shader, "convert_mass", std::array<Binding, 2>{{{this->grid, true}, {this->force, false}}});
  this->poisson_stage = this->create_stage(shader, "solve_poisson", std::array<Binding, 1>{{{this->grid, true}}});
  this->force_stage = this->create_stage(shader, "compute_force", std::array<Binding, 2>{{{this->grid, false}, {this->force, true}}});
}

std::uint64_t WebGPUPhysics::particle_buffer_size(std::uint32_t particle_count) {
  return gpu_vector_bytes(particle_count);
}

std::uint64_t WebGPUPhysics::force_buffer_size(std::uint32_t ngrid) {
  return gpu_vector_bytes(std::uint64_t{ngrid} * ngrid * ngrid);
}

WebGPUPhysics::Stage WebGPUPhysics::create_stage(const wgpu::ShaderModule &shader, const char *entry_point, std::span<const Binding> bindings) const {
  const wgpu::Device &device = this->context.device;
  std::vector<wgpu::BindGroupLayoutEntry> layout_entries(2 + bindings.size());
  std::vector<wgpu::BindGroupEntry> entries(layout_entries.size());
  for (std::uint32_t i = 0; i < entries.size(); ++i) {
    layout_entries[i].binding = i;
    layout_entries[i].visibility = wgpu::ShaderStage::Compute;
    entries[i].binding = i;
  }
  layout_entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
  entries[0].buffer = this->settings_buffer;
  layout_entries[1].buffer.type = wgpu::BufferBindingType::Uniform;
  layout_entries[1].buffer.hasDynamicOffset = true;
  entries[1].buffer = this->range_buffer;
  entries[1].size = RANGE_SIZE;
  for (std::size_t i = 0; i < bindings.size(); ++i) {
    layout_entries[i + 2].buffer.type = bindings[i].writable ? wgpu::BufferBindingType::Storage : wgpu::BufferBindingType::ReadOnlyStorage;
    entries[i + 2].buffer = bindings[i].buffer;
  }

  Stage stage;
  const wgpu::BindGroupLayout layout = create_layout(device, layout_entries);
  stage.group = create_group(device, layout, entries);

  wgpu::PipelineLayoutDescriptor pipeline_layout{};
  pipeline_layout.bindGroupLayoutCount = 1;
  pipeline_layout.bindGroupLayouts = &layout;
  const wgpu::ConstantEntry constants[] = {
      {.key = "GRID", .value = static_cast<double>(this->params.ngrid)},
      {.key = "PARTICLE_WORKGROUP", .value = static_cast<double>(this->params.particle_workgroup)},
  };
  wgpu::ComputePipelineDescriptor descriptor{};
  descriptor.layout = device.CreatePipelineLayout(&pipeline_layout);
  descriptor.compute.module = shader;
  descriptor.compute.entryPoint = entry_point;
  descriptor.compute.constantCount = std::size(constants);
  descriptor.compute.constants = constants;
  stage.pipeline = device.CreateComputePipeline(&descriptor);
  return stage;
}

void WebGPUPhysics::upload(std::span<const std::array<float, 3>> positions, std::span<const std::array<float, 3>> velocities) {
  if (positions.size() != this->params.particle_count || velocities.size() != this->params.particle_count) {
    throw std::invalid_argument("The particle count does not match the GPU buffers.");
  }
  this->upload_particles(this->positions, positions);
  this->upload_particles(this->velocities, velocities);
  this->pending_kick = 0.0f;
}

void WebGPUPhysics::upload_range(std::size_t first, std::span<const std::array<float, 3>> positions, std::span<const std::array<float, 3>> velocities) {
  this->context.queue.WriteBuffer(this->positions, first * sizeof(positions[0]), positions.data(), positions.size_bytes());
  this->context.queue.WriteBuffer(this->velocities, first * sizeof(velocities[0]), velocities.data(), velocities.size_bytes());
  this->pending_kick = 0.0f;
}

void WebGPUPhysics::upload_particles(const wgpu::Buffer &buffer, std::span<const std::array<float, 3>> values) const {
  const wgpu::Queue &queue = this->context.queue;
  for (std::size_t first = 0; first < values.size(); first += UPLOAD_PARTICLES) {
    const auto chunk = values.subspan(first, std::min(UPLOAD_PARTICLES, values.size() - first));
    queue.WriteBuffer(buffer, first * sizeof(chunk[0]), chunk.data(), chunk.size_bytes());
    queue.Submit(0, nullptr);
    this->context.instance.WaitAny(
        queue.OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly, [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {}),
        UINT64_MAX);
  }
}

void WebGPUPhysics::prepare_force(float time_scale) {
  const double cells = static_cast<double>(this->params.ngrid) * this->params.ngrid * this->params.ngrid;
  this->settings.potential_factor = static_cast<float>(compute_potential_factor(this->grid_constants, time_scale) / cells);
  this->write_settings();
}

void WebGPUPhysics::prepare_step(const StepFactors &factors) {
  this->settings.kick = this->pending_kick + factors.opening_kick;
  this->settings.drift = factors.drift;
  this->pending_kick = factors.closing_kick;
  this->prepare_force(factors.time_scale);
}

void WebGPUPhysics::prepare_velocity_sync() {
  this->settings.kick = std::exchange(this->pending_kick, 0.0f);
  this->settings.drift = 0.0f;
  this->write_settings();
}

void WebGPUPhysics::write_settings() const {
  this->context.queue.WriteBuffer(this->settings_buffer, 0, &this->settings, sizeof(this->settings));
}

void WebGPUPhysics::record_force(const wgpu::CommandEncoder &encoder) const {
  this->clear_mass(encoder);
  in_pass(encoder, [this](const wgpu::ComputePassEncoder &pass) {
    this->deposit(pass);
    this->convert_mass(pass);
    this->solve_potential(pass);
    this->compute_force(pass);
  });
}

void WebGPUPhysics::record_step(const wgpu::CommandEncoder &encoder) const {
  in_pass(encoder, [this](const wgpu::ComputePassEncoder &pass) { this->kick_drift(pass); });
  this->record_force(encoder);
}

std::vector<StepPiece> WebGPUPhysics::step_pieces() const {
  std::vector<StepPiece> pieces;
  const auto add = [&pieces](StepStage stage, std::size_t count) {
    for (std::uint32_t i = 0; i < count; ++i) {
      pieces.push_back({stage, i});
    }
  };
  add(StepStage::Move, this->range_counts.size());
  add(StepStage::Deposit, this->range_counts.size());
  add(StepStage::Convert, 1);
  add(StepStage::ForwardFFT, WebGPUFFT::AXES);
  add(StepStage::Poisson, 1);
  add(StepStage::InverseFFT, WebGPUFFT::AXES);
  add(StepStage::Force, 1);
  return pieces;
}

void WebGPUPhysics::record_piece(const wgpu::ComputePassEncoder &pass, const StepPiece &piece) const {
  switch (piece.stage) {
  case StepStage::Move:
    this->dispatch_range(pass, this->kick_drift_stage, piece.index);
    break;
  case StepStage::Deposit:
    this->dispatch_range(pass, this->deposit_stage, piece.index);
    break;
  case StepStage::Convert:
    this->convert_mass(pass);
    break;
  case StepStage::ForwardFFT:
    this->fft.forward_axis(pass, piece.index);
    break;
  case StepStage::Poisson:
    this->dispatch_grid(pass, this->poisson_stage);
    break;
  case StepStage::InverseFFT:
    this->fft.inverse_axis(pass, piece.index);
    break;
  case StepStage::Force:
    this->compute_force(pass);
    break;
  }
}

void WebGPUPhysics::kick_drift(const wgpu::ComputePassEncoder &pass) const {
  this->dispatch_particles(pass, this->kick_drift_stage);
}

void WebGPUPhysics::clear_mass(const wgpu::CommandEncoder &encoder) const {
  encoder.ClearBuffer(this->grid, 0, this->grid.GetSize());
  encoder.ClearBuffer(this->force, 0, this->grid.GetSize());
}

void WebGPUPhysics::deposit(const wgpu::ComputePassEncoder &pass) const {
  this->dispatch_particles(pass, this->deposit_stage);
}

void WebGPUPhysics::convert_mass(const wgpu::ComputePassEncoder &pass) const {
  this->dispatch_grid(pass, this->convert_stage);
}

void WebGPUPhysics::solve_potential(const wgpu::ComputePassEncoder &pass) const {
  this->fft.forward(pass);
  this->dispatch_grid(pass, this->poisson_stage);
  this->fft.inverse(pass);
}

void WebGPUPhysics::compute_force(const wgpu::ComputePassEncoder &pass) const {
  this->dispatch_grid(pass, this->force_stage);
}

void WebGPUPhysics::dispatch_particles(const wgpu::ComputePassEncoder &pass, const Stage &stage) const {
  for (std::uint32_t i = 0; i < this->range_counts.size(); ++i) {
    this->dispatch_range(pass, stage, i);
  }
}

void WebGPUPhysics::dispatch_range(const wgpu::ComputePassEncoder &pass, const Stage &stage, std::uint32_t index) const {
  const std::uint32_t offset = index * RANGE_STRIDE;
  pass.SetPipeline(stage.pipeline);
  pass.SetBindGroup(0, stage.group, 1, &offset);
  pass.DispatchWorkgroups(divide_up(this->range_counts[index], this->params.particle_workgroup));
}

void WebGPUPhysics::dispatch_grid(const wgpu::ComputePassEncoder &pass, const Stage &stage) const {
  const std::uint32_t offset = 0;
  const std::uint32_t row = &stage == &this->poisson_stage ? this->params.ngrid / 2 + 1 : this->params.ngrid;
  pass.SetPipeline(stage.pipeline);
  pass.SetBindGroup(0, stage.group, 1, &offset);
  pass.DispatchWorkgroups(divide_up(row, GRID_WORKGROUP_X), this->params.ngrid / GRID_WORKGROUP_Y, this->params.ngrid);
}
