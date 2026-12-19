#version 460 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aTangent;
layout(location = 4) in ivec4 a_BoneIndices;
layout(location = 5) in vec4 a_BoneWeights;
layout(location = 6) in vec3 a_Morph0;
layout(location = 7) in vec3 a_Morph1;
layout(location = 8) in vec3 a_Morph2;
layout(location = 9) in vec3 a_Morph3;

uniform mat4 u_MVP;
// Per-instance depth draws (9.329): MeshRenderer binds model matrices at
// binding 6 for shadow/prepass batches and supplies the view-projection.
// Non-instanced draws keep u_MVP unchanged.
layout(std430, binding = 6) readonly buffer InstanceModels { mat4 u_InstanceModels[]; };
uniform int u_Instanced = 0;
uniform mat4 u_InstancedViewProj;
uniform int u_SkinningEnabled = 0;
uniform mat4 u_BoneMatrices[128];
uniform int u_MorphCount = 0;
uniform float u_MorphWeights[4];

void main() {
    vec3 pos = aPos;
    if (u_MorphCount > 0) pos += u_MorphWeights[0] * a_Morph0;
    if (u_MorphCount > 1) pos += u_MorphWeights[1] * a_Morph1;
    if (u_MorphCount > 2) pos += u_MorphWeights[2] * a_Morph2;
    if (u_MorphCount > 3) pos += u_MorphWeights[3] * a_Morph3;
    if (u_SkinningEnabled != 0) {
        float ws = a_BoneWeights.x + a_BoneWeights.y +
                   a_BoneWeights.z + a_BoneWeights.w;
        vec4 wts = ws > 0.0 ? a_BoneWeights / ws : vec4(1.0, 0.0, 0.0, 0.0);
        mat4 skin = u_BoneMatrices[a_BoneIndices.x] * wts.x
                  + u_BoneMatrices[a_BoneIndices.y] * wts.y
                  + u_BoneMatrices[a_BoneIndices.z] * wts.z
                  + u_BoneMatrices[a_BoneIndices.w] * wts.w;
        pos = (skin * vec4(pos, 1.0)).xyz;
    }
    gl_Position = (u_Instanced != 0)
        ? u_InstancedViewProj * u_InstanceModels[gl_InstanceID] * vec4(pos, 1.0)
        : u_MVP * vec4(pos, 1.0);
}
