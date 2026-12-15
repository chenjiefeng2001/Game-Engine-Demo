#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_HDRColor;
in vec2 v_UV;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
vec3 ACESFilm(vec3 x) {
    float a = 2.51; float b = 0.03;
    float c = 2.43; float d = 0.59; float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
void main() {
    vec3 hdr = texture(u_HDRColor, v_UV).rgb;
    hdr *= exposure;
    vec3 color = ACESFilm(hdr);
    color = pow(color, vec3(1.0 / gamma));
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(vec3(luma), color, saturation);
    color = (color - 0.5) * contrast + 0.5;
    color += brightness - 1.0;
    FragColor = vec4(color, 1.0);
}
