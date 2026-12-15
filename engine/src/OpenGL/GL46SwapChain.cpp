/**
 * @file GL46SwapChain.cpp
 * @brief GL46 交换链 + 队列实现
 *
 * 注意：GL46Buffer 析构现在在 GL46Device.cpp 中
 */

#include "Engine/Core/RHI/GL46AZDODevice.h"

namespace Engine {
namespace RHI {

// GL46Buffer 的析构在 GL46Device.cpp 中实现
// 此文件仅包含无冲突的函数

uint32_t GL46Texture::GetWidth() const noexcept { return m_Width; }
uint32_t GL46Texture::GetHeight() const noexcept { return m_Height; }
Format GL46Texture::GetFormat() const noexcept { return m_Format; }

void GL46SwapChain::Present() {}
void GL46SwapChain::Resize(uint32_t, uint32_t) {}
IRHITexture* GL46SwapChain::GetBackBuffer(uint32_t) const { return nullptr; }
uint32_t GL46SwapChain::GetCurrentBackBufferIndex() const { return 0; }
uint32_t GL46SwapChain::GetBufferCount() const { return 1; }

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