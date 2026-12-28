#include "acceleration.hh"
#include "fftw3f_util.hh"
#include "parallel_utils.hh"
#include "particle_mesh_system.hh"
#include "periodic_boundary.hh"
#include "space_time.hh"
#include "webgpu_physics.hh"
#include "webgpu_test_util.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>

namespace {
constexpr float GRID_LENGTH = 36.0f;
constexpr double REDSHIFT = 50.0;
constexpr int TIMESTEPS = 260;
constexpr int LATE_STEP = 200;
constexpr int FULL_RUN_TIMESTEPS = 1000;
constexpr int COMPARED_STEPS = 40;
constexpr int TIMING_RUNS = 11;
constexpr double MOTION_TOLERANCE = 1e-4;
constexpr double RETURN_TOLERANCE = 2e-4;
constexpr double MASS_UNIT = 65536.0;

using Vectors = std::vector<std::array<float, 3>>;

struct Options {
  std::vector<int> grids;
  int particles{4096000};
  std::uint32_t workgroup{64};
  bool full_run{false};
  bool timing{false};
};

struct CPURun {
  ParticleMeshSystem system;
  SpaceTime time;
};

bool report(const char *name, const Difference &difference, double tolerance) {
  const bool passed = difference.rms <= tolerance;
  std::printf("  %-28s rms %.1e  max %.1e  %s\n", name, difference.rms, difference.max, passed ? "ok" : "FAILED");
  return passed;
}

bool report(const char *name, bool passed) {
  std::printf("  %-28s %s\n", name, passed ? "exact" : "FAILED");
  return passed;
}

double rms(const Vectors &values) {
  double sum = 0.0;
  for (const auto &value : values) {
    for (const float component : value) {
      sum += static_cast<double>(component) * component;
    }
  }
  return std::sqrt(sum / (3.0 * static_cast<double>(values.size())));
}

Difference compare_vectors(const Vectors &actual, const Vectors &expected, double scale) {
  return compare(actual.size() * 3, [&](std::size_t i) { return actual[i / 3][i % 3]; },
                 [&](std::size_t i) { return expected[i / 3][i % 3]; }, scale);
}

Difference compare_positions(const Vectors &actual, const Vectors &expected, double scale) {
  return compare(actual.size() * 3, [&](std::size_t i) {
    const double difference = static_cast<double>(actual[i / 3][i % 3]) - expected[i / 3][i % 3];
    return std::remainder(difference, static_cast<double>(GRID_LENGTH));
  }, [](std::size_t) { return 0.0; }, scale);
}

Vectors read_vectors(const WebGPUContext &context, const wgpu::Buffer &buffer, std::size_t count) {
  Vectors result(count);
  read_buffer(context, buffer, count * sizeof(result[0]), [&](const void *data) {
    std::memcpy(result.data(), data, count * sizeof(result[0]));
  });
  return result;
}

void run(const WebGPUContext &context, const std::function<void(const wgpu::CommandEncoder &)> &record) {
  const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
  record(encoder);
  submit(context, encoder);
}

void run_pass(const WebGPUContext &context, const std::function<void(const wgpu::ComputePassEncoder &)> &record) {
  run(context, [&](const wgpu::CommandEncoder &encoder) {
    const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    record(pass);
    pass.End();
  });
}

std::vector<std::uint64_t> read_mass(const WebGPUContext &context, const WebGPUPhysics &physics, std::size_t n) {
  std::vector<std::uint64_t> result(n * n * n);
  const std::uint64_t size = physics.grid_buffer().GetSize();
  const auto collect = [&](const wgpu::Buffer &buffer, int shift) {
    read_buffer(context, buffer, size, [&](const void *data) {
      const auto *words = static_cast<const std::uint32_t *>(data);
      for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] += std::uint64_t{words[i / n * (n + 2) + i % n]} << shift;
      }
    });
  };
  collect(physics.grid_buffer(), 0);
  collect(physics.force_buffer(), 32);
  return result;
}

