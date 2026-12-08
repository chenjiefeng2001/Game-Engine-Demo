#version 460 core
// Equirectangular HDR -> cubemap conversion.
//
// The source is a Radiance .hdr loaded as float RGB. stb_image flips rows
// vertically on load so OpenGL's v=1 is the top of the image; the direction
// mapping below matches the OpenGL cube-map face conventions exactly, which
// keeps the environment orientation consistent when the result is sampled
// with texture(samplerCube, dir).
in vec2 vUv;
out vec4 FragColor;

uniform sampler2D u_Equirect;
uniform int u_Face;

const float PI = 3.14159265358979323846;

vec3 FaceDirection(int face, vec2 uv)
{
    vec2 p = uv * 2.0 - 1.0;
    if (face == 0) return normalize(vec3( 1.0, -p.y, -p.x)); // +X
    if (face == 1) return normalize(vec3(-1.0, -p.y,  p.x)); // -X
    if (face == 2) return normalize(vec3( p.x,  1.0,  p.y)); // +Y
    if (face == 3) return normalize(vec3( p.x, -1.0, -p.y)); // -Y
    if (face == 4) return normalize(vec3( p.x, -p.y,  1.0)); // +Z
    return normalize(vec3(-p.x, -p.y, -1.0));                // -Z
}

void main()
{
    vec3 dir = FaceDirection(u_Face, vUv);
    vec2 uv = vec2(atan(dir.z, dir.x) / (2.0 * PI) + 0.5,
                   asin(clamp(dir.y, -1.0, 1.0)) / PI + 0.5);
    FragColor = vec4(texture(u_Equirect, uv).rgb, 1.0);
}
