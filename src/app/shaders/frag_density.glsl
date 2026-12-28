#version 330 core

flat in float vWeight;
flat in float vDensity;

uniform float sprite_falloff;

out vec2 Accumulated;

void main() {
    vec2 offset = 2.0 * gl_PointCoord - 1.0;
    float r2 = dot(offset, offset);
    if (r2 > 1.0) discard;
    float weight = vWeight * exp(-sprite_falloff * r2);
    Accumulated = vec2(weight, weight * vDensity);
}