std::vector<double> reference_mass(const Vectors &positions, int ngrid) {
  const std::size_t n = ngrid;
  const double cells_per_length = ngrid / static_cast<double>(GRID_LENGTH);
  std::vector<double> mass(n * n * n);
  for (const auto &position : positions) {
    std::array<std::array<double, 2>, 3> weights;
    std::array<std::array<std::size_t, 2>, 3> cells;
    for (int axis = 0; axis < 3; ++axis) {
      const double scaled = position[axis] * cells_per_length - 0.5;
      const double low = std::floor(scaled);
      weights[axis] = {1.0 - (scaled - low), scaled - low};
      cells[axis] = {static_cast<std::size_t>(static_cast<int>(low) + ngrid) % n, static_cast<std::size_t>(static_cast<int>(low) + 1 + ngrid) % n};
    }
    for (int corner = 0; corner < 8; ++corner) {
      const int x = corner >> 2;
      const int y = corner >> 1 & 1;
      const int z = corner & 1;
      mass[(cells[0][x] * n + cells[1][y]) * n + cells[2][z]] += weights[0][x] * weights[1][y] * weights[2][z];
    }
  }
  return mass;
}

bool test_deposit(const WebGPUContext &context, WebGPUPhysics &physics, const Vectors &positions, int ngrid) {
  physics.prepare_force(1.0f);
  run(context, [&](const wgpu::CommandEncoder &encoder) {
    physics.clear_mass(encoder);
    const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    physics.deposit(pass);
    pass.End();
  });
  const std::vector<std::uint64_t> mass = read_mass(context, physics, ngrid);
  std::uint64_t total = 0;
  for (const std::uint64_t cell : mass) {
    total += cell;
  }
  bool passed = report("total mass", total == static_cast<std::uint64_t>(MASS_UNIT) * positions.size());
  const std::vector<double> expected = reference_mass(positions, ngrid);
  const double mean = static_cast<double>(positions.size()) / static_cast<double>(mass.size());
  passed &= report("deposit / mean density", compare(mass.size(), [&](std::size_t i) { return static_cast<double>(mass[i]) / MASS_UNIT; },
                                                     [&](std::size_t i) { return expected[i]; }, std::max(mean, 1.0)), 1e-4);
  return passed;
}

bool test_overflow(const WebGPUContext &context, std::uint32_t workgroup) {
  constexpr int NGRID = 32;
  constexpr int COUNT = 1000003;
  WebGPUPhysics physics(context, {NGRID, static_cast<float>(NGRID), COUNT, workgroup});
  const Vectors velocities(COUNT);
  bool passed = true;
  std::printf("Deposit overflow\n");
  for (const bool shared : {false, true}) {
    const float offset = shared ? 0.0f : 0.5f;
    physics.upload(Vectors(COUNT, {offset, 5.5f, 31.5f}), velocities);
    run(context, [&](const wgpu::CommandEncoder &encoder) {
      physics.clear_mass(encoder);
      const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
      physics.deposit(pass);
      pass.End();
    });
    const std::vector<std::uint64_t> mass = read_mass(context, physics, NGRID);
    std::vector<std::uint64_t> expected(mass.size());
    const std::uint64_t total = std::uint64_t{COUNT} << 16;
    const std::size_t row = 5 * NGRID + 31;
    expected[row] = shared ? total / 2 : total;
    if (shared) {
      expected[std::size_t{31} * NGRID * NGRID + row] = total / 2;
    }
    passed &= report(shared ? "two wrapped cells" : "one cell", mass == expected);
  }
  return passed;
}

