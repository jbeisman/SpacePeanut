#include "webgpu_renderer.hh"
#include "triad_mesh.hh"
#include "webgpu_util.hh"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <span>
#include <utility>

#include <SDL3/SDL.h>
#include <glm/gtc/packing.hpp>

namespace {
constexpr wgpu::TextureFormat DEPTH_FORMAT = wgpu::TextureFormat::Depth32Float;
constexpr float MAX_HALF = 65504.0f;
constexpr float HALF_DENSITY_SUM_SCALE = 1.0f / 1024.0f;
constexpr float TINY_SPRITE_MARGIN = 0.999f;
constexpr float TRIAD_SIZE = 100.0f;
constexpr std::uint32_t WORKGROUP_SIZE = 256;
constexpr std::uint32_t MAX_WORKGROUPS = 65535;
constexpr std::uint32_t ROW_ALIGNMENT = 256;

enum DrawTag : std::uint32_t { DRAW_IMAGE, DRAW_OTHER };
constexpr std::uint32_t DRAW_PASSES = 4;

struct SceneUniforms {
  glm::mat4 view_projection;
  glm::mat4 triad_view_projection;
  glm::vec2 viewport;
  float projection_scale;
  float position_scale;
  float sprite_radius;
  float sprite_falloff;
  float min_point_size;
  float max_point_size;
  float max_weight;
  float column_scale;
  float exposure;
  std::uint32_t log_scale;
  float density_sum_scale;
  float tiny_sprite_area;
  float padding[2];
};
static_assert(sizeof(SceneUniforms) == 192);
static_assert(offsetof(SceneUniforms, log_scale) == 172);

glm::mat4 zero_to_one_depth(const glm::mat4 &projection) {
  glm::mat4 correction(1.0f);
  correction[2][2] = 0.5f;
  correction[3][2] = 0.5f;
  return correction * projection;
}

MappedBuffer create_mapped_buffer(const wgpu::Device &device, std::uint64_t size) {
  wgpu::BufferDescriptor descriptor{};
  descriptor.size = size;
  descriptor.usage = wgpu::BufferUsage::MapWrite | wgpu::BufferUsage::CopySrc;
  descriptor.mappedAtCreation = true;
  MappedBuffer mapped;
  mapped.buffer = device.CreateBuffer(&descriptor);
  return mapped;
}

wgpu::TextureView create_target(const wgpu::Device &device, int width, int height, wgpu::TextureFormat format, wgpu::TextureUsage usage) {
  wgpu::TextureDescriptor descriptor{};
  descriptor.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
  descriptor.format = format;
  descriptor.usage = usage | wgpu::TextureUsage::RenderAttachment;
  return device.CreateTexture(&descriptor).CreateView();
}

wgpu::BindGroupLayoutEntry texture_entry(std::uint32_t binding, wgpu::ShaderStage visibility, wgpu::TextureSampleType type, wgpu::TextureViewDimension dimension) {
  wgpu::BindGroupLayoutEntry entry{};
  entry.binding = binding;
  entry.visibility = visibility;
  entry.texture.sampleType = type;
  entry.texture.viewDimension = dimension;
  return entry;
}

wgpu::BindGroupLayoutEntry sampler_entry(std::uint32_t binding, wgpu::ShaderStage visibility) {
  wgpu::BindGroupLayoutEntry entry{};
  entry.binding = binding;
  entry.visibility = visibility;
  entry.sampler.type = wgpu::SamplerBindingType::Filtering;
  return entry;
}

struct PipelineOptions {
  const char *vertex;
  const char *fragment;
  wgpu::TextureFormat format;
  wgpu::PrimitiveTopology topology{wgpu::PrimitiveTopology::TriangleList};
  const wgpu::VertexBufferLayout *vertices{nullptr};
  const wgpu::BlendState *blend{nullptr};
  bool depth_target{false};
  bool depth_test{false};
  bool skip_tiny_sprites{false};
};

wgpu::RenderPipeline create_pipeline(const wgpu::Device &device, const wgpu::ShaderModule &shader, const wgpu::PipelineLayout &layout, const PipelineOptions &options) {
  wgpu::ColorTargetState target{};
  target.format = options.format;
  target.blend = options.blend;

  wgpu::FragmentState fragment{};
  fragment.module = shader;
  fragment.entryPoint = options.fragment;
  fragment.targetCount = 1;
  fragment.targets = &target;

  wgpu::DepthStencilState depth{};
  depth.format = DEPTH_FORMAT;
  depth.depthWriteEnabled = options.depth_test;
  depth.depthCompare = options.depth_test ? wgpu::CompareFunction::Less : wgpu::CompareFunction::Always;

  wgpu::RenderPipelineDescriptor descriptor{};
  descriptor.layout = layout;
  descriptor.vertex.module = shader;
  descriptor.vertex.entryPoint = options.vertex;
  const wgpu::ConstantEntry skip_tiny{.key = "SKIP_TINY_SPRITES", .value = 1.0};
  descriptor.vertex.constantCount = options.skip_tiny_sprites ? 1 : 0;
  descriptor.vertex.constants = &skip_tiny;
  descriptor.vertex.bufferCount = options.vertices ? 1 : 0;
  descriptor.vertex.buffers = options.vertices;
  descriptor.primitive.topology = options.topology;
  descriptor.fragment = &fragment;
  descriptor.depthStencil = options.depth_target ? &depth : nullptr;
  return device.CreateRenderPipeline(&descriptor);
}
}

