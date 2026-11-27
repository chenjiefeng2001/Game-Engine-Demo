#version 460 core

in vec2 vUv;

uniform mat4 u_InvViewProjection;
uniform vec3 u_CameraPos;
uniform vec2 u_Resolution;
uniform float u_CellSize;
uniform float u_Opacity;
uniform int u_Visible;

out vec4 FragColor;

float GridLine(vec2 coord, float period)
{
    vec2 scaled = coord / period;
    vec2 derivative = max(fwidth(scaled), vec2(1e-4));
    vec2 distanceToLine = abs(fract(scaled - 0.5) - 0.5) / derivative;
    return 1.0 - min(min(distanceToLine.x, distanceToLine.y), 1.0);
}

void main()
{
    vec2 uv = vUv;
    vec3 top = vec3(0.095, 0.110, 0.145);
    vec3 bottom = vec3(0.035, 0.043, 0.060);
    vec3 color = mix(bottom, top, smoothstep(0.0, 1.0, uv.y));
    float vignette = smoothstep(1.30, 0.25, length(uv - vec2(0.5)));
    color *= mix(0.70, 1.0, vignette);

    if (u_Visible != 0)
    {
        vec4 nearPoint = u_InvViewProjection * vec4(uv * 2.0 - 1.0, -1.0, 1.0);
        vec4 farPoint = u_InvViewProjection * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
        nearPoint /= nearPoint.w;
        farPoint /= farPoint.w;
        vec3 ray = normalize(farPoint.xyz - nearPoint.xyz);

        if (abs(ray.y) > 1e-4)
        {
            float t = -nearPoint.y / ray.y;
            if (t > 0.0)
            {
                vec3 world = nearPoint.xyz + ray * t;
                float distanceToCamera = length(world - u_CameraPos);
                float fade = 1.0 - smoothstep(u_CellSize * 26.0,
                                              u_CellSize * 110.0,
                                              distanceToCamera);
                fade *= clamp(u_Opacity, 0.0, 1.0);
                if (fade > 0.001)
                {
                    vec2 coord = world.xz / max(u_CellSize, 0.01);
                    float minor = GridLine(coord, 1.0);
                    float major = GridLine(coord, 8.0);
                    color = mix(color, vec3(0.34, 0.37, 0.44), minor * 0.30 * fade);
                    color = mix(color, vec3(0.50, 0.54, 0.62), major * 0.62 * fade);

                    vec2 axisDerivative = max(fwidth(world.xz), vec2(1e-4));
                    float xAxis = 1.0 - min(abs(world.z) / axisDerivative.y, 1.0);
                    float zAxis = 1.0 - min(abs(world.x) / axisDerivative.x, 1.0);
                    color = mix(color, vec3(0.92, 0.28, 0.28), xAxis * fade * 0.92);
                    color = mix(color, vec3(0.24, 0.48, 0.98), zAxis * fade * 0.92);
                }
            }
        }
    }

    FragColor = vec4(color, 1.0);
}
