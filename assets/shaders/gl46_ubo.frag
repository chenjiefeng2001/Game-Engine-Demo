#version 460 core
// GL46 UBO probe fragment (9.244, G3): color comes from the binding-0
// uniform block, proving SetConstantBuffer range binding end to end.
layout(std140, binding = 0) uniform ProbeBlock {
    vec4 color;
} u_block;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = u_block.color;
}
