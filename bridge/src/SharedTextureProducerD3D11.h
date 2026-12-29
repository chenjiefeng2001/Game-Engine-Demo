#pragma once

/**
 * @file SharedTextureProducerD3D11.h
 * @brief v1.41 additive D3D11 shared-texture producer for the GL viewport.
 *
 * The producer owns a D3D11 keyed-mutex texture that is registered into the
 * current WGL context through WGL_NV_DX_interop2. The presentation FBO image is
 * copied into that texture on the GPU (no CPU readback) and the exported
 * global shared handle can then be imported by Avalonia's ANGLE/D3D11
 * composition path.
 *
 * This object is fail-soft: without WGL_NV_DX_interop2, without a D3D11
 * adapter that the GL context can reach, or after a device-lost event it
 * reports itself unavailable and the host keeps publishing PBO readback frames.
 */

#include <cstdint>
#include <memory>

struct GladGLContext;

namespace EngineHostBridge {

class SharedTextureProducerD3D11 {
public:
    /// Creates the producer while a GL context is current on the calling thread.
    /// Returns nullptr when a required capability is missing. The returned
    /// object may still be `IsAvailable() == false` after a later device-lost
    /// event.
    static std::unique_ptr<SharedTextureProducerD3D11> Create(
        GladGLContext& gl, uint32_t width, uint32_t height);

    ~SharedTextureProducerD3D11();

    SharedTextureProducerD3D11(const SharedTextureProducerD3D11&) = delete;
    SharedTextureProducerD3D11& operator=(const SharedTextureProducerD3D11&) = delete;

    bool IsAvailable() const noexcept;
    /// 0 = available, 1 = unavailable (unsupported or transient failure),
    /// 2 = D3D11 device removed/lost; managed fallback keeps CPU readback.
    uint32_t Status() const noexcept;

    /// Deterministic test seam: marks the producer device-lost so op 92 reports
    /// status 2 and the editor falls back to the PBO path.
    void SimulateDeviceLostForTest() noexcept;

    /// Recreates the texture at a new size while a GL context is current.
    /// The generation increments and the published frame id resets to 0.
    bool Resize(GladGLContext& gl, uint32_t width, uint32_t height);

    /// Copies the source GL colour texture into the shared texture. Returns
    /// false when the consumer still owns the previous frame (and the host
    /// should simply keep the PBO path for this frame) or when the GL copy
    /// failed. A false return never marks the producer permanently broken
    /// unless `IsAvailable()` turns false.
    bool Publish(GladGLContext& gl, uint32_t sourceTexture,
                 uint32_t width, uint32_t height, uint64_t frameId);

    /// Test seam: takes the consumer side of the keyed mutex, proving that the
    /// producer released key 1 and that the source texture can be read. Returns
    /// false if the consumer side is not currently available.
    bool ConsumeForTest() noexcept;

    uint64_t SharedHandle() const noexcept;
    uint32_t Width() const noexcept;
    uint32_t Height() const noexcept;
    uint32_t Format() const noexcept;
    uint32_t Generation() const noexcept;
    uint64_t FrameId() const noexcept;

    struct Impl;

private:
    SharedTextureProducerD3D11() = default;

    std::unique_ptr<Impl> m_Impl;
};

} // namespace EngineHostBridge
