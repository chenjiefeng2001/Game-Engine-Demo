#pragma once

/**
 * @file PresentationSurfaceD3D12.h
 * @brief v1.30 additive D3D12 presentation sink for the editor bridge.
 *
 * This object is a FAIL-SOFT sink: it never replaces the GL readback path,
 * never touches GL state, and never aborts the runtime loop. It is owned by
 * the EngineHost runtime thread.
 */

#include <cstdint>
#include <memory>

namespace EngineHostBridge {

class PresentationSurfaceD3D12 {
public:
    static std::unique_ptr<PresentationSurfaceD3D12> Create(
        uint64_t hwnd, uint32_t width, uint32_t height);
    ~PresentationSurfaceD3D12();

    PresentationSurfaceD3D12(const PresentationSurfaceD3D12&) = delete;
    PresentationSurfaceD3D12& operator=(const PresentationSurfaceD3D12&) = delete;

    bool Resize(uint32_t width, uint32_t height);
    bool Present();
    bool IsDeviceLost() const noexcept;

    uint32_t Width() const noexcept { return m_Width; }
    uint32_t Height() const noexcept { return m_Height; }
    uint32_t BufferCount() const noexcept;
    uint32_t BackBufferIndex() const noexcept;
    uint64_t PresentCount() const noexcept { return m_PresentCount; }

private:
    PresentationSurfaceD3D12() = default;

    struct Impl;
    std::unique_ptr<Impl> m_Impl;
    uint32_t m_Width{0};
    uint32_t m_Height{0};
    uint64_t m_PresentCount{0};
};

} // namespace EngineHostBridge
