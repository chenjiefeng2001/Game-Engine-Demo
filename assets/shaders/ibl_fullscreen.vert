#version 460 core
// Attribute-less fullscreen triangle used by the IBL bake passes. Every IBL
// fragment shader receives vUv (0..1 inside the screen) and writes one texel
// of a cube face or the BRDF LUT.
out vec2 vUv;

void main()
{
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUv = corner;
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
