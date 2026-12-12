#version 460 core

// VP3 production 3D Object-ID vertex shader.
// Only the mesh position attribute and MVP transform are required so the ID
// pass rasterizes the same geometry as the color pass. Skinning is gated:
// RenderObjectIds enables it only for objects whose current pose the
// color pass also draws, keeping pick footprints aligned with pixels.
layout(location = 0) in vec3 aPos;
layout(location = 4) in ivec4 a_BoneIndices;
layout(location = 5) in vec4 a_BoneWeights;

uniform mat4 u_MVP;
uniform int u_SkinningEnabled = 0;
uniform mat4 u_BoneMatrices[64];

void main() {
    vec3 pos = aPos;
    if (u_SkinningEnabled != 0) {
        float ws = a_BoneWeights.x + a_BoneWeights.y +
                   a_BoneWeights.z + a_BoneWeights.w;
        vec4 wts = ws > 0.0 ? a_BoneWeights / ws : vec4(1.0, 0.0, 0.0, 0.0);
        mat4 skin = u_BoneMatrices[a_BoneIndices.x] * wts.x
                  + u_BoneMatrices[a_BoneIndices.y] * wts.y
                  + u_BoneMatrices[a_BoneIndices.z] * wts.z
                  + u_BoneMatrices[a_BoneIndices.w] * wts.w;
        pos = (skin * vec4(aPos, 1.0)).xyz;
    }
    gl_Position = u_MVP * vec4(pos, 1.0);
}
