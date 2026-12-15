#version 460 core
// GL46 graphics execution probe fragment shader (9.242): constant
// color so the first real GL46 Draw can be pixel-verified.
layout(location = 0) out vec4 o_color;
void main() {
    o_color = vec4(1.0, 0.25, 0.0, 1.0);
}