bool test_stages(const WebGPUContext &context, WebGPUPhysics &physics, const CPURun &cpu, int ngrid) {
  const std::size_t n = ngrid;
  const ParticleMeshSystem &system = cpu.system;
  const float time_scale = static_cast<float>(cpu.time.get_time_scale());
  const Vectors still(system.pPos.size());
  physics.upload(system.pPos, still);
  bool passed = test_deposit(context, physics, system.pPos, ngrid);

  {
    std::vector<float> padded(n * n * (n + 2));
    for (std::size_t i = 0; i < system.gMass.size(); ++i) {
      padded[i / n * (n + 2) + i % n] = system.gMass[i];
    }
    context.queue.WriteBuffer(physics.grid_buffer(), 0, padded.data(), padded.size() * sizeof(float));
    physics.prepare_force(time_scale);
    run_pass(context, [&](const wgpu::ComputePassEncoder &pass) {
      physics.solve_potential(pass);
      physics.compute_force(pass);
    });
    passed &= report("grid force", compare_vectors(read_vectors(context, physics.force_buffer(), system.gAcc.size()), system.gAcc, rms(system.gAcc)), 2e-5);
  }

  const double force_scale = rms(system.pAcc);
  const auto check_force = [&](const char *name) {
    physics.prepare_step({0.0f, 0.0f, 1.0f, time_scale});
    physics.prepare_velocity_sync();
    run_pass(context, [&](const wgpu::ComputePassEncoder &pass) { physics.kick_drift(pass); });
    return report(name, compare_vectors(read_vectors(context, physics.velocity_buffer(), system.pAcc.size()), system.pAcc, force_scale), 2e-5);
  };
  context.queue.WriteBuffer(physics.force_buffer(), 0, system.gAcc.data(), system.gAcc.size() * sizeof(system.gAcc[0]));
  passed &= check_force("interpolation");

  physics.upload(system.pPos, still);
  physics.prepare_force(time_scale);
  run(context, [&](const wgpu::CommandEncoder &encoder) { physics.record_force(encoder); });
  passed &= check_force("particle force");

  std::mt19937 generator(ngrid);
  std::uniform_real_distribution<float> distribution(-3.0f * GRID_LENGTH, 3.0f * GRID_LENGTH);
  Vectors displacement(system.pPos.size());
  for (auto &value : displacement) {
    value = {distribution(generator), distribution(generator), distribution(generator)};
  }
  Vectors expected = system.pPos;
  update_particle(1.0f, displacement, expected);
  enforce_periodic_boundary_conditions(GRID_LENGTH, expected);
  physics.upload(system.pPos, displacement);
  physics.prepare_step({0.0f, 1.0f, 0.0f, time_scale});
  run_pass(context, [&](const wgpu::ComputePassEncoder &pass) { physics.kick_drift(pass); });
  const Vectors moved = read_vectors(context, physics.position_buffer(), expected.size());
  passed &= report("drift and wrap / cell", compare_positions(moved, expected, GRID_LENGTH / ngrid), 1e-4);
  const bool inside = std::all_of(moved.begin(), moved.end(), [](const auto &position) {
    return std::all_of(position.begin(), position.end(), [](float x) { return x >= 0.0f && x <= GRID_LENGTH; });
  });
  if (!inside) {
    std::printf("  FAILED: a particle left the box\n");
  }
  return passed && inside;
}

StepFactors next_factors(const SpaceTime &time) {
  return compute_step_factors(static_cast<float>(time.get_dt()), time.get_time_current(), 1.0f);
}

void step(CPURun &cpu) {
  cpu.system.integrate_timestep(static_cast<float>(cpu.time.get_dt()), cpu.time.get_time_current());
  cpu.time.advance();
}

void step(const WebGPUContext &context, WebGPUPhysics &physics, SpaceTime &time) {
  physics.prepare_step(next_factors(time));
  run(context, [&](const wgpu::CommandEncoder &encoder) { physics.record_step(encoder); });
  time.advance();
}

void start(const WebGPUContext &context, WebGPUPhysics &physics, const CPURun &cpu) {
  physics.upload(cpu.system.pPos, cpu.system.pVel);
  physics.prepare_force(static_cast<float>(cpu.time.get_time_scale()));
  run(context, [&](const wgpu::CommandEncoder &encoder) { physics.record_force(encoder); });
}

