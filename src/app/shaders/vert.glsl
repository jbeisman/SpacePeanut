#version 330 core

layout(location = 0) in vec3 aPos;

layout(std140) uniform UBO {
    mat4 view;
    mat4 projection;
};

uniform sampler3D densityTexture;
uniform float position_scale;
uniform float sprite_radius;
uniform float viewport_height;
uniform float min_point_size;
uniform float max_point_size;
uniform float max_weight;

flat out float vWeight;
flat out float vDensity;

void main() {
    gl_Position = projection * view * vec4(aPos * position_scale, 1.0);
    float diameter = sprite_radius * projection[1][1] * viewport_height / max(gl_Position.w, 0.0001);
    gl_PointSize = clamp(diameter, min_point_size, max_point_size);
    float coverage = diameter / gl_PointSize;
    vWeight = min(coverage * coverage, max_weight);
    vDensity = textureLod(densityTexture, aPos.zyx, 0.0).r;
}
