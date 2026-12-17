#version 460 core
// Production TAA resolve (9.282, reprojection 9.296): the RHI twin
// post_taa.frag with the same math, paired here with
// object_id_highlight.vert (vUv).
//
// History is sampled at the REPROJECTED uv (current depth -> world ->
// previous view-projection) when u_UseReprojection is set, so camera
// motion does not smear the image. The history is then clamped to the
// 3x3 min/max of the current frame, which bounds ghosting from moving
// objects without per-object motion vectors. u_BlendFactor is the
// history weight (0 = current frame only, 1 = clamped history only).
in vec2 vUv;
out vec4 FragColor;
uniform sampler2D u_Current;
uniform sampler2D u_History;
uniform sampler2D u_Depth;
uniform mat4 u_InvViewProj;
uniform mat4 u_PrevViewProj;
uniform int u_UseReprojection;
uniform vec2 u_TexelSize;
uniform float u_BlendFactor;

void main() {
    vec2 historyUv = vUv;
    if (u_UseReprojection != 0) {
        float depth = texture(u_Depth, vUv).r;
        vec4 world = u_InvViewProj * vec4(vUv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
        if (world.w > 1e-6) {
            world /= world.w;
            vec4 prev = u_PrevViewProj * world;
            if (prev.w > 1e-5) {
                vec2 prevUv = prev.xy / prev.w * 0.5 + 0.5;
                if (all(greaterThanEqual(prevUv, vec2(0.0))) &&
                    all(lessThanEqual(prevUv, vec2(1.0)))) {
                    historyUv = prevUv;
                }
            }
        }
    }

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
    vec3 hist = clamp(texture(u_History, historyUv).rgb, mn, mx);
    FragColor = vec4(mix(curr, hist, clamp(u_BlendFactor, 0.0, 1.0)), 1.0);
}
