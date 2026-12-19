#version 460 core
layout(location=0)in vec3 aPos;layout(location=1)in vec3 aNormal;
layout(location=2)in vec2 aTexCoord;layout(location=3)in vec4 aTangent;
layout(location=4)in ivec4 a_BoneIndices;layout(location=5)in vec4 a_BoneWeights;
layout(location=6)in vec3 a_Morph0;layout(location=7)in vec3 a_Morph1;
layout(location=8)in vec3 a_Morph2;layout(location=9)in vec3 a_Morph3;
layout(location=10)in vec3 a_MorphN0;layout(location=11)in vec3 a_MorphN1;
layout(location=12)in vec3 a_MorphN2;layout(location=13)in vec3 a_MorphN3;
layout(location=14)in vec4 a_VertexColor;
layout(location=15)in vec4 a_TexCoord12;
uniform mat4 u_Model,u_View,u_Projection,u_NormalMatrix,u_MVP;
uniform mat4 u_LightSpaceMatrix;uniform float u_DisplacementStrength=0;
uniform sampler2D u_HeightMap;uniform bool u_HasHeightMap;
uniform int u_SkinningEnabled=0;
uniform mat4 u_BoneMatrices[128];
uniform int u_MorphCount=0;
uniform float u_MorphWeights[4];
layout(std430, binding=5) readonly buffer MorphTangents { vec4 u_MorphTangentDeltas[]; };
uniform int u_MorphTangentVertexCount=0;
// Per-instance model matrices (9.317): MeshRenderer binds the batch at
// binding 6 and toggles u_Instanced; non-instanced draws keep u_Model/u_MVP.
layout(std430, binding=6) readonly buffer InstanceModels { mat4 u_InstanceModels[]; };
uniform int u_Instanced=0;
out vec3 v_WorldPos,v_ViewPos,v_Normal,v_Tangent,v_Bitangent,v_ViewDir;
out vec2 v_TexCoord;out float v_Displacement;out vec4 v_LightSpacePos;
out vec4 v_VertexColor;out vec2 v_TexCoord2;out vec2 v_TexCoord3;
void main(){
    vec3 morphPos=aPos;
    if(u_MorphCount>0)morphPos+=u_MorphWeights[0]*a_Morph0;
    if(u_MorphCount>1)morphPos+=u_MorphWeights[1]*a_Morph1;
    if(u_MorphCount>2)morphPos+=u_MorphWeights[2]*a_Morph2;
    if(u_MorphCount>3)morphPos+=u_MorphWeights[3]*a_Morph3;
    vec3 morphNormal=aNormal;
    if(u_MorphCount>0)morphNormal+=u_MorphWeights[0]*a_MorphN0;
    if(u_MorphCount>1)morphNormal+=u_MorphWeights[1]*a_MorphN1;
    if(u_MorphCount>2)morphNormal+=u_MorphWeights[2]*a_MorphN2;
    if(u_MorphCount>3)morphNormal+=u_MorphWeights[3]*a_MorphN3;
    vec3 morphTangent=vec3(0.0);
    if(u_MorphTangentVertexCount>0){
        for(int t=0;t<u_MorphCount;++t)
            morphTangent+=u_MorphWeights[t]*u_MorphTangentDeltas[t*u_MorphTangentVertexCount+gl_VertexID].xyz;
    }
    vec3 modelPos=morphPos;
    vec3 modelNormal=morphNormal;
    vec3 modelTangent=aTangent.xyz+morphTangent;
    float tangentSign=aTangent.w<0.0?-1.0:1.0;
    if(u_SkinningEnabled!=0){
        float ws=a_BoneWeights.x+a_BoneWeights.y+a_BoneWeights.z+a_BoneWeights.w;
        vec4 wts=ws>0.0?a_BoneWeights/ws:vec4(1.0,0.0,0.0,0.0);
        mat4 skin=u_BoneMatrices[a_BoneIndices.x]*wts.x
                 +u_BoneMatrices[a_BoneIndices.y]*wts.y
                 +u_BoneMatrices[a_BoneIndices.z]*wts.z
                 +u_BoneMatrices[a_BoneIndices.w]*wts.w;
        modelPos=(skin*vec4(morphPos,1.0)).xyz;
        modelNormal=mat3(skin)*morphNormal;
        modelTangent=mat3(skin)*modelTangent;
    }
    mat4 model = (u_Instanced != 0) ? u_InstanceModels[gl_InstanceID] : u_Model;
    vec4 worldPos = model * vec4(modelPos, 1);
    mat3 normalMat = (u_Instanced != 0)
        ? transpose(inverse(mat3(model))) : mat3(u_NormalMatrix);
    float disp=0;
    if(u_HasHeightMap&&u_DisplacementStrength>0){
        float h=texture(u_HeightMap,aTexCoord).r;
        disp=(h-0.5)*u_DisplacementStrength;
        worldPos.xyz+=normalize(normalMat*modelNormal)*disp;
    }
    v_Displacement=disp;v_WorldPos=worldPos.xyz;v_ViewPos=(u_View*worldPos).xyz;
    v_Normal=normalMat*modelNormal;
    if(length(modelTangent)>0.001){
        v_Tangent=normalize(mat3(model)*modelTangent);
        v_Bitangent=normalize(cross(v_Normal,v_Tangent))*tangentSign;
    }else{v_Tangent=mat3(model)*normalize(cross(modelNormal,vec3(0,0,1)));v_Bitangent=cross(v_Normal,v_Tangent);}
    v_TexCoord=aTexCoord;v_TexCoord2=a_TexCoord12.xy;v_TexCoord3=a_TexCoord12.zw;v_VertexColor=a_VertexColor;v_ViewDir=(u_View*vec4(0,0,0,1)-u_View*worldPos).xyz;
    v_LightSpacePos=u_LightSpaceMatrix*worldPos;
    gl_Position=(u_Instanced != 0)
        ? u_Projection * u_View * worldPos
        : u_MVP * vec4(modelPos, 1);
}
