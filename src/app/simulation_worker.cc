#include "simulation_worker.hh"
#include "parallel_utils.hh"
#include "fftw3f_util.hh"

#include <algorithm>
#include <array>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

namespace {
std::filesystem::path user_data_dir() {
  char *pref_path = SDL_GetPrefPath("SpacePeanut", "SpacePeanut");
  if (!pref_path) {
    return {};
  }
  std::filesystem::path dir(pref_path);
  SDL_free(pref_path);
  return dir;
}

std::filesystem::path app_dir() {
  const char *base_path = SDL_GetBasePath();
  return base_path ? std::filesystem::path(base_path) : std::filesystem::path();
}

std::filesystem::path in_dir(const std::filesystem::path &dir,
                             const std::filesystem::path &name) {
  return dir.empty() ? std::filesystem::path() : dir / name;
}

std::string gigabytes(std::size_t bytes) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.1f GB",
                static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  return text;
}

bool file_exists(const std::filesystem::path &path) {
  std::error_code ec;
  return !path.empty() && std::filesystem::exists(path, ec);
}

DensityLimits compute_density_limits(
    const std::vector<float, fftwf_allocator<float>> &density) {
  constexpr std::size_t BIN_COUNT = 4096;
  constexpr int BIN_SHIFT = 19;
  constexpr std::size_t TARGET_SAMPLES = 262144;
  constexpr float DENSITY_FLOOR = 0.0001f;
  constexpr double LOG_LOW_FRACTION = 0.01;
  constexpr double LOG_HIGH_FRACTION = 0.995;
  constexpr double LINEAR_HIGH_FRACTION = 0.95;

  auto [minimum, maximum] = minmax_vec_elems(density);

  std::array<double, BIN_COUNT> histogram{};
  double total = 0.0;
  const std::size_t stride = (density.size() / TARGET_SAMPLES) | 1;
  for (std::size_t i = 0; i < density.size(); i += stride) {
    const float value = std::max(density[i], DENSITY_FLOOR);
    const std::uint32_t bin = std::min<std::uint32_t>(
        std::bit_cast<std::uint32_t>(value) >> BIN_SHIFT, BIN_COUNT - 1);
    histogram[bin] += density[i];
    total += density[i];
  }

  if (total <= 0.0) {
    return {minimum, maximum, minimum, maximum};
  }

  const auto percentile = [&histogram, total, maximum](double fraction) {
    const auto bin_edge = [](std::uint32_t bin) {
      return std::bit_cast<float>(bin << BIN_SHIFT);
    };
    const double target = fraction * total;
    double cumulative = 0.0;
    for (std::uint32_t bin = 0; bin < BIN_COUNT; bin++) {
      if (histogram[bin] > 0.0 && cumulative + histogram[bin] >= target) {
        const float position =
            static_cast<float>((target - cumulative) / histogram[bin]);
        return std::lerp(bin_edge(bin), bin_edge(bin + 1), position);
      }
      cumulative += histogram[bin];
    }
    return maximum;
  };

  return {percentile(LOG_LOW_FRACTION),
          percentile(LOG_HIGH_FRACTION),
          minimum,
          std::min(percentile(LINEAR_HIGH_FRACTION), maximum)};
}

template <typename F>
std::optional<std::string> capture_failure(const char *out_of_memory, F &&fn) {
  try {
    fn();
  } catch (const std::bad_alloc &) {
    return out_of_memory;
  } catch (const std::exception &e) {
    return e.what();
  }
  return std::nullopt;
}

}

std::size_t system_ram_bytes() {
  static const std::size_t bytes = [] {
    const int mb = SDL_GetSystemRAM();
    return mb > 0 ? static_cast<std::size_t>(mb) << 20 : std::size_t{0};
  }();
  return bytes;
}

std::size_t memory_budget_bytes() {
  const std::size_t ram = system_ram_bytes();
  return ram > 0 ? ram / 4 * 3 : std::numeric_limits<std::size_t>::max();
}

