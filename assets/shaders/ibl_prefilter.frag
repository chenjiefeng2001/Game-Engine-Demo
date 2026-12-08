#version 460 core
// Specular prefilter: GGX importance-sampled convolution of the environment
// for one roughness level. The caller renders this shader into every mip of
// the prefiltered cube, with u_Roughness = mip / (mipCount - 1).
in vec2 vUv;
out vec4 FragColor;

uniform samplerCube u_EnvironmentMap;
uniform int u_Face;
uniform int u_SampleCount;
uniform float u_Roughness;
uniform float u_EnvSize;

const float PI = 3.14159265358979323846;

float RadicalInverseVanDerCorput(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec2 Hammersley(uint i, uint n)
{
    return vec2(float(i) / float(n), RadicalInverseVanDerCorput(i));
}

vec3 FaceDirection(int face, vec2 uv)
{
    vec2 p = uv * 2.0 - 1.0;
    if (face == 0) return normalize(vec3( 1.0, -p.y, -p.x));
    if (face == 1) return normalize(vec3(-1.0, -p.y,  p.x));
    if (face == 2) return normalize(vec3( p.x,  1.0,  p.y));
    if (face == 3) return normalize(vec3( p.x, -1.0, -p.y));
    if (face == 4) return normalize(vec3( p.x, -p.y,  1.0));
    return normalize(vec3(-p.x, -p.y, -1.0));
}

vec3 ImportanceSampleGGX(vec2 Xi, vec3 N, float roughness)
{
    float a = roughness * roughness;
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (a * a - 1.0) * Xi.y));
    float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    vec3 H = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, N));
    vec3 bitangent = cross(N, tangent);
    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

float DistributionGGX(float NdotH, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-7);
}

void main()
{
    vec3 N = FaceDirection(u_Face, vUv);
    vec3 V = N;
    float roughness = clamp(u_Roughness, 0.0, 1.0);
    vec3 prefiltered = vec3(0.0);
    float totalWeight = 0.0;
    uint samples = uint(max(u_SampleCount, 1));
    for (uint i = 0u; i < samples; ++i) {
        vec3 H = ImportanceSampleGGX(Hammersley(i, samples), N, roughness);
        vec3 L = normalize(2.0 * dot(V, H) * H - V);
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL > 0.0) {
            float NdotH = max(dot(N, H), 0.0);
            float VdotH = max(dot(V, H), 0.0);
            float D = DistributionGGX(NdotH, roughness);
            float pdf = D * NdotH / (4.0 * VdotH + 1e-4);
            float saTexel = 4.0 * PI / (6.0 * max(u_EnvSize, 1.0));
            float saSample = 1.0 / (float(samples) * pdf + 1e-4);
            float mip = 0.5 * log2(max(saSample / saTexel, 1e-6));
            prefiltered += textureLod(u_EnvironmentMap, L, mip).rgb * NdotL;
            totalWeight += NdotL;
        }
    }
    FragColor = vec4(prefiltered / max(totalWeight, 1e-4), 1.0);
}
