#version 460 core
// Deferred lighting fullscreen triangle (9.245, G4): gl_VertexID
// generated, varying name matches deferred_light.frag's v_UV.
out vec2 v_UV;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_UV = p;
}