SimulationWorker::SimulationWorker()
    : wisdom_file(in_dir(user_data_dir(), fft_util::wisdom_file_name())),
      bundled_wisdom_file(in_dir(app_dir(), fft_util::wisdom_file_name())) {
  this->measuring_fft = !file_exists(this->wisdom_file) &&
                        !file_exists(this->bundled_wisdom_file);
  this->thread = std::thread(&SimulationWorker::run, this);
}

bool SimulationWorker::measuring_fft_plans() const {
  return this->measuring_fft;
}

bool SimulationWorker::finished() const {
  std::lock_guard lock(this->mutex);
  return this->at_boundary;
}

void SimulationWorker::measure_fft_wisdom() {
#if defined(SDL_PLATFORM_WINDOWS)
  const std::filesystem::path tool = in_dir(app_dir(), "fft_wisdom_gen.exe");
#else
  const std::filesystem::path tool = in_dir(app_dir(), "fft_wisdom_gen");
#endif
  if (this->wisdom_file.empty() || !file_exists(tool)) {
    SDL_Log("Cannot measure FFTW plans at startup; they will be measured when first used.");
    return;
  }

  const std::string tool_arg = tool.string();
  const std::string dir_arg = this->wisdom_file.parent_path().string();
  const char *args[] = {tool_arg.c_str(), dir_arg.c_str(), nullptr};
  SDL_Process *process = SDL_CreateProcess(args, false);
  if (!process) {
    SDL_Log("Could not start FFTW plan measurement: %s", SDL_GetError());
    return;
  }

  int exit_code = 0;
  bool stopped = false;
  std::unique_lock lock(this->mutex);
  while (!SDL_WaitProcess(process, false, &exit_code)) {
    if (this->cv.wait_for(lock, std::chrono::milliseconds(100),
                          [this] { return this->stop; })) {
      SDL_KillProcess(process, false);
      SDL_WaitProcess(process, true, &exit_code);
      stopped = true;
      break;
    }
  }
  lock.unlock();
  SDL_DestroyProcess(process);
  if (!stopped && exit_code != 0) {
    SDL_Log("FFTW plan measurement exited with code %d.", exit_code);
  }
}

SimulationWorker::~SimulationWorker() {
  bool busy = false;
  {
    std::lock_guard lock(this->mutex);
    this->stop = true;
    busy = this->initializing;
  }
  this->cv.notify_all();
  if (busy) {
    SDL_Log("Quitting during simulation setup; not waiting for it to finish.");
    std::fflush(nullptr);
    std::_Exit(EXIT_SUCCESS);
  }
  this->thread.join();
}

void SimulationWorker::release_target(std::unique_lock<std::mutex> &lock) {
  this->cv.wait(lock, [this] { return !this->target_in_use; });
  this->target.reset();
}

std::uint64_t SimulationWorker::initialize(const SimulationParams &params) {
  std::unique_lock lock(this->mutex);
  this->release_target(lock);
  this->pending_init = params;
  this->pending_reset = false;
  this->at_boundary = false;
  this->front_fresh = false;
  this->front = {};
  this->stepped = false;
  this->error.reset();
  this->cv.notify_all();
  return ++this->generation;
}

std::uint64_t SimulationWorker::reset() {
  std::unique_lock lock(this->mutex);
  this->release_target(lock);
  this->pending_init.reset();
  this->pending_reset = true;
  this->pending_backward.reset();
  this->running = false;
  this->front_fresh = false;
  this->front = {};
  this->stepped = false;
  this->error.reset();
  this->cv.notify_all();
  return ++this->generation;
}

void SimulationWorker::set_controls(bool running, float evolution_speed,
                                    bool reverse_time) {
  std::lock_guard lock(this->mutex);
  if (this->running == running && this->evolution_speed == evolution_speed &&
      this->reverse_time == reverse_time) {
    return;
  }
  this->running = running;
  this->evolution_speed = evolution_speed;
  this->reverse_time = reverse_time;
  this->at_boundary = false;
  this->cv.notify_all();
}

