#include "cpu_simulation.hh"
#include "webgpu_renderer.hh"
#include "webgpu_simulation.hh"
#include "webgpu_test_util.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

namespace {
constexpr int WIDTH = 1280;
constexpr int HEIGHT = 800;
constexpr int STEPS = 60;
constexpr double IMAGE_TOLERANCE = 0.01;
constexpr double LIMITS_TOLERANCE = 0.01;
constexpr int TIMED_FRAMES = 200;
constexpr auto TIMEOUT = std::chrono::seconds(60);
constexpr wgpu::TextureFormat FORMAT = wgpu::TextureFormat::RGBA8Unorm;

using Image = std::vector<std::uint8_t>;

struct Mode {
  const char *name;
  DisplaySettings settings;
};

const std::vector<Mode> MODES = {
    {"points, log", {.glow = false, .soft = false, .log_scale = true}},
    {"points, linear", {.glow = false, .soft = false, .log_scale = false}},
    {"glow, log", {.glow = true, .soft = false, .log_scale = true}},
    {"glow, linear", {.glow = true, .soft = false, .log_scale = false}},
    {"soft glow, log", {.glow = true, .soft = true, .log_scale = true}},
    {"soft glow, linear", {.glow = true, .soft = true, .log_scale = false}},
};

bool report(const char *name, bool passed) {
  std::printf("  %-36s %s\n", name, passed ? "ok" : "FAILED");
  return passed;
}

class Session {
public:
  Session(WebGPUContext &context, bool gpu) : context(context), renderer(context) {
    if (gpu) {
      this->simulation = std::make_unique<WebGPUSimulation>(context);
    } else {
      this->simulation = std::make_unique<CPUSimulation>();
    }
    wgpu::TextureDescriptor descriptor{};
    descriptor.size = {WIDTH, HEIGHT, 1};
    descriptor.format = FORMAT;
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    this->target = context.device.CreateTexture(&descriptor);
  }

  void initialize(const SimulationParams &params) {
    this->controls = {false, 1.0f, false};
    this->simulation->initialize(params);
  }

  void reset() {
    this->simulation->reset();
    this->renderer.clear();
    this->colored = false;
  }

  void frame(const DisplaySettings &settings = {}) {
    this->context.instance.ProcessEvents();
    this->context.encoder = this->context.device.CreateCommandEncoder();
    this->context.frame_view = this->target.CreateView();
    this->context.clear_color = {0.0, 0.0, 0.0, 1.0};
    this->context.frame_cleared = false;
    this->simulation->update(this->controls, this->renderer);
    if (this->status().initialized) {
      if (!this->colored) {
        this->renderer.change_color(Color::ColorType::BlueOrange);
        this->colored = true;
      }
      this->renderer.display(WIDTH, HEIGHT, settings);
    }
    submit(this->context, this->context.encoder);
    this->context.encoder = nullptr;
  }

