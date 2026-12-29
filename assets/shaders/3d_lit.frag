#version 460 core
in vec3 v_WorldPos,v_ViewPos,v_Normal,v_Tangent,v_Bitangent,v_ViewDir;
in vec2 v_TexCoord;in float v_Displacement;
in vec4 v_VertexColor;in vec2 v_TexCoord2;in vec2 v_TexCoord3;
out vec4 FragColor;

uniform sampler2D u_Texture;uniform bool u_HasTexture;uniform vec4 u_ObjectColor;
uniform vec2 u_UvOffset=vec2(0.0);uniform vec2 u_UvScale=vec2(1.0);
uniform float u_UvRotation=0.0;uniform vec2 u_UvCenter=vec2(0.0);
uniform vec2 u_NormalUvOffset=vec2(0.0);uniform vec2 u_NormalUvScale=vec2(1.0);
uniform float u_NormalUvRotation=0.0;uniform vec2 u_NormalUvCenter=vec2(0.0);
uniform sampler2D u_MetallicRoughnessMap;uniform bool u_HasMetallicRoughnessMap=false;
uniform int u_MetallicRoughnessUvSet=0;
uniform vec2 u_MrUvOffset=vec2(0.0);uniform vec2 u_MrUvScale=vec2(1.0);
uniform float u_MrUvRotation=0.0;uniform vec2 u_MrUvCenter=vec2(0.0);
uniform sampler2D u_OcclusionMap;uniform bool u_HasOcclusionMap=false;
uniform int u_OcclusionUvSet=0;
uniform vec2 u_OccUvOffset=vec2(0.0);uniform vec2 u_OccUvScale=vec2(1.0);
uniform float u_OccUvRotation=0.0;uniform vec2 u_OccUvCenter=vec2(0.0);
uniform sampler2D u_EmissiveMap;uniform bool u_HasEmissiveMap=false;
uniform int u_EmissiveUvSet=0;
uniform vec2 u_EmissiveUvOffset=vec2(0.0);uniform vec2 u_EmissiveUvScale=vec2(1.0);
uniform float u_EmissiveUvRotation=0.0;uniform vec2 u_EmissiveUvCenter=vec2(0.0);
uniform vec3 u_Emissive=vec3(0.0);
uniform int u_UnlitMaterial=0;
uniform vec3 u_SpecularColor=vec3(1.0);
uniform float u_DielectricF0=0.04;
uniform int u_DoubleSided=0;
uniform sampler2D u_SpecularMap;uniform bool u_HasSpecularMap=false;
uniform int u_SpecularUvSet=0;
uniform vec2 u_SpecUvOffset=vec2(0.0);uniform vec2 u_SpecUvScale=vec2(1.0);
uniform float u_SpecUvRotation=0.0;uniform vec2 u_SpecUvCenter=vec2(0.0);
uniform sampler2D u_SpecularColorMap;uniform bool u_HasSpecularColorMap=false;
uniform int u_SpecularColorUvSet=0;
uniform vec2 u_SpecColorUvOffset=vec2(0.0);uniform vec2 u_SpecColorUvScale=vec2(1.0);
uniform float u_SpecColorUvRotation=0.0;uniform vec2 u_SpecColorUvCenter=vec2(0.0);
uniform float u_ClearcoatFactor=0.0;
uniform float u_ClearcoatRoughnessFactor=0.0;
uniform float u_ClearcoatNormalScale=1.0;
uniform sampler2D u_ClearcoatMap;uniform bool u_HasClearcoatMap=false;
uniform int u_ClearcoatUvSet=0;
uniform vec2 u_ClearcoatUvOffset=vec2(0.0);uniform vec2 u_ClearcoatUvScale=vec2(1.0);
uniform float u_ClearcoatUvRotation=0.0;uniform vec2 u_ClearcoatUvCenter=vec2(0.0);
uniform vec3 u_SheenColor=vec3(0.0);
uniform float u_SheenRoughness=0.0;
uniform sampler2D u_SheenColorMap;uniform bool u_HasSheenColorMap=false;
uniform int u_SheenColorUvSet=0;
uniform vec2 u_SheenColorUvOffset=vec2(0.0);uniform vec2 u_SheenColorUvScale=vec2(1.0);
uniform float u_SheenColorUvRotation=0.0;uniform vec2 u_SheenColorUvCenter=vec2(0.0);
uniform sampler2D u_SheenRoughnessMap;uniform bool u_HasSheenRoughnessMap=false;
uniform int u_SheenRoughnessUvSet=0;
uniform vec2 u_SheenRoughUvOffset=vec2(0.0);uniform vec2 u_SheenRoughUvScale=vec2(1.0);
uniform float u_SheenRoughUvRotation=0.0;uniform vec2 u_SheenRoughUvCenter=vec2(0.0);
uniform float u_AnisotropyStrength=0.0;
uniform vec2 u_AnisotropyRotation=vec2(1.0,0.0);
uniform sampler2D u_AnisotropyMap;uniform bool u_HasAnisotropyMap=false;
uniform int u_AnisotropyUvSet=0;
uniform vec2 u_AnisoUvOffset=vec2(0.0);uniform vec2 u_AnisoUvScale=vec2(1.0);
uniform float u_AnisoUvRotation=0.0;uniform vec2 u_AnisoUvCenter=vec2(0.0);
uniform float u_IridescenceFactor=0.0;
uniform float u_IridescenceIor=1.3;
uniform float u_IridescenceThicknessMin=100.0;
uniform float u_IridescenceThicknessMax=400.0;
uniform sampler2D u_IridescenceMap;uniform bool u_HasIridescenceMap=false;
uniform int u_IridescenceUvSet=0;
uniform vec2 u_IridescenceUvOffset=vec2(0.0);uniform vec2 u_IridescenceUvScale=vec2(1.0);
uniform float u_IridescenceUvRotation=0.0;uniform vec2 u_IridescenceUvCenter=vec2(0.0);
uniform sampler2D u_IridescenceThicknessMap;uniform bool u_HasIridescenceThicknessMap=false;
uniform int u_IridescenceThickUvSet=0;
uniform vec2 u_IridescenceThickUvOffset=vec2(0.0);uniform vec2 u_IridescenceThickUvScale=vec2(1.0);
uniform float u_IridescenceThickUvRotation=0.0;uniform vec2 u_IridescenceThickUvCenter=vec2(0.0);
uniform float u_TransmissionFactor=0.0;
uniform float u_ThicknessFactor=0.0;
uniform vec3 u_AttenuationColor=vec3(1.0);
uniform float u_AttenuationDistance=1e4;
uniform sampler2D u_TransmissionMap;uniform bool u_HasTransmissionMap=false;
uniform int u_TransmissionUvSet=0;
uniform vec2 u_TransUvOffset=vec2(0.0);uniform vec2 u_TransUvScale=vec2(1.0);
uniform float u_TransUvRotation=0.0;uniform vec2 u_TransUvCenter=vec2(0.0);
uniform sampler2D u_ThicknessMap;uniform bool u_HasThicknessMap=false;
uniform int u_ThicknessUvSet=0;
uniform vec2 u_ThickUvOffset=vec2(0.0);uniform vec2 u_ThickUvScale=vec2(1.0);
uniform float u_ThickUvRotation=0.0;uniform vec2 u_ThickUvCenter=vec2(0.0);
uniform sampler2D u_TransmissionFrame;uniform int u_HasTransmissionFrame=0;
uniform vec2 u_ViewportSize=vec2(1.0);
uniform float u_Ior=1.5;
uniform mat4 u_Model;uniform mat4 u_View;uniform mat4 u_Projection;
uniform sampler2D u_ClearcoatRoughnessMap;uniform bool u_HasClearcoatRoughnessMap=false;
uniform int u_ClearcoatRoughnessUvSet=0;
uniform vec2 u_ClearcoatRoughUvOffset=vec2(0.0);uniform vec2 u_ClearcoatRoughUvScale=vec2(1.0);
uniform float u_ClearcoatRoughUvRotation=0.0;uniform vec2 u_ClearcoatRoughUvCenter=vec2(0.0);
uniform sampler2D u_ClearcoatNormalMap;uniform bool u_HasClearcoatNormalMap=false;
uniform int u_ClearcoatNormalUvSet=0;
uniform vec2 u_ClearcoatNormalUvOffset=vec2(0.0);uniform vec2 u_ClearcoatNormalUvScale=vec2(1.0);
uniform float u_ClearcoatNormalUvRotation=0.0;uniform vec2 u_ClearcoatNormalUvCenter=vec2(0.0);
uniform int u_BaseUvSet=0;uniform int u_NormalUvSet=0;
uniform sampler2D u_NormalMap;uniform bool u_HasNormalMap;uniform float u_NormalStrength=1;
uniform sampler2D u_HeightMap;uniform bool u_HasHeightMap;
uniform float u_ParallaxScale=0.05,u_Shininess=32,u_SpecularStrength=0.5;
// Metallic-roughness workflow (E2.1): these two authored factors drive the
// Cook-Torrance BRDF below. u_Shininess is retained for legacy callers but is
// unused by the PBR integrator; the specular view channel keeps its own
// meaning (u_SpecularStrength still scales the dielectric F0).
uniform float u_Roughness=0.5,u_Metallic=0.0;
uniform vec3 u_ViewPos,u_AmbientColor;
// UI-EC EC-05 (v1.26): debug view channel. Values follow Engine::ViewMode.
// Only channels this shader can actually produce are implemented below.
uniform int u_ViewMode=0;
uniform float u_Exposure=1.0;

