#version 460 core
// Screen-space Cavity / AO from the production depth texture.
//
// The forward renderer has no normal G-buffer, so occlusion is estimated from
// depth curvature: a pixel whose neighbours are closer to the camera sits in a
// concavity and is darkened. Large depth jumps are treated as silhouettes and
// ignored, which keeps the effect from haloing around object edges.
in vec2 vUv;
out float FragColor;

uniform sampler2D u_DepthMap;
uniform mat4 u_InvProjection;
uniform vec2 u_TexelSize;   // 1 / full render-target size
uniform float u_Radius;     // sample radius in pixels
uniform float u_Strength;   // 0..1
uniform float u_Bias;       // soft depth threshold, world units
uniform float u_MaxDelta;   // larger jumps are silhouettes, not cavities

float LinearDepth(vec2 uv) {
    float d = texture(u_DepthMap, uv).r;
    vec4 clip = vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec4 view = u_InvProjection * clip;
    return -view.z / view.w;
}

void main() {
    float raw = texture(u_DepthMap, vUv).r;
    // Cleared background (no geometry) never contributes occlusion.
    if (raw >= 0.99999) { FragColor = 1.0; return; }

    float center = LinearDepth(vUv);
    float occ = 0.0;
    const int kSamples = 8;
    const float kTau = 6.28318530718;

    for (int i = 0; i < kSamples; ++i) {
        float a = (float(i) + 0.5) * kTau / float(kSamples);
        vec2 dir = vec2(cos(a), sin(a));
        float n1 = LinearDepth(vUv + dir * u_TexelSize * u_Radius);
        float n2 = LinearDepth(vUv + dir * u_TexelSize * (u_Radius * 2.0));
        float d1 = center - n1;
        if (d1 > 0.0 && d1 < u_MaxDelta) occ += smoothstep(0.0, u_Bias, d1);
        float d2 = center - n2;
        if (d2 > 0.0 && d2 < u_MaxDelta)
            occ += smoothstep(0.0, u_Bias, d2) * 0.5;
    }

    float ao = 1.0 - clamp(occ / float(kSamples), 0.0, 1.0) * u_Strength;
    FragColor = clamp(ao, 0.0, 1.0);
}