WebGPURenderer::WebGPURenderer(WebGPUContext &context)
    : context(context),
      density_format(context.float32_filterable ? wgpu::TextureFormat::R32Float : wgpu::TextureFormat::R16Float),
      accum_format(context.float32_blendable ? wgpu::TextureFormat::RG32Float : wgpu::TextureFormat::RG16Float),
      timer(context, DRAW_PASSES) {}

void WebGPURenderer::clear() {
  this->gpu = {};
  this->target_width = 0;
  this->target_height = 0;
  this->target_mapped = false;
  this->reuse_image = false;
  this->image_ready = false;
  this->density = {};
  this->half_density = {};
  this->context.draw_cost = {};
}

void WebGPURenderer::reset_camera() {
  this->camera = Camera(glm::vec3(1.1f, 1.0f, -1.5f) * this->gridlen, glm::vec3(this->gridlen / 2),
                        glm::vec3(0.0f, 1.0f, 0.0f));
}

void WebGPURenderer::attach(const WebGPUFrameSource &source) {
  this->clear();
  this->reuse_image = true;
  this->numbods = source.particle_count;
  this->gridlen = source.gridlen;
  this->reset_camera();

  WebGPUResources res;
  res.particles = source.particles;
  res.limits = source.limits;
  check_errors(this->context, "Not enough GPU memory to draw this simulation.", [&] {
    this->create_scene_buffers(res);
    this->create_pipelines(res);
  });
  this->gpu = std::move(res);
}

void WebGPURenderer::init(const SimulationSnapshot &snapshot) {
  this->clear();
  this->numbods = static_cast<std::uint32_t>(snapshot.positions.size());
  this->numgrid = static_cast<std::uint32_t>(snapshot.ngrid);
  this->density_count = snapshot.density.size();
  this->staging_index = 0;
  this->gridlen = snapshot.gridlen;
  this->reset_camera();

  WebGPUResources res;
  check_errors(this->context, "Not enough GPU memory for this many particles or this grid size.", [&] {
    this->create_buffers(res, snapshot);
    this->create_pipelines(res);
    this->create_density_pass(res);
    const wgpu::CommandEncoder encoder = this->context.device.CreateCommandEncoder();
    this->sample_density(res, encoder);
    const wgpu::CommandBuffer commands = encoder.Finish();
    this->context.queue.Submit(1, &commands);
  });
  this->density.clear();
  if (!this->density_is_staged()) {
    this->density.resize(this->density_count);
  }
  this->gpu = std::move(res);
}

