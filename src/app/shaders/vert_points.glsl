#version 330 core

layout(location = 0) in vec3 aPos;

layout(std140) uniform UBO {
    mat4 view;
    mat4 projection;
};

uniform float position_scale;

out vec3 vPos;

void main() {
    gl_PointSize = 1.0;
    vPos = aPos * position_scale;
    gl_Position = projection * view * vec4(vPos, 1.0);
}
