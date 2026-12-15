#version 460 core
layout(location = 0) out float FragColor;
layout(binding = 0) uniform sampler2D u_Depth;
in vec2 v_UV;
uniform float u_FocusDistance;
uniform float u_FocusRange;
void main() {
    float depth = texture(u_Depth, v_UV).r;
    float coc = abs(depth - u_FocusDistance) / u_FocusRange;
    FragColor = clamp(coc, 0.0, 1.0);
}