Vectors synced_velocities(const WebGPUContext &context, WebGPUPhysics &physics, std::size_t count) {
  physics.prepare_velocity_sync();
  run_pass(context, [&](const wgpu::ComputePassEncoder &pass) { physics.kick_drift(pass); });
  return read_vectors(context, physics.velocity_buffer(), count);
}

bool test_motion(const WebGPUContext &context, WebGPUPhysics &physics, CPURun &cpu, int ngrid) {
  const std::size_t count = cpu.system.pPos.size();
  const double cell = GRID_LENGTH / static_cast<double>(ngrid);
  const Vectors first_positions = cpu.system.pPos;
  const Vectors first_velocities = cpu.system.pVel;
  SpaceTime time = cpu.time;
  start(context, physics, cpu);
  cpu.system.keep_particle_order = true;
  for (int i = 0; i < COMPARED_STEPS; ++i) {
    step(cpu);
    step(context, physics, time);
  }
  cpu.system.keep_particle_order = false;
  bool passed = report("positions / cell", compare_positions(read_vectors(context, physics.position_buffer(), count), cpu.system.pPos, cell), MOTION_TOLERANCE);
  const Vectors velocities = synced_velocities(context, physics, count);
  passed &= report("velocities", compare_vectors(velocities, cpu.system.pVel, rms(cpu.system.pVel)), MOTION_TOLERANCE);

  time.reverse();
  for (int i = 0; i < COMPARED_STEPS; ++i) {
    step(context, physics, time);
  }
  passed &= report("returned positions / cell", compare_positions(read_vectors(context, physics.position_buffer(), count), first_positions, cell), RETURN_TOLERANCE);
  passed &= report("returned velocities", compare_vectors(synced_velocities(context, physics, count), first_velocities, rms(first_velocities)), RETURN_TOLERANCE);
  return passed;
}

void time_stages(const TestDevice &test, WebGPUPhysics &physics, const char *label) {
  if (!test.has_timestamps) {
    std::printf("  GPU timings need timestamp queries, which this device does not support\n");
    return;
  }
  const WebGPUContext &context = test.context;
  using Record = std::function<void(const wgpu::ComputePassEncoder &)>;
  const std::vector<Record> stages = {
      [&](const auto &pass) { physics.kick_drift(pass); },
      [&](const auto &pass) { physics.deposit(pass); },
      [&](const auto &pass) { physics.convert_mass(pass); },
      [&](const auto &pass) { physics.solve_potential(pass); },
      [&](const auto &pass) { physics.compute_force(pass); },
  };
  wgpu::QuerySetDescriptor query_descriptor{};
  query_descriptor.type = wgpu::QueryType::Timestamp;
  query_descriptor.count = static_cast<std::uint32_t>(2 * stages.size());
  const wgpu::QuerySet queries = context.device.CreateQuerySet(&query_descriptor);
  const std::uint64_t size = query_descriptor.count * sizeof(std::uint64_t);
  const wgpu::Buffer results = create_buffer(context, nullptr, size, wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc);

  std::vector<std::vector<double>> times(stages.size() + 1);
  physics.prepare_step({0.0f, 0.0f, 0.0f, 1.0f});
  for (int i = 0; i < TIMING_RUNS; ++i) {
    run(context, [&](const wgpu::CommandEncoder &encoder) {
      for (std::uint32_t stage = 0; stage < stages.size(); ++stage) {
        if (stage == 1) {
          physics.clear_mass(encoder);
        }
        wgpu::PassTimestampWrites writes{};
        writes.querySet = queries;
        writes.beginningOfPassWriteIndex = 2 * stage;
        writes.endOfPassWriteIndex = 2 * stage + 1;
        wgpu::ComputePassDescriptor descriptor{};
        descriptor.timestampWrites = &writes;
        const wgpu::ComputePassEncoder pass = encoder.BeginComputePass(&descriptor);
        stages[stage](pass);
        pass.End();
      }
      encoder.ResolveQuerySet(queries, 0, query_descriptor.count, results, 0);
    });
    read_buffer(context, results, size, [&](const void *data) {
      const auto *ticks = static_cast<const std::uint64_t *>(data);
      for (std::size_t stage = 0; stage < stages.size(); ++stage) {
        times[stage].push_back(static_cast<double>(ticks[2 * stage + 1] - ticks[2 * stage]) * 1e-6);
      }
      times.back().push_back(static_cast<double>(ticks[2 * stages.size() - 1] - ticks[0]) * 1e-6);
    });
  }
  std::printf("  GPU %-9s step %8.2f ms: move %.2f, deposit %.2f, convert %.2f, potential %.2f, force %.2f\n", label,
              median(times[5]), median(times[0]), median(times[1]), median(times[2]), median(times[3]), median(times[4]));
}

