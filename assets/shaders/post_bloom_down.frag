#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Source;
in vec2 v_UV;
uniform vec2 u_TexelSize;
void main() {
    vec2 size = u_TexelSize;
    vec3 s00 = texture(u_Source, v_UV + vec2(-1, -1) * size).rgb;
    vec3 s01 = texture(u_Source, v_UV + vec2(-1,  1) * size).rgb;
    vec3 s10 = texture(u_Source, v_UV + vec2( 1, -1) * size).rgb;
    vec3 s11 = texture(u_Source, v_UV + vec2( 1,  1) * size).rgb;
    FragColor = vec4((s00 + s01 + s10 + s11) * 0.25, 1.0);
}
