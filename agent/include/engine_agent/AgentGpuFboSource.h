#pragma once

/**
 * @file AgentGpuFboSource.h
 * @brief GPU multi-target FBO -> AgentFrameSource readback adapter (AI-6.4).
 *
 * Bridges real OpenGL multi-target framebuffers (engine OpenGLFramebuffer
 * layout: RGBA8 color at COLOR_ATTACHMENT0, R32I entity id at
 * COLOR_ATTACHMENT1, depth attachment) to the zero-copy frame observation
 * pipeline:
 *     GPU MRT FBO --glReadPixels--> owned CPU staging surfaces
 *                 --AgentFrameObserver--> ROI/downsample channel views
 *
 * This is an honest renderer adapter: pixels come from the current GL context
 * via glReadPixels, never from synthetic data. OpenGL's bottom-left row order
 * is flipped to canonical top-left frame order. Reverse-Z depth (the engine's
 * PerspectiveCamera convention) is linearized to positive view distance when
 * requested. All validation/GL errors fail closed and leave the previously
 * captured source untouched.
 */

#include "engine_agent/AgentFrameObservation.h"

#include "Engine/OpenGL/OpenGLFramebuffer.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace engine_agent {

inline constexpr uint32_t kAgentGpuFboSupportedChannels =
    static_cast<uint32_t>(AgentFrameChannel::ColorRgba8) |
    static_cast<uint32_t>(AgentFrameChannel::LinearDepth) |
    static_cast<uint32_t>(AgentFrameChannel::ObjectId);

enum class AgentGpuDepthMode : uint32_t {
    /// Return raw window-space depth in [0, 1] without conversion.
    RawWindow = 0,
    /// Engine production reverse-Z perspective (0 = far, 1 = near):
    /// linear distance = near * far / (near + d * (far - near)).
    LinearPerspectiveReverseZ = 1,
    /// Standard OpenGL perspective (0 = near, 1 = far):
    /// linear distance = near * far / (far - d * (far - near)).
    LinearPerspectiveStandard = 2
};

struct AgentGpuFboBinding {
    uint64_t framebuffer = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    /// Color attachment index (0..15); attachment = GL_COLOR_ATTACHMENTn.
    uint32_t colorAttachment = 0;
    /// Entity-id attachment index (0..15); attachment = GL_COLOR_ATTACHMENTn.
    uint32_t objectIdAttachment = 1;
    bool hasColor = true;
    bool hasObjectId = true;
    bool hasDepth = true;
    AgentGpuDepthMode depthMode =
        AgentGpuDepthMode::LinearPerspectiveReverseZ;
    float nearPlane = 0.1f;
    float farPlane = 100.0f;
};

/// Builds a binding matching Engine::OpenGLFramebuffer's production MRT
/// attachments (color attachment 0, pick/id attachment 1, depth texture).
inline AgentGpuFboBinding MakeAgentGpuFboBinding(
    const Engine::OpenGLFramebuffer& framebuffer,
    float nearPlane = 0.1f,
    float farPlane = 100.0f,
    AgentGpuDepthMode depthMode =
        AgentGpuDepthMode::LinearPerspectiveReverseZ) {
    AgentGpuFboBinding binding;
    binding.framebuffer = framebuffer.GetFramebufferID();
    binding.width = framebuffer.GetWidth();
    binding.height = framebuffer.GetHeight();
    binding.colorAttachment = 0;
    binding.objectIdAttachment = 1;
    binding.hasColor = framebuffer.GetColorTextureID() != 0;
    binding.hasObjectId = framebuffer.HasPickTexture();
    binding.hasDepth = framebuffer.GetDepthTextureID() != 0;
    binding.depthMode = depthMode;
    binding.nearPlane = nearPlane;
    binding.farPlane = farPlane;
    return binding;
}

/// Owns the CPU staging buffers read back from one GPU MRT FBO capture.
/// AgentFrameSource returned by Source() references these buffers and stays
/// valid until the next successful Capture() or Reset()/destruction.
class AgentGpuFboFrameSource {
public:
    AgentGpuFboFrameSource() = default;

