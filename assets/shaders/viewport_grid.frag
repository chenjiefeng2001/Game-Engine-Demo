#version 460 core

in vec2 vUv;

uniform mat4 u_InvViewProjection;
uniform vec3 u_CameraPos;
uniform vec2 u_Resolution;
uniform float u_CellSize;
uniform float u_Opacity;
uniform int u_Visible;

out vec4 FragColor;

// Screen-space stable line coverage. fwidth() keeps one-pixel lines readable
// from centimetres to kilometres without aliasing into a solid block.
float GridLine(vec2 worldXz, float cellSize)
{
    vec2 scaled = worldXz / max(cellSize, 1e-5);
    vec2 derivative = max(fwidth(scaled), vec2(1e-5));
    vec2 distanceToLine = abs(fract(scaled - 0.5) - 0.5) / derivative;
    return 1.0 - min(min(distanceToLine.x, distanceToLine.y), 1.0);
}

void main()
{
    vec2 uv = vUv;
    // Neutral work-surface grey. It reads as a viewport in both Nova themes
    // instead of a black patch under the light surface system.
    vec3 top = vec3(0.231, 0.259, 0.322);
    vec3 bottom = vec3(0.137, 0.157, 0.200);
    vec3 color = mix(bottom, top, smoothstep(0.0, 1.0, uv.y));
    float vignette = smoothstep(1.30, 0.25, length(uv - vec2(0.5)));
    color *= mix(0.78, 1.0, vignette);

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

                // Logarithmic multi-tier LOD: when the camera rises by 10x the
                // fine tier advances one decade, while the two coarser tiers
                // stay visible. The fine tier fades exactly where the next
                // decade takes over, so zooming can never erase the grid.
                float cameraHeight = max(abs(u_CameraPos.y), 0.5);
                float lod = log(cameraHeight) / log(10.0);
                float tier = floor(lod);
                float tierAlpha = fract(lod);
                float baseCell = max(u_CellSize, 1e-4);
                float cell0 = max(0.001, pow(10.0, tier - 1.0) * baseCell);
                float cell1 = cell0 * 10.0;
                float cell2 = cell0 * 100.0;

                float fineFade = 1.0 - smoothstep(0.30, 0.85, tierAlpha);
                float horizonFade = pow(clamp(abs(ray.y), 0.0, 1.0), 0.65);
                float distanceFade = 1.0 - smoothstep(cell2 * 20.0,
                                                      cell2 * 90.0,
                                                      distanceToCamera);
                float fade = clamp(u_Opacity, 0.0, 1.0) *
                             horizonFade * distanceFade;

                if (fade > 0.001)
                {
                    float fine = GridLine(world.xz, cell0) * fineFade;
                    float middle = GridLine(world.xz, cell1);
                    float coarse = GridLine(world.xz, cell2);

                    color = mix(color, vec3(0.55, 0.60, 0.68),
                                fine * 0.20 * fade);
                    color = mix(color, vec3(0.62, 0.67, 0.75),
                                middle * 0.34 * fade);
                    color = mix(color, vec3(0.78, 0.83, 0.90),
                                coarse * 0.58 * fade);

                    // World X / Z axes remain readable at every LOD.
                    vec2 axisWidth = max(fwidth(world.xz), vec2(1e-4));
                    float xAxis = 1.0 - min(abs(world.z) / axisWidth.y, 1.0);
                    float zAxis = 1.0 - min(abs(world.x) / axisWidth.x, 1.0);
                    color = mix(color, vec3(0.92, 0.28, 0.28),
                                xAxis * fade * 0.92);
                    color = mix(color, vec3(0.24, 0.48, 0.98),
                                zAxis * fade * 0.92);
                }
            }
        }
    }

    FragColor = vec4(color, 1.0);
}
