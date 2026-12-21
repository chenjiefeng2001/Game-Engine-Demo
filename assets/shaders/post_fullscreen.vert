#version 460 core
// No explicit location on the varying: Mesa only matches a fragment input
// without an explicit location against a vertex output that also has none.
// With layout(location = 0) here, every post-process program failed to link
// with "fragment shader input `v_UV' has no matching output in the previous
// stage" (reproduced on Mesa 24 and 26; NVIDIA accepts the mixed form).
out vec2 v_UV;
void main() {
    // gl_VertexID bit trick (avoids gl_VertexIndex, which NVIDIA
    // desktop GLSL rejects without GL_ARB_shader_draw_parameters).
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_UV = p; // uv = clip*0.5+0.5 with clip = 2p-1 (range 0..2)
}
