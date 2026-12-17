#version 450
// Vulkan graphics probe fragment shader (9.290): UBO-driven color.
//   glslangValidator -V -o vk_test.frag.spv vk_test.frag
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform Params {
    vec4 color;
} params;
void main() {
    FragColor = params.color;
}