  bool run_until(const std::function<bool(const SimulationStatus &)> &reached, bool pace = true) {
    const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
    while (std::chrono::steady_clock::now() < deadline) {
      this->frame();
      if (this->status().new_frame) {
        ++this->frames_shown;
      }
      if (reached(this->status())) {
        return true;
      }
      if (pace) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return false;
  }

  Image image(const DisplaySettings &settings) {
    this->frame(settings);
    wgpu::BufferDescriptor descriptor{};
    descriptor.size = WIDTH * HEIGHT * 4;
    descriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
    const wgpu::Buffer buffer = this->context.device.CreateBuffer(&descriptor);
    wgpu::TexelCopyTextureInfo from{};
    from.texture = this->target;
    wgpu::TexelCopyBufferInfo to{};
    to.buffer = buffer;
    to.layout.bytesPerRow = WIDTH * 4;
    to.layout.rowsPerImage = HEIGHT;
    const wgpu::Extent3D extent{WIDTH, HEIGHT, 1};
    const wgpu::CommandEncoder encoder = this->context.device.CreateCommandEncoder();
    encoder.CopyTextureToBuffer(&from, &to, &extent);
    submit(this->context, encoder);
    Image result(descriptor.size);
    read_buffer(this->context, buffer, descriptor.size, [&](const void *data) { std::memcpy(result.data(), data, result.size()); });
    return result;
  }

  DensityLimits limits() {
    DensityLimits result{};
    read_buffer(this->context, this->renderer.limits_buffer(), sizeof(result), [&](const void *data) { std::memcpy(&result, data, sizeof(result)); });
    return result;
  }

  SimulationStatus status() const { return this->simulation->status(); }
  void start_drag() { this->renderer.camera.start_drag({WIDTH / 2.0f, HEIGHT / 2.0f}); }
  void drag(int distance) { this->renderer.camera.update_drag({WIDTH / 2.0f + static_cast<float>(distance % 200), HEIGHT / 2.0f}, {WIDTH, HEIGHT}); }
  void set_backward(bool backward) { this->simulation->set_backward(backward); }

  SimulationControls controls{false, 1.0f, false};
  int frames_shown{0};

private:
  WebGPUContext &context;
  WebGPURenderer renderer;
  std::unique_ptr<Simulation> simulation;
  wgpu::Texture target;
  bool colored{false};
};

double image_difference(const Image &a, const Image &b) {
  double error = 0.0;
  double signal = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (i % 4 == 3) {
      continue;
    }
    error += std::abs(static_cast<double>(a[i]) - b[i]);
    signal += b[i];
  }
  return error / std::max(signal, 1.0);
}

bool compare_sessions(Session &gpu, Session &cpu, const char *label) {
  std::printf(" %s\n", label);
  bool passed = report("redshift", std::abs(gpu.status().redshift - cpu.status().redshift) < 1e-9);
  const DensityLimits a = gpu.limits();
  const DensityLimits b = cpu.limits();
  const auto check_limit = [&](const char *name, float actual, float expected) {
    const bool close = std::abs(actual - expected) <= LIMITS_TOLERANCE * std::abs(expected) + 1e-4;
    std::printf("  %-20s GPU %-11.5g CPU %-11.5g %s\n", name, actual, expected, close ? "ok" : "FAILED");
    passed &= close;
  };
  check_limit("log minimum", a.log_min, b.log_min);
  check_limit("log maximum", a.log_max, b.log_max);
  check_limit("linear minimum", a.linear_min, b.linear_min);
  check_limit("linear maximum", a.linear_max, b.linear_max);
  for (const Mode &mode : MODES) {
    const double difference = image_difference(gpu.image(mode.settings), cpu.image(mode.settings));
    const bool close = difference <= IMAGE_TOLERANCE;
    std::printf("  %-20s image difference %.3f%%  %s\n", mode.name, 100.0 * difference, close ? "ok" : "FAILED");
    passed &= close;
  }
  return passed;
}

bool initialized(const SimulationStatus &status) { return status.initialized; }

bool test_images(WebGPUContext &context, const SimulationParams &params) {
  std::printf("%d^3 grid, %d particles\n", params.ngrid, particle_count(params.nbods, params.init_options.method));
  Session gpu(context, true);
  Session cpu(context, false);
  bool passed = true;
  for (Session *session : {&gpu, &cpu}) {
    session->initialize(params);
    passed &= session->run_until(initialized);
  }
  passed &= compare_sessions(gpu, cpu, "Start");
  for (Session *session : {&gpu, &cpu}) {
    session->frames_shown = 0;
    session->controls.running = true;
    passed &= report("reached the end", session->run_until([](const auto &status) { return status.at_end && status.finished; }));
    passed &= report("showed every step", session->frames_shown == params.nsteps);
  }
  passed &= compare_sessions(gpu, cpu, "End");
  return passed;
}

bool test_controls(WebGPUContext &context, const SimulationParams &params) {
  std::printf("Controls\n");
  Session gpu(context, true);
  gpu.initialize(params);
  const DisplaySettings glow{};
  bool passed = report("initialize", gpu.run_until(initialized));
  const Image start = gpu.image(glow);

  const double start_redshift = gpu.status().redshift;
  gpu.controls.running = true;
  gpu.run_until([&](const auto &status) { return status.redshift < start_redshift / 2.0; });
  gpu.controls.running = false;
  for (int i = 0; i < 60; ++i) {
    gpu.frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  const double paused = gpu.status().redshift;
  for (int i = 0; i < 30; ++i) {
    gpu.frame();
  }
  passed &= report("pause", gpu.status().redshift == paused && paused > 0.0);

  gpu.set_backward(true);
  gpu.controls.running = true;
  passed &= report("reverse to the start", gpu.run_until([](const auto &status) { return status.at_start && status.finished; }));
  const double difference = image_difference(gpu.image(glow), start);
  std::printf("  %-20s image difference %.3f%%  %s\n", "returned start", 100.0 * difference, difference <= IMAGE_TOLERANCE ? "ok" : "FAILED");
  passed &= difference <= IMAGE_TOLERANCE;

  gpu.controls.reverse_time = true;
  bool turned = gpu.run_until([](const auto &status) { return status.at_end; });
  turned &= gpu.run_until([](const auto &status) { return status.at_start && status.backward; });
  turned &= gpu.run_until([](const auto &status) { return !status.at_start && !status.backward; });
  passed &= report("cyclical time", turned);

  gpu.reset();
  passed &= report("reset during a step", !gpu.status().initialized);
  SimulationParams other = params;
  other.ngrid = params.ngrid * 2;
  other.nbods = params.nbods / 2;
  gpu.initialize(other);
  gpu.reset();
  gpu.initialize(params);
  passed &= report("cancel and initialize again", gpu.run_until(initialized));
  passed &= report("same seed, same image", gpu.image(glow) == start);

  gpu.reset();
  gpu.initialize(other);
  passed &= report("change grid and particles", gpu.run_until(initialized));
  gpu.reset();
  SimulationParams random = params;
  random.init_options.method = InitMethod::UniformRandom;
  random.nbods = 1000003;
  gpu.initialize(random);
  passed &= report("uniform random", gpu.run_until(initialized));
  return passed;
}

bool test_memory_limits(WebGPUContext &context) {
  std::printf("Memory limits\n");
  constexpr std::uint64_t GB = std::uint64_t{1} << 30;
  const GPUMemoryLimits small{4 * GB, 2 * GB - 1};
  bool passed = report("64 million on 256^3 fits 4 GB", gpu_memory_problem(small, 64 * GB, 64000000, 256).empty());
  passed &= report("200 million is refused", !gpu_memory_problem(small, 64 * GB, 200000000, 256).empty());
  passed &= report("small buffer limit is refused", !gpu_memory_problem({4 * GB, GB / 8}, 64 * GB, 4096000, 256).empty());
  const int most = max_gpu_particle_count(small, 64 * GB, 256);
  passed &= report("largest count fits", most > 0 && gpu_memory_problem(small, 64 * GB, most, 256).empty());

  Session gpu(context, true);
  gpu.initialize({50.0, STEPS, 2000000000, 512, 36.0f, {}});
  std::string message;
  try {
    gpu.frame();
  } catch (const std::exception &e) {
    message = e.what();
    context.encoder = nullptr;
  }
  std::printf("  %s\n", message.c_str());
  return passed & report("oversized run is explained", !message.empty());
}

void time_frames(WebGPUContext &context, int particles, int ngrid) {
  Session gpu(context, true);
  gpu.initialize({50.0, 1000, particles, ngrid, 36.0f, {InitMethod::Zeldovich, 1, false}});
  double longest_setup = 0.0;
  const double setup = milliseconds([&] {
    while (!gpu.status().initialized) {
      longest_setup = std::max(longest_setup, milliseconds([&] { gpu.frame(); }));
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
  });
  gpu.controls.running = true;
  const auto wait = [&] {
    context.instance.WaitAny(context.queue.OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly, [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {}), UINT64_MAX);
  };
  for (int i = 0; i < 100; ++i) {
    gpu.frame();
    wait();
  }
  std::printf("%d^3 grid, %d particles: ready in %.0f ms, longest setup frame %.1f ms\n", ngrid, particle_count(particles, InitMethod::Zeldovich), setup, longest_setup);
  for (const bool moving : {false, true}) {
    std::vector<double> times;
    int steps = 0;
    gpu.start_drag();
    const double total = milliseconds([&] {
      for (int i = 0; i < TIMED_FRAMES; ++i) {
        if (moving) {
          gpu.drag(i);
        }
        times.push_back(milliseconds([&] {
          gpu.frame();
          wait();
        }));
        steps += gpu.status().new_frame;
      }
    });
    std::sort(times.begin(), times.end());
    std::printf("  %s camera: frame median %.1f ms, 95%% %.1f ms, longest %.1f ms, %.2f steps per frame, %.1f ms per step\n",
                moving ? "moving" : "still ", times[TIMED_FRAMES / 2], times[TIMED_FRAMES * 95 / 100], times.back(),
                static_cast<double>(steps) / TIMED_FRAMES, total / std::max(steps, 1));
  }
}
}

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  try {
    TestDevice test = create_device();
    WebGPUContext &context = test.context;
    context.surface_format = FORMAT;
    if (argc == 4 && std::string(argv[1]) == "--timing") {
      time_frames(context, std::stoi(argv[2]), std::stoi(argv[3]));
      return EXIT_SUCCESS;
    }
    const SimulationParams small{50.0, STEPS, 1000000, 64, 36.0f, {InitMethod::Zeldovich, 1, false}};
    const SimulationParams large{50.0, STEPS, 4096000, 128, 36.0f, {InitMethod::Zeldovich, 7, true}};
    bool passed = test_images(context, small);
    passed &= test_images(context, large);
    passed &= test_controls(context, small);
    passed &= test_memory_limits(context);
    std::printf(passed ? "GPU simulation matches the CPU.\n" : "GPU simulation does not match the CPU.\n");
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return EXIT_FAILURE;
  }
}