#define MAX_LIGHTS 4
uniform int u_LightCount;uniform vec3 u_LightPos[MAX_LIGHTS];
uniform vec3 u_LightColor[MAX_LIGHTS];uniform float u_LightIntensity[MAX_LIGHTS];

uniform sampler2DArray u_ShadowMap;uniform mat4 u_LightSpaceMatrix;uniform mat4 u_CascadeVP[4];uniform float u_CascadeSplits[4];uniform int u_CascadeCount=1;
uniform float u_ShadowBias=0.005;uniform bool u_ShadowEnabled=false;
uniform sampler2D u_SSAOMap;uniform bool u_SSAOEnabled=false;uniform float u_SSAOStrength=1;
// E2.3 image-based lighting. When u_HasIBL is false the shader keeps the
// original single ambient term (diffuse only, muted for metals) so a missing
// environment never pretends to reflect.
uniform samplerCube u_IrradianceMap;uniform samplerCube u_PrefilterMap;
uniform sampler2D u_BRDFLUT;uniform bool u_HasIBL=false;
uniform float u_IBLIntensity=1.0;
// v1.50 light probes: nearest baked probe atlas (3x2 tiles of 144 px =
// 128 px face + 8 px gutter per side, faces +X,-X,+Y,-Y,+Z,-Z, atlas
// 432x288) with a mip chain. The gutter continues each face past its
// border so mip filtering never blends a neighbouring face.
// u_ProbeWeight is the per-object smooth falloff over the probe range; 0
// keeps the ambient/IBL terms untouched. Diffuse irradiance samples a
// blurred mip; reflections scale the mip with roughness.
uniform sampler2D u_ProbeMap;
uniform float u_ProbeWeight=0;
uniform bool u_ProbeEnabled=false;
// Second-nearest baked probe (unit 9), blended by relative weight.
uniform sampler2D u_ProbeMap2;
uniform float u_ProbeWeight2=0;
uniform bool u_ProbeEnabled2=false;
// Atlas layout and max sampled mip, supplied from LightProbeAtlasLayout.h so
// gutter size, stride, atlas size and sampling LOD stay in sync.
uniform float u_ProbeInnerSize=128.0;
uniform float u_ProbeGutter=8.0;
uniform float u_ProbeStride=144.0;
uniform vec2 u_ProbeAtlasSize=vec2(432.0,288.0);
uniform float u_ProbeMaxLod=3.0;
vec3 SampleProbeAtlas(sampler2D probeMap, vec3 dir, float lod){
    vec3 ad=abs(dir);
    vec3 f,r,u2;int face;
    if(ad.x>=ad.y&&ad.x>=ad.z){
        face=dir.x>=0.0?0:1;
        f=vec3(dir.x>=0.0?1.0:-1.0,0.0,0.0);
        r=vec3(0.0,0.0,dir.x>=0.0?1.0:-1.0);
        u2=vec3(0.0,1.0,0.0);
    }else if(ad.y>=ad.z){
        face=dir.y>=0.0?2:3;
        f=vec3(0.0,dir.y>=0.0?1.0:-1.0,0.0);
        r=vec3(-1.0,0.0,0.0);
        u2=dir.y>=0.0?vec3(0.0,0.0,-1.0):vec3(0.0,0.0,1.0);
    }else{
        face=dir.z>=0.0?4:5;
        f=vec3(0.0,0.0,dir.z>=0.0?1.0:-1.0);
        r=vec3(dir.z>=0.0?-1.0:1.0,0.0,0.0);
        u2=vec3(0.0,1.0,0.0);
    }
    float denom=max(dot(dir,f),1e-5);
    vec2 ndc=vec2(dot(dir,r),dot(dir,u2))/denom;
    vec2 uv=ndc*0.5+0.5;
    vec2 tilePx=vec2(float(face%3),float(face/3))*u_ProbeStride
        +u_ProbeGutter+uv*u_ProbeInnerSize;
    return textureLod(probeMap,tilePx/u_ProbeAtlasSize,lod).rgb;
}

const float PI=3.14159265358979323846;

