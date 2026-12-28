#version 330 core

flat in float vWeight;
flat in float vDensity;

out vec2 Accumulated;

void main() {
    Accumulated = vec2(vWeight, vWeight * vDensity);
}
