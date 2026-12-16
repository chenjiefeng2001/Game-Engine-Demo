#version 460 core
// Production TAA resolve (9.282): the RHI twin post_taa.frag with the
// same math, paired here with object_id_highlight.vert (vUv).
// The history is clamped to the 3x3 min/max of the current frame,
// which bounds ghosting without motion vectors; u_BlendFactor is the
// history weight (0 = current frame only, 1 = clamped history only).
in vec2 vUv;
out vec4 FragColor;
uniform sampler2D u_Current;
uniform sampler2D u_History;
uniform vec2 u_TexelSize;
uniform float u_BlendFactor;

void main() {
    vec3 curr = texture(u_Current, vUv).rgb;
    vec3 mn = curr;
    vec3 mx = curr;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            if (x == 0 && y == 0) continue;
            vec3 c = texture(u_Current, vUv + vec2(x, y) * u_TexelSize).rgb;
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    vec3 hist = clamp(texture(u_History, vUv).rgb, mn, mx);
    FragColor = vec4(mix(curr, hist, clamp(u_BlendFactor, 0.0, 1.0)), 1.0);
}
