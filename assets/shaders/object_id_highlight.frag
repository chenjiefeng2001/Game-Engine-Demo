#version 460 core

#define MAX_SELECTION_IDS 64

uniform highp isampler2D u_PickIds;
uniform int u_HoverId;
uniform int u_SelectedCount;
uniform int u_SelectedIds[MAX_SELECTION_IDS];
uniform vec4 u_HoverFill;
uniform vec4 u_HoverOutline;
uniform vec4 u_SelectedFill;
uniform vec4 u_SelectedOutline;
uniform ivec2 u_TextureSize;

out vec4 FragColor;

bool IsTarget(ivec2 pixel, int id)
{
    if (id <= 0 || pixel.x < 0 || pixel.y < 0 ||
        pixel.x >= u_TextureSize.x || pixel.y >= u_TextureSize.y)
        return false;
    return texelFetch(u_PickIds, pixel, 0).r == id;
}

bool IsHover(ivec2 pixel) { return IsTarget(pixel, u_HoverId); }

bool IsSelected(ivec2 pixel)
{
    for (int i = 0; i < MAX_SELECTION_IDS && i < u_SelectedCount; ++i)
        if (IsTarget(pixel, u_SelectedIds[i])) return true;
    return false;
}

bool HasNeighbour(ivec2 pixel, bool selected)
{
    for (int i = 0; i < MAX_SELECTION_IDS && i < u_SelectedCount; ++i)
        if (IsTarget(pixel + ivec2(1, 0), u_SelectedIds[i]) ||
            IsTarget(pixel + ivec2(-1, 0), u_SelectedIds[i]) ||
            IsTarget(pixel + ivec2(0, 1), u_SelectedIds[i]) ||
            IsTarget(pixel + ivec2(0, -1), u_SelectedIds[i]))
            return true;
    if (!selected && u_HoverId > 0 &&
        (IsHover(pixel + ivec2(1, 0)) || IsHover(pixel + ivec2(-1, 0)) ||
         IsHover(pixel + ivec2(0, 1)) || IsHover(pixel + ivec2(0, -1))))
        return true;
    return false;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    bool selected = IsSelected(pixel);
    bool hovered = !selected && IsHover(pixel);
    bool edge = false;
    if (!selected && !hovered)
        edge = HasNeighbour(pixel, false);

    if (selected) {
        FragColor = edge ? u_SelectedOutline : u_SelectedFill;
        return;
    }
    if (hovered) {
        FragColor = u_HoverFill;
        return;
    }
    if (edge) {
        FragColor = u_SelectedOutline;
        return;
    }
    discard;
}
