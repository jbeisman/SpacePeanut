#version 330 core

uniform sampler2D accumTexture;
uniform sampler1D colorMapTexture;
uniform float density_min;
uniform float density_max;
uniform bool log_scale;
uniform float column_scale;
uniform float exposure;

out vec4 FragColor;

const float WHITE_POINT = 64.0;

float scaled(float value) {
    return log_scale ? log(max(value, 0.0001)) : value;
}

void main() {
    vec2 accumulated = texelFetch(accumTexture, ivec2(gl_FragCoord.xy), 0).rg;
    if (accumulated.r <= 0.0) discard;

    float density = scaled(accumulated.g / accumulated.r);
    float densityMin = scaled(density_min);
    float densityRange = scaled(density_max) - densityMin;
    float normalizedDensity = densityRange > 0.0
        ? (density - densityMin) / densityRange
        : float(density > densityMin);
    normalizedDensity = clamp(normalizedDensity, 0.0, 1.0);
    float paletteSize = float(textureSize(colorMapTexture, 0));
    float paletteCoord = (normalizedDensity * (paletteSize - 1.0) + 0.5) / paletteSize;
    vec3 color = texture(colorMapTexture, paletteCoord).rgb;

    float column = accumulated.r * column_scale;
    float brightness = min(log(1.0 + exposure * column) / log(1.0 + WHITE_POINT), 1.0);
    FragColor = vec4(color * brightness, brightness);
}
