#version 460 core
// Diffuse irradiance convolution. For each output direction N the shader
// integrates L(direction) * cos(theta) over the hemisphere with cosine-weighted
// importance sampling and returns PI * average, which is the irradiance term
// used by the lit shader as `irradiance * albedo`.
in vec2 vUv;
out vec4 FragColor;

uniform samplerCube u_EnvironmentMap;
uniform int u_Face;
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

vec3 CosineSample(vec2 Xi, vec3 N)
{
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt(1.0 - Xi.y);
    float sinTheta = sqrt(Xi.y);
    vec3 H = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, N));
    vec3 bitangent = cross(N, tangent);
    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

void main()
{
    vec3 N = FaceDirection(u_Face, vUv);
    vec3 irradiance = vec3(0.0);
    uint samples = uint(max(u_SampleCount, 1));
    for (uint i = 0u; i < samples; ++i) {
        vec3 L = CosineSample(Hammersley(i, samples), N);
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL > 0.0)
            irradiance += texture(u_EnvironmentMap, L).rgb * NdotL;
    }
    irradiance = PI * irradiance / float(samples);
    FragColor = vec4(irradiance, 1.0);
}
