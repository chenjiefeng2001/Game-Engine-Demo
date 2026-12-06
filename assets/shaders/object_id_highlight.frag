#version 460 core

// Selection IDs live in an SSBO so the number of outlined objects is no
// longer capped by a uniform-array limit. The CPU uploads them in ascending
// order, which keeps membership an O(log N) binary search in the mask pass
// and in the fallback path when the R8 mask is unavailable. The mask path
// below only fetches the resolved mask.
layout(std430, binding = 0) buffer SelectionIds
{
    uint u_SelectedIds[];
};

uniform highp isampler2D u_PickIds;
uniform int u_HoverId;
uniform int u_SelectedCount;
uniform sampler2D u_SelectionMask;
uniform int u_UseSelectionMask;
uniform vec4 u_HoverFill;
uniform vec4 u_HoverOutline;
uniform vec4 u_SelectedFill;
uniform vec4 u_SelectedOutline;
uniform ivec2 u_TextureSize;

out vec4 FragColor;

int PickId(ivec2 pixel)
{
    if (pixel.x < 0 || pixel.y < 0 ||
        pixel.x >= u_TextureSize.x || pixel.y >= u_TextureSize.y)
        return 0;
    return texelFetch(u_PickIds, pixel, 0).r;
}

bool IsSelectedId(int id)
{
    if (id <= 0 || u_SelectedCount <= 0)
        return false;
    const uint value = uint(id);
    int low = 0;
    int high = u_SelectedCount - 1;
    while (low <= high)
    {
        const int mid = low + (high - low) / 2;
        const uint candidate = u_SelectedIds[mid];
        if (candidate == value) return true;
        if (candidate < value) low = mid + 1;
        else high = mid - 1;
    }
    return false;
}

bool IsSelected(ivec2 pixel)
{
    if (u_UseSelectionMask != 0)
    {
        if (pixel.x < 0 || pixel.y < 0 ||
            pixel.x >= u_TextureSize.x || pixel.y >= u_TextureSize.y)
            return false;
        return texelFetch(u_SelectionMask, pixel, 0).r > 0.5;
    }
    return IsSelectedId(PickId(pixel));
}

bool IsHover(ivec2 pixel)
{
    const int id = PickId(pixel);
    return id > 0 && id == u_HoverId;
}

bool HasSelectedNeighbour(ivec2 pixel)
{
    return IsSelected(pixel + ivec2(1, 0)) ||
           IsSelected(pixel + ivec2(-1, 0)) ||
           IsSelected(pixel + ivec2(0, 1)) ||
           IsSelected(pixel + ivec2(0, -1));
}

bool HasHoverNeighbour(ivec2 pixel)
{
    return u_HoverId > 0 &&
           (IsHover(pixel + ivec2(1, 0)) ||
            IsHover(pixel + ivec2(-1, 0)) ||
            IsHover(pixel + ivec2(0, 1)) ||
            IsHover(pixel + ivec2(0, -1)));
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    bool selected = IsSelected(pixel);
    bool hovered = !selected && IsHover(pixel);
    bool edge = false;
    if (!selected && !hovered)
        edge = HasSelectedNeighbour(pixel) || HasHoverNeighbour(pixel);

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
