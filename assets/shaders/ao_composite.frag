#version 460 core
// Fullscreen composite for the Cavity/AO post pass.
//
// The caller chooses the blend state: GL_ZERO / GL_SRC_COLOR multiplies the
// already-rendered colour by the AO term, while disabled blending replaces the
// colour with the AO buffer for the AO debug channel.
in vec2 vUv;
out vec4 FragColor;

uniform sampler2D u_AOTex;

void main() {
    float ao = texture(u_AOTex, vUv).r;
    FragColor = vec4(vec3(ao), 1.0);
}