void time_steps(const TestDevice &test, WebGPUPhysics &physics, CPURun &cpu) {
  const WebGPUContext &context = test.context;
  const std::size_t count = cpu.system.pPos.size();
  SpaceTime time = cpu.time;
  start(context, physics, cpu);
  time_stages(test, physics, "start");
  for (int i = 0; i < LATE_STEP; ++i) {
    step(context, physics, time);
  }
  time_stages(test, physics, "clustered");
  Vectors shuffled = read_vectors(context, physics.position_buffer(), count);
  std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(1));
  physics.upload(shuffled, cpu.system.pVel);
  time_stages(test, physics, "shuffled");
  std::vector<double> times;
  for (int i = 0; i < TIMING_RUNS; ++i) {
    times.push_back(milliseconds([&] { step(cpu); }));
  }
  std::printf("  CPU start     step %8.2f ms\n", median(times));
}

struct DensityStats {
  double contrast{0.0};
  double peak{0.0};
};

DensityStats density_stats(const std::vector<float> &density) {
  DensityStats stats;
  for (const float value : density) {
    stats.contrast += (value - 1.0) * (value - 1.0);
    stats.peak = std::max<double>(stats.peak, value);
  }
  stats.contrast = std::sqrt(stats.contrast / static_cast<double>(density.size()));
  return stats;
}

double correlation(const std::vector<float> &a, const std::vector<float> &b) {
  double product = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    product += (a[i] - 1.0) * (b[i] - 1.0);
  }
  return product / static_cast<double>(a.size()) / (density_stats(a).contrast * density_stats(b).contrast);
}

std::vector<float> density(const Vectors &positions, int ngrid) {
  const std::vector<double> mass = reference_mass(positions, ngrid);
  std::vector<float> result(mass.size());
  std::transform(mass.begin(), mass.end(), result.begin(), [&](double value) {
    return static_cast<float>(value * static_cast<double>(mass.size()) / static_cast<double>(positions.size()));
  });
  return result;
}

bool test_full_run(const WebGPUContext &context, WebGPUPhysics &physics, CPURun &cpu, const std::function<void(CPURun &, int)> &initialize, int ngrid) {
  std::printf("  Full run of %d steps\n", FULL_RUN_TIMESTEPS);
  initialize(cpu, FULL_RUN_TIMESTEPS);
  CPURun nudged;
  initialize(nudged, FULL_RUN_TIMESTEPS);
  for (std::size_t i = 0; i < nudged.system.pPos.size(); ++i) {
    float &x = nudged.system.pPos[i][i % 3];
    x = std::nextafter(x, i % 2 ? 0.0f : GRID_LENGTH);
  }
  SpaceTime time = cpu.time;
  start(context, physics, cpu);
  for (int i = 0; i < FULL_RUN_TIMESTEPS; ++i) {
    step(cpu);
    step(nudged);
    step(context, physics, time);
  }
  const std::vector<float> expected = density(cpu.system.pPos, ngrid);
  const std::vector<float> gpu = density(read_vectors(context, physics.position_buffer(), cpu.system.pPos.size()), ngrid);
  const std::vector<float> noise = density(nudged.system.pPos, ngrid);
  const auto show = [&](const char *name, const std::vector<float> &field) {
    const DensityStats stats = density_stats(field);
    std::printf("  %-28s contrast %.4f  peak %.0f  correlation with CPU %.6f\n", name, stats.contrast, stats.peak, correlation(field, expected));
  };
  show("CPU", expected);
  show("CPU, nudged start", noise);
  show("GPU", gpu);
  const double change = std::abs(density_stats(gpu).contrast / density_stats(expected).contrast - 1.0);
  const bool passed = change <= 0.01 && correlation(gpu, expected) >= 0.99;
  std::printf("  %-28s %s\n", "density statistics", passed ? "ok" : "FAILED");
  return passed;
}