vec2 ApplyUvTransform(vec2 uvIn,vec2 off,vec2 scale,float rot,vec2 center){
    float cosR=cos(rot);float sinR=sin(rot);
    vec2 centered=uvIn*scale-center;
    return vec2(centered.x*cosR-centered.y*sinR,centered.x*sinR+centered.y*cosR)+center+off;
}
vec2 ParallaxOffset(sampler2D hm,vec2 uv,vec3 vTS){
    if(!u_HasHeightMap||u_ParallaxScale<=0)return uv;
    float l=mix(32.0,8.0,abs(dot(vec3(0,0,1),vTS)));
    float ld=1/l,cd=0;vec2 duv=vTS.xy*u_ParallaxScale/l;vec2 cuv=uv;
    float h=1-texture(hm,cuv).r;while(cd<h){cuv-=duv;h=1-texture(hm,cuv).r;cd+=ld;}
    vec2 puv=cuv+duv;float ad=h-cd,bd=(1-texture(hm,puv).r)-(cd-ld);
    return mix(cuv,puv,ad/(ad-bd));
}
vec3 GetNormal(vec2 uv){
    if(!u_HasNormalMap)return normalize(v_Normal);
    vec3 n=texture(u_NormalMap,uv).rgb*2-1;n.xy*=u_NormalStrength;n=normalize(n);
    vec3 N=normalize(v_Normal),T=normalize(v_Tangent),B=normalize(v_Bitangent);
    return normalize(mat3(T,B,N)*n);
}
vec3 GetCoatNormal(vec2 uv){
    if(!u_HasClearcoatNormalMap)return normalize(v_Normal);
    vec3 n=texture(u_ClearcoatNormalMap,uv).rgb*2-1;n.xy*=u_ClearcoatNormalScale;n=normalize(n);
    vec3 N=normalize(v_Normal),T=normalize(v_Tangent),B=normalize(v_Bitangent);
    return normalize(mat3(T,B,N)*n);
}
float ShadowPCF(vec3 worldPos,float viewDepth){
    if(!u_ShadowEnabled)return 0;
    int ci=u_CascadeCount-1;if(ci<0)ci=0;
    for(int i=0;i<u_CascadeCount;i++){if(viewDepth<=u_CascadeSplits[i]){ci=i;break;}}
    vec4 lp4=u_CascadeVP[ci]*vec4(worldPos,1.0);
    vec3 p=lp4.xyz/lp4.w*0.5+0.5;
    if(p.x<0||p.x>1||p.y<0||p.y>1||p.z>1)return 0;
    float cur=p.z-u_ShadowBias,s=0;vec2 ts=1.0/textureSize(u_ShadowMap,0).xy;
    for(int x=-1;x<=1;x++)for(int y=-1;y<=1;y++)s+=cur>texture(u_ShadowMap,vec3(p.xy+vec2(x,y)*ts,float(ci))).r?1:0;
    return s/9.0;
}

