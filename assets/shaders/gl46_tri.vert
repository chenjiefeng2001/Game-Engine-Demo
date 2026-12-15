#version 460 core
// GL46 graphics vertex-input probe (9.243, G2): interleaved
// position+color attributes consumed through the PSO vertex layout.
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec4 a_color;
out vec4 v_color;
void main() {
    gl_Position = vec4(a_pos, 1.0);
    v_color = a_color;
}
