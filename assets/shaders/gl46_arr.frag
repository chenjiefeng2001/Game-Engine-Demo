#version 460 core
// GL46 texture-array probe fragment (9.249, G10): samples layer 0 of
// the bound sampler2DArray and republishes its red channel.
layout(binding = 0) uniform sampler2DArray u_tex;
// No explicit location: the vertex stage's v_uv output has none either.
// Mesa rejects a mixed pair ("fragment shader input with explicit location
// has no matching output"), NVIDIA accepts it.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    float v = texture(u_tex, vec3(v_uv, 0.0)).r;
    o_color = vec4(v, v, v, 1.0);
}
