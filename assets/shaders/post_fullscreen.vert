#version 460 core
layout(location = 0) out vec2 v_UV;
void main() {
    // gl_VertexID bit trick (avoids gl_VertexIndex, which NVIDIA
    // desktop GLSL rejects without GL_ARB_shader_draw_parameters).
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_UV = p; // uv = clip*0.5+0.5 with clip = 2p-1 (range 0..2)
}
