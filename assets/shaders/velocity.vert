#version 460 core
// Velocity pass vertex shader (9.310): screen-space motion of every
// vertex, currUV - prevUV, from the CURRENT and PREVIOUS object models
// against the UNJITTERED current/previous view-projections (jitter must
// never leak into velocity, or static objects would appear to move).
layout(location = 0) in vec3 a_Position;

uniform mat4 u_Model;
uniform mat4 u_PrevModel;
uniform mat4 u_CurrViewProj; // unjittered
uniform mat4 u_PrevViewProj; // unjittered

out vec2 v_Velocity;

vec2 ToUv(vec4 clip) {
    float w = clip.w;
    if (abs(w) < 1e-6) return vec2(0.0);
    return clip.xy / w * 0.5 + 0.5;
}

void main() {
    vec4 currClip = u_CurrViewProj * (u_Model * vec4(a_Position, 1.0));
    vec4 prevClip = u_PrevViewProj * (u_PrevModel * vec4(a_Position, 1.0));
    v_Velocity = ToUv(currClip) - ToUv(prevClip);
    gl_Position = currClip;
}
