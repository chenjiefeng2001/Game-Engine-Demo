#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_SceneColor;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
in vec2 v_UV;
void main() {
    vec3 color = texture(u_SceneColor, v_UV).rgb;
    float luminance = dot(color, vec3(0.2126, 0.7152, 0.0722));
    float amount = clamp(luminance - bloomThreshold, 0.0, 1.0);
    FragColor = vec4(color * amount * bloomIntensity, 1.0);
}
