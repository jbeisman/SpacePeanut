struct Scene {
    view_projection: mat4x4f,
    triad_view_projection: mat4x4f,
    viewport: vec2f,
    projection_scale: f32,
    position_scale: f32,
    sprite_radius: f32,
    sprite_falloff: f32,
    min_point_size: f32,
    max_point_size: f32,
    max_weight: f32,
    column_scale: f32,
    exposure: f32,
    log_scale: u32,
    density_sum_scale: f32,
    tiny_sprite_area: f32,
}

struct DensityLimits {
    log_min: f32,
    log_max: f32,
    linear_min: f32,
    linear_max: f32,
}

@group(0) @binding(0) var<uniform> scene: Scene;
@group(0) @binding(1) var palette_texture: texture_2d<f32>;
@group(0) @binding(2) var palette_sampler: sampler;
@group(0) @binding(3) var<uniform> limits: DensityLimits;
@group(1) @binding(0) var accum_texture: texture_2d<f32>;
@group(1) @binding(0) var<storage, read> packed_particles: array<vec2u>;

@group(0) @binding(0) var density_texture: texture_3d<f32>;
@group(0) @binding(1) var density_sampler: sampler;
@group(0) @binding(2) var<storage, read_write> particles: array<vec2u>;

override SKIP_TINY_SPRITES: bool = false;

const WHITE_POINT = 64.0;
const MAX_HALF = 65504.0;
const WORKGROUP_SIZE = 256;
const ONE_PIXEL_SPRITE = 0.5;
const OUTSIDE_CLIP = vec4f(0.0, 0.0, 2.0, 1.0);
const SPRITE_CORNERS = array(vec2f(0.0, 2.0), vec2f(-1.7320508, -1.0), vec2f(1.7320508, -1.0));

fn unpack_position(particle: vec2u) -> vec3f {
    return vec3f(unpack2x16unorm(particle.x), unpack2x16unorm(particle.y).x);
}

@compute @workgroup_size(WORKGROUP_SIZE)
fn sample_density(@builtin(global_invocation_id) id: vec3u, @builtin(num_workgroups) groups: vec3u) {
    let index = id.y * groups.x * WORKGROUP_SIZE + id.x;
    if (index >= arrayLength(&particles)) {
        return;
    }
    let particle = particles[index];
    let density = textureSampleLevel(density_texture, density_sampler, unpack_position(particle).zyx, 0.0).r;
    particles[index].y = (particle.y & 0xffff) | (pack2x16float(vec2f(min(density, MAX_HALF), 0.0)) << 16);
}

fn scaled(value: f32) -> f32 {
    return select(value, log(max(value, 0.0001)), scene.log_scale != 0);
}

fn palette_color(density: f32) -> vec3f {
    let value = scaled(density);
    let low = scaled(select(limits.linear_min, limits.log_min, scene.log_scale != 0));
    let range = scaled(select(limits.linear_max, limits.log_max, scene.log_scale != 0)) - low;
    var normalized = select(0.0, 1.0, value > low);
    if (range > 0.0) {
        normalized = clamp((value - low) / range, 0.0, 1.0);
    }
    let size = f32(textureDimensions(palette_texture).x);
    let coordinate = (normalized * (size - 1.0) + 0.5) / size;
    return textureSampleLevel(palette_texture, palette_sampler, vec2f(coordinate, 0.5), 0.0).rgb;
}

struct PointVertex {
    @builtin(position) clip: vec4f,
    @location(0) @interpolate(flat, either) density: f32,
}

@vertex
fn vs_points(@location(0) position: vec3f, @location(1) density: f32) -> PointVertex {
    var out: PointVertex;
    out.clip = scene.view_projection * vec4f(position * scene.position_scale, 1.0);
    out.density = density;
    return out;
}

@fragment
fn fs_points(in: PointVertex) -> @location(0) vec4f {
    return vec4f(palette_color(in.density), 1.0);
}

struct Sprite {
    clip: vec4f,
    size: f32,
    weight: f32,
    tiny: bool,
}

fn make_sprite(position: vec3f) -> Sprite {
    var sprite: Sprite;
    sprite.clip = scene.view_projection * vec4f(position * scene.position_scale, 1.0);
    let diameter = scene.sprite_radius * scene.projection_scale * scene.viewport.y / max(sprite.clip.w, 0.0001);
    sprite.size = clamp(diameter, scene.min_point_size, scene.max_point_size);
    sprite.tiny = diameter < scene.min_point_size;
    let coverage = diameter / sprite.size;
    sprite.weight = min(coverage * coverage, scene.max_weight);
    return sprite;
}