    /// Captures the requested channels (ColorRgba8 / LinearDepth / ObjectId
    /// only; normal/velocity are not part of an MRT color+id+depth FBO) from
    /// @p binding on the current GL context into freshly allocated staging
    /// surfaces. On any validation or GL error the previous capture and
    /// Source() remain unchanged.
    bool Capture(
        GladGLContext& gl,
        const AgentGpuFboBinding& binding,
        uint64_t frameId,
        uint32_t requestedMask = kAgentGpuFboSupportedChannels) {
        if (!ValidateBinding(binding) || frameId == 0 ||
            !IsAgentFrameChannelMaskValid(requestedMask)) {
            return false;
        }
        const uint32_t colorBit =
            static_cast<uint32_t>(AgentFrameChannel::ColorRgba8);
        const uint32_t depthBit =
            static_cast<uint32_t>(AgentFrameChannel::LinearDepth);
        const uint32_t objectIdBit =
            static_cast<uint32_t>(AgentFrameChannel::ObjectId);
        if ((requestedMask & ~kAgentGpuFboSupportedChannels) != 0)
            return false;
        if ((requestedMask & colorBit) && !binding.hasColor) return false;
        if ((requestedMask & depthBit) && !binding.hasDepth) return false;
        if ((requestedMask & objectIdBit) && !binding.hasObjectId)
            return false;
        if ((requestedMask & depthBit) &&
            binding.depthMode != AgentGpuDepthMode::RawWindow) {
            if (!std::isfinite(binding.nearPlane) ||
                !std::isfinite(binding.farPlane) ||
                binding.nearPlane <= 0.0f ||
                binding.farPlane <= binding.nearPlane) {
                return false;
            }
        }
        if (!HasUsableContext(gl)) return false;

        const size_t width = binding.width;
        const size_t height = binding.height;
        const size_t pixelCount = width * height;
        std::vector<uint8_t> color;
        std::vector<float> depth;
        std::vector<int32_t> objectId;
        try {
            if (requestedMask & colorBit) color.resize(pixelCount * 4u);
            if (requestedMask & depthBit) depth.resize(pixelCount);
            if (requestedMask & objectIdBit) objectId.resize(pixelCount);
        } catch (...) {
            return false;
        }

        // Drain any stale caller error so our per-read GetError checks only
        // observe operations issued below.
        while (gl.GetError() != GL_NO_ERROR) {
        }

        GLint previousReadFbo = 0;
        GLint previousDrawFbo = 0;
        gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFbo);
        gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDrawFbo);
        struct RestoreFramebuffer {
            GladGLContext& gl;
            GLint readFbo;
            GLint drawFbo;
            ~RestoreFramebuffer() {
                gl.BindFramebuffer(GL_READ_FRAMEBUFFER,
                                   static_cast<GLuint>(readFbo));
                gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,
                                   static_cast<GLuint>(drawFbo));
            }
        } restore{gl, previousReadFbo, previousDrawFbo};

        gl.BindFramebuffer(GL_FRAMEBUFFER,
                           static_cast<GLuint>(binding.framebuffer));
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) !=
            GL_FRAMEBUFFER_COMPLETE) {
            return false;
        }
        GLint previousReadBuffer = GL_COLOR_ATTACHMENT0;
        gl.GetIntegerv(GL_READ_BUFFER, &previousReadBuffer);

        const GLsizei glWidth = static_cast<GLsizei>(binding.width);
        const GLsizei glHeight = static_cast<GLsizei>(binding.height);

        bool ok = true;
        if (requestedMask & colorBit) {
            gl.ReadBuffer(static_cast<GLenum>(
                GL_COLOR_ATTACHMENT0 + binding.colorAttachment));
            gl.ReadPixels(0, 0, glWidth, glHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                          color.data());
            if (gl.GetError() != GL_NO_ERROR) {
                ok = false;
            } else {
                FlipRows(color, width * 4u, binding.height);
            }
        }
        if (ok && (requestedMask & objectIdBit)) {
            gl.ReadBuffer(static_cast<GLenum>(
                GL_COLOR_ATTACHMENT0 + binding.objectIdAttachment));
            gl.ReadPixels(0, 0, glWidth, glHeight, GL_RED_INTEGER, GL_INT,
                          objectId.data());
            if (gl.GetError() != GL_NO_ERROR) {
                ok = false;
            } else {
                FlipRows(objectId, width, binding.height);
            }
        }
        if (ok && (requestedMask & depthBit)) {
            gl.ReadPixels(0, 0, glWidth, glHeight, GL_DEPTH_COMPONENT,
                          GL_FLOAT, depth.data());
            if (gl.GetError() != GL_NO_ERROR) {
                ok = false;
            } else {
                FlipRows(depth, width, binding.height);
                if (binding.depthMode != AgentGpuDepthMode::RawWindow) {
                    LinearizeDepth(depth, binding);
                }
            }
        }
        // Restore the target FBO's original read buffer state.
        gl.ReadBuffer(static_cast<GLenum>(previousReadBuffer));
        if (!ok) return false;

        m_Color.swap(color);
        m_Depth.swap(depth);
        m_ObjectId.swap(objectId);
        m_Source = BuildSource(binding, frameId, requestedMask);
        return true;
    }

    /// Captures then feeds the result into an AgentFrameObserver in one call.
    /// Failure (capture or ROI/downsample validation) leaves @p out untouched.
    bool Observe(
        GladGLContext& gl,
        const AgentGpuFboBinding& binding,
        AgentFrameObserver& observer,
        uint64_t frameId,
        uint32_t requestedMask = kAgentGpuFboSupportedChannels,
        uint32_t roiX = 0,
        uint32_t roiY = 0,
        uint32_t roiWidth = 0,
        uint32_t roiHeight = 0,
        uint32_t downsample = 1,
        AgentFrameObservation* out = nullptr) {
        if (!out) return false;
        if (!Capture(gl, binding, frameId, requestedMask)) return false;
        return observer.Observe(Source(), requestedMask, roiX, roiY, roiWidth,
                                roiHeight, downsample, *out);
    }

    /// Returns the latest successful capture (zeroed before first capture or
    /// after Reset). Views point into buffers owned by this adapter.
    const AgentFrameSource& Source() const { return m_Source; }

    void Reset() {
        m_Source = AgentFrameSource{};
        m_Color.clear();
        m_Depth.clear();
        m_ObjectId.clear();
    }