void WebGPURenderer::create_scene_buffers(WebGPUResources &res) {
  const std::vector<TriadVertex> triad = triad_vertices(this->gridlen);
  res.triad = create_buffer(this->context, triad.data(), triad.size() * sizeof(TriadVertex), wgpu::BufferUsage::Vertex);
  res.scene = create_buffer(this->context, nullptr, sizeof(SceneUniforms), wgpu::BufferUsage::Uniform);
  wgpu::SamplerDescriptor sampler{};
  sampler.magFilter = wgpu::FilterMode::Linear;
  sampler.minFilter = wgpu::FilterMode::Linear;
  res.palette_sampler = this->context.device.CreateSampler(&sampler);
}

void WebGPURenderer::create_buffers(WebGPUResources &res, const SimulationSnapshot &snapshot) {
  this->create_scene_buffers(res);
  res.particles = create_buffer(this->context, snapshot.positions.data(),
                                snapshot.positions.size() * sizeof(PackedPosition),
                                wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Storage);
  res.limits = create_buffer(this->context, &snapshot.limits, sizeof(snapshot.limits), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopySrc);

  wgpu::TextureDescriptor texture{};
  texture.dimension = wgpu::TextureDimension::e3D;
  texture.size = {this->numgrid, this->numgrid, this->numgrid};
  texture.format = this->density_format;
  texture.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
  res.density = this->context.device.CreateTexture(&texture);
  this->write_density(res.density, snapshot.density);

  for (FrameStaging &staging : res.staging) {
    staging.particles = create_mapped_buffer(this->context.device, snapshot.positions.size() * sizeof(PackedPosition));
    if (this->density_is_staged()) {
      staging.density = create_mapped_buffer(this->context.device, this->density_count * sizeof(float));
    }
  }
}

