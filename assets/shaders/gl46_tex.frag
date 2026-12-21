#version 460 core
// GL46 texture probe fragment (9.244, G3): samples the bound texture
// at the center quadrant; with NEAREST filtering the screen center
// resolves to texel (1,1).
layout(binding = 0) uniform sampler2D u_tex;
// No explicit location: the vertex stage's v_uv output has none either.
// Mesa rejects a mixed pair; NVIDIA accepts it.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = texture(u_tex, v_uv * 0.5 + vec2(0.25));
}
