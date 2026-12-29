#include "webgpu_backend.hh"
#include "webgpu_renderer.hh"
#include "webgpu_simulation.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_wgpu.h"

namespace {
constexpr Uint32 SKIPPED_FRAME_DELAY_MS = 5;
constexpr Uint32 DEVICE_POLL_DELAY_MS = 1;
constexpr int REFRESH_SAMPLE_FRAMES = 16;
constexpr double MIN_REFRESH_MS = 1000.0 / 240.0;
constexpr double DRAW_COST_SMOOTHING = 0.2;

void log_message(const char *kind, wgpu::StringView message) {
  static std::mutex mutex;
  static std::string previous;
  std::string text = std::string(kind) + ": " + std::string(std::string_view(message));
  std::lock_guard lock(mutex);
  if (text == previous) {
    return;
  }
  SDL_Log("%s", text.c_str());
  previous = std::move(text);
}

const char *error_name(wgpu::ErrorType type) {
  switch (type) {
  case wgpu::ErrorType::Validation:
    return "WebGPU validation error";
  case wgpu::ErrorType::OutOfMemory:
    return "WebGPU out of memory";
  case wgpu::ErrorType::Internal:
    return "WebGPU internal error";
  default:
    return "WebGPU error";
  }
}

template <typename T>
bool contains(std::span<const T> values, T value) {
  return std::find(values.begin(), values.end(), value) != values.end();
}
}

WebGPUBackend::~WebGPUBackend() {
  this->context.encoder = nullptr;
  this->context.frame_view = nullptr;
  if (this->surface && this->surface_width > 0) {
    this->surface.Unconfigure();
  }
  this->surface = nullptr;
  this->context.queue = nullptr;
  this->context.device = nullptr;
  this->adapter = nullptr;
  this->context.instance = nullptr;
  if (this->metal_view) {
    SDL_Metal_DestroyView(this->metal_view);
  }
  if (this->window_ptr) {
    SDL_DestroyWindow(this->window_ptr);
  }
}

bool WebGPUBackend::create_window(const char *title, int width, int height) {
  const char *driver = SDL_GetCurrentVideoDriver();
  SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (driver && std::string_view(driver) == "cocoa") {
    window_flags |= SDL_WINDOW_METAL;
  }

  this->window_ptr = SDL_CreateWindow(title, width, height, window_flags);
  if (this->window_ptr == nullptr) {
    SDL_Log("Error: SDL_CreateWindow(): %s", SDL_GetError());
    return false;
  }

  const wgpu::InstanceFeatureName features[] = {wgpu::InstanceFeatureName::TimedWaitAny};
  wgpu::InstanceDescriptor descriptor{};
  descriptor.requiredFeatureCount = IS_WEB ? 0 : std::size(features);
  descriptor.requiredFeatures = features;
  this->context.instance = wgpu::CreateInstance(&descriptor);
  if (!this->context.instance) {
    SDL_Log("Error: could not create a WebGPU instance");
    return false;
  }

  if (!this->create_surface()) {
    return false;
  }
  this->request_device();
  return true;
}

