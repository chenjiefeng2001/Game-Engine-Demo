#version 460 core
// Single-pass FXAA (console-style simplified): luma-gradient edge search
// along the local edge direction with range-clamped blending. Runs on the
// resolved presentation color for the Shaded/Rendered channels only;
// geometry edges already carry MSAA, this covers shader/specular aliasing.

in vec2 vUv;
out vec4 FragColor;

uniform sampler2D u_Source;
uniform vec2 u_TexelSize;

float Luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
    vec3 center = texture(u_Source, vUv).rgb;
    float lumaC = Luma(center);
    vec3 n = texture(u_Source, vUv + vec2(0.0, u_TexelSize.y)).rgb;
    vec3 s = texture(u_Source, vUv - vec2(0.0, u_TexelSize.y)).rgb;
    vec3 e = texture(u_Source, vUv + vec2(u_TexelSize.x, 0.0)).rgb;
    vec3 w = texture(u_Source, vUv - vec2(u_TexelSize.x, 0.0)).rgb;
    float lumaN = Luma(n), lumaS = Luma(s), lumaE = Luma(e), lumaW = Luma(w);

    float lumaMin = min(lumaC, min(min(lumaN, lumaS), min(lumaE, lumaW)));
    float lumaMax = max(lumaC, max(max(lumaN, lumaS), max(lumaE, lumaW)));
    float lumaRange = lumaMax - lumaMin;
    if (lumaRange < max(0.03125, lumaC * 0.125)) {
        FragColor = vec4(center, 1.0);
        return;
    }

    // Edge direction perpendicular to the dominant luma gradient.
    float gradX = (lumaE + lumaN + lumaS) - (lumaW + lumaN + lumaS);
    float gradY = (lumaN + lumaE + lumaW) - (lumaS + lumaE + lumaW);
    vec2 dir = vec2(-gradY, gradX);
    float gradLen = abs(dir.x) + abs(dir.y);
    if (gradLen < 1e-5) {
        FragColor = vec4(center, 1.0);
        return;
    }
    dir /= gradLen;

    // Sample along the edge at increasing distances; blend the endpoint
    // pair only when the local contrast suggests a true edge crossing.
    vec2 stepUv = dir * u_TexelSize;
    vec3 rgbA = 0.5 * (texture(u_Source, vUv + stepUv * 1.5).rgb +
                       texture(u_Source, vUv - stepUv * 1.5).rgb);
    vec3 rgbB = 0.5 * (rgbA +
                       0.5 * (texture(u_Source, vUv + stepUv * 3.5).rgb +
                              texture(u_Source, vUv - stepUv * 3.5).rgb));
    float lumaA = Luma(rgbA);
    float lumaB = Luma(rgbB);
    float blend = 0.0;
    if (!((lumaC < lumaMin) || (lumaC > lumaMax))) {
        float edgeThresholdA = clamp(abs(lumaMax - lumaC), 0.0, 1.0) * 0.25 + 1.0 / 16.0;
        float edgeThresholdB = clamp(abs(lumaC - lumaMin), 0.0, 1.0) * 0.25 + 1.0 / 16.0;
        bool earlyExitA = abs(lumaA - lumaC) >= edgeThresholdA;
        bool earlyExitB = abs(lumaB - lumaC) >= edgeThresholdB;
        if (!earlyExitA) {
            blend = 0.5;
        } else if (!earlyExitB) {
            blend = 0.25;
        }
    }
    vec3 result = mix(center, rgbB, blend);
    FragColor = vec4(result, 1.0);
}
