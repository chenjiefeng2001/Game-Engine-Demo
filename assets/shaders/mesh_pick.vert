#version 460 core

// VP3 production 3D Object-ID vertex shader.
// Only the mesh position attribute and MVP transform are required so the ID
// pass rasterizes the same geometry as the color pass.
layout(location = 0) in vec3 aPos;

uniform mat4 u_MVP;

void main() {
    gl_Position = u_MVP * vec4(aPos, 1.0);
}