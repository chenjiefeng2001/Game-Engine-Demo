#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_LowRes;
layout(binding = 1) uniform sampler2D u_HighRes;
in vec2 v_UV;
uniform float u_Intensity;
void main() {
    vec3 low = texture(u_LowRes, v_UV).rgb;
    vec3 high = texture(u_HighRes, v_UV).rgb;
    FragColor = vec4(low + high * u_Intensity, 1.0);
}