bool test_grid(const TestDevice &test, int ngrid, const Options &options) {
  const WebGPUContext &context = test.context;
  const int count = particle_count(options.particles, InitMethod::Zeldovich);
  const std::uint64_t largest = std::max({WebGPUPhysics::particle_buffer_size(count), WebGPUPhysics::force_buffer_size(ngrid), WebGPUFFT::buffer_size(ngrid)});
  std::printf("%d^3 grid, %d particles\n", ngrid, count);
  if (largest > test.limits.maxBufferSize || largest > test.limits.maxStorageBufferBindingSize) {
    std::printf("  FAILED: this GPU's buffer limit is too small\n");
    return false;
  }
  const auto initialize = [&](CPURun &cpu, int timesteps) {
    cpu.system.setup_system(count, ngrid, GRID_LENGTH);
    cpu.time.setup_time(REDSHIFT, timesteps);
    cpu.system.initialize_system(static_cast<float>(cpu.time.get_time_scale()), {InitMethod::Zeldovich, 1, false});
  };
  CPURun cpu;
  initialize(cpu, TIMESTEPS);
  WebGPUPhysics physics(context, {static_cast<std::uint32_t>(ngrid), GRID_LENGTH, static_cast<std::uint32_t>(count), options.workgroup});
  if (options.timing) {
    time_steps(test, physics, cpu);
    return true;
  }
  bool passed = true;
  int completed = 0;
  for (const int first : {0, LATE_STEP}) {
    for (; completed < first; ++completed) {
      step(cpu);
    }
    std::printf(" From step %d\n", first);
    passed &= test_stages(context, physics, cpu, ngrid);
    passed &= test_motion(context, physics, cpu, ngrid);
    completed += COMPARED_STEPS;
  }
  if (options.full_run) {
    passed &= test_full_run(context, physics, cpu, initialize, ngrid);
  }
  return passed;
}

Options parse_options(int argc, char **argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    const auto value = [&](std::string_view name) { return std::stoi(argument.substr(name.size())); };
    if (argument.starts_with("--particles=")) {
      options.particles = value("--particles=");
    } else if (argument.starts_with("--workgroup=")) {
      options.workgroup = static_cast<std::uint32_t>(value("--workgroup="));
    } else if (argument == "--full-run") {
      options.full_run = true;
    } else if (argument == "--timing") {
      options.timing = true;
    } else {
      options.grids.push_back(std::stoi(argument));
    }
  }
  if (options.grids.empty()) {
    options.grids.assign(fft_util::GRID_SIZES.begin(), fft_util::GRID_SIZES.end());
  }
  if (options.workgroup < 64 || options.workgroup > 256) {
    throw std::invalid_argument("The workgroup size must be between 64 and 256.");
  }
  return options;
}
}

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  try {
    const Options options = parse_options(argc, argv);
    const char *base_path = SDL_GetBasePath();
    fft_util::init_fftw3f({}, std::filesystem::path(base_path ? base_path : "") / fft_util::wisdom_file_name());

    const TestDevice test = create_device();
    bool passed = true;
    check_errors(test.context, "Not enough GPU memory for the overflow test.", [&] { passed &= test_overflow(test.context, options.workgroup); });
    for (const int ngrid : options.grids) {
      check_errors(test.context, "Not enough GPU memory for this grid size.", [&] { passed &= test_grid(test, ngrid, options); });
    }
    std::printf(passed ? "GPU physics matches the CPU.\n" : "GPU physics does not match the CPU.\n");
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return EXIT_FAILURE;
  }
}
