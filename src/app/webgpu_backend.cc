#include "webgpu_backend.hh"
#include "webgpu_renderer.hh"

#include <algorithm>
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
  descriptor.requiredFeatureCount = std::size(features);
  descriptor.requiredFeatures = features;
  this->context.instance = wgpu::CreateInstance(&descriptor);
  if (!this->context.instance) {
    SDL_Log("Error: could not create a WebGPU instance");
    return false;
  }

  return this->create_surface() && this->create_device();
}

bool WebGPUBackend::create_surface() {
  const char *driver_name = SDL_GetCurrentVideoDriver();
  const std::string_view driver = driver_name ? driver_name : "";
  const SDL_PropertiesID properties = SDL_GetWindowProperties(this->window_ptr);

  wgpu::SurfaceSourceMetalLayer metal{};
  wgpu::SurfaceSourceXlibWindow x11{};
  wgpu::SurfaceSourceWaylandSurface wayland{};
  wgpu::SurfaceDescriptor descriptor{};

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

bool WebGPUBackend::create_device() {
  this->adapter = nullptr;
  this->context.device = nullptr;
  this->context.queue = nullptr;

  wgpu::RequestAdapterOptions options{};
  options.compatibleSurface = this->surface;
  options.powerPreference = wgpu::PowerPreference::HighPerformance;
  this->context.instance.WaitAny(
      this->context.instance.RequestAdapter(
          &options, wgpu::CallbackMode::WaitAnyOnly,
          [this](wgpu::RequestAdapterStatus status, wgpu::Adapter result, wgpu::StringView message) {
            if (status == wgpu::RequestAdapterStatus::Success) {
              this->adapter = std::move(result);
            } else {
              log_message("Error: could not find a WebGPU adapter", message);
            }
          }),
      UINT64_MAX);
  if (!this->adapter) {
    return false;
  }

  std::vector<wgpu::FeatureName> features;
  const auto request_feature = [&](wgpu::FeatureName feature) {
    const bool supported = this->adapter.HasFeature(feature);
    if (supported) {
      features.push_back(feature);
    }
    return supported;
  };
  this->context.float32_filterable = request_feature(wgpu::FeatureName::Float32Filterable);
  this->context.float32_blendable = request_feature(wgpu::FeatureName::Float32Blendable);

  wgpu::Limits supported{};
  wgpu::Limits required{};
  if (this->adapter.GetLimits(&supported) == wgpu::Status::Success) {
    required.maxBufferSize = supported.maxBufferSize;
    required.maxStorageBufferBindingSize = supported.maxStorageBufferBindingSize;
    required.maxTextureDimension2D = supported.maxTextureDimension2D;
  }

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
  this->context.instance.WaitAny(
      this->adapter.RequestDevice(
          &descriptor, wgpu::CallbackMode::WaitAnyOnly,
          [this](wgpu::RequestDeviceStatus status, wgpu::Device result, wgpu::StringView message) {
            if (status == wgpu::RequestDeviceStatus::Success) {
              this->context.device = std::move(result);
            } else {
              log_message("Error: could not create a WebGPU device", message);
            }
          }),
      UINT64_MAX);
  if (!this->context.device) {
    return false;
  }
  this->context.queue = this->context.device.GetQueue();
  this->lost = false;
  this->surface_width = 0;
  this->surface_height = 0;
  return this->choose_surface_format();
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
  this->imgui_platform_ready = ImGui_ImplSDL3_InitForOther(this->window_ptr);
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

bool WebGPUBackend::recover_device() {
  this->context.encoder = nullptr;
  this->context.frame_view = nullptr;
  this->shutdown_imgui_renderer();
  return this->create_device() && this->init_imgui_renderer();
}

std::unique_ptr<Renderer> WebGPUBackend::create_renderer() {
  return std::make_unique<WebGPURenderer>(this->context);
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

void WebGPUBackend::begin_frame(int width, int height, const glm::vec4 &clear_color) {
  this->context.instance.ProcessEvents();
  if (!this->acquire_frame(width, height)) {
    return;
  }
  this->context.encoder = this->context.device.CreateCommandEncoder();
  this->context.clear_color = {clear_color.r, clear_color.g, clear_color.b, clear_color.a};
  this->context.frame_cleared = false;
  this->context.pixel_density = SDL_GetWindowPixelDensity(this->window_ptr);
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
    SDL_Delay(SKIPPED_FRAME_DELAY_MS);
    return;
  }
  const wgpu::CommandBuffer commands = this->context.encoder.Finish();
  this->context.encoder = nullptr;
  this->context.queue.Submit(1, &commands);
  this->surface.Present();
  this->context.frame_view = nullptr;
}
