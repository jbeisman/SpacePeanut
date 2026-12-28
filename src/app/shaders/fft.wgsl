override GRID: u32;
override AXIS: u32;
override INVERSE: bool;
override LENGTH: u32;
override LINES: u32;
override FIRST_RADIX: u32;
override WORKGROUP_SIZE: u32;

override ROW = GRID / 2 + 1;
override SPAN = LENGTH / 8;

const SQRT_HALF = 0.70710678118654752;

@group(0) @binding(0) var<storage, read_write> grid: array<vec2f>;
@group(0) @binding(1) var<storage, read> roots: array<vec2f>;

var<workgroup> lines: array<vec2f, LENGTH * LINES>;

struct Line {
    start: u32,
    stride: u32,
}

fn find_line(index: u32) -> Line {
    if (AXIS == 0) {
        return Line(index, GRID * ROW);
    }
    if (AXIS == 1) {
        return Line(index / ROW * GRID * ROW + index % ROW, ROW);
    }
    return Line(index * ROW, 1);
}

fn conjugate(a: vec2f) -> vec2f {
    return vec2f(a.x, -a.y);
}

fn multiply(a: vec2f, b: vec2f) -> vec2f {
    return vec2f(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

fn root(index: u32) -> vec2f {
    let w = roots[index];
    return select(w, conjugate(w), INVERSE);
}

fn quarter_turn(a: vec2f) -> vec2f {
    return select(vec2f(a.y, -a.x), vec2f(-a.y, a.x), INVERSE);
}

fn radix4(a: vec2f, b: vec2f, c: vec2f, d: vec2f) -> array<vec2f, 4> {
    let even_sum = a + c;
    let even_difference = a - c;
    let odd_sum = b + d;
    let odd_difference = quarter_turn(b - d);
    return array(even_sum + odd_sum, even_difference + odd_difference,
                 even_sum - odd_sum, even_difference - odd_difference);
}

fn radix8(v: ptr<function, array<vec2f, 8>>) {
    let even = radix4(v[0], v[2], v[4], v[6]);
    let odd = radix4(v[1], v[3], v[5], v[7]);
    let odd1 = SQRT_HALF * (odd[1] + quarter_turn(odd[1]));
    let odd2 = quarter_turn(odd[2]);
    let odd3 = SQRT_HALF * (quarter_turn(odd[3]) - odd[3]);
    v[0] = even[0] + odd[0];
    v[1] = even[1] + odd1;
    v[2] = even[2] + odd2;
    v[3] = even[3] + odd3;
    v[4] = even[0] - odd[0];
    v[5] = even[1] - odd1;
    v[6] = even[2] - odd2;
    v[7] = even[3] - odd3;
}

fn twisted_radix8(v: ptr<function, array<vec2f, 8>>, position: u32, span: u32) {
    let step = position * (GRID / (span * 8));
    for (var i = 1u; i < 8; i++) {
        v[i] = multiply(v[i], root(i * step));
    }
    radix8(v);
}

fn load_shared(v: ptr<function, array<vec2f, 8>>, base: u32, lane: u32) {
    storageBarrier();
    workgroupBarrier();
    for (var i = 0u; i < 8; i++) {
        v[i] = lines[base + lane + i * SPAN];
    }
}

fn first_stage(v: ptr<function, array<vec2f, 8>>, base: u32, lane: u32) {
    if (FIRST_RADIX == 8) {
        radix8(v);
        for (var i = 0u; i < 8; i++) {
            lines[base + lane * 8 + i] = v[i];
        }
    } else if (FIRST_RADIX == 4) {
        for (var i = 0u; i < 2; i++) {
            let turned = radix4(v[i], v[i + 2], v[i + 4], v[i + 6]);
            let start = base + (lane + i * SPAN) * 4;
            lines[start] = turned[0];
            lines[start + 1] = turned[1];
            lines[start + 2] = turned[2];
            lines[start + 3] = turned[3];
        }
    } else {
        for (var i = 0u; i < 4; i++) {
            let start = base + (lane + i * SPAN) * 2;
            lines[start] = v[i] + v[i + 4];
            lines[start + 1] = v[i] - v[i + 4];
        }
    }
}

fn middle_stage(v: ptr<function, array<vec2f, 8>>, base: u32, lane: u32) {
    let position = lane % FIRST_RADIX;
    twisted_radix8(v, position, FIRST_RADIX);
    let start = base + (lane - position) * 8 + position;
    workgroupBarrier();
    for (var i = 0u; i < 8; i++) {
        lines[start + i * FIRST_RADIX] = v[i];
    }
}

fn pack_halves(start: u32, k: u32) -> vec2f {
    let low = grid[start + k];
    let high = grid[start + LENGTH - k];
    if (k == 0) {
        return vec2f(low.x + high.x, low.x - high.x);
    }
    let odd = multiply(low - conjugate(high), root(k));
    return low + conjugate(high) + vec2f(-odd.y, odd.x);
}

fn split_halves(start: u32, base: u32, k: u32) {
    let low = lines[base + k];
    if (k == 0) {
        grid[start] = vec2f(low.x + low.y, 0);
        grid[start + LENGTH] = vec2f(low.x - low.y, 0);
        return;
    }
    let high = conjugate(lines[base + LENGTH - k]);
    let odd = multiply(low - high, root(k));
    grid[start + k] = 0.5 * (low + high + vec2f(odd.y, -odd.x));
}

@compute @workgroup_size(WORKGROUP_SIZE)
fn transform(@builtin(workgroup_id) group: vec3u, @builtin(local_invocation_index) invocation: u32) {
    let slot = invocation / SPAN;
    let lane = invocation % SPAN;
    let base = slot * LENGTH;
    let line = find_line(group.x * LINES + slot);

    var v: array<vec2f, 8>;
    for (var i = 0u; i < 8; i++) {
        let k = lane + i * SPAN;
        if (AXIS == 2 && INVERSE) {
            v[i] = pack_halves(line.start, k);
        } else {
            v[i] = grid[line.start + k * line.stride];
        }
    }

    first_stage(&v, base, lane);
    load_shared(&v, base, lane);
    if (SPAN > FIRST_RADIX) {
        middle_stage(&v, base, lane);
        load_shared(&v, base, lane);
    }
    twisted_radix8(&v, lane, SPAN);

    if (AXIS == 2 && !INVERSE) {
        workgroupBarrier();
        for (var i = 0u; i < 8; i++) {
            lines[base + lane + i * SPAN] = v[i];
        }
        workgroupBarrier();
        for (var i = 0u; i < 8; i++) {
            split_halves(line.start, base, lane + i * SPAN);
        }
    } else {
        for (var i = 0u; i < 8; i++) {
            grid[line.start + (lane + i * SPAN) * line.stride] = v[i];
        }
    }
}