bool WebGPUBackend::create_surface() {
  [[maybe_unused]] const char *driver_name = SDL_GetCurrentVideoDriver();
  [[maybe_unused]] const std::string_view driver = driver_name ? driver_name : "";
  const SDL_PropertiesID properties = SDL_GetWindowProperties(this->window_ptr);

  wgpu::SurfaceDescriptor descriptor{};
#ifdef __EMSCRIPTEN__
  wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector canvas{};
  if (const char *selector = SDL_GetStringProperty(properties, SDL_PROP_WINDOW_EMSCRIPTEN_CANVAS_ID_STRING, nullptr)) {
    canvas.selector = selector;
    descriptor.nextInChain = &canvas;
  }
#else
  wgpu::SurfaceSourceMetalLayer metal{};
  wgpu::SurfaceSourceXlibWindow x11{};
  wgpu::SurfaceSourceWaylandSurface wayland{};
  if (driver == "cocoa") {
    if (!this->metal_view) {
      this->metal_view = SDL_Metal_CreateView(this->window_ptr);
    }
    metal.layer = this->metal_view ? SDL_Metal_GetLayer(this->metal_view) : nullptr;
    descriptor.nextInChain = metal.layer ? &metal : nullptr;
  } else if (driver == "x11") {
    x11.display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    x11.window = static_cast<std::uint64_t>(
        SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    descriptor.nextInChain = x11.display && x11.window ? &x11 : nullptr;
  } else if (driver == "wayland") {
    wayland.display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    wayland.surface = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    descriptor.nextInChain = wayland.display && wayland.surface ? &wayland : nullptr;
  } else {
    SDL_Log("Error: the WebGPU renderer does not support the \"%s\" video driver", driver_name ? driver_name : "unknown");
    return false;
  }
#endif

  if (!descriptor.nextInChain) {
    SDL_Log("Error: could not get the native window for WebGPU: %s", SDL_GetError());
    return false;
  }
  this->surface = this->context.instance.CreateSurface(&descriptor);
  if (!this->surface) {
    SDL_Log("Error: could not create a WebGPU surface");
    return false;
  }
  return true;
}

void WebGPUBackend::request_device() {
  this->device_state = DeviceState::Pending;
  this->adapter = nullptr;
  this->context.device = nullptr;
  this->context.queue = nullptr;

  wgpu::RequestAdapterOptions options{};
  options.compatibleSurface = this->surface;
  options.powerPreference = wgpu::PowerPreference::HighPerformance;
  this->context.instance.RequestAdapter(
      &options, wgpu::CallbackMode::AllowProcessEvents,
      [this](wgpu::RequestAdapterStatus status, wgpu::Adapter result, wgpu::StringView message) {
        if (status == wgpu::RequestAdapterStatus::Success) {
          this->adapter = std::move(result);
          this->create_device();
        } else {
          log_message("Error: could not find a WebGPU adapter", message);
          this->device_state = DeviceState::Failed;
        }
      });
}

void WebGPUBackend::create_device() {
  const std::vector<wgpu::FeatureName> features = choose_features(this->adapter, this->context);
  const wgpu::Limits required = choose_limits(this->adapter, this->context);

  wgpu::DeviceDescriptor descriptor{};
  descriptor.requiredFeatureCount = features.size();
  descriptor.requiredFeatures = features.data();
  descriptor.requiredLimits = &required;
  descriptor.SetDeviceLostCallback(
      wgpu::CallbackMode::AllowProcessEvents,
      [this](const wgpu::Device &, wgpu::DeviceLostReason reason, wgpu::StringView message) {
        if (reason == wgpu::DeviceLostReason::Unknown) {
          log_message("WebGPU device lost", message);
          this->lost = true;
        }
      });
  descriptor.SetUncapturedErrorCallback(
      [](const wgpu::Device &, wgpu::ErrorType type, wgpu::StringView message) {
        log_message(error_name(type), message);
      });
  this->adapter.RequestDevice(
      &descriptor, wgpu::CallbackMode::AllowProcessEvents,
      [this](wgpu::RequestDeviceStatus status, wgpu::Device result, wgpu::StringView message) {
        if (status != wgpu::RequestDeviceStatus::Success) {
          log_message("Error: could not create a WebGPU device", message);
          this->device_state = DeviceState::Failed;
          return;
        }
        this->context.device = std::move(result);
        this->context.queue = this->context.device.GetQueue();
        this->lost = false;
        this->surface_width = 0;
        this->surface_height = 0;
        this->device_state = this->choose_surface_format() ? DeviceState::Ready : DeviceState::Failed;
      });
}

WebGPUBackend::DeviceState WebGPUBackend::poll_device() {
  if (this->device_state == DeviceState::Pending) {
    this->context.instance.ProcessEvents();
    if (!IS_WEB && this->device_state == DeviceState::Pending) {
      SDL_Delay(DEVICE_POLL_DELAY_MS);
    }
  }
  return this->device_state;
}

bool WebGPUBackend::choose_surface_format() {
  wgpu::SurfaceCapabilities capabilities;
  if (this->surface.GetCapabilities(this->adapter, &capabilities) != wgpu::Status::Success ||
      capabilities.formatCount == 0) {
    SDL_Log("Error: this GPU cannot draw to the window through WebGPU");
    return false;
  }

  const std::span formats(capabilities.formats, capabilities.formatCount);
  this->context.surface_format = formats.front();
  for (const wgpu::TextureFormat format :
       {wgpu::TextureFormat::BGRA8Unorm, wgpu::TextureFormat::RGBA8Unorm}) {
    if (contains(formats, format)) {
      this->context.surface_format = format;
      break;
    }
  }

  const std::span present_modes(capabilities.presentModes, capabilities.presentModeCount);
  this->present_mode = contains(present_modes, wgpu::PresentMode::FifoRelaxed)
                           ? wgpu::PresentMode::FifoRelaxed
                           : wgpu::PresentMode::Fifo;

  const std::span alpha_modes(capabilities.alphaModes, capabilities.alphaModeCount);
  this->alpha_mode = contains(alpha_modes, wgpu::CompositeAlphaMode::Opaque)
                         ? wgpu::CompositeAlphaMode::Opaque
                         : wgpu::CompositeAlphaMode::Auto;
  return true;
}

void WebGPUBackend::configure_surface(int width, int height) {
  wgpu::SurfaceConfiguration configuration{};
  configuration.device = this->context.device;
  configuration.format = this->context.surface_format;
  configuration.usage = wgpu::TextureUsage::RenderAttachment;
  configuration.width = static_cast<std::uint32_t>(width);
  configuration.height = static_cast<std::uint32_t>(height);
  configuration.presentMode = this->present_mode;
  configuration.alphaMode = this->alpha_mode;
  this->surface.Configure(&configuration);
  this->surface_width = width;
  this->surface_height = height;
}

bool WebGPUBackend::init_imgui() {
  this->imgui_platform_ready = this->imgui_platform_ready || ImGui_ImplSDL3_InitForOther(this->window_ptr);
  if (!this->imgui_platform_ready || !this->init_imgui_renderer()) {
    SDL_Log("Error: could not initialize the ImGui WebGPU backend");
    return false;
  }
  return true;
}

bool WebGPUBackend::init_imgui_renderer() {
  ImGui_ImplWGPU_InitInfo info;
  info.Device = this->context.device.Get();
  info.RenderTargetFormat = static_cast<WGPUTextureFormat>(this->context.surface_format);
  this->imgui_renderer_ready = ImGui_ImplWGPU_Init(&info);
  return this->imgui_renderer_ready;
}

void WebGPUBackend::shutdown_imgui_renderer() {
  if (this->imgui_renderer_ready) {
    ImGui_ImplWGPU_Shutdown();
    this->imgui_renderer_ready = false;
  }
}

void WebGPUBackend::shutdown_imgui() {
  this->shutdown_imgui_renderer();
  if (this->imgui_platform_ready) {
    ImGui_ImplSDL3_Shutdown();
    this->imgui_platform_ready = false;
  }
}

void WebGPUBackend::recover_device() {
  this->context.encoder = nullptr;
  this->context.frame_view = nullptr;
  this->shutdown_imgui_renderer();
  this->request_device();
}

std::unique_ptr<WebGPURenderer> WebGPUBackend::create_renderer() {
  return std::make_unique<WebGPURenderer>(this->context);
}

std::unique_ptr<Simulation> WebGPUBackend::create_gpu_simulation() {
  return std::make_unique<WebGPUSimulation>(this->context);
}

GPUMemoryLimits WebGPUBackend::gpu_memory_limits() const {
  return WebGPUSimulation::memory_limits(this->context);
}

void WebGPUBackend::new_imgui_frame() {
  ImGui_ImplWGPU_NewFrame();
  ImGui_ImplSDL3_NewFrame();
}

bool WebGPUBackend::acquire_frame(int width, int height) {
  constexpr SDL_WindowFlags NOT_VISIBLE =
      SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN;
  if (this->lost || width <= 0 || height <= 0 ||
      (SDL_GetWindowFlags(this->window_ptr) & NOT_VISIBLE)) {
    return false;
  }
  if (width != this->surface_width || height != this->surface_height) {
    this->configure_surface(width, height);
  }

  wgpu::SurfaceTexture current;
  this->surface.GetCurrentTexture(&current);
  switch (current.status) {
  case wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal:
    break;
  case wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal:
    this->surface_width = 0;
    break;
  case wgpu::SurfaceGetCurrentTextureStatus::Timeout:
    return false;
  case wgpu::SurfaceGetCurrentTextureStatus::Lost:
    this->surface = nullptr;
    this->lost = !this->create_surface();
    this->surface_width = 0;
    return false;
  default:
    this->surface_width = 0;
    return false;
  }
  this->context.frame_view = current.texture.CreateView();
  return true;
}

double WebGPUBackend::refresh_ms() const {
  if (IS_WEB) {
    return this->measured_refresh_ms;
  }
  const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(this->window_ptr));
  return 1000.0 / (mode && mode->refresh_rate > 0.0f ? mode->refresh_rate : 60.0f);
}

