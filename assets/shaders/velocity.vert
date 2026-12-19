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
// 9.330: instanced velocity reads per-instance current (binding 6) and
// previous (binding 8) models from MeshRenderer batches.
uniform int u_Instanced = 0;
layout(std430, binding = 6) readonly buffer InstanceModels {
    mat4 u_InstanceModels[];
};
layout(std430, binding = 8) readonly buffer PrevInstanceModels {
    mat4 u_PrevInstanceModels[];
};

out vec2 v_Velocity;

vec2 ToUv(vec4 clip) {
    float w = clip.w;
    if (abs(w) < 1e-6) return vec2(0.0);
    return clip.xy / w * 0.5 + 0.5;
}

void main() {
    mat4 model = (u_Instanced != 0)
        ? u_InstanceModels[gl_InstanceID] : u_Model;
    mat4 prevModel = (u_Instanced != 0)
        ? u_PrevInstanceModels[gl_InstanceID] : u_PrevModel;
    vec4 currClip = u_CurrViewProj * (model * vec4(a_Position, 1.0));
    vec4 prevClip = u_PrevViewProj * (prevModel * vec4(a_Position, 1.0));
    v_Velocity = ToUv(currClip) - ToUv(prevClip);
    gl_Position = currClip;
}
