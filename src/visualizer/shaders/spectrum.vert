// SPDX-License-Identifier: GPL-3.0-only
#version 440

// One corner of a unit box, and the bar it belongs to.
layout(location = 0) in vec3 corner;
layout(location = 1) in float shade;
layout(location = 2) in vec3 bar;    // x, z, height
layout(location = 3) in vec3 color;

layout(location = 0) out vec3 v_color;

layout(std140, binding = 0) uniform Uniforms {
    mat4 mvp;
};

void main()
{
    // Kodi's bars are 0.1 wide and deep.
    v_color = color * shade;
    gl_Position = mvp * vec4(bar.x + corner.x * 0.1, corner.y * bar.z, bar.y + corner.z * 0.1, 1.0);
}
