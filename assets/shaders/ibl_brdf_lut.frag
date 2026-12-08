#version 460 core
// Split-sum BRDF LUT. x = NdotV, y = roughness. Returns (scale, bias) so the
// lit shader can evaluate prefiltered * (F0 * scale + bias) without per-pixel
// integration.
in vec2 vUv;
out vec4 FragColor;

uniform int u_SampleCount;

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

float GeometrySchlickGGX(float NdotX, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-6);
}

vec2 IntegrateBRDF(float NdotV, float roughness)
{
    vec3 V = vec3(sqrt(max(1.0 - NdotV * NdotV, 0.0)), 0.0, NdotV);
    vec3 N = vec3(0.0, 0.0, 1.0);
    float scale = 0.0;
    float bias = 0.0;
    uint samples = uint(max(u_SampleCount, 1));
    for (uint i = 0u; i < samples; ++i) {
        vec3 H = ImportanceSampleGGX(Hammersley(i, samples), N, roughness);
        vec3 L = normalize(2.0 * dot(V, H) * H - V);
        float NdotL = max(L.z, 0.0);
        float NdotH = max(H.z, 0.0);
        float VdotH = max(dot(V, H), 0.0);
        if (NdotL > 0.0) {
            float G = GeometrySchlickGGX(NdotV, roughness) *
                      GeometrySchlickGGX(NdotL, roughness);
            float GVis = (G * VdotH) / (NdotH * max(NdotV, 1e-4));
            float Fc = pow(1.0 - VdotH, 5.0);
            scale += (1.0 - Fc) * GVis;
            bias += Fc * GVis;
        }
    }
    return vec2(scale, bias) / float(samples);
}

void main()
{
    float NdotV = clamp(vUv.x, 1e-3, 1.0);
    float roughness = clamp(vUv.y, 1e-3, 1.0);
    vec2 brdf = IntegrateBRDF(NdotV, roughness);
    FragColor = vec4(brdf, 0.0, 1.0);
}