fn accumulated_sample(density: f32, weight: f32) -> vec2f {
    return vec2f(weight, weight * density * scene.density_sum_scale);
}

struct SharpVertex {
    @builtin(position) clip: vec4f,
    @location(0) @interpolate(flat, either) accumulated: vec2f,
}

@vertex
fn vs_sharp(@location(0) position: vec3f, @location(1) density: f32) -> SharpVertex {
    let sprite = make_sprite(position);
    var out: SharpVertex;
    out.clip = sprite.clip;
    out.accumulated = accumulated_sample(density, sprite.weight);
    return out;
}

@fragment
fn fs_sharp(in: SharpVertex) -> @location(0) vec2f {
    return in.accumulated;
}

fn shrink_to_pixel(sprite: Sprite) -> Sprite {
    let half_viewport = 0.5 * scene.viewport;
    let pixel = floor((sprite.clip.xy / sprite.clip.w + 1.0) * half_viewport) + 0.5;
    var out = sprite;
    out.clip = vec4f((pixel / half_viewport - 1.0) * sprite.clip.w, sprite.clip.zw);
    out.size = ONE_PIXEL_SPRITE;
    out.weight *= scene.tiny_sprite_area;
    return out;
}

@vertex
fn vs_tiny(@location(0) position: vec3f, @location(1) density: f32) -> SharpVertex {
    let sprite = make_sprite(position);
    let point = shrink_to_pixel(sprite);
    var out: SharpVertex;
    out.clip = select(OUTSIDE_CLIP, point.clip, sprite.tiny);
    out.accumulated = accumulated_sample(density, point.weight);
    return out;
}

struct SoftVertex {
    @builtin(position) clip: vec4f,
    @location(0) offset: vec2f,
    @location(1) @interpolate(flat, either) accumulated: vec2f,
}

@vertex
fn vs_soft(@builtin(vertex_index) vertex: u32) -> SoftVertex {
    let particle = packed_particles[vertex / 3];
    let density = unpack2x16float(particle.y).y;
    var sprite = make_sprite(unpack_position(particle));
    if (sprite.tiny) {
        sprite = shrink_to_pixel(sprite);
    }
    let corner = SPRITE_CORNERS[vertex % 3];
    var out: SoftVertex;
    if (sprite.tiny && SKIP_TINY_SPRITES) {
        out.clip = OUTSIDE_CLIP;
        return out;
    }
    out.clip = sprite.clip;
    out.clip += vec4f(corner * sprite.size / scene.viewport * sprite.clip.w, 0.0, 0.0);
    out.offset = select(corner, vec2f(0.0), sprite.tiny);
    out.accumulated = accumulated_sample(density, sprite.weight);
    return out;
}

@fragment
fn fs_soft(in: SoftVertex) -> @location(0) vec2f {
    let r2 = dot(in.offset, in.offset);
    if (r2 > 1.0) {
        discard;
    }
    return in.accumulated * exp(-scene.sprite_falloff * r2);
}

@vertex
fn vs_fullscreen(@builtin(vertex_index) vertex: u32) -> @builtin(position) vec4f {
    let corner = vec2f(f32((vertex << 1) & 2), f32(vertex & 2));
    return vec4f(2.0 * corner - 1.0, 0.0, 1.0);
}

@fragment
fn fs_tonemap(@builtin(position) pixel: vec4f) -> @location(0) vec4f {
    let accumulated = textureLoad(accum_texture, vec2i(pixel.xy), 0).rg;
    if (accumulated.r <= 0.0) {
        discard;
    }
    let color = palette_color(accumulated.g / (accumulated.r * scene.density_sum_scale));
    let column = accumulated.r * scene.column_scale;
    let brightness = min(log(1.0 + scene.exposure * column) / log(1.0 + WHITE_POINT), 1.0);
    return vec4f(color * brightness, brightness);
}

struct TriadVertex {
    @builtin(position) clip: vec4f,
    @location(0) color: vec3f,
}

@vertex
fn vs_triad(@location(0) position: vec3f, @location(1) color: vec3f) -> TriadVertex {
    var out: TriadVertex;
    out.clip = scene.triad_view_projection * vec4f(position, 1.0);
    out.color = color;
    return out;
}

@fragment
fn fs_triad(in: TriadVertex) -> @location(0) vec4f {
    return vec4f(in.color, 1.0);
}
