#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Color;
in vec2 v_UV;
uniform vec2 u_TexelSize;
void main() {
    vec3 color = texture(u_Color, v_UV).rgb;
    float luma = dot(color, vec3(0.299, 0.587, 0.114));
    float lumaL = dot(texture(u_Color, v_UV + vec2(-1, 0) * u_TexelSize).rgb, vec3(0.299, 0.587, 0.114));
    float lumaR = dot(texture(u_Color, v_UV + vec2( 1, 0) * u_TexelSize).rgb, vec3(0.299, 0.587, 0.114));
    float lumaU = dot(texture(u_Color, v_UV + vec2(0, -1) * u_TexelSize).rgb, vec3(0.299, 0.587, 0.114));
    float lumaD = dot(texture(u_Color, v_UV + vec2(0,  1) * u_TexelSize).rgb, vec3(0.299, 0.587, 0.114));
    float edge = max(abs(luma - lumaL), max(abs(luma - lumaR), max(abs(luma - lumaU), abs(luma - lumaD))));
    float blend = smoothstep(0.1, 0.3, edge);
    vec3 avg = (texture(u_Color, v_UV + vec2(-1, -1) * u_TexelSize).rgb +
                texture(u_Color, v_UV + vec2( 1, -1) * u_TexelSize).rgb +
                texture(u_Color, v_UV + vec2(-1,  1) * u_TexelSize).rgb +
                texture(u_Color, v_UV + vec2( 1,  1) * u_TexelSize).rgb) * 0.25;
    FragColor = vec4(mix(color, avg, blend), 1.0);
}
