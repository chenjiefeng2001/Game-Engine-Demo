#version 460 core
// GPU particle billboard fragment shader (9.319): soft circular mask.
in vec2 v_TexCoord;
in vec4 v_Color;
out vec4 o_Color;

void main() {
    vec2 centered = v_TexCoord - vec2(0.5);
    float dist = length(centered);
    if (dist > 0.5) discard;
    float alpha = smoothstep(0.5, 0.0, dist) * v_Color.a;
    o_Color = vec4(v_Color.rgb, alpha);
}