void SimulationWorker::set_backward(bool backward) {
  std::lock_guard lock(this->mutex);
  this->pending_backward = backward;
  this->at_boundary = false;
  this->cv.notify_all();
}

void SimulationWorker::provide_frame_target(std::uint64_t generation,
                                            const FrameTarget &buffers) {
  std::lock_guard lock(this->mutex);
  if (generation != this->generation || this->target_in_use) {
    return;
  }
  this->target = PendingTarget{generation, buffers};
  this->cv.notify_all();
}

std::optional<SimulationError> SimulationWorker::take_error() {
  std::lock_guard lock(this->mutex);
  return std::exchange(this->error, std::nullopt);
}

std::optional<SimulationSnapshot> SimulationWorker::take_snapshot(
    std::uint64_t generation) {
  std::lock_guard lock(this->mutex);
  if (!this->front_fresh || this->front.generation != generation) {
    return std::nullopt;
  }
  std::optional<SimulationSnapshot> snapshot =
      std::exchange(this->front, SimulationSnapshot{});
  snapshot->backward = this->pending_backward.value_or(snapshot->backward);
  this->front_fresh = false;
  this->cv.notify_all();
  return snapshot;
}

void SimulationWorker::publish_error(std::uint64_t generation,
                                     std::string message) {
  this->sim_ready = false;
  this->stepped = false;
  if (generation == this->generation) {
    this->error = SimulationError{generation, std::move(message)};
  }
}

bool SimulationWorker::target_available() const {
  return this->target && !this->front_fresh && this->sim_ready &&
         this->target->generation == this->sim_generation;
}

void SimulationWorker::pack_positions(PackedPosition *out) {
  const std::array<float, 3> *in = this->simulator->get_positions();
  const std::size_t count =
      static_cast<std::size_t>(this->simulator->get_num_particles());
  const float scale = 65535.0f / this->sim_gridlen;
  const auto pack = [in, out, scale](std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end; ++i) {
      PackedPosition packed{};
      for (std::size_t k = 0; k < 3; ++k) {
        const float v = in[i][k] * scale + 0.5f;
        packed[k] = static_cast<std::uint16_t>(
            v >= 0.0f ? (v < 65535.0f ? v : 65535.0f) : 0.0f);
      }
      out[i] = packed;
    }
  };
  parallel_for_chunks(count, pack);
}

void SimulationWorker::copy_density(float *out) {
  const float *in = this->simulator->get_mass_density();
  const std::size_t count = this->simulator->get_mass_density_ref().size();
  parallel_for_chunks(count, [in, out](std::size_t begin, std::size_t end) {
    std::copy(in + begin, in + end, out + begin);
  });
}

void SimulationWorker::fill_metadata(SimulationSnapshot &snapshot,
                                     std::uint64_t generation) {
  snapshot.generation = generation;
  snapshot.positions = {};
  snapshot.density = {};
  snapshot.limits = compute_density_limits(this->simulator->get_mass_density_ref());
  snapshot.redshift = this->simulator->get_redshift();
  snapshot.backward = this->simulator->running_backward();
  snapshot.at_start = this->simulator->at_start();
  snapshot.at_end = this->simulator->at_end();
  snapshot.ngrid = this->sim_ngrid;
  snapshot.gridlen = this->sim_gridlen;
}

