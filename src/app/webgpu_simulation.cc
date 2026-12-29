#include "webgpu_simulation.hh"
#include "simulation_worker.hh"
#include "webgpu_renderer.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {
constexpr std::uint32_t MAX_TIMED_PIECES = 128;
constexpr std::size_t UPLOAD_PARTICLES = std::size_t{1} << 21;
constexpr int MAX_SUBMITS_IN_FLIGHT = 4;
constexpr double FRAME_MARGIN_MS = 1.5;
constexpr double COST_SMOOTHING = 0.2;
constexpr std::uint32_t COUNT_DENSITY_COST = 14;
constexpr std::uint32_t WRITE_FRAME_COST = 15;

std::uint32_t cost_index(const StepPiece &piece) {
  switch (piece.stage) {
  case StepStage::Move:
    return 0;
  case StepStage::Deposit:
    return 1;
  case StepStage::Convert:
    return 2;
  case StepStage::Poisson:
    return 3;
  case StepStage::Force:
    return 4;
  case StepStage::ForwardFFT:
    return 5 + piece.index;
  case StepStage::InverseFFT:
    return 5 + WebGPUFFT::AXES + piece.index;
  }
  return 0;
}
}

WebGPUSimulation::Run::Run(const WebGPUContext &context, const PhysicsParams &params)
    : physics(context, params), output(context, params, this->physics) {
  for (const StepPiece &piece : this->physics.step_pieces()) {
    if (piece.stage == StepStage::Move) {
      ++this->first_force_piece;
    }
    this->pieces.push_back({PieceKind::Physics, piece, cost_index(piece)});
    if (piece.stage == StepStage::Convert) {
      this->pieces.push_back({PieceKind::CountDensity, {}, COUNT_DENSITY_COST});
      this->pieces.push_back({PieceKind::WriteFrame, {}, WRITE_FRAME_COST});
    }
  }
  this->next_piece = this->pieces.size();
}

WebGPUSimulation::WebGPUSimulation(WebGPUContext &context) : context(context), timer(context, MAX_TIMED_PIECES) {}

GPUMemoryLimits WebGPUSimulation::memory_limits(const WebGPUContext &context) {
  const std::uint64_t total = context.memory_bytes > 0 ? context.memory_bytes / 5 * 4 : std::numeric_limits<std::uint64_t>::max();
  return {total, std::min(context.limits.maxBufferSize, context.limits.maxStorageBufferBindingSize)};
}

void WebGPUSimulation::initialize(const SimulationParams &params) {
  const std::optional<bool> backward = this->pending_backward;
  this->reset();
  this->pending_backward = backward;
  this->params = params;
  this->params.nbods = particle_count(params.nbods, params.init_options.method);
  this->error = gpu_memory_problem(memory_limits(this->context), memory_budget_bytes(), this->params.nbods, params.ngrid);
  if (!this->error.empty()) {
    return;
  }
  this->time.setup_time(params.redshift, params.nsteps);
  this->generator.start({this->params.nbods, params.ngrid, params.gmax, static_cast<float>(this->time.get_time_scale()), params.init_options});
}

void WebGPUSimulation::reset() {
  this->generator.cancel();
  this->particles = {};
  this->uploaded = 0;
  this->run.reset();
  this->costs = {};
  this->finished_work = std::make_shared<std::vector<FinishedWork>>();
  this->context.late_error = std::make_shared<std::string>();
  this->pending_backward.reset();
  this->error.clear();
  this->current = {};
}

void WebGPUSimulation::set_backward(bool backward) {
  this->pending_backward = backward;
  this->current.backward = backward;
  this->current.finished = false;
}

void WebGPUSimulation::update(const SimulationControls &controls, WebGPURenderer &renderer) {
  this->current.new_frame = false;
  if (!this->error.empty()) {
    throw std::runtime_error(std::exchange(this->error, {}));
  }
  if (!this->context.late_error->empty()) {
    throw std::runtime_error(std::exchange(*this->context.late_error, {}));
  }
  if (std::optional<ParticleSet> generated = this->generator.take()) {
    this->particles = std::move(*generated);
    this->create_run();
  }
  this->update_costs();
  if (!this->run || *this->submits_in_flight >= MAX_SUBMITS_IN_FLIGHT) {
    return;
  }
  if (!this->particles.positions.empty()) {
    this->upload_particles();
    return;
  }
  this->run_pieces(controls, renderer);
}

void WebGPUSimulation::create_run() {
  const PhysicsParams physics{static_cast<std::uint32_t>(this->params.ngrid), this->params.gmax, static_cast<std::uint32_t>(this->params.nbods)};
  std::unique_ptr<Run> created;
  check_errors(this->context, "Not enough GPU memory for this many particles or this grid size.", [&] {
    created = std::make_unique<Run>(this->context, physics);
  });
  this->run = std::move(created);
}

void WebGPUSimulation::upload_particles() {
  const std::size_t count = std::min(UPLOAD_PARTICLES, this->particles.positions.size() - this->uploaded);
  this->run->physics.upload_range(this->uploaded, std::span(this->particles.positions).subspan(this->uploaded, count),
                                  std::span(this->particles.velocities).subspan(this->uploaded, count));
  this->uploaded += count;
  if (this->uploaded == this->particles.positions.size()) {
    this->particles = {};
    this->run->physics.prepare_force(static_cast<float>(this->time.get_time_scale()));
    this->run->next_piece = this->run->first_force_piece;
  }
  wgpu::CommandEncoder encoder = this->context.device.CreateCommandEncoder();
  this->submit(encoder);
}