void WebGPUBackend::measure_refresh() {
  const WorkClock::Time now = WorkClock::now();
  if (this->refresh_frames == REFRESH_SAMPLE_FRAMES) {
    const std::chrono::duration<double, std::milli> span = now - this->refresh_started;
    this->measured_refresh_ms = std::clamp(span.count() / REFRESH_SAMPLE_FRAMES, MIN_REFRESH_MS, this->measured_refresh_ms);
    this->refresh_frames = 0;
  }
  if (this->refresh_frames++ == 0) {
    this->refresh_started = now;
  }
}

void WebGPUBackend::begin_frame(int width, int height, const glm::vec4 &clear_color) {
  this->context.instance.ProcessEvents();
  this->context.pixel_density = SDL_GetWindowPixelDensity(this->window_ptr);
  this->measure_refresh();
  this->context.refresh_ms = this->refresh_ms();
  if (!this->context.has_timestamps) {
    this->context.draw_cost.other_ms = *this->draw_ms;
  }
  if (!this->acquire_frame(width, height)) {
    return;
  }
  this->context.encoder = this->context.device.CreateCommandEncoder();
  this->context.clear_color = {clear_color.r, clear_color.g, clear_color.b, clear_color.a};
  this->context.frame_cleared = false;
}

void WebGPUBackend::draw_imgui() {
  if (!this->context.encoder) {
    return;
  }
  const wgpu::RenderPassColorAttachment color = this->context.frame_attachment();
  wgpu::RenderPassDescriptor descriptor{};
  descriptor.colorAttachmentCount = 1;
  descriptor.colorAttachments = &color;
  wgpu::RenderPassEncoder pass = this->context.encoder.BeginRenderPass(&descriptor);
  ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass.Get());
  pass.End();
}

void WebGPUBackend::end_frame() {
  if (!this->context.encoder) {
    if (!IS_WEB) {
      SDL_Delay(SKIPPED_FRAME_DELAY_MS);
    }
    return;
  }
  const wgpu::CommandBuffer commands = this->context.encoder.Finish();
  this->context.encoder = nullptr;
  this->context.queue.Submit(1, &commands);
  if (!this->context.has_timestamps) {
    this->context.queue.OnSubmittedWorkDone(
        WORK_DONE_MODE,
        [clock = this->context.work_clock, draw_ms = this->draw_ms, submitted = WorkClock::now()](wgpu::QueueWorkDoneStatus, wgpu::StringView) {
          *draw_ms += DRAW_COST_SMOOTHING * (clock->finish(submitted) - *draw_ms);
        });
  }
#ifndef __EMSCRIPTEN__
  this->surface.Present();
#endif
  this->context.frame_view = nullptr;
}
