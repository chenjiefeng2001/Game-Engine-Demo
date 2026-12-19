#version 460 core
// GPU particle simulation update (9.319): RHI compute pass.
// Runs through IRHICommandList::Dispatch with a persistent particle buffer
// (binding 0). Struct layout is 64 bytes and matches GPUParticle in C++.
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec4 position;   // xyz world position, w padding
    vec4 velocity;   // xyz velocity, w padding
    vec4 color;      // rgba
    float size;
    float lifetime;
    float age;
    uint alive;
};

layout(std430, binding = 0) buffer ParticleBuf {
    Particle particles[];
} buf;

uniform float u_DeltaTime;
uniform float u_Gravity;
uniform float u_Bounce;
uniform uint u_MaxParticles;
// 9.331: optional scene-depth collision through RHI compute sampling:
// u_DepthTexture is bound at texture unit / binding 1, u_ViewProj maps
// world -> clip, and the depth texture stores normalized device depth
// (ndc.z * 0.5 + 0.5) in the red channel. Disabled keeps the analytic path.
layout(binding = 1) uniform sampler2D u_DepthTexture;
uniform mat4 u_ViewProj;
uniform float u_DepthBias;
uniform uint u_DepthCollisionEnabled;

void main() {
    uint id = gl_GlobalInvocationID.x;
    if (id >= u_MaxParticles) return;

    Particle p = buf.particles[id];
    if (p.alive == 0u) return;

    p.age += u_DeltaTime;
    if (p.age >= p.lifetime) {
        p.alive = 0u;
        buf.particles[id] = p;
        return;
    }

    p.velocity.y += u_Gravity * u_DeltaTime;
    p.position.xyz += p.velocity.xyz * u_DeltaTime;
    if (p.position.y < 0.0) {
        p.position.y = 0.0;
        p.velocity.y = abs(p.velocity.y) * u_Bounce;
    }
    if (u_DepthCollisionEnabled != 0u) {
        vec4 clip = u_ViewProj * vec4(p.position.xyz, 1.0);
        if (clip.w > 1e-6) {
            vec3 ndc = clip.xyz / clip.w;
            vec2 uv = ndc.xy * 0.5 + 0.5;
            if (all(greaterThanEqual(uv, vec2(0.0))) &&
                all(lessThanEqual(uv, vec2(1.0)))) {
                float sceneDepth = texture(u_DepthTexture, uv).r;
                float particleDepth = ndc.z * 0.5 + 0.5;
                if (particleDepth > sceneDepth + u_DepthBias) {
                    vec4 world = inverse(u_ViewProj) *
                                 vec4(ndc.xy, sceneDepth * 2.0 - 1.0, 1.0);
                    if (abs(world.w) > 1e-6) {
                        vec3 surface = world.xyz / world.w;
                        p.position.xyz = mix(p.position.xyz, surface, 0.5);
                        p.velocity.y = abs(p.velocity.y) * u_Bounce;
                    }
                }
            }
        }
    }
    buf.particles[id] = p;
}
