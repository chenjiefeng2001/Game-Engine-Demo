#version 450
// Vulkan graphics probe vertex shader (9.290): fullscreen triangle.
// Vulkan GLSL exposes gl_VertexIndex (not gl_VertexID).
//   glslangValidator -V -o vk_test.vert.spv vk_test.vert
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
