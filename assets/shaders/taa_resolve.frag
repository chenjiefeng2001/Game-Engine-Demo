#version 460 core
// Production TAA resolve (9.282, reprojection 9.296, velocity 9.310):
// paired with object_id_highlight.vert (vUv).
//
// History sampling:
//   - u_UseVelocity: per-object screen-space velocity from the velocity
//     pass (RG16F, currUV - prevUV), dilated to the 3x3 CLOSEST depth so
//     moving silhouettes do not smear. Background pixels (velocity clear
//     sentinel) fall back to pure camera reprojection.
//   - u_UseReprojection: camera-only reprojection from depth + previous
//     view-projection (used when no velocity texture is available).
//   - Off-screen history uv is REJECTED (falls back to the current uv).
//
// Anti-ghosting: the history is clipped in YCoCg space to a 3x3 variance
// box (mean +- gamma * stddev), and the history weight is halved on
// high-speed pixels so moving objects resolve to the current frame fast.
in vec2 vUv;
out vec4 FragColor;
uniform sampler2D u_Current;
uniform sampler2D u_History;
uniform sampler2D u_Depth;
uniform sampler2D u_Velocity;
uniform mat4 u_InvViewProj;
uniform mat4 u_PrevViewProj;
uniform int u_UseReprojection;
uniform int u_UseVelocity;
uniform vec2 u_TexelSize;
uniform float u_BlendFactor;

vec2 CameraVelocity(vec2 uv) {
    if (u_UseReprojection == 0) return vec2(0.0);
    float depth = texture(u_Depth, uv).r;
    vec4 world = u_InvViewProj * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    if (world.w <= 1e-6) return vec2(0.0);
    world /= world.w;
    vec4 prev = u_PrevViewProj * world;
    if (prev.w <= 1e-5) return vec2(0.0);
    return uv - (prev.xy / prev.w * 0.5 + 0.5);
}

vec2 ResolveVelocity(vec2 uv) {
    vec2 sampled = texture(u_Velocity, uv).rg;
    // Sentinel from the velocity clear: nothing drew this pixel.
    if (sampled.x < -999.0) return CameraVelocity(uv);
    // 3x3 closest-depth dilation. Standard Z (near = 0): min = closest.
    float bestDepth = texture(u_Depth, uv).r;
    vec2 best = sampled;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            if (x == 0 && y == 0) continue;
            vec2 nuv = uv + vec2(x, y) * u_TexelSize;
            float d = texture(u_Depth, nuv).r;
            if (d < bestDepth) {
                bestDepth = d;
                best = texture(u_Velocity, nuv).rg;
            }
        }
    }
    return best;
}

vec3 RgbToYCoCg(vec3 c) {
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)),
                dot(c, vec3(0.5, 0.0, -0.5)),
                dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 YCoCgToRgb(vec3 c) {
    float t = c.x - c.z;
    return vec3(t + c.y, c.x + c.z, t - c.y);
}

void main() {
    vec2 velocity = vec2(0.0);
    if (u_UseVelocity != 0) velocity = ResolveVelocity(vUv);
    else velocity = CameraVelocity(vUv);

    vec2 historyUv = vUv - velocity;
    if (any(lessThan(historyUv, vec2(0.0))) ||
        any(greaterThan(historyUv, vec2(1.0)))) {
        historyUv = vUv; // reject off-screen history
    }

    // 3x3 neighborhood in YCoCg for variance clipping.
    vec3 moments = vec3(0.0);
    vec3 moments2 = vec3(0.0);
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec3 c = RgbToYCoCg(texture(u_Current, vUv + vec2(x, y) * u_TexelSize).rgb);
            moments += c;
            moments2 += c * c;
        }
    }
    const float n = 9.0;
    vec3 mean = moments / n;
    vec3 sigma = sqrt(max(moments2 / n - mean * mean, vec3(0.0)));
    const float gamma = 1.25;
    vec3 lo = mean - gamma * sigma;
    vec3 hi = mean + gamma * sigma;

    vec3 history = RgbToYCoCg(texture(u_History, historyUv).rgb);
    history = clamp(history, lo, hi);
    vec3 curr = texture(u_Current, vUv).rgb;

    // High-speed pixels trust the history less (anti-ghosting).
    float speed = length(velocity);
    float boost = clamp(speed * 20.0, 0.0, 1.0);
    float historyWeight = mix(clamp(u_BlendFactor, 0.0, 1.0),
                              clamp(u_BlendFactor, 0.0, 1.0) * 0.5, boost);

    FragColor = vec4(mix(curr, YCoCgToRgb(history), historyWeight), 1.0);
}
