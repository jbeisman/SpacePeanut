override GRID: u32;
override PARTICLE_WORKGROUP: u32;

const MASS_UNIT = 65536u;
const HALF_UNIT = 32768u;
const MAX_FRACTION = 65535u;

struct Settings {
    grid_length: f32,
    cell_half: f32,
    cells_per_length: f32,
    particle_weight: f32,
    gradient_scale: f32,
    potential_factor: f32,
    kick: f32,
    drift: f32,
}

struct ParticleRange {
    first: u32,
    count: u32,
}

struct Cell {
    low: vec3i,
    fraction: vec3f,
}

@group(0) @binding(0) var<uniform> settings: Settings;
@group(0) @binding(1) var<uniform> range: ParticleRange;

@group(0) @binding(2) var<storage, read_write> positions: array<f32>;
@group(0) @binding(3) var<storage, read_write> velocities: array<f32>;
@group(0) @binding(4) var<storage, read> particle_force: array<f32>;

@group(0) @binding(2) var<storage, read> deposit_positions: array<f32>;
@group(0) @binding(3) var<storage, read_write> mass: array<atomic<u32>>;
@group(0) @binding(4) var<storage, read_write> mass_carry: array<atomic<u32>>;

@group(0) @binding(2) var<storage, read_write> mass_bits: array<u32>;
@group(0) @binding(3) var<storage, read> carry_bits: array<u32>;

@group(0) @binding(2) var<storage, read_write> spectrum: array<vec2f>;

@group(0) @binding(2) var<storage, read> potential: array<f32>;
@group(0) @binding(3) var<storage, read_write> grid_force: array<f32>;

fn padded_index(cell: vec3u) -> u32 {
    return (cell.x * GRID + cell.y) * (GRID + 2) + cell.z;
}

fn force_index(cell: vec3u) -> u32 {
    return ((cell.x * GRID + cell.y) * GRID + cell.z) * 3;
}

fn wrap_cell(cell: vec3i) -> vec3u {
    return vec3u(cell) & vec3u(GRID - 1);
}

fn find_cell(position: vec3f) -> Cell {
    let scaled = (position - settings.cell_half) * settings.cells_per_length;
    let low = floor(scaled);
    return Cell(vec3i(low), clamp(scaled - low, vec3f(0), vec3f(1)));
}

fn interpolate_force(position: vec3f) -> vec3f {
    let cell = find_cell(position);
    var total = vec3f(0);
    for (var corner = 0u; corner < 8; corner++) {
        let offset = vec3u(corner >> 2, corner >> 1, corner) & vec3u(1);
        let weights = select(1 - cell.fraction, cell.fraction, offset == vec3u(1));
        let index = force_index(wrap_cell(cell.low + vec3i(offset)));
        let force = vec3f(particle_force[index], particle_force[index + 1], particle_force[index + 2]);
        total += weights.x * weights.y * weights.z * force;
    }
    return total;
}

fn wrap_position(position: vec3f) -> vec3f {
    let wrapped = position - settings.grid_length * floor(position / settings.grid_length);
    return select(position, wrapped, (position < vec3f(0)) | (position >= vec3f(settings.grid_length)));
}

@compute @workgroup_size(PARTICLE_WORKGROUP)
fn kick_drift(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= range.count) {
        return;
    }
    let index = (range.first + id.x) * 3;
    var position = vec3f(positions[index], positions[index + 1], positions[index + 2]);
    var velocity = vec3f(velocities[index], velocities[index + 1], velocities[index + 2]);
    velocity += interpolate_force(position) * settings.kick;
    position = wrap_position(position + velocity * settings.drift);
    velocities[index] = velocity.x;
    velocities[index + 1] = velocity.y;
    velocities[index + 2] = velocity.z;
    positions[index] = position.x;
    positions[index + 1] = position.y;
    positions[index + 2] = position.z;
}

fn split_mass(amount: u32, fraction: u32) -> vec2u {
    let upper = (amount * fraction + HALF_UNIT) >> 16;
    return vec2u(amount - upper, upper);
}

fn add_mass(cell: vec3i, amount: u32) {
    if (amount == 0) {
        return;
    }
    let index = padded_index(wrap_cell(cell));
    let previous = atomicAdd(&mass[index], amount);
    if (previous + amount < previous) {
        atomicAdd(&mass_carry[index], 1);
    }
}

@compute @workgroup_size(PARTICLE_WORKGROUP)
fn deposit(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= range.count) {
        return;
    }
    let index = (range.first + id.x) * 3;
    let cell = find_cell(vec3f(deposit_positions[index], deposit_positions[index + 1], deposit_positions[index + 2]));
    let fraction = min(vec3u(cell.fraction * f32(MASS_UNIT) + 0.5), vec3u(MAX_FRACTION));
    let planes = split_mass(MASS_UNIT, fraction.x);
    for (var x = 0u; x < 2; x++) {
        let rows = split_mass(planes[x], fraction.y);
        for (var y = 0u; y < 2; y++) {
            let cells = split_mass(rows[y], fraction.z);
            add_mass(cell.low + vec3i(vec3u(x, y, 0)), cells.x);
            add_mass(cell.low + vec3i(vec3u(x, y, 1)), cells.y);
        }
    }
}

@compute @workgroup_size(32, 2)
fn convert_mass(@builtin(global_invocation_id) id: vec3u) {
    let index = padded_index(id.zyx);
    let particles = f32(carry_bits[index]) * f32(MASS_UNIT) + f32(mass_bits[index]) / f32(MASS_UNIT);
    mass_bits[index] = bitcast<u32>(particles * settings.particle_weight);
}

fn wave_number(index: u32) -> f32 {
    return select(f32(index) - f32(GRID), f32(index), index <= GRID / 2);
}

@compute @workgroup_size(32, 2)
fn solve_poisson(@builtin(global_invocation_id) id: vec3u) {
    if (id.x > GRID / 2) {
        return;
    }
    let wave = vec3f(wave_number(id.z), wave_number(id.y), f32(id.x));
    let squared = dot(wave, wave);
    let index = (id.z * GRID + id.y) * (GRID / 2 + 1) + id.x;
    if (squared == 0) {
        spectrum[index] = vec2f(0);
    } else {
        spectrum[index] *= settings.potential_factor / squared;
    }
}

fn potential_at(cell: vec3i) -> f32 {
    return potential[padded_index(wrap_cell(cell))];
}

fn gradient(cell: vec3i, axis: vec3i) -> f32 {
    return settings.gradient_scale * (potential_at(cell - 2 * axis) - 8 * potential_at(cell - axis)
        + 8 * potential_at(cell + axis) - potential_at(cell + 2 * axis));
}

@compute @workgroup_size(32, 2)
fn compute_force(@builtin(global_invocation_id) id: vec3u) {
    let cell = vec3i(id.zyx);
    let index = force_index(id.zyx);
    grid_force[index] = gradient(cell, vec3i(1, 0, 0));
    grid_force[index + 1] = gradient(cell, vec3i(0, 1, 0));
    grid_force[index + 2] = gradient(cell, vec3i(0, 0, 1));
}
