#version 460 core
// FXAA 3.11 (quality subset): luma edge detection with an early
// out on flat areas, then a directional blur along the detected
// edge. Replaces the former neighbourhood-average approximation
// (9.275), whose edge behaviour was untested.
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Color;
in vec2 v_UV;
uniform vec2 u_TexelSize;

float Luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec2 uv = v_UV;
    vec3 rgbM  = texture(u_Color, uv).rgb;
    vec3 rgbNW = texture(u_Color, uv + vec2(-1.0, -1.0) * u_TexelSize).rgb;
    vec3 rgbNE = texture(u_Color, uv + vec2( 1.0, -1.0) * u_TexelSize).rgb;
    vec3 rgbSW = texture(u_Color, uv + vec2(-1.0,  1.0) * u_TexelSize).rgb;
    vec3 rgbSE = texture(u_Color, uv + vec2( 1.0,  1.0) * u_TexelSize).rgb;
    float lumaM  = Luma(rgbM);
    float lumaNW = Luma(rgbNW);
    float lumaNE = Luma(rgbNE);
    float lumaSW = Luma(rgbSW);
    float lumaSE = Luma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    // Flat region: keep the original sample (exact passthrough).
    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125)) {
        FragColor = vec4(rgbM, 1.0);
        return;
    }

    // Edge direction from the luma gradient of the 2x2 neighbourhood.
    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 / 8.0),
                          1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u_TexelSize;

    // Two-tap average (rgbA) and a wider four-tap average (rgbB);
    // rgbB is only used when it stays inside the local luma range.
    vec3 rgbA = 0.5 * (texture(u_Color, uv + dir * (1.0 / 3.0 - 0.5)).rgb +
                      texture(u_Color, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(u_Color, uv + dir * -0.5).rgb +
                                    texture(u_Color, uv + dir *  0.5).rgb);
    float lumaB = Luma(rgbB);
    FragColor = vec4(
        (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB, 1.0);
}
