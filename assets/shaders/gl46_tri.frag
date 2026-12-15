#version 460 core
// GL46 graphics vertex-input probe fragment (9.243, G2).
layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = v_color;
}
