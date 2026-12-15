/**
 * @file GL46SwapChain.cpp
 * @brief GL46 交换链 + 队列实现（9.267）
 *
 * GL46 交换链是无头后备缓冲链：后备缓冲为设备纹理（可经
 * BeginRendering 作用域直接渲染），Present 仅推进当前索引并
 * 排空 GL 管线。真正的窗口呈现（glfwSwapBuffers）归宿主窗口
 * 路径，不属于 RHI 设备（设备不持有窗口句柄）。
 *
 * 注意：GL46Buffer 析构在 GL46Device.cpp 中
 */

#include "Engine/Core/RHI/GL46AZDODevice.h"

#include <algorithm>

namespace Engine {
namespace RHI {

// GL46Buffer 的析构在 GL46Device.cpp 中实现

uint32_t GL46Texture::GetWidth() const noexcept { return m_Width; }
uint32_t GL46Texture::GetHeight() const noexcept { return m_Height; }
Format GL46Texture::GetFormat() const noexcept { return m_Format; }

GL46SwapChain::GL46SwapChain(GL46Device* owner, GladGLContext* gl,
                             const SwapChainDesc& desc)
    : m_Owner(owner), m_GL(gl), m_Format(desc.format),
      m_Width(desc.width), m_Height(desc.height) {
    m_RequestedCount = (std::max)(1u, (std::min)(4u, desc.bufferCount));
    Rebuild(desc.width, desc.height);
}

void GL46SwapChain::Rebuild(uint32_t width, uint32_t height) {
    m_Width = width;
    m_Height = height;
    m_BackBuffers.clear();
    if (!m_Owner) return;
    const size_t buffers = m_RequestedCount;
    m_BackBuffers.reserve(buffers);
    for (size_t i = 0; i < buffers; ++i) {
        TextureDesc td;
        td.width = width;
        td.height = height;
        td.format = m_Format;
        m_BackBuffers.push_back(m_Owner->CreateTexture(td));
    }
    if (m_Current >= m_BackBuffers.size()) m_Current = 0;
}

void GL46SwapChain::Present() {
    if (m_GL) m_GL->Finish();
    if (!m_BackBuffers.empty()) {
        m_Current = (m_Current + 1) % static_cast<uint32_t>(m_BackBuffers.size());
    }
}

void GL46SwapChain::Resize(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return;
    if (width == m_Width && height == m_Height) return;
    Rebuild(width, height);
}

IRHITexture* GL46SwapChain::GetBackBuffer(uint32_t idx) const {
    return idx < m_BackBuffers.size() ? m_BackBuffers[idx].get() : nullptr;
}

uint32_t GL46SwapChain::GetCurrentBackBufferIndex() const { return m_Current; }

uint32_t GL46SwapChain::GetBufferCount() const {
    return static_cast<uint32_t>(m_BackBuffers.size());
}

void GL46Queue::ExecuteCommandLists(uint32 count, IRHICommandList** lists) {
    for (uint32_t i = 0; i < count; ++i) {
        auto* cmd = static_cast<GL46CommandList*>(lists[i]);
        cmd->ExecuteOnMainThread();
    }
    // Dispatch 等 GL 命令已由 CommandList 方法直接执行。
    // ExecuteCommandLists 后需要确保 GPU 可见性
}

void GL46Queue::WaitIdle() {
    // Immediate mode: submitted work is already in the GL pipe;
    // Finish is the queue-level completion point (mirrors
    // GL46Device::WaitIdle). Null when the device is a stub.
    if (m_GL) m_GL->Finish();
}

QueueType GL46Queue::GetType() const noexcept { return QueueType::Graphics; }

} // namespace RHI
} // namespace Engine
