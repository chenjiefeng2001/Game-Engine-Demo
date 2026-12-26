#pragma once

/**
 * @file AgentFrameObservation.h
 * @brief Zero-copy multi-channel frame observation pipeline (AI-2 / 9.449).
 *
 * Produces read-only views over caller-owned frame surfaces without copying
 * pixels or allocating heap memory inside Observe():
 *   - RGB Color (RGBA8), Linear Depth (float), Object-ID (uint32),
 *     World Normal (3x float), Velocity (2x float)
 *   - on-demand channel selection
 *   - ROI crop and integer downsample are expressed via view pointer + byte
 *     strides (rowStrideBytes / pixelStrideBytes), never by repacking pixels
 *   - atomic failure: every requested channel is validated before the output
 *     observation is written; malformed sources/ROI/downsample leave `out`
 *     untouched
 *
 * The observer rejects regressing frame ids (stale frames) but permits
 * multiple ROI/channel observations of the same frame id.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace engine_agent {

enum class AgentFrameChannel : uint32_t {
    ColorRgba8 = 1u << 0,
    LinearDepth = 1u << 1,
    ObjectId = 1u << 2,
    WorldNormal = 1u << 3,
    Velocity = 1u << 4
};

inline constexpr uint32_t kAgentFrameChannelAll =
    static_cast<uint32_t>(AgentFrameChannel::ColorRgba8) |
    static_cast<uint32_t>(AgentFrameChannel::LinearDepth) |
    static_cast<uint32_t>(AgentFrameChannel::ObjectId) |
    static_cast<uint32_t>(AgentFrameChannel::WorldNormal) |
    static_cast<uint32_t>(AgentFrameChannel::Velocity);

inline constexpr uint32_t kAgentFrameChannelCount = 5;
inline constexpr uint32_t kAgentFrameMaxDimension = 16384;
inline constexpr uint32_t kAgentFrameMaxDownsample = 64;

struct AgentFrameSurface {
    const uint8_t* data = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    size_t rowPitchBytes = 0;  ///< 0 = tightly packed width * elementBytes
};

struct AgentFrameSource {
    uint64_t frameId = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    AgentFrameSurface color;
    AgentFrameSurface depth;
    AgentFrameSurface objectId;
    AgentFrameSurface normal;
    AgentFrameSurface velocity;
};

struct AgentFrameChannelView {
    AgentFrameChannel channel = AgentFrameChannel::ColorRgba8;
    const uint8_t* data = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t elementBytes = 0;
    size_t rowStrideBytes = 0;
    size_t pixelStrideBytes = 0;
    bool valid = false;

    const uint8_t* ElementAt(uint32_t x, uint32_t y) const {
        if (!valid || x >= width || y >= height || !data) return nullptr;
        return data + static_cast<size_t>(y) * rowStrideBytes +
               static_cast<size_t>(x) * pixelStrideBytes;
    }
};

struct AgentFrameObservation {
    uint64_t frameId = 0;
    uint32_t fullWidth = 0;
    uint32_t fullHeight = 0;
    uint32_t requestedMask = 0;
    uint32_t roiX = 0;
    uint32_t roiY = 0;
    uint32_t roiWidth = 0;
    uint32_t roiHeight = 0;
    uint32_t downsample = 1;
    AgentFrameChannelView channels[kAgentFrameChannelCount];
    bool complete = false;
};

inline uint32_t AgentFrameChannelIndex(AgentFrameChannel channel) {
    switch (channel) {
        case AgentFrameChannel::ColorRgba8: return 0;
        case AgentFrameChannel::LinearDepth: return 1;
        case AgentFrameChannel::ObjectId: return 2;
        case AgentFrameChannel::WorldNormal: return 3;
        case AgentFrameChannel::Velocity: return 4;
    }
    return kAgentFrameChannelCount;
}

inline uint32_t AgentFrameChannelElementBytes(AgentFrameChannel channel) {
    switch (channel) {
        case AgentFrameChannel::ColorRgba8: return 4;
        case AgentFrameChannel::LinearDepth: return 4;
        case AgentFrameChannel::ObjectId: return 4;
        case AgentFrameChannel::WorldNormal: return 12;
        case AgentFrameChannel::Velocity: return 8;
    }
    return 0;
}

inline uint32_t AgentFrameChannelBit(AgentFrameChannel channel) {
    return static_cast<uint32_t>(channel);
}

inline bool IsAgentFrameChannelMaskValid(uint32_t mask) {
    return mask != 0 && (mask & ~kAgentFrameChannelAll) == 0;
}

inline bool FindAgentFrameChannel(const AgentFrameObservation& observation,
                                  AgentFrameChannel channel,
                                  const AgentFrameChannelView** outView) {
    if (!outView) return false;
    const uint32_t index = AgentFrameChannelIndex(channel);
    if (index >= kAgentFrameChannelCount) return false;
    const AgentFrameChannelView& view = observation.channels[index];
    if (!view.valid || view.channel != channel) return false;
    *outView = &view;
    return true;
}

inline bool ValidateAgentFrameSurface(const AgentFrameSurface& surface,
                                      uint32_t width, uint32_t height,
                                      uint32_t elementBytes,
                                      size_t& outRowPitch) {
    if (!surface.data || elementBytes == 0 || width == 0 || height == 0 ||
        width > kAgentFrameMaxDimension || height > kAgentFrameMaxDimension) {
        return false;
    }
    if (surface.width != width || surface.height != height) return false;
    const size_t minPitch = static_cast<size_t>(width) * elementBytes;
    const size_t pitch =
        surface.rowPitchBytes == 0 ? minPitch : surface.rowPitchBytes;
    if (pitch < minPitch) return false;
    if (pitch > (std::numeric_limits<size_t>::max)() / height) {
        return false;
    }
    if (pitch * height >
        (std::numeric_limits<size_t>::max)() - elementBytes) {
        return false;
    }
    outRowPitch = pitch;
    return true;
}

inline bool BuildAgentFrameChannelView(const AgentFrameSurface& surface,
                                       AgentFrameChannel channel,
                                       uint32_t fullWidth, uint32_t fullHeight,
                                       uint32_t roiX, uint32_t roiY,
                                       uint32_t roiWidth, uint32_t roiHeight,
                                       uint32_t downsample,
                                       AgentFrameChannelView& outView,
                                       bool& outPresent) {
    const uint32_t elementBytes = AgentFrameChannelElementBytes(channel);
    if (elementBytes == 0) return false;
    const bool empty = surface.data == nullptr && surface.width == 0 &&
                       surface.height == 0;
    if (empty) {
        outPresent = false;
        outView = AgentFrameChannelView{};
        return true;
    }
    size_t rowPitch = 0;
    if (!ValidateAgentFrameSurface(surface, fullWidth, fullHeight,
                                   elementBytes, rowPitch)) {
        return false;
    }
    AgentFrameChannelView view;
    view.channel = channel;
    view.width = (roiWidth + downsample - 1) / downsample;
    view.height = (roiHeight + downsample - 1) / downsample;
    if (view.width == 0 || view.height == 0) return false;
    view.elementBytes = elementBytes;
    view.rowStrideBytes = rowPitch * static_cast<size_t>(downsample);
    view.pixelStrideBytes =
        static_cast<size_t>(elementBytes) * static_cast<size_t>(downsample);
    view.data = surface.data + static_cast<size_t>(roiY) * rowPitch +
                static_cast<size_t>(roiX) * elementBytes;
    view.valid = true;
    outView = view;
    outPresent = true;
    return true;
}

class AgentFrameObserver {
public:
    /**
     * Observe @p source into @p out. No heap allocation, no pixel copy; on
     * failure @p out is untouched. Same-frame ROI queries are allowed, stale
     * (regressing) frame ids are rejected.
     */
    bool Observe(const AgentFrameSource& source, uint32_t requestedMask,
                 uint32_t roiX, uint32_t roiY, uint32_t roiWidth,
                 uint32_t roiHeight, uint32_t downsample,
                 AgentFrameObservation& out) noexcept {
        if (source.frameId == 0 || source.width == 0 || source.height == 0 ||
            source.width > kAgentFrameMaxDimension ||
            source.height > kAgentFrameMaxDimension) {
            return false;
        }
        if (!IsAgentFrameChannelMaskValid(requestedMask)) return false;
        if (downsample == 0 || downsample > kAgentFrameMaxDownsample)
            return false;
        if (source.frameId < m_LastFrameId) return false;

        uint32_t effectiveX = roiX;
        uint32_t effectiveY = roiY;
        uint32_t effectiveW = roiWidth;
        uint32_t effectiveH = roiHeight;
        if (roiWidth == 0 && roiHeight == 0) {
            effectiveX = 0;
            effectiveY = 0;
            effectiveW = source.width;
            effectiveH = source.height;
        } else {
            if (roiWidth == 0 || roiHeight == 0) return false;
            if (roiX >= source.width || roiY >= source.height) return false;
            if (roiWidth > source.width - roiX ||
                roiHeight > source.height - roiY) {
                return false;
            }
        }
        if (effectiveW == 0 || effectiveH == 0) return false;

        const AgentFrameSurface* surfaces[kAgentFrameChannelCount] = {
            &source.color, &source.depth, &source.objectId, &source.normal,
            &source.velocity};
        const AgentFrameChannel channels[kAgentFrameChannelCount] = {
            AgentFrameChannel::ColorRgba8, AgentFrameChannel::LinearDepth,
            AgentFrameChannel::ObjectId, AgentFrameChannel::WorldNormal,
            AgentFrameChannel::Velocity};

        AgentFrameObservation result;
        result.frameId = source.frameId;
        result.fullWidth = source.width;
        result.fullHeight = source.height;
        result.requestedMask = requestedMask;
        result.roiX = effectiveX;
        result.roiY = effectiveY;
        result.roiWidth = effectiveW;
        result.roiHeight = effectiveH;
        result.downsample = downsample;
        for (uint32_t i = 0; i < kAgentFrameChannelCount; ++i) {
            const bool requested =
                (requestedMask & AgentFrameChannelBit(channels[i])) != 0;
            const AgentFrameSurface& surface = *surfaces[i];
            if (!requested) {
                // Unrequested channels must still be structurally valid if
                // supplied; absent surfaces stay absent.
                const bool absent = surface.data == nullptr &&
                                    surface.width == 0 &&
                                    surface.height == 0;
                if (!absent) {
                    size_t pitch = 0;
                    if (!ValidateAgentFrameSurface(
                            surface, source.width, source.height,
                            AgentFrameChannelElementBytes(channels[i]),
                            pitch)) {
                        return false;
                    }
                }
                continue;
            }
            AgentFrameChannelView view;
            bool present = false;
            if (!BuildAgentFrameChannelView(
                    surface, channels[i], source.width, source.height,
                    effectiveX, effectiveY, effectiveW, effectiveH,
                    downsample, view, present) ||
                !present) {
                return false;
            }
            result.channels[i] = view;
        }
        result.complete = true;
        out = result;
        m_LastFrameId = source.frameId;
        ++m_ObservedCount;
        return true;
    }

    uint64_t LastFrameId() const { return m_LastFrameId; }
    uint64_t ObservedCount() const { return m_ObservedCount; }

    void Reset() {
        m_LastFrameId = 0;
        m_ObservedCount = 0;
    }

