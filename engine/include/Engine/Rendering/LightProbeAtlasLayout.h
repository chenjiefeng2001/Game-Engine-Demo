#pragma once

#include <cstdint>

namespace Engine::Rendering::LightProbeAtlas {

    // Baked light probe atlas layout: 3x2 faces (+X,-X,+Y,-Y,+Z,-Z).
    // Each face has a kInnerSize px inner region plus a gutter of
    // (1 << kMaxLod) px per side, so every sampled mip level keeps at least
    // one texel of same-face padding around the inner region and mip
    // filtering never blends a neighbouring face. Raising kMaxLod
    // automatically widens the gutter, stride and atlas; the GPU side reads
    // these values as uniforms from the shared definition below.
    inline constexpr uint32_t kMaxLod = 3;
    inline constexpr uint32_t kInnerSize = 128;
    inline constexpr uint32_t kGutter = 1u << kMaxLod; // 8 px per side
    inline constexpr uint32_t kStride = kInnerSize + kGutter * 2; // 144
    inline constexpr uint32_t kColumns = 3;
    inline constexpr uint32_t kRows = 2;
    inline constexpr uint32_t kAtlasWidth = kStride * kColumns;   // 432
    inline constexpr uint32_t kAtlasHeight = kStride * kRows;     // 288
    inline constexpr float kMaxLodF = static_cast<float>(kMaxLod);
    // Full 144 px tile spans stride/inner times the 90-degree face NDC.
    inline constexpr float kFaceNdcScale =
        static_cast<float>(kStride) / static_cast<float>(kInnerSize);

    static_assert(kGutter >= (1u << kMaxLod),
                  "probe gutter must keep >= 1 texel at the max sampled mip");
    static_assert(kInnerSize > 0 && kColumns > 0 && kRows > 0,
                  "probe atlas layout must be non-empty");

} // namespace Engine::Rendering::LightProbeAtlas