void SimulationWorker::run() {
  if (this->measuring_fft) {
    this->measure_fft_wisdom();
    this->measuring_fft = false;
  }

  std::unique_lock lock(this->mutex);
  while (true) {
    this->cv.wait(lock, [this] {
      return this->stop || this->pending_reset || this->pending_init ||
             (this->stepped && this->target_available()) ||
             (this->sim_ready && this->running && !this->stepped && !this->at_boundary);
    });

    if (this->stop) {
      break;
    }

    if (this->pending_reset) {
      this->pending_reset = false;
      this->sim_ready = false;
      this->stepped = false;
      lock.unlock();
      this->simulator.reset();
      this->back = {};
      lock.lock();
      continue;
    }

    if (this->pending_init) {
      const SimulationParams params = *this->pending_init;
      const std::uint64_t gen = this->generation;
      this->pending_init.reset();
      this->sim_ready = false;
      this->stepped = false;
      this->initializing = true;
      lock.unlock();

      std::optional<std::string> failure;
      const std::size_t needed = estimate_init_bytes(
          particle_count(params.nbods, params.init_options.method), params.ngrid);
      const std::size_t budget = memory_budget_bytes();
      if (needed > budget) {
        failure = "This needs about " + gigabytes(needed) +
                  " of memory, but the limit on this machine is " +
                  gigabytes(budget) +
                  " (75% of RAM). Use fewer particles or a smaller grid.";
      } else {
        failure = capture_failure(
            "Not enough memory for this many particles or this grid size.",
            [&] {
              this->simulator.reset();
              this->simulator = std::make_unique<ParticleMeshSimulator>(
                  this->wisdom_file, this->bundled_wisdom_file);
              this->sim_ngrid = params.ngrid;
              this->sim_gridlen = params.gmax;
              this->simulator->initialize_simulation(params.redshift, params.nsteps,
                                                     params.nbods, params.ngrid,
                                                     params.gmax, params.init_options);
              this->fill_metadata(this->back, gen);
              this->back.positions.resize(
                  static_cast<std::size_t>(this->simulator->get_num_particles()));
              this->pack_positions(this->back.positions.data());
              const auto &density = this->simulator->get_mass_density_ref();
              this->back.density.assign(density.begin(), density.end());
            });
      }

      lock.lock();
      this->initializing = false;
      if (failure) {
        this->publish_error(gen, std::move(*failure));
      } else if (gen == this->generation) {
        this->sim_ready = true;
        this->sim_generation = gen;
        std::swap(this->front, this->back);
        this->front_fresh = true;
      }
      this->back = {};
      continue;
    }

    if (this->stepped && this->target_available()) {
      const FrameTarget dest = this->target->buffers;
      const std::uint64_t gen = this->sim_generation;
      this->target.reset();
      this->target_in_use = true;
      lock.unlock();

      std::optional<std::string> failure = capture_failure(
          "Ran out of memory while running the simulation.", [&] {
            if (dest.position_count !=
                    static_cast<std::size_t>(this->simulator->get_num_particles()) ||
                dest.density_count != this->simulator->get_mass_density_ref().size()) {
              throw std::runtime_error("Render buffer size does not match the simulation.");
            }
            this->pack_positions(dest.positions);
            this->copy_density(dest.density);
          });

      lock.lock();
      this->target_in_use = false;
      this->stepped = false;
      this->cv.notify_all();
      if (failure) {
        this->publish_error(gen, std::move(*failure));
      } else if (gen == this->generation) {
        std::swap(this->front, this->back);
        this->front_fresh = true;
      }
      continue;
    }

    const std::uint64_t gen = this->sim_generation;
    const float speed = this->evolution_speed;
    const bool reverse = this->reverse_time;
    const std::optional<bool> backward = std::exchange(this->pending_backward, std::nullopt);
    lock.unlock();

    bool advanced = false;
    std::optional<std::string> failure = capture_failure(
        "Ran out of memory while running the simulation.", [&] {
          if (backward) this->simulator->set_backward(*backward);
          advanced = this->simulator->advance_single_timestep(speed, reverse);
          this->fill_metadata(this->back, gen);
        });

    lock.lock();
    if (failure) {
      this->publish_error(gen, std::move(*failure));
    } else if (gen == this->generation) {
      if (advanced) {
        this->stepped = true;
      } else if (this->evolution_speed == speed && this->reverse_time == reverse &&
                 !this->pending_backward) {
        this->at_boundary = true;
      }
    }
  }

  lock.unlock();
  this->simulator.reset();
}
