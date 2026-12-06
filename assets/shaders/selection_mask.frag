#version 460 core

// Selection membership is expensive when the outline fragment shader has to
// test five neighbours against a large sorted id set. This pass resolves the
// object-ID attachment once into a single-channel mask, so the outline pass
// becomes one R8 fetch per pixel plus one fetch per neighbour instead of a
// binary search per fetch.
layout(std430, binding = 0) buffer SelectionIds
{
    uint u_SelectedIds[];
};

uniform highp isampler2D u_PickIds;
uniform int u_SelectedCount;
uniform ivec2 u_TextureSize;

layout(location = 0) out float FragMask;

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

void main()
{
    FragMask = IsSelectedId(PickId(ivec2(gl_FragCoord.xy))) ? 1.0 : 0.0;
}
