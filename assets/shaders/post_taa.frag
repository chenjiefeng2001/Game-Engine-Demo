#version 460 core
// TAA resolve (9.278): neighbourhood-clamped history blend.
// The history is clamped to the 3x3 min/max of the current frame,
// which kills ghosting from disoccluded or moving pixels without
// needing motion vectors; u_BlendFactor is the history weight
// (0 = current frame only, 1 = clamped history only).
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Current;
layout(binding = 1) uniform sampler2D u_History;
in vec2 v_UV;
uniform vec2 u_TexelSize;
uniform float u_BlendFactor;

void main() {
    vec2 uv = v_UV;
    vec3 curr = texture(u_Current, uv).rgb;
    vec3 mn = curr;
    vec3 mx = curr;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            if (x == 0 && y == 0) continue;
            vec3 c = texture(u_Current, uv + vec2(x, y) * u_TexelSize).rgb;
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    vec3 hist = clamp(texture(u_History, uv).rgb, mn, mx);
    FragColor = vec4(mix(curr, hist, clamp(u_BlendFactor, 0.0, 1.0)), 1.0);
}
