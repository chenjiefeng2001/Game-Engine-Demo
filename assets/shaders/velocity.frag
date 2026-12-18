#version 460 core
// Velocity pass fragment shader (9.310): RG holds currUV - prevUV.
// The target is RG16F; BA are written but dropped.
in vec2 v_Velocity;
out vec4 o_Velocity;

void main() {
    o_Velocity = vec4(v_Velocity, 0.0, 1.0);
}
