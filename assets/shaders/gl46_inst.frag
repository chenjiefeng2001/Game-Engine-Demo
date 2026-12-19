#version 460 core
// GL46 instanced-draw probe (9.314): instance 0 red, instance 1 green.
in flat int v_Instance;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = v_Instance == 0 ? vec4(1.0, 0.0, 0.0, 1.0)
                             : vec4(0.0, 1.0, 0.0, 1.0);
}
