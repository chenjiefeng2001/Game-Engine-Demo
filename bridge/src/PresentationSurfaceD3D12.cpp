/**
 * @file PresentationSurfaceD3D12.cpp
 * @brief Additive D3D12 presentation sink; GL readback path stays authoritative.
 */

#include "PresentationSurfaceD3D12.h"

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
#include "Engine/Core/RHI/D3D12IRHIDevice.h"
#endif
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#endif

namespace EngineHostBridge {

struct PresentationSurfaceD3D12::Impl {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    std::unique_ptr<Engine::RHI::IRHIDevice> device;
    std::unique_ptr<Engine::RHI::IRHISwapChain> swapChain;
    bool comInitialized{false};
#endif
};

std::unique_ptr<PresentationSurfaceD3D12> PresentationSurfaceD3D12::Create(
    uint64_t hwnd, uint32_t width, uint32_t height) {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    if (!hwnd || width == 0 || height == 0) return nullptr;
    if (!IsWindow(reinterpret_cast<HWND>(static_cast<uintptr_t>(hwnd)))) return nullptr;
    if (!Engine::RHI::HasD3D12Support()) return nullptr;

    auto surface = std::unique_ptr<PresentationSurfaceD3D12>(new PresentationSurfaceD3D12());
    surface->m_Impl = std::make_unique<Impl>();
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    surface->m_Impl->comInitialized = SUCCEEDED(comHr);

    surface->m_Impl->device = Engine::RHI::CreateD3D12Device();
    if (!surface->m_Impl->device
        || !surface->m_Impl->device->Initialize(nullptr, 0, 0)) {
        if (surface->m_Impl->comInitialized) CoUninitialize();
        return nullptr;
    }

    Engine::RHI::SwapChainDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = Engine::RHI::Format::BGRA8_UNorm;
    desc.bufferCount = 3;
    desc.vSync = false;
    desc.windowHandle = reinterpret_cast<void*>(static_cast<uintptr_t>(hwnd));
    surface->m_Impl->swapChain = surface->m_Impl->device->CreateSwapChain(desc);
    if (!surface->m_Impl->swapChain) {
        if (surface->m_Impl->comInitialized) CoUninitialize();
        return nullptr;
    }

    surface->m_Width = width;
    surface->m_Height = height;
    return surface;
#else
    (void)hwnd; (void)width; (void)height;
    return nullptr;
#endif
}

PresentationSurfaceD3D12::~PresentationSurfaceD3D12() {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    if (m_Impl) {
        m_Impl->swapChain.reset();
        m_Impl->device.reset();
        if (m_Impl->comInitialized) {
            CoUninitialize();
            m_Impl->comInitialized = false;
        }
    }
#endif
}

bool PresentationSurfaceD3D12::Resize(uint32_t width, uint32_t height) {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    if (!m_Impl || !m_Impl->swapChain || width == 0 || height == 0) return false;
    if (IsDeviceLost()) return false;
    m_Impl->swapChain->Resize(width, height);
    m_Width = width;
    m_Height = height;
    return true;
#else
    (void)width; (void)height;
    return false;
#endif
}

bool PresentationSurfaceD3D12::Present() {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    if (!m_Impl || !m_Impl->device || !m_Impl->swapChain) return false;
    if (IsDeviceLost()) return false;

    auto* backBuffer = m_Impl->swapChain->GetBackBuffer(
        m_Impl->swapChain->GetCurrentBackBufferIndex());
    if (!backBuffer) return false;

    auto commandList = m_Impl->device->CreateCommandList(
        Engine::RHI::CommandListType::Direct);
    if (!commandList) return false;

    Engine::RHI::RenderTargetDesc target{};
    target.color[0] = backBuffer;
    target.colorCount = 1;
    target.clear = true;
    target.clearColor[0] = 0.15f;
    target.clearColor[1] = 0.20f;
    target.clearColor[2] = 0.35f;
    target.clearColor[3] = 1.0f;

    commandList->Begin();
    commandList->BeginRendering(target);
    commandList->EndRendering();
    commandList->End();
    commandList->Submit();
    m_Impl->swapChain->Present();
    ++m_PresentCount;
    if (!IsDeviceLost()) return true;
#endif
    return false;
}

bool PresentationSurfaceD3D12::IsDeviceLost() const noexcept {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    auto* device = dynamic_cast<Engine::RHI::D3D12Device*>(m_Impl ? m_Impl->device.get() : nullptr);
    return device && device->IsDeviceLost();
#else
    return false;
#endif
}

uint32_t PresentationSurfaceD3D12::BufferCount() const noexcept {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    return m_Impl && m_Impl->swapChain ? m_Impl->swapChain->GetBufferCount() : 0;
#else
    return 0;
#endif
}

uint32_t PresentationSurfaceD3D12::BackBufferIndex() const noexcept {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
    return m_Impl && m_Impl->swapChain ? m_Impl->swapChain->GetCurrentBackBufferIndex() : 0;
#else
    return 0;
#endif
}

} // namespace EngineHostBridge