// Cook-Torrance metallic-roughness BRDF (E2.1). GGX distribution + Smith
// geometry + Schlick Fresnel, evaluated per analytic light.
float DistributionGGX(float NdotH,float roughness){
    float a=roughness*roughness;
    float a2=a*a;
    float d=NdotH*NdotH*(a2-1.0)+1.0;
    return a2/max(PI*d*d,1e-6);
}
float GeometrySchlickGGX(float NdotX,float roughness){
    float r=roughness+1.0;
    float k=(r*r)/8.0;
    return NdotX/max(NdotX*(1.0-k)+k,1e-6);
}
float GeometrySmith(float NdotV,float NdotL,float roughness){
    return GeometrySchlickGGX(NdotV,roughness)*GeometrySchlickGGX(NdotL,roughness);
}
// Charlie sheen (Estevez & Kulla 2017), per three.js r160 / Filament.
float D_Charlie(float roughness,float dotNH){
    float alpha=roughness*roughness;
    float invAlpha=1.0/max(alpha,1e-6);
    float cos2h=dotNH*dotNH;
    float sin2h=max(1.0-cos2h,0.0078125);
    return (2.0+invAlpha)*pow(sin2h,invAlpha*0.5)/(2.0*PI);
}
// Hemisphere-integrated Charlie sheen for IBL (Estevez & Kulla 2017
// curve fit, per three.js r160).
float IBLSheenBRDF(vec3 normal,vec3 viewDir,float roughness){
    float dotNV=clamp(dot(normal,viewDir),0.0,1.0);
    float r2=roughness*roughness;
    float a=roughness<0.25?-339.2*r2+161.4*roughness-25.9:-8.48*r2+14.3*roughness-9.95;
    float b=roughness<0.25?44.0*r2-23.7*roughness+3.26:1.97*r2-3.27*roughness+0.72;
    float DG=exp(a*dotNV+b)+(roughness<0.25?0.0:0.1*(roughness-0.25));
    return clamp(DG/PI,0.0,1.0);
}
float V_Neubelt(float dotNV,float dotNL){
    return clamp(1.0/(4.0*(dotNL+dotNV-dotNL*dotNV)),0.0,1.0);
}
vec3 FresnelSchlick(float cosTheta,vec3 F0){
    return F0+(1.0-F0)*pow(clamp(1.0-cosTheta,0.0,1.0),5.0);
}
vec3 SchlickToF0(vec3 f,float f90,float dotVH){
    float x=clamp(1.0-dotVH,0.0,1.0);
    float x2=x*x;
    float x5=clamp(x*x2*x2,0.0,0.9999);
    return (f-vec3(f90)*x5)/(1.0-x5);
}
vec3 FresnelSchlickRoughness(float cosTheta,vec3 F0,float roughness){
    return F0+(max(vec3(1.0-roughness),F0)-F0)*pow(clamp(1.0-cosTheta,0.0,1.0),5.0);
}
// Thin-film iridescence Fresnel (KHR_materials_iridescence reference:
// Belcour & Barla 2017, analytical spectral integration).
float IorToFresnel0(float transmittedIor,float incidentIor){
    return pow((transmittedIor-incidentIor)/(transmittedIor+incidentIor),2.0);
}
vec3 Fresnel0ToIor(vec3 F0){
    vec3 sqrtF0=sqrt(F0);
    return (vec3(1.0)+sqrtF0)/(vec3(1.0)-sqrtF0);
}
vec3 IridescenceEvalSensitivity(float OPD,vec3 shift){
    float phase=2.0*PI*OPD*1.0e-9;
    vec3 val=vec3(5.4856e-13,4.4201e-13,5.2481e-13);
    vec3 pos=vec3(1.6810e6,1.7953e6,2.2084e6);
    vec3 varr=vec3(4.3278e9,9.3046e9,6.6121e9);
    vec3 xyz=val*sqrt(2.0*PI*varr)*cos(pos*phase+shift)*exp(-varr*phase*phase);
    xyz.x+=9.7470e-14*sqrt(2.0*PI*4.5282e9)*cos(2.2399e6*phase+shift[0])*exp(-4.5282e9*phase*phase);
    xyz/=1.0685e-7;
    mat3 XYZ_TO_REC709=mat3(
         3.2404542,-0.9692660, 0.0556434,
        -1.5371385, 1.8760108,-0.2040259,
        -0.4985314, 0.0415560, 1.0572252);
    return XYZ_TO_REC709*xyz;
}
vec3 IridescentFresnel(float outsideIor,float iridescenceIor,vec3 baseF0,float thickness,float cosTheta1){
    float R0=IorToFresnel0(iridescenceIor,outsideIor);
    float R12=R0+(1.0-R0)*pow(clamp(1.0-cosTheta1,0.0,1.0),5.0);
    float R21=R12;
    float T121=1.0-R12;
    float sinTheta2Sq=pow(outsideIor/iridescenceIor,2.0)*(1.0-pow(cosTheta1,2.0));
    float cosTheta2Sq=1.0-sinTheta2Sq;
    if(cosTheta2Sq<0.0)return vec3(1.0);
    float cosTheta2=sqrt(cosTheta2Sq);
    vec3 baseIor=Fresnel0ToIor(baseF0+0.0001);
    vec3 R1=vec3(IorToFresnel0(baseIor[0],iridescenceIor),
                 IorToFresnel0(baseIor[1],iridescenceIor),
                 IorToFresnel0(baseIor[2],iridescenceIor));
    vec3 R23=FresnelSchlick(cosTheta2,R1);
    float phi12=iridescenceIor<outsideIor?PI:0.0;
    float phi21=PI-phi12;
    vec3 phi23=vec3(lessThan(baseIor,vec3(iridescenceIor)))*PI;
    vec3 phi=vec3(phi21)+phi23;
    float OPD=2.0*iridescenceIor*thickness*cosTheta2;
    vec3 R123=clamp(R21*R23,1e-5,0.9999);
    vec3 r123=sqrt(R123);
    vec3 Rs=(T121*T121)*R23/(vec3(1.0)-R123);
    vec3 I=R12+Rs;
    vec3 Cm=Rs-T121;
    for(int m=1;m<=2;++m){
        Cm*=r123;
        vec3 Sm=2.0*IridescenceEvalSensitivity(float(m)*OPD,float(m)*phi);
        I+=Cm*Sm;
    }
    return max(I,vec3(0.0));
}
vec3 CalcLight(vec3 lP,vec3 lC,float I,vec3 P,vec3 N,vec3 V,vec3 base,
               vec3 F0,float roughness,float metallic,
               float anisoAt,float anisoAb,vec3 anisoT,vec3 anisoB,
               vec3 iridFresnel,float iridescence){
    vec3 L=normalize(lP-P);
    float NdotL=max(dot(N,L),0.0);
    if(NdotL<=0.0)return vec3(0.0);
    vec3 H=normalize(L+V);
    float NdotV=max(dot(N,V),1e-4);
    float NdotH=max(dot(N,H),0.0);
    float VdotH=max(dot(V,H),0.0);
    float d=length(lP-P);
    float atten=1/(1+0.07*d+0.03*d*d);
    float D;float G;
    if(anisoAt!=anisoAb){
        float a2=anisoAt*anisoAb;
        vec3 f=vec3(anisoAb*dot(anisoT,H),anisoAt*dot(anisoB,H),a2*NdotH);
        float w2=a2/max(dot(f,f),1e-6);
        D=a2*w2*w2/PI;
        float gv=NdotL*length(vec3(anisoAt*dot(anisoT,V),anisoAb*dot(anisoB,V),NdotV));
        float gl=NdotV*length(vec3(anisoAt*dot(anisoT,L),anisoAb*dot(anisoB,L),NdotL));
        G=clamp(0.5/max(gv+gl,1e-6),0.0,1.0);
    }else{
        D=DistributionGGX(NdotH,roughness);
        G=GeometrySmith(NdotV,NdotL,roughness);
    }
    vec3 F=FresnelSchlick(VdotH,F0);
    if(iridescence>0.0)F=mix(F,iridFresnel,iridescence);
    vec3 spec=(D*G*F)/max(4.0*NdotV*NdotL,1e-4);
    vec3 kD=(vec3(1.0)-F)*(1.0-metallic);
    vec3 diffuse=kD*base/PI;
    return (diffuse+spec)*lC*I*NdotL*atten;
}

