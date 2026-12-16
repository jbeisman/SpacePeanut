// fragment shader for point data with linear or log-linear color scheme
#version 330 core

in vec3 vPos;

uniform sampler3D densityTexture;
uniform sampler1D colorMapTexture;

uniform vec3 grid_origin;
uniform vec3 grid_size;
uniform float density_min;
uniform float density_max;
uniform bool log_scale;

out vec4 FragColor;

float scaled(float value) {
    return log_scale ? log(max(value, 0.0001)) : value;
}

void main() {

    vec3 texCoord = (vPos - grid_origin) / grid_size;
    float density = scaled(texture(densityTexture, texCoord.zyx).r);
    float densityMin = scaled(density_min);
    float densityMax = scaled(density_max);
    float densityRange = densityMax - densityMin;
    float normalizedDensity = densityRange > 0.0
        ? (density - densityMin) / densityRange
        : float(density > densityMin);
    normalizedDensity = clamp(normalizedDensity, 0.0, 1.0);
    float paletteSize = float(textureSize(colorMapTexture, 0));
    float paletteCoord = (normalizedDensity * (paletteSize - 1.0) + 0.5) / paletteSize;
    vec3 color = texture(colorMapTexture, paletteCoord).rgb;
    FragColor = vec4(color, 1.0);
}
