#version 460 core
// GL46 graphics execution probe vertex shader (9.242): gl_VertexID
// fullscreen triangle consuming no vertex buffers, so the first
// real GL46 Draw path can be pixel-verified without vertex layout.
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_uv = p;
}