void main(){
    vec3 vTS=normalize(vec3(dot(normalize(u_ViewPos-v_WorldPos),normalize(v_Tangent)),
        dot(normalize(u_ViewPos-v_WorldPos),normalize(v_Bitangent)),
        dot(normalize(u_ViewPos-v_WorldPos),normalize(v_Normal))));
    vec2 texUv=ApplyUvTransform(v_TexCoord,u_UvOffset,u_UvScale,u_UvRotation,u_UvCenter);
    vec2 texUv2=ApplyUvTransform(v_TexCoord2,u_UvOffset,u_UvScale,u_UvRotation,u_UvCenter);
    vec2 texUvS2=ApplyUvTransform(v_TexCoord3,u_UvOffset,u_UvScale,u_UvRotation,u_UvCenter);
    vec2 nrmUv=ApplyUvTransform(v_TexCoord,u_NormalUvOffset,u_NormalUvScale,u_NormalUvRotation,u_NormalUvCenter);
    vec2 nrmUv2=ApplyUvTransform(v_TexCoord2,u_NormalUvOffset,u_NormalUvScale,u_NormalUvRotation,u_NormalUvCenter);
    vec2 nrmUvS2=ApplyUvTransform(v_TexCoord3,u_NormalUvOffset,u_NormalUvScale,u_NormalUvRotation,u_NormalUvCenter);
    vec2 uv=ParallaxOffset(u_HeightMap,texUv,vTS);
    vec2 nrmUvP=ParallaxOffset(u_HeightMap,nrmUv,vTS);
    vec3 N=GetNormal(u_NormalUvSet==2?nrmUvS2:(u_NormalUvSet==1?nrmUv2:nrmUvP));vec3 V=normalize(u_ViewPos-v_WorldPos);
    if(!gl_FrontFacing){
        if(u_DoubleSided==0&&u_ViewMode!=2&&u_ViewMode!=3&&u_ViewMode!=4)discard;
        N=-N;
    }
    vec4 base=u_HasTexture?texture(u_Texture,u_BaseUvSet==2?texUvS2:(u_BaseUvSet==1?texUv2:uv)):u_ObjectColor;
    base*=v_VertexColor;
    float ao=1.0;if(u_SSAOEnabled)ao=mix(1.0,texture(u_SSAOMap,gl_FragCoord.xy/textureSize(u_SSAOMap,0)).r,u_SSAOStrength);
    if(u_HasOcclusionMap){
        vec2 occUv0=ApplyUvTransform(v_TexCoord,u_OccUvOffset,u_OccUvScale,u_OccUvRotation,u_OccUvCenter);
        vec2 occUv1=ApplyUvTransform(v_TexCoord2,u_OccUvOffset,u_OccUvScale,u_OccUvRotation,u_OccUvCenter);
        vec2 occUvS2=ApplyUvTransform(v_TexCoord3,u_OccUvOffset,u_OccUvScale,u_OccUvRotation,u_OccUvCenter);
        ao*=texture(u_OcclusionMap,u_OcclusionUvSet==2?occUvS2:(u_OcclusionUvSet==1?occUv1:occUv0)).r;
    }
    vec3 mrMap=vec3(1.0);
    if(u_HasMetallicRoughnessMap){
        vec2 mrUv0=ApplyUvTransform(v_TexCoord,u_MrUvOffset,u_MrUvScale,u_MrUvRotation,u_MrUvCenter);
        vec2 mrUv1=ApplyUvTransform(v_TexCoord2,u_MrUvOffset,u_MrUvScale,u_MrUvRotation,u_MrUvCenter);
        vec2 mrUvS2=ApplyUvTransform(v_TexCoord3,u_MrUvOffset,u_MrUvScale,u_MrUvRotation,u_MrUvCenter);
        mrMap=texture(u_MetallicRoughnessMap,u_MetallicRoughnessUvSet==2?mrUvS2:(u_MetallicRoughnessUvSet==1?mrUv1:mrUv0)).rgb;
    }
    float roughness=clamp(u_Roughness*mrMap.g,0.045,1.0);
    float metallic=clamp(u_Metallic*mrMap.b,0.0,1.0);
    float transmissionAmount=u_TransmissionFactor;
    if(u_HasTransmissionMap){
        vec2 transUv0=ApplyUvTransform(v_TexCoord,u_TransUvOffset,u_TransUvScale,u_TransUvRotation,u_TransUvCenter);
        vec2 transUv1=ApplyUvTransform(v_TexCoord2,u_TransUvOffset,u_TransUvScale,u_TransUvRotation,u_TransUvCenter);
        vec2 transUvS2=ApplyUvTransform(v_TexCoord3,u_TransUvOffset,u_TransUvScale,u_TransUvRotation,u_TransUvCenter);
        transmissionAmount*=texture(u_TransmissionMap,u_TransmissionUvSet==2?transUvS2:(u_TransmissionUvSet==1?transUv1:transUv0)).r;
    }
    float transThickness=u_ThicknessFactor;
    if(u_HasThicknessMap){
        vec2 thickUv0=ApplyUvTransform(v_TexCoord,u_ThickUvOffset,u_ThickUvScale,u_ThickUvRotation,u_ThickUvCenter);
        vec2 thickUv1=ApplyUvTransform(v_TexCoord2,u_ThickUvOffset,u_ThickUvScale,u_ThickUvRotation,u_ThickUvCenter);
        vec2 thickUvS2=ApplyUvTransform(v_TexCoord3,u_ThickUvOffset,u_ThickUvScale,u_ThickUvRotation,u_ThickUvCenter);
        transThickness*=texture(u_ThicknessMap,u_ThicknessUvSet==2?thickUvS2:(u_ThicknessUvSet==1?thickUv1:thickUv0)).g;
    }
    float anisoStrength=u_AnisotropyStrength;
    vec2 anisoDir=u_AnisotropyRotation;
    if(u_HasAnisotropyMap){
        vec2 anisoUv0=ApplyUvTransform(v_TexCoord,u_AnisoUvOffset,u_AnisoUvScale,u_AnisoUvRotation,u_AnisoUvCenter);
        vec2 anisoUv1=ApplyUvTransform(v_TexCoord2,u_AnisoUvOffset,u_AnisoUvScale,u_AnisoUvRotation,u_AnisoUvCenter);
        vec2 anisoUvS2=ApplyUvTransform(v_TexCoord3,u_AnisoUvOffset,u_AnisoUvScale,u_AnisoUvRotation,u_AnisoUvCenter);
        vec3 anisoTex=texture(u_AnisotropyMap,u_AnisotropyUvSet==2?anisoUvS2:(u_AnisotropyUvSet==1?anisoUv1:anisoUv0)).rgb;
        vec2 rawDir=anisoTex.rg*2.0-vec2(1.0);
        float rawLen=length(rawDir);
        if(rawLen>1e-6){
            vec2 rot=u_AnisotropyRotation;
            anisoDir=mat2(rot.x,rot.y,-rot.y,rot.x)*(rawDir/rawLen);
        }
        anisoStrength*=anisoTex.b;
    }
    vec3 anisoN=normalize(v_Normal);
    vec3 anisoTRaw=normalize(v_Tangent)*anisoDir.x+normalize(v_Bitangent)*anisoDir.y;
    vec3 anisoT=length(anisoTRaw)>1e-6?normalize(anisoTRaw)
        :normalize(cross(anisoN,abs(anisoN.y)<0.9?vec3(0.0,1.0,0.0):vec3(1.0,0.0,0.0)));
    vec3 anisoB=normalize(cross(anisoN,anisoT));
    float anisoAlphaRough=roughness*roughness;
    float anisoAt=mix(anisoAlphaRough,1.0,anisoStrength*anisoStrength);
    float anisoAb=anisoAlphaRough;
    float coatAmount=u_ClearcoatFactor;
    if(u_HasClearcoatMap){
        vec2 coatUv0=ApplyUvTransform(v_TexCoord,u_ClearcoatUvOffset,u_ClearcoatUvScale,u_ClearcoatUvRotation,u_ClearcoatUvCenter);
        vec2 coatUv1=ApplyUvTransform(v_TexCoord2,u_ClearcoatUvOffset,u_ClearcoatUvScale,u_ClearcoatUvRotation,u_ClearcoatUvCenter);
        vec2 coatUvS2=ApplyUvTransform(v_TexCoord3,u_ClearcoatUvOffset,u_ClearcoatUvScale,u_ClearcoatUvRotation,u_ClearcoatUvCenter);
        coatAmount*=texture(u_ClearcoatMap,u_ClearcoatUvSet==2?coatUvS2:(u_ClearcoatUvSet==1?coatUv1:coatUv0)).r;
    }
    float coatRoughness=u_ClearcoatRoughnessFactor;
    if(u_HasClearcoatRoughnessMap){
        vec2 coatRUv0=ApplyUvTransform(v_TexCoord,u_ClearcoatRoughUvOffset,u_ClearcoatRoughUvScale,u_ClearcoatRoughUvRotation,u_ClearcoatRoughUvCenter);
        vec2 coatRUv1=ApplyUvTransform(v_TexCoord2,u_ClearcoatRoughUvOffset,u_ClearcoatRoughUvScale,u_ClearcoatRoughUvRotation,u_ClearcoatRoughUvCenter);
        vec2 coatRUvS2=ApplyUvTransform(v_TexCoord3,u_ClearcoatRoughUvOffset,u_ClearcoatRoughUvScale,u_ClearcoatRoughUvRotation,u_ClearcoatRoughUvCenter);
        coatRoughness*=texture(u_ClearcoatRoughnessMap,u_ClearcoatRoughnessUvSet==2?coatRUvS2:(u_ClearcoatRoughnessUvSet==1?coatRUv1:coatRUv0)).g;
    }
    coatRoughness=clamp(coatRoughness,0.045,1.0);
    vec3 coatN=N;
    if(u_HasClearcoatNormalMap){
        vec2 coatNUv0=ApplyUvTransform(v_TexCoord,u_ClearcoatNormalUvOffset,u_ClearcoatNormalUvScale,u_ClearcoatNormalUvRotation,u_ClearcoatNormalUvCenter);
        vec2 coatNUv1=ApplyUvTransform(v_TexCoord2,u_ClearcoatNormalUvOffset,u_ClearcoatNormalUvScale,u_ClearcoatNormalUvRotation,u_ClearcoatNormalUvCenter);
        vec2 coatNUvS2=ApplyUvTransform(v_TexCoord3,u_ClearcoatNormalUvOffset,u_ClearcoatNormalUvScale,u_ClearcoatNormalUvRotation,u_ClearcoatNormalUvCenter);
        coatN=GetCoatNormal(u_ClearcoatNormalUvSet==2?coatNUvS2:(u_ClearcoatNormalUvSet==1?coatNUv1:coatNUv0));
    }
    if(!gl_FrontFacing)coatN=-coatN;
    vec3 sheenColor=u_SheenColor;
    if(u_HasSheenColorMap){
        vec2 sheenCUv0=ApplyUvTransform(v_TexCoord,u_SheenColorUvOffset,u_SheenColorUvScale,u_SheenColorUvRotation,u_SheenColorUvCenter);
        vec2 sheenCUv1=ApplyUvTransform(v_TexCoord2,u_SheenColorUvOffset,u_SheenColorUvScale,u_SheenColorUvRotation,u_SheenColorUvCenter);
        vec2 sheenCUvS2=ApplyUvTransform(v_TexCoord3,u_SheenColorUvOffset,u_SheenColorUvScale,u_SheenColorUvRotation,u_SheenColorUvCenter);
        sheenColor*=texture(u_SheenColorMap,u_SheenColorUvSet==2?sheenCUvS2:(u_SheenColorUvSet==1?sheenCUv1:sheenCUv0)).rgb;
    }
    float sheenRoughness=clamp(u_SheenRoughness,0.0,1.0);
    if(u_HasSheenRoughnessMap){
        vec2 sheenRUv0=ApplyUvTransform(v_TexCoord,u_SheenRoughUvOffset,u_SheenRoughUvScale,u_SheenRoughUvRotation,u_SheenRoughUvCenter);
        vec2 sheenRUv1=ApplyUvTransform(v_TexCoord2,u_SheenRoughUvOffset,u_SheenRoughUvScale,u_SheenRoughUvRotation,u_SheenRoughUvCenter);
        vec2 sheenRUvS2=ApplyUvTransform(v_TexCoord3,u_SheenRoughUvOffset,u_SheenRoughUvScale,u_SheenRoughUvRotation,u_SheenRoughUvCenter);
        sheenRoughness*=texture(u_SheenRoughnessMap,u_SheenRoughnessUvSet==2?sheenRUvS2:(u_SheenRoughnessUvSet==1?sheenRUv1:sheenRUv0)).g;
    }
    // The authored specular strength only scales the dielectric F0; metals get
    // their reflectance from the albedo, as the metallic workflow requires.
    float specIntensity=clamp(u_SpecularStrength*2.0,0.0,1.0);
    vec3 specColor=u_SpecularColor;
    if(u_HasSpecularMap){
        vec2 specUv0=ApplyUvTransform(v_TexCoord,u_SpecUvOffset,u_SpecUvScale,u_SpecUvRotation,u_SpecUvCenter);
        vec2 specUv1=ApplyUvTransform(v_TexCoord2,u_SpecUvOffset,u_SpecUvScale,u_SpecUvRotation,u_SpecUvCenter);
        vec2 specUvS2=ApplyUvTransform(v_TexCoord3,u_SpecUvOffset,u_SpecUvScale,u_SpecUvRotation,u_SpecUvCenter);
        specIntensity*=texture(u_SpecularMap,u_SpecularUvSet==2?specUvS2:(u_SpecularUvSet==1?specUv1:specUv0)).b;
    }
    if(u_HasSpecularColorMap){
        vec2 specCUv0=ApplyUvTransform(v_TexCoord,u_SpecColorUvOffset,u_SpecColorUvScale,u_SpecColorUvRotation,u_SpecColorUvCenter);
        vec2 specCUv1=ApplyUvTransform(v_TexCoord2,u_SpecColorUvOffset,u_SpecColorUvScale,u_SpecColorUvRotation,u_SpecColorUvCenter);
        vec2 specCUvS2=ApplyUvTransform(v_TexCoord3,u_SpecColorUvOffset,u_SpecColorUvScale,u_SpecColorUvRotation,u_SpecColorUvCenter);
        specColor*=texture(u_SpecularColorMap,u_SpecularColorUvSet==2?specCUvS2:(u_SpecularColorUvSet==1?specCUv1:specCUv0)).rgb;
    }
    vec3 dielectricF0=specColor*(u_DielectricF0*specIntensity);
    float iridescence=u_IridescenceFactor;
    if(u_HasIridescenceMap){
        vec2 iridUv0=ApplyUvTransform(v_TexCoord,u_IridescenceUvOffset,u_IridescenceUvScale,u_IridescenceUvRotation,u_IridescenceUvCenter);
        vec2 iridUv1=ApplyUvTransform(v_TexCoord2,u_IridescenceUvOffset,u_IridescenceUvScale,u_IridescenceUvRotation,u_IridescenceUvCenter);
        vec2 iridUvS2=ApplyUvTransform(v_TexCoord3,u_IridescenceUvOffset,u_IridescenceUvScale,u_IridescenceUvRotation,u_IridescenceUvCenter);
        iridescence*=texture(u_IridescenceMap,u_IridescenceUvSet==2?iridUvS2:(u_IridescenceUvSet==1?iridUv1:iridUv0)).r;
    }
    float iridThickness=u_IridescenceThicknessMax;
    if(u_HasIridescenceThicknessMap){
        vec2 iridThickUv0=ApplyUvTransform(v_TexCoord,u_IridescenceThickUvOffset,u_IridescenceThickUvScale,u_IridescenceThickUvRotation,u_IridescenceThickUvCenter);
        vec2 iridThickUv1=ApplyUvTransform(v_TexCoord2,u_IridescenceThickUvOffset,u_IridescenceThickUvScale,u_IridescenceThickUvRotation,u_IridescenceThickUvCenter);
        vec2 iridThickUvS2=ApplyUvTransform(v_TexCoord3,u_IridescenceThickUvOffset,u_IridescenceThickUvScale,u_IridescenceThickUvRotation,u_IridescenceThickUvCenter);
        iridThickness=mix(u_IridescenceThicknessMin,u_IridescenceThicknessMax,
            texture(u_IridescenceThicknessMap,u_IridescenceThickUvSet==2?iridThickUvS2:(u_IridescenceThickUvSet==1?iridThickUv1:iridThickUv0)).g);
    }
    vec3 iridFresnel=iridescence>0.0
        ? IridescentFresnel(1.0,u_IridescenceIor,dielectricF0,iridThickness,clamp(dot(N,V),0.0,1.0))
        : vec3(0.0);
    vec3 F0=mix(dielectricF0,base.rgb,metallic);
    // Ambient: real split-sum IBL when baked textures are bound, otherwise the
    // original single authored term. The fallback contributes diffuse
    // irradiance only and is muted for metals to stay energy-honest.
    vec3 ambient;
    vec3 sheenIndirect=vec3(0.0);
    vec3 coatIndirect=vec3(0.0);
    if(u_HasIBL){
        float NdotV=max(dot(N,V),1e-4);
        vec3 F0Indirect=F0;
        if(iridescence>0.0)
            F0Indirect=mix(F0,SchlickToF0(iridFresnel,1.0,NdotV),iridescence);
        vec3 F=FresnelSchlickRoughness(NdotV,F0Indirect,roughness);
        vec3 kS=F;
        vec3 kD=(vec3(1.0)-F)*(1.0-metallic);
        vec3 irradiance=texture(u_IrradianceMap,N).rgb*u_IBLIntensity;
        vec3 diffuse=irradiance*base.rgb;
        vec3 R=reflect(-V,N);
        if(anisoStrength>0.0){
            // Bent-normal IBL direction (KHR_materials_anisotropy
            // reference): stretch the sample along the anisotropic
            // direction, blended back by the lobe width.
            vec3 bentN=normalize(cross(anisoB,V));
            bentN=normalize(cross(bentN,anisoB));
            float bentX=1.0-anisoStrength*(1.0-roughness);
            float bentA=bentX*bentX*bentX*bentX;
            bentN=normalize(mix(bentN,N,bentA));
            R=normalize(mix(reflect(-V,bentN),bentN,roughness*roughness));
        }
        float maxLod=float(max(textureQueryLevels(u_PrefilterMap)-1,1));
        vec3 prefiltered=textureLod(u_PrefilterMap,R,roughness*maxLod).rgb*u_IBLIntensity;
        vec2 brdf=texture(u_BRDFLUT,vec2(NdotV,roughness)).rg;
        vec3 specularIBL=prefiltered*(F*brdf.x+brdf.y);
        ambient=(kD*diffuse+specularIBL)*ao;
        if(sheenColor.r>0.0||sheenColor.g>0.0||sheenColor.b>0.0)
            sheenIndirect+=irradiance*sheenColor*IBLSheenBRDF(N,V,sheenRoughness)*ao;
        if(coatAmount>0.0){
            vec3 coatRefl=reflect(-V,coatN);
            float coatMaxLod=float(max(textureQueryLevels(u_PrefilterMap)-1,1));
            vec3 coatRad=textureLod(u_PrefilterMap,coatRefl,coatRoughness*coatMaxLod).rgb*u_IBLIntensity;
            float coatNdotV=max(dot(coatN,V),0.0);
            vec2 coatBrdf=texture(u_BRDFLUT,vec2(coatNdotV,coatRoughness)).rg;
            vec3 coatF=FresnelSchlickRoughness(coatNdotV,vec3(0.04),coatRoughness);
            coatIndirect+=coatRad*(coatF*coatBrdf.x+coatBrdf.y)*ao;
        }
    }else{
        ambient=u_AmbientColor*base.rgb*ao*(1.0-metallic);
    }
    if(u_ProbeEnabled&&u_ProbeWeight>0.0){
        float rawW1=clamp(u_ProbeWeight,0.0,1.0);
        float rawW2=u_ProbeEnabled2?clamp(u_ProbeWeight2,0.0,1.0):0.0;
        float blendW=clamp(rawW1+rawW2,0.0,1.0);
        // Diffuse irradiance uses a heavily blurred mip; reflections scale
        // the mip with roughness so rough surfaces do not sample LOD0.
        float probeIrradianceLod=u_ProbeMaxLod;
        float probeReflLod=clamp(roughness*u_ProbeMaxLod,0.0,u_ProbeMaxLod);
        vec3 probeIrradiance=SampleProbeAtlas(u_ProbeMap,N,probeIrradianceLod);
        vec3 probeRefl=SampleProbeAtlas(u_ProbeMap,reflect(-V,N),probeReflLod);
        if(rawW2>0.0){
            float rel2=rawW2/max(rawW1+rawW2,1e-5);
            probeIrradiance=mix(probeIrradiance,
                                SampleProbeAtlas(u_ProbeMap2,N,probeIrradianceLod),rel2);
            probeRefl=mix(probeRefl,
                          SampleProbeAtlas(u_ProbeMap2,reflect(-V,N),probeReflLod),rel2);
        }
        vec3 probeAmbient=probeIrradiance*base.rgb*ao*(1.0-metallic);
        ambient=mix(ambient,probeAmbient,blendW);
        // Specular environment from the same LOD0 captures, faded out as
        // roughness grows (no prefilter mip chain exists to blur it).
        float probeSpecF=blendW*(1.0-smoothstep(0.1,0.9,roughness));
        ambient+=probeRefl*F0*probeSpecF*ao*2.0;
    }
    vec3 result=ambient;
    vec3 direct=vec3(0.0);
    vec3 sheenDirect=vec3(0.0);
    vec3 coatDirect=vec3(0.0);
    for(int i=0;i<MAX_LIGHTS;i++){if(i>=u_LightCount)break;
        direct+=CalcLight(u_LightPos[i],u_LightColor[i],u_LightIntensity[i],v_WorldPos,N,V,base.rgb,F0,roughness,metallic,anisoAt,anisoAb,anisoT,anisoB,iridFresnel,iridescence);
        if(sheenColor.r>0.0||sheenColor.g>0.0||sheenColor.b>0.0){
            vec3 sheenL=normalize(u_LightPos[i]-v_WorldPos);
            float sheenNL=max(dot(N,sheenL),0.0);
            if(sheenNL>0.0){
                vec3 sheenH=normalize(sheenL+V);
                float sheenD=D_Charlie(sheenRoughness,max(dot(N,sheenH),0.0));
                float sheenV=V_Neubelt(max(dot(N,V),0.0),sheenNL);
                float sheenDist=length(u_LightPos[i]-v_WorldPos);
                float sheenAtten=1/(1+0.07*sheenDist+0.03*sheenDist*sheenDist);
                sheenDirect+=sheenColor*(sheenD*sheenV)*u_LightColor[i]*u_LightIntensity[i]*sheenNL*sheenAtten;
            }
        }
        if(coatAmount>0.0){
            vec3 L=normalize(u_LightPos[i]-v_WorldPos);
            float coatNdotL=max(dot(coatN,L),0.0);
            if(coatNdotL>0.0){
                vec3 H=normalize(L+V);
                float coatNdotV=max(dot(coatN,V),1e-4);
                float coatD=length(u_LightPos[i]-v_WorldPos);
                float coatAtten=1/(1+0.07*coatD+0.03*coatD*coatD);
                float coatDist=DistributionGGX(max(dot(coatN,H),0.0),coatRoughness);
                float coatGeom=GeometrySmith(coatNdotV,coatNdotL,coatRoughness);
                vec3 coatF=FresnelSchlick(max(dot(V,H),0.0),vec3(0.04));
                coatDirect+=(coatDist*coatGeom*coatF)/max(4.0*coatNdotV*coatNdotL,1e-4)
                    *u_LightColor[i]*u_LightIntensity[i]*coatNdotL*coatAtten;
            }
        }}
    if(u_ShadowEnabled&&u_LightCount>0){
        float shadowFactor=(1-ShadowPCF(v_WorldPos,-v_ViewPos.z)*0.6);
        direct*=shadowFactor;
        sheenDirect*=shadowFactor;
        coatDirect*=shadowFactor;
    }
    result+=direct;
    if(u_HasTransmissionFrame!=0&&transmissionAmount>0.0){
        // Refracted ray through the volume (three.js getIBLVolumeRefraction
        // structure, linear mip sampling instead of bicubic).
        vec3 refrDir=refract(-V,N,1.0/max(u_Ior,1.0));
        vec3 modelScale=vec3(length(u_Model[0].xyz),length(u_Model[1].xyz),length(u_Model[2].xyz));
        vec3 transRay=refrDir*transThickness*modelScale;
        vec4 ndcPos=u_Projection*u_View*vec4(v_WorldPos+transRay,1.0);
        vec2 refrUv=ndcPos.xy/max(ndcPos.w,1e-6)*0.5+0.5;
        float lod=log2(float(textureSize(u_TransmissionFrame,0).x))
            *roughness*clamp(u_Ior*2.0-2.0,0.0,1.0);
        vec3 transmitted=textureLod(u_TransmissionFrame,refrUv,lod).rgb;
        vec3 attenuation=exp(log(max(u_AttenuationColor,vec3(1e-6)))
            *(length(transRay)/max(u_AttenuationDistance,1e-4)));
        result*=(1.0-transmissionAmount);
        result+=transmitted*attenuation*transmissionAmount;
    }
    {
        vec3 emissiveTerm=u_Emissive;
        if(u_HasEmissiveMap){
            vec2 emiUv0=ApplyUvTransform(v_TexCoord,u_EmissiveUvOffset,u_EmissiveUvScale,u_EmissiveUvRotation,u_EmissiveUvCenter);
            vec2 emiUv1=ApplyUvTransform(v_TexCoord2,u_EmissiveUvOffset,u_EmissiveUvScale,u_EmissiveUvRotation,u_EmissiveUvCenter);
            vec2 emiUvS2=ApplyUvTransform(v_TexCoord3,u_EmissiveUvOffset,u_EmissiveUvScale,u_EmissiveUvRotation,u_EmissiveUvCenter);
            emissiveTerm*=texture(u_EmissiveMap,u_EmissiveUvSet==2?emiUvS2:(u_EmissiveUvSet==1?emiUv1:emiUv0)).rgb;
        }
        result+=emissiveTerm;
    }
    // Sheen/clearcoat energy compensation (three.js r160): the base
    // layer is dimmed by each topping layer's share, then the layer
    // terms are added back scaled by their amount.
    {
        float sheenMax=max(max(sheenColor.r,sheenColor.g),sheenColor.b);
        float sheenEnergyComp=1.0-0.157*sheenMax;
        result=result*sheenEnergyComp+sheenDirect+sheenIndirect;
    }
    if(coatAmount>0.0){
        float dotNVcc=clamp(dot(coatN,V),0.0,1.0);
        vec3 Fcc=vec3(0.04)+(vec3(1.0)-vec3(0.04))*pow(clamp(1.0-dotNVcc,0.0,1.0),5.0);
        result=result*(1.0-coatAmount*Fcc)+(coatDirect+coatIndirect)*coatAmount;
    }
    // KHR_materials_unlit: final color is the base color term alone.
    if(u_UnlitMaterial!=0)result=base.rgb;
    // UI-EC EC-05 (v1.26): debug channels produced by this shader. Values follow
    // Engine::ViewMode; the native boundary only accepts the ones listed here.
    if(u_ViewMode==1){                      // Unlit: base color only
        FragColor=vec4(base.rgb,base.a);return;
    }
    if(u_ViewMode==10){                     // GBuffer_Normal: world normal
        FragColor=vec4(N*0.5+0.5,1.0);return;
    }
    if(u_ViewMode==11){                     // GBuffer_Depth: linear depth
        float d=clamp(length(u_ViewPos-v_WorldPos)/200.0,0.0,1.0);
        FragColor=vec4(vec3(1.0-d),1.0);return;
    }
    if(u_ViewMode==12){                     // GBuffer_Albedo
        FragColor=vec4(base.rgb,1.0);return;
    }
    if(u_ViewMode==20){                     // LightingOnly: luminance of lit result
        float lum=dot(result,vec3(0.2126,0.7152,0.0722));
        FragColor=vec4(vec3(lum),1.0);return;
    }
    if(u_ViewMode==15){                     // GBuffer_Specular: material specular strength
        FragColor=vec4(vec3(u_SpecularStrength),1.0);return;
    }
    if(u_ViewMode==13){                     // GBuffer_Roughness: authored material factor
        FragColor=vec4(vec3(u_Roughness),1.0);return;
    }
    if(u_ViewMode==14){                     // GBuffer_Metallic: authored material factor
        FragColor=vec4(vec3(u_Metallic),1.0);return;
    }
    if(u_ViewMode==4){                      // X-Ray: translucent shell, no depth
        FragColor=vec4(result,0.22);return;
    }
    if(u_ViewMode==23){                     // Rendered: exposure + ACES + sRGB
        vec3 c=max(result*u_Exposure,vec3(0.0));
        c=clamp(c*(2.51*c+0.03)/(c*(2.43*c+0.59)+0.14),0.0,1.0);
        c=mix(1.055*pow(c,vec3(1.0/2.4))-0.055,c*12.92,step(c,vec3(0.0031308)));
        FragColor=vec4(c,base.a);return;
    }
    FragColor=vec4(result,base.a);
}
