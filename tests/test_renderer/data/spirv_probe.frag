#version 460 core
// SPIR-V probe fragment shader (9.288): constant green.
//   glslangValidator -G -o spirv_probe.frag.spv spirv_probe.frag
layout(location = 0) out vec4 FragColor;
void main() {
    FragColor = vec4(0.0, 1.0, 0.0, 1.0);
}
