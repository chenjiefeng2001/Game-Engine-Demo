#version 460 core
// SPIR-V probe vertex shader (9.288): fullscreen triangle from gl_VertexID.
// Compile for OpenGL semantics (ARB_gl_spirv):
//   glslangValidator -G -o spirv_probe.vert.spv spirv_probe.vert
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
