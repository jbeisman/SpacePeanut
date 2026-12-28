#pragma once

#include "camera.hh"
#include "color_palette.hh"
#include "simulation.hh"
#include "sprite_shape.hh"
#include "webgpu_context.hh"
#include "webgpu_timer.hh"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

struct DisplaySettings {
  bool glow{true};
  bool soft{false};
  bool log_scale{true};
  float exposure{50.0f};
};

struct MappedBuffer {
  wgpu::Buffer buffer;
  wgpu::Future ready;
};

struct FrameStaging {
  MappedBuffer particles;
  MappedBuffer density;
};

struct WebGPUFrameSource {
  wgpu::Buffer particles;
  wgpu::Buffer limits;
  std::uint32_t particle_count;
  float gridlen;
};

struct WebGPUResources {
  std::array<FrameStaging, 2> staging;
  wgpu::Buffer particles;
  wgpu::Buffer triad;
  wgpu::Buffer scene;
  wgpu::Buffer limits;
  wgpu::Texture density;
  wgpu::Sampler palette_sampler;
  wgpu::BindGroupLayout scene_layout;
  wgpu::BindGroupLayout accum_layout;
  wgpu::BindGroupLayout particles_layout;
  wgpu::BindGroup scene_group;
  wgpu::BindGroup particles_group;
  wgpu::BindGroup density_group;
  wgpu::ComputePipeline density_pipeline;
  wgpu::BindGroup accum_group;
  wgpu::RenderPipeline points_pipeline;
  wgpu::RenderPipeline sharp_pipeline;
  wgpu::RenderPipeline soft_pipeline;
  wgpu::RenderPipeline soft_large_pipeline;
  wgpu::RenderPipeline soft_tiny_pipeline;
  wgpu::RenderPipeline tonemap_pipeline;
  wgpu::RenderPipeline triad_pipeline;
  wgpu::TextureView accum_view;
  wgpu::TextureView depth_view;
};

enum class SoftDraw { Triangles, PointsAndTriangles, Points };

class WebGPURenderer {
public:
  explicit WebGPURenderer(WebGPUContext &context);
  void init(const SimulationSnapshot &snapshot);
  void attach(const WebGPUFrameSource &source);
  void particles_changed() { this->image_ready = false; }
  void clear();
  const wgpu::Buffer &limits_buffer() const { return this->gpu.limits; }
  bool upload(const SimulationSnapshot &snapshot);
  std::optional<FrameTarget> map_frame_target();
  void change_color(Color::ColorType color);
  void display(int width, int height, const DisplaySettings &settings);

  Camera camera;

private:
  void reset_camera();
  void create_scene_buffers(WebGPUResources &res);
  void create_buffers(WebGPUResources &res, const SimulationSnapshot &snapshot);
  void create_pipelines(WebGPUResources &res);
  void create_density_pass(WebGPUResources &res);
  void sample_density(const WebGPUResources &res, const wgpu::CommandEncoder &encoder);
  void copy_density(const wgpu::CommandEncoder &encoder, const wgpu::Buffer &source);
  bool density_is_staged() const;
  void remap(MappedBuffer &mapped);
  void *wait_for_mapping(MappedBuffer &mapped);
  void write_density(const wgpu::Texture &texture, const std::vector<float> &values);
  void resize_targets(int width, int height);
  void write_scene(int width, int height, const DisplaySettings &settings, const SpriteShape &shape);
  SoftDraw choose_soft_draw(int height, const SpriteShape &shape) const;
  void accumulate_particles(bool soft);
  void draw_points(const wgpu::RenderPassEncoder &pass, const wgpu::RenderPipeline &pipeline);
  void draw_sprites(const wgpu::RenderPassEncoder &pass);
  void draw_triad(const wgpu::RenderPassEncoder &pass, int height);
  wgpu::RenderPassEncoder begin_frame_pass();
  void update_draw_cost();

  WebGPUContext &context;
  wgpu::TextureFormat density_format;
  wgpu::TextureFormat accum_format;
  WebGPUResources gpu;
  std::size_t staging_index{0};
  std::size_t density_count{0};
  std::vector<float> density;
  std::vector<std::uint16_t> half_density;
  bool target_mapped{false};
  std::uint32_t numbods{0};
  std::uint32_t numgrid{0};
  float gridlen{0.0f};
  int target_width{0};
  int target_height{0};
  bool reuse_image{false};
  bool image_ready{false};
  bool image_soft{false};
  SoftDraw soft_draw{SoftDraw::Triangles};
  glm::mat4 image_view{0.0f};
  WebGPUTimer timer;
};