bool WebGPUSimulation::begin_step(const SimulationControls &controls) {
  if (const std::optional<bool> backward = std::exchange(this->pending_backward, std::nullopt)) {
    this->time.set_backward(*backward);
  }
  this->current.finished = !this->time.begin_step(controls.reverse_time);
  if (this->current.finished) {
    return false;
  }
  this->run->physics.prepare_step(compute_step_factors(static_cast<float>(this->time.get_dt()), this->time.get_time_current()));
  this->time.advance();
  this->run->next_piece = 0;
  return true;
}

void WebGPUSimulation::run_pieces(const SimulationControls &controls, WebGPURenderer &renderer) {
  const double budget = this->frame_budget();
  double used = 0.0;
  bool recorded = false;
  bool step_started = false;
  wgpu::CommandEncoder encoder;
  while (true) {
    if (this->run->next_piece == this->run->pieces.size()) {
      if (step_started || !controls.running) {
        break;
      }
      this->submit(encoder);
      if (!this->begin_step(controls)) {
        break;
      }
      step_started = true;
    }

    const Piece &piece = this->run->pieces[this->run->next_piece];
    const bool writes_frame = piece.kind == PieceKind::WriteFrame;
    if (writes_frame && this->current.new_frame) {
      break;
    }
    double cost = this->costs[piece.cost].value_or(budget);
    if (writes_frame && !this->context.draw_cost.view_changed) {
      cost += this->context.draw_cost.image_ms;
    }
    if (recorded && used + cost > budget) {
      break;
    }
    if (!encoder) {
      encoder = this->context.device.CreateCommandEncoder();
      this->timer.begin();
    }
    this->record(encoder, piece);
    ++this->run->next_piece;
    used += cost;
    recorded = true;
    if (writes_frame) {
      this->show_frame(renderer);
    }
  }
  this->submit(encoder);
}

void WebGPUSimulation::record(const wgpu::CommandEncoder &encoder, const Piece &piece) {
  if (piece.kind == PieceKind::CountDensity) {
    this->run->output.clear(encoder);
  } else if (piece.kind == PieceKind::Physics && piece.physics.stage == StepStage::Deposit && piece.physics.index == 0) {
    this->run->physics.clear_mass(encoder);
  }

  if (!this->context.has_timestamps) {
    this->recorded_costs.push_back(piece.cost);
  }
  const std::optional<wgpu::PassTimestampWrites> times = this->timer.time_pass(piece.cost);
  wgpu::ComputePassDescriptor descriptor{};
  descriptor.timestampWrites = times ? &*times : nullptr;
  const wgpu::ComputePassEncoder pass = encoder.BeginComputePass(&descriptor);
  switch (piece.kind) {
  case PieceKind::Physics:
    this->run->physics.record_piece(pass, piece.physics);
    break;
  case PieceKind::CountDensity:
    this->run->output.count_density(pass);
    break;
  case PieceKind::WriteFrame:
    this->run->output.write_frame(pass);
    break;
  }
  pass.End();
}

void WebGPUSimulation::submit(wgpu::CommandEncoder &encoder) {
  if (!encoder) {
    return;
  }
  this->timer.resolve(encoder);
  const wgpu::CommandBuffer commands = encoder.Finish();
  encoder = nullptr;
  this->context.queue.Submit(1, &commands);
  ++*this->submits_in_flight;
  this->context.queue.OnSubmittedWorkDone(
      WORK_DONE_MODE,
      [in_flight = this->submits_in_flight, clock = this->context.work_clock, finished = this->finished_work,
       costs = std::exchange(this->recorded_costs, {}), submitted = WorkClock::now()](wgpu::QueueWorkDoneStatus, wgpu::StringView) {
        --*in_flight;
        const double milliseconds = clock->finish(submitted);
        if (!costs.empty()) {
          finished->push_back({costs, milliseconds});
        }
      });
}

void WebGPUSimulation::show_frame(WebGPURenderer &renderer) {
  if (this->current.initialized) {
    renderer.particles_changed();
  } else {
    renderer.attach({this->run->output.particle_buffer(), this->run->output.limits_buffer(),
                     static_cast<std::uint32_t>(this->params.nbods), this->params.gmax});
    this->current.initialized = true;
  }
  this->current.new_frame = true;
  this->current.redshift = this->time.get_redshift_current();
  this->current.backward = this->pending_backward.value_or(this->time.running_backward());
  this->current.at_start = this->time.at_start();
  this->current.at_end = this->time.at_end();
}

void WebGPUSimulation::update_costs() {
  for (const std::vector<PassTime> &frame : this->timer.collect()) {
    for (const PassTime &pass : frame) {
      this->update_cost(pass.tag, pass.milliseconds());
    }
  }
  for (const FinishedWork &work : std::exchange(*this->finished_work, {})) {
    double expected = 0.0;
    for (const std::uint32_t index : work.costs) {
      expected += this->costs[index].value_or(work.milliseconds);
    }
    const double scale = expected > 0.0 ? work.milliseconds / expected : 1.0;
    for (const std::uint32_t index : work.costs) {
      this->update_cost(index, this->costs[index].value_or(work.milliseconds) * scale);
    }
  }
}

void WebGPUSimulation::update_cost(std::uint32_t index, double milliseconds) {
  std::optional<double> &cost = this->costs[index];
  const double previous = cost.value_or(milliseconds);
  cost = previous + COST_SMOOTHING * (milliseconds - previous);
}

double WebGPUSimulation::frame_budget() const {
  const DrawCost &draw = this->context.draw_cost;
  const double drawing = draw.other_ms + (draw.view_changed ? draw.image_ms : 0.0);
  return std::max(this->context.refresh_ms - FRAME_MARGIN_MS - drawing, drawing);
}
