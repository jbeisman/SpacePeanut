#include "particle_generator.hh"
#include "fftw3f_util.hh"
#include "particle_mesh_system.hh"

#include <chrono>
#include <exception>
#include <mutex>
#include <new>
#include <stdexcept>
#include <utility>

namespace {
constexpr std::chrono::milliseconds CANCEL_POLL_INTERVAL{10};
}

ParticleGenerator::~ParticleGenerator() {
  this->cancel();
  this->join_cancelled(true);
}

void ParticleGenerator::start(const ParticleRequest &request) {
  this->cancel();
  this->current = std::make_unique<Job>();
  this->current->thread = std::thread([job = this->current.get(), request] {
    try {
      std::unique_lock lock(fft_util::planner_mutex(), std::defer_lock);
      while (!job->cancelled && !lock.try_lock_for(CANCEL_POLL_INTERVAL)) {
      }
      if (!job->cancelled) {
        fft_util::init_threads();
        generate_particles(job->particles.positions, job->particles.velocities, request.count, request.ngrid,
                           request.grid_length, request.time_scale, request.options, job->cancelled);
      }
    } catch (const std::bad_alloc &) {
      job->error = "Not enough memory to create this many particles.";
    } catch (const std::exception &e) {
      job->error = e.what();
    }
    if (job->cancelled || !job->error.empty()) {
      job->particles = {};
    }
    job->done = true;
  });
}

void ParticleGenerator::cancel() {
  if (this->current) {
    this->current->cancelled = true;
    this->cancelled.push_back(std::move(this->current));
  }
  this->join_cancelled(false);
}

std::optional<ParticleSet> ParticleGenerator::take() {
  this->join_cancelled(false);
  if (!this->current || !this->current->done) {
    return std::nullopt;
  }
  const std::unique_ptr<Job> job = std::move(this->current);
  job->thread.join();
  if (!job->error.empty()) {
    throw std::runtime_error(job->error);
  }
  return std::move(job->particles);
}

void ParticleGenerator::join_cancelled(bool wait) {
  std::erase_if(this->cancelled, [wait](const std::unique_ptr<Job> &job) {
    if (!wait && !job->done) {
      return false;
    }
    job->thread.join();
    return true;
  });
}
