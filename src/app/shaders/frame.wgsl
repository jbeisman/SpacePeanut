override GRID: u32;
override GRID_LENGTH: f32;
override SAMPLE_STRIDE: u32;
override SAMPLE_COUNT: u32;

const BIN_COUNT = 4096u;
const BLOCK_COUNT = 64u;
const BLOCK_BINS = BIN_COUNT / BLOCK_COUNT;
const BIN_SHIFT = 19u;
const BIN_MASK = 0x7ffffu;
const OFFSET_SHIFT = 6u;
const DENSITY_FLOOR = 0.0001;
const FLOOR_UNITS = 4096.0;
const LOG_LOW_FRACTION = 0.01;
const LOG_HIGH_FRACTION = 0.995;
const LINEAR_HIGH_FRACTION = 0.95;
const MAX_HALF = 65504.0;
const PACK_WORKGROUP = 256u;

struct Histogram {
    inverted_minimum: atomic<u32>,
    maximum: atomic<u32>,
    floor_sum: atomic<u32>,
    counts: array<atomic<u32>, BIN_COUNT>,
    offsets: array<atomic<u32>, BIN_COUNT>,
}

struct Limits {
    log_min: f32,
    log_max: f32,
    linear_min: f32,
    linear_max: f32,
}

@group(0) @binding(0) var<storage, read> density: array<f32>;
@group(0) @binding(1) var<storage, read_write> histogram: Histogram;
@group(0) @binding(2) var<storage, read_write> limits: Limits;
@group(0) @binding(3) var<storage, read> positions: array<f32>;
@group(0) @binding(4) var<storage, read_write> packed: array<vec2u>;

var<workgroup> group_inverted_minimum: atomic<u32>;
var<workgroup> group_maximum: atomic<u32>;
var<workgroup> block_sums: array<f32, BLOCK_COUNT>;

fn density_at(cell: vec3u) -> f32 {
    return density[(cell.x * GRID + cell.y) * (GRID + 2) + cell.z];
}

@compute @workgroup_size(8, 8)
fn find_range(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) local: u32) {
    var low = density_at(vec3u(id.xy, 0));
    var high = low;
    for (var z = 1u; z < GRID; z++) {
        let value = density_at(vec3u(id.xy, z));
        low = min(low, value);
        high = max(high, value);
    }
    atomicMax(&group_inverted_minimum, ~bitcast<u32>(max(low, 0.0)));
    atomicMax(&group_maximum, bitcast<u32>(max(high, 0.0)));
    workgroupBarrier();
    if (local == 0) {
        atomicMax(&histogram.inverted_minimum, atomicLoad(&group_inverted_minimum));
        atomicMax(&histogram.maximum, atomicLoad(&group_maximum));
    }
}

@compute @workgroup_size(256)
fn count_density(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= SAMPLE_COUNT) {
        return;
    }
    let index = id.x * SAMPLE_STRIDE;
    let value = density_at(vec3u(index / (GRID * GRID), index / GRID % GRID, index % GRID));
    if (value < DENSITY_FLOOR) {
        atomicAdd(&histogram.floor_sum, u32(max(value, 0.0) / DENSITY_FLOOR * FLOOR_UNITS));
        return;
    }
    let bits = bitcast<u32>(value);
    atomicAdd(&histogram.counts[bits >> BIN_SHIFT], 1);
    atomicAdd(&histogram.offsets[bits >> BIN_SHIFT], (bits & BIN_MASK) >> OFFSET_SHIFT);
}

fn bin_edge(bin: u32) -> f32 {
    return bitcast<f32>(bin << BIN_SHIFT);
}

fn bin_sum(bin: u32) -> f32 {
    let count = atomicLoad(&histogram.counts[bin]);
    var sum = 0.0;
    if (count > 0) {
        let low = bin_edge(bin);
        let width = bin_edge(bin + 1) - low;
        let offset = f32(atomicLoad(&histogram.offsets[bin])) / f32((BIN_MASK + 1) >> OFFSET_SHIFT);
        sum = f32(count) * low + offset * width;
    }
    if (bin == bitcast<u32>(f32(DENSITY_FLOOR)) >> BIN_SHIFT) {
        sum += f32(atomicLoad(&histogram.floor_sum)) * (DENSITY_FLOOR / FLOOR_UNITS);
    }
    return sum;
}

fn percentile(target_sum: f32, maximum: f32) -> f32 {
    var cumulative = 0.0;
    for (var block = 0u; block < BLOCK_COUNT; block++) {
        if (cumulative + block_sums[block] < target_sum) {
            cumulative += block_sums[block];
            continue;
        }
        for (var i = 0u; i < BLOCK_BINS; i++) {
            let bin = block * BLOCK_BINS + i;
            let sum = bin_sum(bin);
            if (sum > 0.0 && cumulative + sum >= target_sum) {
                return mix(bin_edge(bin), bin_edge(bin + 1), (target_sum - cumulative) / sum);
            }
            cumulative += sum;
        }
    }
    return maximum;
}

@compute @workgroup_size(BLOCK_COUNT)
fn find_limits(@builtin(local_invocation_index) local: u32) {
    var sum = 0.0;
    for (var i = 0u; i < BLOCK_BINS; i++) {
        sum += bin_sum(local * BLOCK_BINS + i);
    }
    block_sums[local] = sum;
    workgroupBarrier();
    if (local != 0) {
        return;
    }
    let minimum = bitcast<f32>(~atomicLoad(&histogram.inverted_minimum));
    let maximum = bitcast<f32>(atomicLoad(&histogram.maximum));
    var total = 0.0;
    for (var block = 0u; block < BLOCK_COUNT; block++) {
        total += block_sums[block];
    }
    if (total <= 0.0) {
        limits = Limits(minimum, maximum, minimum, maximum);
        return;
    }
    limits = Limits(
        percentile(LOG_LOW_FRACTION * total, maximum),
        percentile(LOG_HIGH_FRACTION * total, maximum),
        minimum,
        min(percentile(LINEAR_HIGH_FRACTION * total, maximum), maximum));
}

fn sample_density(position: vec3f) -> f32 {
    let scaled = position * f32(GRID) - 0.5;
    let low = floor(scaled);
    let fraction = scaled - low;
    var total = 0.0;
    for (var corner = 0u; corner < 8; corner++) {
        let offset = vec3u(corner >> 2, corner >> 1, corner) & vec3u(1);
        let weights = select(1 - fraction, fraction, offset == vec3u(1));
        let cell = vec3u(vec3i(low) + vec3i(offset)) & vec3u(GRID - 1);
        total += weights.x * weights.y * weights.z * density_at(cell);
    }
    return total;
}

@compute @workgroup_size(PACK_WORKGROUP)
fn pack_particles(@builtin(global_invocation_id) id: vec3u, @builtin(num_workgroups) groups: vec3u) {
    let index = id.y * groups.x * PACK_WORKGROUP + id.x;
    if (index >= arrayLength(&packed)) {
        return;
    }
    let position = vec3f(positions[3 * index], positions[3 * index + 1], positions[3 * index + 2]) / GRID_LENGTH;
    let value = min(sample_density(position), MAX_HALF);
    packed[index] = vec2u(pack2x16unorm(position.xy),
        (pack2x16unorm(vec2f(position.z, 0.0)) & 0xffff) | (pack2x16float(vec2f(value, 0.0)) << 16));
}
