#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_SceneColor;
layout(binding = 1) uniform sampler2D u_Bloom;
in vec2 v_UV;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
void main() {
    vec3 scene = texture(u_SceneColor, v_UV).rgb;
    vec3 bloom = texture(u_Bloom, v_UV).rgb;
    FragColor = vec4(scene + bloom * bloomIntensity, 1.0);
}
