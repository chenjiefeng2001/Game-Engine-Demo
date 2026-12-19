#version 460 core
// GL46 instanced-draw probe (9.314): half-screen triangle shifted by
// gl_InstanceID so each instance covers a distinct half. The instance id
// is forwarded flat: gl_InstanceID is a vertex-stage input only.
out flat int v_Instance;
void main() {
    const vec2 base[3] = vec2[3](vec2(-1.0, -1.0), vec2(0.0, -1.0),
                                vec2(-1.0, 1.0));
    vec2 p = base[gl_VertexID] + vec2(float(gl_InstanceID), 0.0);
    v_Instance = gl_InstanceID;
    gl_Position = vec4(p, 0.0, 1.0);
}