private:
    uint64_t m_LastFrameId = 0;
    uint64_t m_ObservedCount = 0;
};

inline bool ReadAgentFrameColorPixel(const AgentFrameChannelView& view,
                                     uint32_t x, uint32_t y,
                                     uint8_t outRgba[4]) {
    if (!outRgba || view.channel != AgentFrameChannel::ColorRgba8 ||
        view.elementBytes != 4) {
        return false;
    }
    const uint8_t* p = view.ElementAt(x, y);
    if (!p) return false;
    std::memcpy(outRgba, p, 4);
    return true;
}

inline bool ReadAgentFrameDepthPixel(const AgentFrameChannelView& view,
                                     uint32_t x, uint32_t y, float& outDepth) {
    if (view.channel != AgentFrameChannel::LinearDepth ||
        view.elementBytes != 4) {
        return false;
    }
    const uint8_t* p = view.ElementAt(x, y);
    if (!p) return false;
    std::memcpy(&outDepth, p, 4);
    return true;
}

inline bool ReadAgentFrameObjectIdPixel(const AgentFrameChannelView& view,
                                        uint32_t x, uint32_t y,
                                        uint32_t& outId) {
    if (view.channel != AgentFrameChannel::ObjectId ||
        view.elementBytes != 4) {
        return false;
    }
    const uint8_t* p = view.ElementAt(x, y);
    if (!p) return false;
    std::memcpy(&outId, p, 4);
    return true;
}

inline bool ReadAgentFrameNormalPixel(const AgentFrameChannelView& view,
                                      uint32_t x, uint32_t y,
                                      float outNormal[3]) {
    if (!outNormal || view.channel != AgentFrameChannel::WorldNormal ||
        view.elementBytes != 12) {
        return false;
    }
    const uint8_t* p = view.ElementAt(x, y);
    if (!p) return false;
    std::memcpy(outNormal, p, 12);
    return true;
}

inline bool ReadAgentFrameVelocityPixel(const AgentFrameChannelView& view,
                                        uint32_t x, uint32_t y,
                                        float outVelocity[2]) {
    if (!outVelocity || view.channel != AgentFrameChannel::Velocity ||
        view.elementBytes != 8) {
        return false;
    }
    const uint8_t* p = view.ElementAt(x, y);
    if (!p) return false;
    std::memcpy(outVelocity, p, 8);
    return true;
}

}  // namespace engine_agent
