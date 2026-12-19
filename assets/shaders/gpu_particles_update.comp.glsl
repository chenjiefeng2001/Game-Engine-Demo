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
    buf.particles[id] = p;
}