void WebGPURenderer::create_pipelines(WebGPUResources &res) {
  using enum wgpu::ShaderStage;
  const wgpu::Device &device = this->context.device;

  wgpu::BindGroupLayoutEntry scene_entry{};
  scene_entry.binding = 0;
  scene_entry.visibility = Vertex | Fragment;
  scene_entry.buffer.type = wgpu::BufferBindingType::Uniform;
  wgpu::BindGroupLayoutEntry limits_entry = scene_entry;
  limits_entry.binding = 3;
  limits_entry.visibility = Fragment;
  const wgpu::BindGroupLayoutEntry scene_entries[] = {
      scene_entry,
      texture_entry(1, Fragment, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
      sampler_entry(2, Fragment), limits_entry};
  const wgpu::BindGroupLayoutEntry accum_entries[] = {
      texture_entry(0, Fragment, wgpu::TextureSampleType::UnfilterableFloat, wgpu::TextureViewDimension::e2D)};
  wgpu::BindGroupLayoutEntry particles_entry{};
  particles_entry.binding = 0;
  particles_entry.visibility = Vertex;
  particles_entry.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
  res.scene_layout = create_layout(device, scene_entries);
  res.accum_layout = create_layout(device, accum_entries);
  res.particles_layout = create_layout(device, {&particles_entry, 1});

  wgpu::BindGroupEntry particles_binding{};
  particles_binding.binding = 0;
  particles_binding.buffer = res.particles;
  res.particles_group = create_group(device, res.particles_layout, {&particles_binding, 1});

  const auto pipeline_layout = [&](std::initializer_list<wgpu::BindGroupLayout> groups) {
    wgpu::PipelineLayoutDescriptor descriptor{};
    descriptor.bindGroupLayoutCount = groups.size();
    descriptor.bindGroupLayouts = groups.begin();
    return device.CreatePipelineLayout(&descriptor);
  };
  const wgpu::PipelineLayout scene_layout = pipeline_layout({res.scene_layout});
  const wgpu::PipelineLayout sprite_layout = pipeline_layout({res.scene_layout, res.particles_layout});
  const wgpu::PipelineLayout tonemap_layout = pipeline_layout({res.scene_layout, res.accum_layout});

  const wgpu::ShaderModule shader = create_shader(device, "webgpu.wgsl");

  wgpu::VertexAttribute particle_attributes[2]{};
  particle_attributes[0].format = wgpu::VertexFormat::Unorm16x4;
  particle_attributes[1].format = wgpu::VertexFormat::Float16;
  particle_attributes[1].offset = 3 * sizeof(PackedPosition::value_type);
  particle_attributes[1].shaderLocation = 1;
  wgpu::VertexBufferLayout particles{};
  particles.arrayStride = sizeof(PackedPosition);
  particles.stepMode = wgpu::VertexStepMode::Vertex;
  particles.attributeCount = std::size(particle_attributes);
  particles.attributes = particle_attributes;

  wgpu::VertexAttribute triad_attributes[2]{};
  triad_attributes[0].format = wgpu::VertexFormat::Float32x3;
  triad_attributes[0].offset = offsetof(TriadVertex, position);
  triad_attributes[1].format = wgpu::VertexFormat::Float32x3;
  triad_attributes[1].offset = offsetof(TriadVertex, color);
  triad_attributes[1].shaderLocation = 1;
  wgpu::VertexBufferLayout triad{};
  triad.arrayStride = sizeof(TriadVertex);
  triad.stepMode = wgpu::VertexStepMode::Vertex;
  triad.attributeCount = std::size(triad_attributes);
  triad.attributes = triad_attributes;

  wgpu::BlendState additive{};
  additive.color.srcFactor = wgpu::BlendFactor::One;
  additive.color.dstFactor = wgpu::BlendFactor::One;
  additive.alpha = additive.color;
  wgpu::BlendState premultiplied = additive;
  premultiplied.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
  premultiplied.alpha = premultiplied.color;

  using enum wgpu::PrimitiveTopology;
  const wgpu::TextureFormat surface = this->context.surface_format;
  res.points_pipeline = create_pipeline(device, shader, scene_layout,
      {.vertex = "vs_points", .fragment = "fs_points", .format = surface, .topology = PointList,
       .vertices = &particles, .depth_target = true, .depth_test = true});
  res.sharp_pipeline = create_pipeline(device, shader, scene_layout,
      {.vertex = "vs_sharp", .fragment = "fs_sharp", .format = this->accum_format, .topology = PointList,
       .vertices = &particles, .blend = &additive});
  res.soft_pipeline = create_pipeline(device, shader, sprite_layout,
      {.vertex = "vs_soft", .fragment = "fs_soft", .format = this->accum_format, .blend = &additive});
  res.soft_large_pipeline = create_pipeline(device, shader, sprite_layout,
      {.vertex = "vs_soft", .fragment = "fs_soft", .format = this->accum_format, .blend = &additive,
       .skip_tiny_sprites = true});
  res.soft_tiny_pipeline = create_pipeline(device, shader, scene_layout,
      {.vertex = "vs_tiny", .fragment = "fs_sharp", .format = this->accum_format, .topology = PointList,
       .vertices = &particles, .blend = &additive});
  res.tonemap_pipeline = create_pipeline(device, shader, tonemap_layout,
      {.vertex = "vs_fullscreen", .fragment = "fs_tonemap", .format = surface,
       .blend = &premultiplied, .depth_target = true});
  res.triad_pipeline = create_pipeline(device, shader, scene_layout,
      {.vertex = "vs_triad", .fragment = "fs_triad", .format = surface,
       .vertices = &triad, .depth_target = true, .depth_test = true});
}

void WebGPURenderer::create_density_pass(WebGPUResources &res) {
  using enum wgpu::ShaderStage;
  const wgpu::Device &device = this->context.device;
  const wgpu::ShaderModule shader = create_shader(device, "webgpu.wgsl");

  wgpu::BindGroupLayoutEntry particles{};
  particles.binding = 2;
  particles.visibility = Compute;
  particles.buffer.type = wgpu::BufferBindingType::Storage;
  const wgpu::BindGroupLayoutEntry layout_entries[] = {
      texture_entry(0, Compute, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e3D),
      sampler_entry(1, Compute), particles};
  const wgpu::BindGroupLayout layout = create_layout(device, layout_entries);

  wgpu::SamplerDescriptor sampler{};
  sampler.magFilter = wgpu::FilterMode::Linear;
  sampler.minFilter = wgpu::FilterMode::Linear;
  sampler.addressModeU = wgpu::AddressMode::Repeat;
  sampler.addressModeV = wgpu::AddressMode::Repeat;
  sampler.addressModeW = wgpu::AddressMode::Repeat;

  wgpu::BindGroupEntry entries[3]{};
  entries[0].binding = 0;
  entries[0].textureView = res.density.CreateView();
  entries[1].binding = 1;
  entries[1].sampler = device.CreateSampler(&sampler);
  entries[2].binding = 2;
  entries[2].buffer = res.particles;
  res.density_group = create_group(device, layout, entries);

  wgpu::PipelineLayoutDescriptor pipeline_layout{};
  pipeline_layout.bindGroupLayoutCount = 1;
  pipeline_layout.bindGroupLayouts = &layout;
  wgpu::ComputePipelineDescriptor descriptor{};
  descriptor.layout = device.CreatePipelineLayout(&pipeline_layout);
  descriptor.compute.module = shader;
  descriptor.compute.entryPoint = "sample_density";
  res.density_pipeline = device.CreateComputePipeline(&descriptor);
}

void WebGPURenderer::sample_density(const WebGPUResources &res, const wgpu::CommandEncoder &encoder) {
  const std::uint32_t groups = (this->numbods + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE;
  const std::uint32_t rows = (groups + MAX_WORKGROUPS - 1) / MAX_WORKGROUPS;
  const wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
  pass.SetPipeline(res.density_pipeline);
  pass.SetBindGroup(0, res.density_group);
  pass.DispatchWorkgroups(std::min(groups, MAX_WORKGROUPS), rows);
  pass.End();
}

void WebGPURenderer::write_density(const wgpu::Texture &texture, const std::vector<float> &values) {
  const void *data = values.data();
  std::size_t texel_size = sizeof(float);
  if (this->density_format == wgpu::TextureFormat::R16Float) {
    this->half_density.resize(values.size());
    std::transform(values.begin(), values.end(), this->half_density.begin(),
                   [](float value) { return glm::packHalf1x16(std::min(value, MAX_HALF)); });
    data = this->half_density.data();
    texel_size = sizeof(std::uint16_t);
  }

  wgpu::TexelCopyTextureInfo destination{};
  destination.texture = texture;
  wgpu::TexelCopyBufferLayout layout{};
  layout.bytesPerRow = static_cast<std::uint32_t>(this->numgrid * texel_size);
  layout.rowsPerImage = this->numgrid;
  const wgpu::Extent3D extent{this->numgrid, this->numgrid, this->numgrid};
  this->context.queue.WriteTexture(&destination, data, values.size() * texel_size, &layout, &extent);
}

bool WebGPURenderer::density_is_staged() const {
  return this->density_format == wgpu::TextureFormat::R32Float &&
         this->numgrid * sizeof(float) % ROW_ALIGNMENT == 0;
}

void WebGPURenderer::copy_density(const wgpu::CommandEncoder &encoder, const wgpu::Buffer &source) {
  wgpu::TexelCopyBufferInfo from{};
  from.buffer = source;
  from.layout.bytesPerRow = this->numgrid * sizeof(float);
  from.layout.rowsPerImage = this->numgrid;
  wgpu::TexelCopyTextureInfo to{};
  to.texture = this->gpu.density;
  const wgpu::Extent3D extent{this->numgrid, this->numgrid, this->numgrid};
  encoder.CopyBufferToTexture(&from, &to, &extent);
}

void WebGPURenderer::remap(MappedBuffer &mapped) {
  mapped.ready = mapped.buffer.MapAsync(wgpu::MapMode::Write, 0, mapped.buffer.GetSize(),
                                        wgpu::CallbackMode::WaitAnyOnly,
                                        [](wgpu::MapAsyncStatus, wgpu::StringView) {});
}

void *WebGPURenderer::wait_for_mapping(MappedBuffer &mapped) {
  if (mapped.ready.id != 0) {
    this->context.instance.WaitAny(std::exchange(mapped.ready, {}), UINT64_MAX);
  }
  return mapped.buffer.GetMappedRange();
}

bool WebGPURenderer::upload(const SimulationSnapshot &snapshot) {
  if (!std::exchange(this->target_mapped, false)) {
    return false;
  }
  FrameStaging &staging = this->gpu.staging[this->staging_index];
  staging.particles.buffer.Unmap();
  const wgpu::CommandEncoder encoder = this->context.device.CreateCommandEncoder();
  encoder.CopyBufferToBuffer(staging.particles.buffer, 0, this->gpu.particles, 0, this->gpu.particles.GetSize());
  if (this->density_is_staged()) {
    staging.density.buffer.Unmap();
    this->copy_density(encoder, staging.density.buffer);
  } else {
    this->write_density(this->gpu.density, this->density);
  }
  this->sample_density(this->gpu, encoder);
  const wgpu::CommandBuffer commands = encoder.Finish();
  this->context.queue.Submit(1, &commands);

  this->remap(staging.particles);
  if (this->density_is_staged()) {
    this->remap(staging.density);
  }
  this->staging_index = (this->staging_index + 1) % this->gpu.staging.size();
  this->context.queue.WriteBuffer(this->gpu.limits, 0, &snapshot.limits, sizeof(snapshot.limits));
  this->particles_changed();
  return true;
}

std::optional<FrameTarget> WebGPURenderer::map_frame_target() {
  if (this->target_mapped) {
    return std::nullopt;
  }
  FrameStaging &staging = this->gpu.staging[this->staging_index];
  void *positions = this->wait_for_mapping(staging.particles);
  void *density = this->density_is_staged() ? this->wait_for_mapping(staging.density) : this->density.data();
  if (!positions || !density) {
    return std::nullopt;
  }
  this->target_mapped = true;
  return FrameTarget{static_cast<PackedPosition *>(positions), this->numbods,
                     static_cast<float *>(density), this->density_count};
}

void WebGPURenderer::change_color(Color::ColorType color) {
  std::vector<glm::u8vec4> texels;
  for (const glm::vec3 &entry : getColormap(color)) {
    texels.emplace_back(glm::round(glm::vec4(entry, 1.0f) * 255.0f));
  }

  wgpu::TextureDescriptor descriptor{};
  descriptor.size = {static_cast<std::uint32_t>(texels.size()), 1, 1};
  descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
  descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
  const wgpu::Texture palette = this->context.device.CreateTexture(&descriptor);
  wgpu::TexelCopyTextureInfo destination{};
  destination.texture = palette;
  wgpu::TexelCopyBufferLayout layout{};
  layout.bytesPerRow = descriptor.size.width * sizeof(glm::u8vec4);
  this->context.queue.WriteTexture(&destination, texels.data(), layout.bytesPerRow, &layout, &descriptor.size);

  wgpu::BindGroupEntry entries[4]{};
  for (std::uint32_t i = 0; i < std::size(entries); ++i) {
    entries[i].binding = i;
  }
  entries[0].buffer = this->gpu.scene;
  entries[1].textureView = palette.CreateView();
  entries[2].sampler = this->gpu.palette_sampler;
  entries[3].buffer = this->gpu.limits;
  this->gpu.scene_group = create_group(this->context.device, this->gpu.scene_layout, entries);
}

void WebGPURenderer::resize_targets(int width, int height) {
  if (width == this->target_width && height == this->target_height) {
    return;
  }
  check_errors(this->context, "Not enough GPU memory for a window this large.", [&] {
    const wgpu::Device &device = this->context.device;
    this->gpu.depth_view = create_target(device, width, height, DEPTH_FORMAT, wgpu::TextureUsage::None);
    this->gpu.accum_view = create_target(device, width, height, this->accum_format, wgpu::TextureUsage::TextureBinding);
    wgpu::BindGroupEntry entry{};
    entry.binding = 0;
    entry.textureView = this->gpu.accum_view;
    this->gpu.accum_group = create_group(device, this->gpu.accum_layout, {&entry, 1});
  });
  this->target_width = width;
  this->target_height = height;
  this->image_ready = false;
}

void WebGPURenderer::write_scene(int width, int height, const DisplaySettings &settings, const SpriteShape &shape) {
  const glm::mat4 projection =
      this->camera.get_projection_matrix(static_cast<float>(width) / static_cast<float>(height));
  const glm::mat4 triad_view = triad_view_matrix(this->gridlen) * this->camera.get_rotation_matrix();

  SceneUniforms scene{};
  scene.view_projection = zero_to_one_depth(projection) * this->camera.get_view_matrix();
  scene.triad_view_projection = zero_to_one_depth(this->camera.get_projection_matrix(1.0f)) * triad_view;
  scene.viewport = {width, height};
  scene.projection_scale = projection[1][1];
  scene.position_scale = this->gridlen;
  scene.sprite_radius = shape.radius;
  scene.sprite_falloff = shape.falloff;
  scene.min_point_size = shape.min_point_size;
  scene.max_point_size = shape.max_point_size;
  scene.max_weight = shape.max_weight;
  scene.tiny_sprite_area = sprite_area(0.5f * shape.min_point_size, shape.falloff);
  scene.column_scale = 1.0f / shape.mean_column;
  scene.exposure = settings.exposure;
  scene.log_scale = settings.log_scale;
  scene.density_sum_scale = this->accum_format == wgpu::TextureFormat::RG16Float ? HALF_DENSITY_SUM_SCALE : 1.0f;
  this->context.queue.WriteBuffer(this->gpu.scene, 0, &scene, sizeof(scene));

  this->soft_draw = this->choose_soft_draw(height, shape);

  const bool view_changed = scene.view_projection != this->image_view || settings.soft != this->image_soft;
  this->context.draw_cost.view_changed = view_changed;
  if (view_changed) {
    this->image_ready = false;
    this->image_view = scene.view_projection;
    this->image_soft = settings.soft;
  }
}

SoftDraw WebGPURenderer::choose_soft_draw(int height, const SpriteShape &shape) const {
  const glm::mat4 view = this->camera.get_view_matrix();
  const float projection_scale = this->camera.get_projection_matrix(1.0f)[1][1];
  const auto tiny_at = [&](const glm::vec3 &corner) {
    const float distance = -(view * glm::vec4(corner * this->gridlen, 1.0f)).z;
    const float diameter = shape.radius * projection_scale * static_cast<float>(height) / distance;
    return distance > 0.0f && diameter < TINY_SPRITE_MARGIN * shape.min_point_size;
  };
  bool all_tiny = true;
  for (int i = 0; i < 8; ++i) {
    all_tiny &= tiny_at({i & 1, i >> 1 & 1, i >> 2});
  }
  if (all_tiny) {
    return SoftDraw::Points;
  }
  return tiny_at(glm::vec3(0.5f)) ? SoftDraw::PointsAndTriangles : SoftDraw::Triangles;
}

void WebGPURenderer::draw_points(const wgpu::RenderPassEncoder &pass, const wgpu::RenderPipeline &pipeline) {
  pass.SetPipeline(pipeline);
  pass.SetBindGroup(0, this->gpu.scene_group);
  pass.SetVertexBuffer(0, this->gpu.particles);
  pass.Draw(this->numbods);
}

void WebGPURenderer::draw_sprites(const wgpu::RenderPassEncoder &pass) {
  if (this->soft_draw != SoftDraw::Triangles) {
    this->draw_points(pass, this->gpu.soft_tiny_pipeline);
  }
  if (this->soft_draw == SoftDraw::Points) {
    return;
  }
  pass.SetPipeline(this->soft_draw == SoftDraw::Triangles ? this->gpu.soft_pipeline : this->gpu.soft_large_pipeline);
  pass.SetBindGroup(0, this->gpu.scene_group);
  pass.SetBindGroup(1, this->gpu.particles_group);
  pass.Draw(3 * this->numbods);
}

void WebGPURenderer::accumulate_particles(bool soft) {
  wgpu::RenderPassColorAttachment color{};
  color.view = this->gpu.accum_view;
  color.loadOp = wgpu::LoadOp::Clear;
  color.storeOp = wgpu::StoreOp::Store;
  const std::optional<wgpu::PassTimestampWrites> times = this->timer.time_pass(DRAW_IMAGE);
  wgpu::RenderPassDescriptor descriptor{};
  descriptor.timestampWrites = times ? &*times : nullptr;
  descriptor.colorAttachmentCount = 1;
  descriptor.colorAttachments = &color;
  const wgpu::RenderPassEncoder pass = this->context.encoder.BeginRenderPass(&descriptor);
  if (soft) {
    this->draw_sprites(pass);
  } else {
    this->draw_points(pass, this->gpu.sharp_pipeline);
  }
  pass.End();
}

wgpu::RenderPassEncoder WebGPURenderer::begin_frame_pass() {
  const wgpu::RenderPassColorAttachment color = this->context.frame_attachment();
  wgpu::RenderPassDepthStencilAttachment depth{};
  depth.view = this->gpu.depth_view;
  depth.depthLoadOp = wgpu::LoadOp::Clear;
  depth.depthStoreOp = wgpu::StoreOp::Discard;
  depth.depthClearValue = 1.0f;
  const std::optional<wgpu::PassTimestampWrites> times = this->timer.time_pass(DRAW_OTHER);
  wgpu::RenderPassDescriptor descriptor{};
  descriptor.timestampWrites = times ? &*times : nullptr;
  descriptor.colorAttachmentCount = 1;
  descriptor.colorAttachments = &color;
  descriptor.depthStencilAttachment = &depth;
  return this->context.encoder.BeginRenderPass(&descriptor);
}

void WebGPURenderer::draw_triad(const wgpu::RenderPassEncoder &pass, int height) {
  const float size = std::floor(TRIAD_SIZE * this->context.pixel_density);
  pass.SetViewport(0.0f, static_cast<float>(height) - size, size, size, 0.0f, 1.0f);
  pass.SetPipeline(this->gpu.triad_pipeline);
  pass.SetBindGroup(0, this->gpu.scene_group);
  pass.SetVertexBuffer(0, this->gpu.triad);
  pass.Draw(TRIAD_VERTEX_COUNT);
}

void WebGPURenderer::update_draw_cost() {
  for (const std::vector<PassTime> &frame : this->timer.collect()) {
    double image = 0.0;
    double end = 0.0;
    for (const PassTime &pass : frame) {
      end = std::max(end, pass.end_ms);
      if (pass.tag == DRAW_IMAGE) {
        image = pass.milliseconds();
        this->context.draw_cost.image_ms = image;
      }
    }
    this->context.draw_cost.other_ms = std::max(end - image, 0.0);
  }
}

void WebGPURenderer::display(int width, int height, const DisplaySettings &settings) {
  if (!this->context.encoder || width <= 0 || height <= 0) {
    return;
  }
  this->update_draw_cost();
  if (!settings.glow) {
    this->context.draw_cost.image_ms = 0.0;
  }
  this->resize_targets(width, height);
  this->timer.begin();
  const SpriteShape shape =
      sprite_shape(settings.soft, this->gridlen, static_cast<int>(this->numbods));
  this->write_scene(width, height, settings, shape);

  if (settings.glow) {
    if (!this->reuse_image || !this->image_ready) {
      this->accumulate_particles(settings.soft);
      this->image_ready = true;
    }
  } else {
    const wgpu::RenderPassEncoder points = this->begin_frame_pass();
    this->draw_points(points, this->gpu.points_pipeline);
    points.End();
  }

  const wgpu::RenderPassEncoder pass = this->begin_frame_pass();
  if (settings.glow) {
    pass.SetPipeline(this->gpu.tonemap_pipeline);
    pass.SetBindGroup(0, this->gpu.scene_group);
    pass.SetBindGroup(1, this->gpu.accum_group);
    pass.Draw(3);
  }
  this->draw_triad(pass, height);
  pass.End();
  this->timer.resolve(this->context.encoder);
}
