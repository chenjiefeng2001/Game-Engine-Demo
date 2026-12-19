#version 460 core
// GPU particle billboard vertex shader (9.319): particle state comes from
// the same RHI buffer the compute pass updates (binding 0); draw is
// instanced with instanced-quad vertex input.
layout(location = 0) in vec2 a_Position;
layout(location = 1) in vec2 a_TexCoord;

struct Particle {
    vec4 position;
    vec4 velocity;
    vec4 color;
    float size;
    float lifetime;
    float age;
    uint alive;
};

layout(std430, binding = 0) readonly buffer ParticleBuf {
    Particle particles[];
} buf;

uniform mat4 u_ViewProj;

out vec2 v_TexCoord;
out vec4 v_Color;

void main() {
    Particle p = buf.particles[gl_InstanceID];
    if (p.alive == 0u) {
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
        v_TexCoord = vec2(0.0);
        v_Color = vec4(0.0);
        return;
    }
    vec3 camRight = vec3(u_ViewProj[0][0], u_ViewProj[1][0], u_ViewProj[2][0]);
    vec3 camUp = vec3(u_ViewProj[0][1], u_ViewProj[1][1], u_ViewProj[2][1]);
    vec3 worldPos = p.position.xyz +
        (a_Position.x * camRight + a_Position.y * camUp) * p.size;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
    v_TexCoord = a_TexCoord;
    v_Color = p.color;
}