private:
    static bool ValidateBinding(const AgentGpuFboBinding& binding) {
        if (binding.framebuffer == 0 || binding.width == 0 ||
            binding.height == 0 ||
            binding.width > kAgentFrameMaxDimension ||
            binding.height > kAgentFrameMaxDimension) {
            return false;
        }
        if (binding.colorAttachment > 15u ||
            binding.objectIdAttachment > 15u) {
            return false;
        }
        if (binding.depthMode != AgentGpuDepthMode::RawWindow &&
            binding.depthMode !=
                AgentGpuDepthMode::LinearPerspectiveReverseZ &&
            binding.depthMode !=
                AgentGpuDepthMode::LinearPerspectiveStandard) {
            return false;
        }
        return true;
    }

    static bool HasUsableContext(GladGLContext& gl) {
        if (glfwGetCurrentContext() == nullptr) return false;
        return gl.BindFramebuffer != nullptr && gl.ReadBuffer != nullptr &&
               gl.ReadPixels != nullptr && gl.GetIntegerv != nullptr &&
               gl.CheckFramebufferStatus != nullptr &&
               gl.GetError != nullptr;
    }

    template <typename T>
    static void FlipRows(std::vector<T>& data, size_t rowElements,
                         uint32_t height) {
        if (height <= 1u || rowElements == 0) return;
        for (uint32_t y = 0; y < height / 2u; ++y) {
            T* top = data.data() + static_cast<size_t>(y) * rowElements;
            T* bottom = data.data() +
                        static_cast<size_t>(height - 1u - y) * rowElements;
            for (size_t x = 0; x < rowElements; ++x) {
                std::swap(top[x], bottom[x]);
            }
        }
    }

    static void LinearizeDepth(std::vector<float>& depth,
                               const AgentGpuFboBinding& binding) {
        const float nearPlane = binding.nearPlane;
        const float farPlane = binding.farPlane;
        const float nearFar = nearPlane * farPlane;
        const float range = farPlane - nearPlane;
        const bool reverse =
            binding.depthMode ==
            AgentGpuDepthMode::LinearPerspectiveReverseZ;
        for (float& value : depth) {
            const float clamped = std::clamp(value, 0.0f, 1.0f);
            const float denominator = reverse
                ? nearPlane + clamped * range
                : farPlane - clamped * range;
            value = denominator > 0.0f ? nearFar / denominator
                                       : farPlane;
        }
    }

    AgentFrameSource BuildSource(const AgentGpuFboBinding& binding,
                                 uint64_t frameId,
                                 uint32_t requestedMask) const {
        AgentFrameSource source;
        source.frameId = frameId;
        source.width = binding.width;
        source.height = binding.height;
        const uint32_t colorBit =
            static_cast<uint32_t>(AgentFrameChannel::ColorRgba8);
        const uint32_t depthBit =
            static_cast<uint32_t>(AgentFrameChannel::LinearDepth);
        const uint32_t objectIdBit =
            static_cast<uint32_t>(AgentFrameChannel::ObjectId);
        if (requestedMask & colorBit) {
            source.color.data = m_Color.data();
            source.color.width = binding.width;
            source.color.height = binding.height;
            source.color.rowPitchBytes =
                static_cast<size_t>(binding.width) * 4u;
        }
        if (requestedMask & depthBit) {
            source.depth.data =
                reinterpret_cast<const uint8_t*>(m_Depth.data());
            source.depth.width = binding.width;
            source.depth.height = binding.height;
            source.depth.rowPitchBytes =
                static_cast<size_t>(binding.width) * sizeof(float);
        }
        if (requestedMask & objectIdBit) {
            source.objectId.data =
                reinterpret_cast<const uint8_t*>(m_ObjectId.data());
            source.objectId.width = binding.width;
            source.objectId.height = binding.height;
            source.objectId.rowPitchBytes =
                static_cast<size_t>(binding.width) * sizeof(int32_t);
        }
        return source;
    }

    std::vector<uint8_t> m_Color;
    std::vector<float> m_Depth;
    std::vector<int32_t> m_ObjectId;
    AgentFrameSource m_Source;
};

}  // namespace engine_agent
