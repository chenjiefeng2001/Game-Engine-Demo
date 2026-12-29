#version 460 core
// v1.50 light probe capture background. Fills one probe atlas face with the
// baked environment (prefiltered cube, mid mip) using the same face basis as
// SampleProbeAtlas() in 3d_lit.frag, so sampling the atlas along a surface
// normal sees the real environment instead of the black clear.
in vec2 v_UV;
out vec4 FragColor;

uniform samplerCube u_EnvMap;
uniform int u_Face;
uniform float u_Lod;
// When the baked IBL is unavailable/disabled, fill with the scene's real
// ambient fallback color instead of a black clear.
uniform int u_UseEnvMap;
uniform vec3 u_FallbackColor;
// Full tile NDC scale (stride/inner); supplied from the shared C++ layout.
uniform float u_FaceNdcScale = 1.125;

vec3 ProbeFaceDirection(int face, vec2 ndc)
{
    vec3 f, r, u2;
    if (face == 0) {
        f = vec3(1.0, 0.0, 0.0);
        r = vec3(0.0, 0.0, 1.0);
        u2 = vec3(0.0, 1.0, 0.0);
    } else if (face == 1) {
        f = vec3(-1.0, 0.0, 0.0);
        r = vec3(0.0, 0.0, -1.0);
        u2 = vec3(0.0, 1.0, 0.0);
    } else if (face == 2) {
        f = vec3(0.0, 1.0, 0.0);
        r = vec3(-1.0, 0.0, 0.0);
        u2 = vec3(0.0, 0.0, -1.0);
    } else if (face == 3) {
        f = vec3(0.0, -1.0, 0.0);
        r = vec3(-1.0, 0.0, 0.0);
        u2 = vec3(0.0, 0.0, 1.0);
    } else if (face == 4) {
        f = vec3(0.0, 0.0, 1.0);
        r = vec3(-1.0, 0.0, 0.0);
        u2 = vec3(0.0, 1.0, 0.0);
    } else {
        f = vec3(0.0, 0.0, -1.0);
        r = vec3(1.0, 0.0, 0.0);
        u2 = vec3(0.0, 1.0, 0.0);
    }
    return normalize(f + r * ndc.x + u2 * ndc.y);
}

void main()
{
    vec2 ndc = v_UV * 2.0 - 1.0;
    vec3 c = u_FallbackColor;
    if (u_UseEnvMap != 0) {
        // The tile contains the 90-degree face plus a gutter per side, so
        // the full tile spans u_FaceNdcScale times the face NDC.
        vec3 dir = ProbeFaceDirection(u_Face, ndc * u_FaceNdcScale);
        c = textureLod(u_EnvMap, dir, u_Lod).rgb;
    }
    FragColor = vec4(c, 1.0);
}
