/**
 * @file D3D12GraphicsFactory.cpp
 * @brief Phase A D3D12 IGraphicsFactory — only honestly backed capabilities.
 *
 * Sharing one device between the factory and its render context is deliberate:
 * buffers created by Create*Buffer_RHI() must be usable by the command list
 * that presents through the swap chain (D3D12 resources are device-bound).
 */

#include "Engine/D3D12/D3D12GraphicsFactory.h"

#include "Engine/Core/IWindow.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/IUIManager.h"
#include "Engine/Core/RHI/GBuffer.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Core/RHI/IRHIVertexBuffer.h"
#include "Engine/Core/RHI/IRHIIndexBuffer.h"
#include "Engine/Core/RHI/IRHIVertexArray.h"
#include "Engine/Core/RHI/RHIWindow.h"
#include "Engine/Core/RenderResources/ShaderStage.h"

#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef CreateWindow
#undef CreateWindow
#endif
#endif

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
#define ENGINE_D3D12_FACTORY_AVAILABLE 1
#include "Engine/Core/RHI/D3D12IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSOCache.h"
#include "Engine/Core/StringID.h"
#include <GLFW/glfw3.h>
#else
#define ENGINE_D3D12_FACTORY_AVAILABLE 0
#endif

namespace Engine {
namespace {

const char* const kUnsupported = "not supported by D3D12GraphicsFactory (Phase A)";

#if ENGINE_D3D12_FACTORY_AVAILABLE

// ── RHI buffer wrappers ───────────────────────────────────────────────

class D3D12VertexBuffer final : public RHI::IRHIVertexBuffer {
public:
    D3D12VertexBuffer(std::shared_ptr<RHI::IRHIBuffer> buffer, size_t size, uint32 stride)
        : m_Buffer(std::move(buffer)), m_Size(size), m_Stride(stride) {}

    RHI::IRHIBuffer* GetBuffer() const noexcept { return m_Buffer.get(); }
    uint32 GetStride() const noexcept { return m_Stride; }

    void Bind() const override {
        m_Note = "Bind() is a no-op on D3D12: vertex buffers are bound to a command "
                 "list via SetVertexBuffer and encoded in the pipeline input layout.";
    }
    void Unbind() const override {
        m_Note = "Unbind() is a no-op on D3D12: there is no GL-style global VAO state.";
    }
    size_t GetSize() const override { return m_Size; }
    uint32 GetVertexCount() const override {
        return m_Stride ? static_cast<uint32>(m_Size / m_Stride) : 0;
    }

    void UpdateData(const void* data, size_t size, size_t offset) override {
        if (!data || offset > m_Size || size > m_Size - offset) {
            m_Note = "UpdateData failed: range exceeds buffer size.";
            return;
        }
        auto* native = static_cast<RHI::D3D12Buffer*>(m_Buffer.get());
        ID3D12Resource* resource = native ? native->GetD3D12Resource() : nullptr;
        if (!resource) {
            m_Note = "UpdateData failed: no backing D3D12 resource.";
            return;
        }
        void* mapped = nullptr;
        if (FAILED(resource->Map(0, nullptr, &mapped)) || !mapped) {
            m_Note = "UpdateData failed: resource is not CPU-mappable "
                     "(create the buffer with CPU_To_GPU usage).";
            return;
        }
        std::memcpy(static_cast<uint8_t*>(mapped) + offset, data, size);
        resource->Unmap(0, nullptr);
    }

    const std::string& GetNote() const noexcept { return m_Note; }

private:
    std::shared_ptr<RHI::IRHIBuffer> m_Buffer;
    size_t m_Size = 0;
    uint32 m_Stride = 0;
    mutable std::string m_Note;
};

class D3D12IndexBuffer final : public RHI::IRHIIndexBuffer {
public:
    D3D12IndexBuffer(std::shared_ptr<RHI::IRHIBuffer> buffer, size_t size, uint32 count)
        : m_Buffer(std::move(buffer)), m_Size(size), m_Count(count) {}

    RHI::IRHIBuffer* GetBuffer() const noexcept { return m_Buffer.get(); }

    void Bind() const override {
        m_Note = "Bind() is a no-op on D3D12: index buffers are bound to a command "
                 "list via SetIndexBuffer.";
    }
    void Unbind() const override {
        m_Note = "Unbind() is a no-op on D3D12: there is no GL-style global VAO state.";
    }
    uint32 GetCount() const override { return m_Count; }
    size_t GetSize() const override { return m_Size; }

    void UpdateData(const void* data, size_t size, size_t offset) override {
        if (!data || offset > m_Size || size > m_Size - offset) {
            m_Note = "UpdateData failed: range exceeds buffer size.";
            return;
        }
        auto* native = static_cast<RHI::D3D12Buffer*>(m_Buffer.get());
        ID3D12Resource* resource = native ? native->GetD3D12Resource() : nullptr;
        if (!resource) {
            m_Note = "UpdateData failed: no backing D3D12 resource.";
            return;
        }
        void* mapped = nullptr;
        if (FAILED(resource->Map(0, nullptr, &mapped)) || !mapped) {
            m_Note = "UpdateData failed: resource is not CPU-mappable "
                     "(create the buffer with CPU_To_GPU usage).";
            return;
        }
        std::memcpy(static_cast<uint8_t*>(mapped) + offset, data, size);
        resource->Unmap(0, nullptr);
    }

    const std::string& GetNote() const noexcept { return m_Note; }

private:
    std::shared_ptr<RHI::IRHIBuffer> m_Buffer;
    size_t m_Size = 0;
    uint32 m_Count = 0;
    mutable std::string m_Note;
};

class D3D12VertexArray final : public RHI::IRHIVertexArray {
public:
    struct Entry {
        std::shared_ptr<RHI::IRHIVertexBuffer> buffer;
        std::vector<RHI::RHIVertexAttribute> attributes;
    };

    void Bind() const override {
        m_Note = "Bind() is a no-op on D3D12: bindings are recorded per command list; "
                 "there is no GL-style VAO object to bind.";
    }
    void Unbind() const override {
        m_Note = "Unbind() is a no-op on D3D12: bindings are recorded per command list.";
    }

    void AddVertexBuffer(const std::shared_ptr<RHI::IRHIVertexBuffer>& vertexBuffer,
                         const RHI::RHIVertexAttribute* attributes,
                         uint32 attributeCount) override {
        if (!vertexBuffer) {
            m_Note = "AddVertexBuffer ignored: null vertex buffer.";
            return;
        }
        Entry entry;
        entry.buffer = vertexBuffer;
        if (attributes && attributeCount) {
            entry.attributes.assign(attributes, attributes + attributeCount);
        }
        m_VertexBuffers.push_back(std::move(entry));
    }

    void SetIndexBuffer(const std::shared_ptr<RHI::IRHIIndexBuffer>& indexBuffer) override {
        m_IndexBuffer = indexBuffer;
    }

    const std::shared_ptr<RHI::IRHIIndexBuffer>& GetIndexBuffer() const override {
        return m_IndexBuffer;
    }

    uint32 GetIndexCount() const override {
        return m_IndexBuffer ? m_IndexBuffer->GetCount() : 0;
    }

    const std::vector<Entry>& GetVertexBuffers() const noexcept { return m_VertexBuffers; }
    const std::string& GetNote() const noexcept { return m_Note; }

private:
    std::vector<Entry> m_VertexBuffers;
    std::shared_ptr<RHI::IRHIIndexBuffer> m_IndexBuffer;
    mutable std::string m_Note;
};

// ── IWindow adapter (GLFW_NO_API, HWND exposed to D3D12) ──────────────

class D3D12Window final : public IWindow {
public:
    D3D12Window(std::unique_ptr<RHI::RHIWindow> window, void* hwnd)
        : m_Window(std::move(window))
        , m_HWND(hwnd)
        , m_OwnerThreadId(std::this_thread::get_id()) {
        InstallCallbacks();
    }

    ~D3D12Window() override {
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (glfwWindow && std::this_thread::get_id() == m_OwnerThreadId) {
            glfwSetWindowUserPointer(glfwWindow, nullptr);
            glfwSetFramebufferSizeCallback(glfwWindow, nullptr);
            glfwSetKeyCallback(glfwWindow, nullptr);
            glfwSetCursorPosCallback(glfwWindow, nullptr);
            glfwSetMouseButtonCallback(glfwWindow, nullptr);
            glfwSetScrollCallback(glfwWindow, nullptr);
            glfwSetWindowCloseCallback(glfwWindow, nullptr);
            glfwSetWindowFocusCallback(glfwWindow, nullptr);
            glfwSetWindowContentScaleCallback(glfwWindow, nullptr);
        }
    }

    void OnUpdate() override {
        // GLFW delivers events through PollEvents/WaitEvents; no per-frame work needed.
    }

    void PollEvents() override {
        if (m_Window) m_Window->PollEvents();
    }

    void WaitEvents(double timeoutSec = 0.0) override {
        if (std::this_thread::get_id() != m_OwnerThreadId) return;
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow) {
            m_Note = "WaitEvents: no GLFW window.";
            return;
        }
        if (timeoutSec > 0.0) glfwWaitEventsTimeout(timeoutSec);
        else glfwWaitEvents();
    }

    bool ShouldClose() const override {
        return m_Window ? m_Window->ShouldClose() : true;
    }

    void SetShouldClose(bool close) override {
        if (std::this_thread::get_id() != m_OwnerThreadId) return;
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow) {
            m_Note = "SetShouldClose: no GLFW window.";
            return;
        }
        glfwSetWindowShouldClose(glfwWindow, close ? GLFW_TRUE : GLFW_FALSE);
    }

    bool IsActive() const override {
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow || std::this_thread::get_id() != m_OwnerThreadId) return false;
        return glfwGetWindowAttrib(glfwWindow, GLFW_FOCUSED) != 0;
    }

    bool IsMinimized() const override {
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow || std::this_thread::get_id() != m_OwnerThreadId) return false;
        return glfwGetWindowAttrib(glfwWindow, GLFW_ICONIFIED) != 0;
    }

    bool IsResizing() const override {
        // GLFW exposes no "user is resizing" query. Returning false is the safe
        // neutral value; do not report a made-up true.
        m_Note = "IsResizing is not available through GLFW; returning false.";
        return false;
    }

    IRenderContext* GetContext() override {
        m_Note = "GetContext: this factory does not attach a context to the window; "
                 "use CreateRenderContext(nativeWindowHandle).";
        return nullptr;
    }

    float GetContentScale() const override {
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow || std::this_thread::get_id() != m_OwnerThreadId) return 1.0f;
        float x = 1.0f, y = 1.0f;
        glfwGetWindowContentScale(glfwWindow, &x, &y);
        return x > 0.0f ? x : 1.0f;
    }

    void SetEventCallback(const EventCallbackFn& callback) override {
        m_EventCallback = callback;
    }

    void* GetNativeHandle() const override {
        if (!m_HWND) m_Note = "GetNativeHandle: no Win32 HWND available.";
        return m_HWND;
    }

    const std::string& GetNote() const noexcept { return m_Note; }

private:
    static D3D12Window* From(GLFWwindow* win) {
        return win ? static_cast<D3D12Window*>(glfwGetWindowUserPointer(win)) : nullptr;
    }

    void InstallCallbacks() {
        GLFWwindow* glfwWindow = m_Window ? m_Window->GetGLFWHandle() : nullptr;
        if (!glfwWindow || std::this_thread::get_id() != m_OwnerThreadId) return;
        glfwSetWindowUserPointer(glfwWindow, this);

        glfwSetFramebufferSizeCallback(glfwWindow, [](GLFWwindow* win, int w, int h) {
            D3D12Window* self = From(win);
            if (self) self->DispatchResize(w, h);
        });
        glfwSetKeyCallback(glfwWindow, [](GLFWwindow* win, int key, int scancode,
                                          int action, int mods) {
            D3D12Window* self = From(win);
            if (self) self->DispatchKey(key, scancode, action, mods);
        });
        glfwSetCursorPosCallback(glfwWindow, [](GLFWwindow* win, double x, double y) {
            D3D12Window* self = From(win);
            if (self) self->DispatchMouseMove(x, y);
        });
        glfwSetMouseButtonCallback(glfwWindow, [](GLFWwindow* win, int button,
                                                  int action, int mods) {
            D3D12Window* self = From(win);
            if (self) self->DispatchMouseButton(button, action, mods);
        });
        glfwSetScrollCallback(glfwWindow, [](GLFWwindow* win, double xOff, double yOff) {
            D3D12Window* self = From(win);
            if (self) self->DispatchScroll(xOff, yOff);
        });
        glfwSetWindowCloseCallback(glfwWindow, [](GLFWwindow* win) {
            D3D12Window* self = From(win);
            if (self) self->DispatchClose();
        });
        glfwSetWindowFocusCallback(glfwWindow, [](GLFWwindow* win, int focused) {
            D3D12Window* self = From(win);
            if (self) self->DispatchFocus(focused != 0);
        });
        glfwSetWindowContentScaleCallback(glfwWindow, [](GLFWwindow* win, float x, float y) {
            D3D12Window* self = From(win);
            if (self) self->OnContentScale(x, y);
        });
    }

    void DispatchResize(int width, int height) {
        if (!m_EventCallback) return;
        Event e{ EventType::WindowResize };
        e.resize.width = width;
        e.resize.height = height;
        m_EventCallback(e);
    }
    void DispatchKey(int key, int scancode, int action, int mods) {
        if (!m_EventCallback) return;
        Event e{ action == GLFW_RELEASE ? EventType::KeyRelease : EventType::KeyPress };
        e.key.key = key;
        e.key.scancode = scancode;
        e.key.action = action;
        e.key.mods = mods;
        m_EventCallback(e);
    }
    void DispatchMouseMove(double x, double y) {
        if (!m_EventCallback) return;
        Event e{ EventType::MouseMove };
        e.mouseMove.x = x;
        e.mouseMove.y = y;
        m_EventCallback(e);
    }
    void DispatchMouseButton(int button, int action, int mods) {
        if (!m_EventCallback) return;
        Event e{ EventType::MouseClick };
        e.mouseButton.button = button;
        e.mouseButton.action = action;
        e.mouseButton.mods = mods;
        m_EventCallback(e);
    }
    void DispatchScroll(double xOff, double yOff) {
        if (!m_EventCallback) return;
        Event e{ EventType::MouseScroll };
        e.mouseScroll.xOffset = xOff;
        e.mouseScroll.yOffset = yOff;
        m_EventCallback(e);
    }
    void DispatchClose() {
        if (!m_EventCallback) return;
        Event e{ EventType::WindowClose };
        m_EventCallback(e);
    }
    void DispatchFocus(bool focused) {
        if (!m_EventCallback) return;
        Event e{ focused ? EventType::WindowFocusGained : EventType::WindowFocusLost };
        m_EventCallback(e);
    }
    void OnContentScale(float x, float y) {
        if (x > 0.0f) m_ContentScale = x;
        else if (y > 0.0f) m_ContentScale = y;
    }

    std::unique_ptr<RHI::RHIWindow> m_Window;
    void* m_HWND = nullptr;
    std::thread::id m_OwnerThreadId;
    EventCallbackFn m_EventCallback;
    float m_ContentScale = 1.0f;
    mutable std::string m_Note;
};

// ── IRenderContext backed by a real D3D12 command list ───────────────

class D3D12RenderContext final : public IRenderContext {
public:
    D3D12RenderContext(RHI::IRHIDevice* device,
                       std::unique_ptr<RHI::IRHISwapChain> swapChain,
                       int32 width, int32 height)
        : m_Device(device)
        , m_SwapChain(std::move(swapChain))
        , m_Width(width)
        , m_Height(height) {}

    void Init() override {
        m_LastError.clear();
        m_InitCalled = true;
        if (!m_Device || !m_SwapChain) {
            SetError("Init failed: device or swap chain is null.");
            return;
        }
        m_CommandList = m_Device->CreateCommandList(RHI::CommandListType::Direct);
        if (!m_CommandList) SetError("Init failed: CreateCommandList returned nullptr.");
    }

    bool IsInitialized() const noexcept { return m_CommandList != nullptr; }

    void ClearColor(float r, float g, float b, float a) override {
        m_ClearColor[0] = r;
        m_ClearColor[1] = g;
        m_ClearColor[2] = b;
        m_ClearColor[3] = a;
        m_ClearPending = true;
    }

    void SwapBuffers() override {
        if (m_Recording && m_CommandList) {
            m_CommandList->EndRendering();
            m_CommandList->End();
            m_CommandList->Submit();
            m_Recording = false;
        }
        if (m_SwapChain) m_SwapChain->Present();
        else SetError("SwapBuffers: no swap chain.");
    }

    void DrawIndexed(const std::shared_ptr<VertexArray>&) override {
        SetError("DrawIndexed is not supported by D3D12GraphicsFactory (Phase A); "
                 "use DrawIndexed_RHI with an RHI vertex array.");
    }

    void DrawIndexed_RHI(const std::shared_ptr<RHI::IRHIVertexArray>& va) override {
        m_LastError.clear();
        if (!m_CommandList && !m_InitCalled) Init();
        if (!m_Device || !m_SwapChain || !m_CommandList) {
            SetError("DrawIndexed_RHI failed: device/swap chain/command list unavailable.");
            return;
        }

        auto* array = va ? dynamic_cast<D3D12VertexArray*>(va.get()) : nullptr;
        if (!array) {
            SetError("DrawIndexed_RHI failed: expected a vertex array created by "
                     "D3D12GraphicsFactory::CreateVertexArray_RHI.");
            return;
        }
        const uint32 indexCount = array->GetIndexCount();
        auto* indexBuffer = static_cast<D3D12IndexBuffer*>(array->GetIndexBuffer().get());
        if (!indexCount || !indexBuffer || !indexBuffer->GetBuffer() ||
            array->GetVertexBuffers().empty()) {
            SetError("DrawIndexed_RHI failed: vertex array has no drawable "
                     "indexed geometry.");
            return;
        }

        if (!EnsurePSO(array)) return;

        if (!m_Recording) {
            RHI::IRHITexture* backBuffer =
                m_SwapChain->GetBackBuffer(m_SwapChain->GetCurrentBackBufferIndex());
            if (!backBuffer) {
                SetError("DrawIndexed_RHI failed: swap chain has no back buffer.");
                return;
            }
            RHI::RenderTargetDesc targets{};
            targets.color[0] = backBuffer;
            targets.colorCount = 1;
            targets.clear = m_ClearPending;
            targets.clearColor[0] = m_ClearColor[0];
            targets.clearColor[1] = m_ClearColor[1];
            targets.clearColor[2] = m_ClearColor[2];
            targets.clearColor[3] = m_ClearColor[3];

            m_CommandList->Begin();
            RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(m_Width),
                              static_cast<float>(m_Height), 0.0f, 1.0f };
            m_CommandList->SetViewport(vp);
            RHI::Rect scissor{ 0, 0, m_Width, m_Height };
            m_CommandList->SetScissorRect(scissor);
            m_CommandList->BeginRendering(targets);
            m_Recording = true;
            m_ClearPending = false;
            m_ProfileFrame.passCount = 0;
            m_Passes.clear();
        }

        m_CommandList->SetPipelineState(m_PSO.get());
        uint32 slot = 0;
        for (const auto& entry : array->GetVertexBuffers()) {
            auto* vertexBuffer = static_cast<D3D12VertexBuffer*>(entry.buffer.get());
            if (!vertexBuffer || !vertexBuffer->GetBuffer()) {
                SetError("DrawIndexed_RHI failed: vertex buffer has no D3D12 resource.");
                return;
            }
            m_CommandList->SetVertexBuffer(slot, vertexBuffer->GetBuffer(),
                                           vertexBuffer->GetStride(), 0);
            ++slot;
        }
        m_CommandList->SetIndexBuffer(indexBuffer->GetBuffer(), 0);
        m_CommandList->SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
        m_CommandList->DrawIndexed(indexCount, 0, 0);
        ++m_DrawCalls;
    }

    void OnResize(int32 width, int32 height) override {
        m_LastError.clear();
        if (width <= 0 || height <= 0) {
            SetError("OnResize failed: invalid dimensions.");
            return;
        }
        m_Width = width;
        m_Height = height;
        if (m_SwapChain) m_SwapChain->Resize(static_cast<uint32_t>(width),
                                             static_cast<uint32_t>(height));
        else SetError("OnResize: no swap chain.");
    }

    uint32 GetDrawCallCount() const override { return m_DrawCalls; }
    uint32 GetAndResetDrawCallCount() override {
        const uint32 count = m_DrawCalls;
        m_DrawCalls = 0;
        return count;
    }

    int32 BeginGPUPass(const std::string& passName) override {
        m_LastError.clear();
        if (!m_CommandList || !m_Recording || !m_Device->SupportsGpuTimestamps() ||
            m_ProfileFrame.passCount >= GPUProfileFrame::kMaxPasses) {
            SetError("BeginGPUPass failed: no recording command list with timestamp "
                     "support, or pass limit reached.");
            return -1;
        }
        const uint32 slot = m_CommandList->WriteTimestamp();
        if (slot == RHI::IRHICommandList::kInvalidTimestamp) {
            SetError("BeginGPUPass failed: WriteTimestamp returned an invalid slot.");
            return -1;
        }
        const int32 index = static_cast<int32>(m_ProfileFrame.passCount++);
        m_Passes.resize(m_ProfileFrame.passCount);
        m_Passes[index].name = passName;
        m_Passes[index].begin = slot;
        return index;
    }

    void EndGPUPass(int32 queryIndex) override {
        if (queryIndex < 0 || static_cast<uint32>(queryIndex) >= m_Passes.size() ||
            !m_CommandList || !m_Recording) {
            SetError("EndGPUPass failed: invalid query index or no active recording.");
            return;
        }
        const uint32 slot = m_CommandList->WriteTimestamp();
        if (slot == RHI::IRHICommandList::kInvalidTimestamp) {
            SetError("EndGPUPass failed: WriteTimestamp returned an invalid slot.");
            return;
        }
        m_Passes[queryIndex].end = slot;
    }

    bool GetGPUProfileFrame(GPUProfileFrame& outFrame) override {
        outFrame = GPUProfileFrame{};
        if (!m_CommandList || m_Passes.empty()) return false;
        uint32 resolved = 0;
        for (const auto& pass : m_Passes) {
            if (pass.end == RHI::IRHICommandList::kInvalidTimestamp ||
                resolved >= GPUProfileFrame::kMaxPasses) continue;
            double ms = 0.0;
            if (!m_CommandList->ResolveTimestampSpan(pass.begin, pass.end, ms)) continue;
            auto& record = outFrame.passes[resolved];
            record.passName = pass.name;
            record.beginTimestamp = pass.begin;
            record.endTimestamp = pass.end;
            record.elapsedMs = static_cast<float>(ms);
            ++resolved;
        }
        outFrame.passCount = resolved;
        return resolved > 0;
    }

    const std::string& GetLastError() const noexcept { return m_LastError; }

private:
    struct PassRecord {
        std::string name;
        uint32 begin = RHI::IRHICommandList::kInvalidTimestamp;
        uint32 end = RHI::IRHICommandList::kInvalidTimestamp;
    };

    void SetError(std::string message) const { m_LastError = std::move(message); }

    // Build a real PSO from the fallback POSITION/COLOR shaders in
    // D3D12ShaderRegistry. Anything other than 3/4 float components cannot be
    // expressed by that fallback input layout, so we fail honestly instead of
    // issuing an invalid draw.
    bool EnsurePSO(const D3D12VertexArray* array) {
        if (m_PSO) return true;
        RHI::IRHITexture* backBuffer =
            m_SwapChain->GetBackBuffer(m_SwapChain->GetCurrentBackBufferIndex());
        if (!backBuffer) {
            SetError("PSO creation failed: no back buffer.");
            return false;
        }

        RHI::GraphicsPSODesc desc;
        desc.vertexShader = StringID::Runtime("d3d12_factory_fallback_vs");
        desc.pixelShader = StringID::Runtime("d3d12_factory_fallback_ps");
        desc.rtvCount = 1;
        desc.rtvFormats[0] = backBuffer->GetFormat();
        desc.depthStencil.depthTest = false;
        desc.depthStencil.depthWrite = false;
        desc.rasterizer.cullMode = RHI::CullMode::None;
        desc.topology = RHI::PrimitiveTopology::TriangleList;

        uint32 slot = 0;
        for (const auto& entry : array->GetVertexBuffers()) {
            auto* vb = static_cast<D3D12VertexBuffer*>(entry.buffer.get());
            if (!vb || !vb->GetStride()) {
                SetError("PSO creation failed: vertex buffer has no stride.");
                return false;
            }
            desc.vertexInput.buffers.push_back(
                { slot, vb->GetStride(), RHI::VertexInputRate::Vertex });
            for (const auto& attr : entry.attributes) {
                RHI::Format format = RHI::Format::Unknown;
                if (attr.size == 3) format = RHI::Format::RGB32_Float;
                else if (attr.size == 4) format = RHI::Format::RGBA32_Float;
                if (format == RHI::Format::Unknown) {
                    SetError("PSO creation failed: vertex attributes must be 3 or 4 "
                             "32-bit float components for the fallback shader.");
                    return false;
                }
                desc.vertexInput.attributes.push_back(
                    { attr.location, slot, format, attr.offset });
            }
            ++slot;
        }
        if (desc.vertexInput.attributes.empty()) {
            SetError("PSO creation failed: vertex array declares no attributes.");
            return false;
        }

        m_PSO = RHI::PSOCache::Get().GetOrCreate(*m_Device, desc);
        if (!m_PSO) {
            SetError("PSO creation failed: device could not create a graphics PSO.");
            return false;
        }
        return true;
    }

    RHI::IRHIDevice* m_Device = nullptr;
    std::unique_ptr<RHI::IRHISwapChain> m_SwapChain;
    std::unique_ptr<RHI::IRHICommandList> m_CommandList;
    std::shared_ptr<RHI::IRHIPipelineState> m_PSO;
    int32 m_Width = 1280;
    int32 m_Height = 720;
    float m_ClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    bool m_ClearPending = false;
    bool m_InitCalled = false;
    bool m_Recording = false;
    uint32 m_DrawCalls = 0;
    GPUProfileFrame m_ProfileFrame;
    std::vector<PassRecord> m_Passes;
    mutable std::string m_LastError;
};

#endif // ENGINE_D3D12_FACTORY_AVAILABLE

} // namespace

// ── Factory implementation ────────────────────────────────────────────

std::unique_ptr<IGraphicsFactory> CreateD3D12GraphicsFactory() {
#if ENGINE_D3D12_FACTORY_AVAILABLE
    auto factory = std::make_unique<D3D12GraphicsFactory>();
    // Never hand back a factory whose device failed to initialize.
    if (!factory->IsReady()) return nullptr;
    return factory;
#else
    return nullptr;
#endif
}

D3D12GraphicsFactory::D3D12GraphicsFactory() {
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!RHI::HasD3D12Support()) {
        SetError("D3D12 runtime is unavailable on this system.");
        return;
    }
    auto device = RHI::CreateD3D12Device();
    if (!device) {
        SetError("CreateD3D12Device returned nullptr.");
        return;
    }
    if (!device->Initialize(nullptr, 0, 0)) {
        SetError("D3D12 device Initialize(nullptr, 0, 0) failed.");
        return;
    }
    m_Device = std::move(device);
#else
    SetError("D3D12 backend is not compiled in (requires Windows + ENGINE_HAS_D3D12).");
#endif
}

D3D12GraphicsFactory::~D3D12GraphicsFactory() = default;

void D3D12GraphicsFactory::SetError(std::string message) const {
    m_LastError = std::move(message);
}

bool D3D12GraphicsFactory::IsReady() const noexcept { return m_Device != nullptr; }

const std::string& D3D12GraphicsFactory::GetLastError() const noexcept {
    return m_LastError;
}

RHI::IRHIDevice* D3D12GraphicsFactory::GetDevice() const noexcept {
    return m_Device.get();
}

std::unique_ptr<IWindow> D3D12GraphicsFactory::CreateWindow(
    int width, int height, const std::string& title) {
    m_LastError.clear();
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!IsReady()) {
        SetError("CreateWindow failed: D3D12 device is not ready.");
        return nullptr;
    }
    if (width <= 0 || height <= 0) {
        SetError("CreateWindow failed: invalid dimensions.");
        return nullptr;
    }
    auto window = std::make_unique<RHI::RHIWindow>(
        width, height, title, RHI::RHIBackend::D3D12);
    if (!window->GetGLFWHandle()) {
        SetError("CreateWindow failed: GLFW_NO_API window creation failed.");
        return nullptr;
    }
    void* hwnd = window->GetHWND();
    if (!hwnd) {
        SetError("CreateWindow failed: no HWND for the D3D12 swap chain.");
        return nullptr;
    }
    return std::make_unique<D3D12Window>(std::move(window), hwnd);
#else
    (void)width; (void)height; (void)title;
    SetError(std::string("CreateWindow ") + kUnsupported);
    return nullptr;
#endif
}

std::unique_ptr<IRenderContext> D3D12GraphicsFactory::CreateRenderContext(
    void* nativeWindowHandle) {
    m_LastError.clear();
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!IsReady()) {
        SetError("CreateRenderContext failed: D3D12 device is not ready.");
        return nullptr;
    }
    if (m_ContextCreated) {
        SetError("CreateRenderContext failed: this device already owns a swap chain; "
                 "only one presentation target is supported.");
        return nullptr;
    }
    if (!nativeWindowHandle) {
        SetError("CreateRenderContext failed: nativeWindowHandle (HWND) is null.");
        return nullptr;
    }

    RECT rect{};
    if (!GetClientRect(static_cast<HWND>(nativeWindowHandle), &rect) ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        rect.left = 0; rect.top = 0; rect.right = 1280; rect.bottom = 720;
    }
    const int32 width = rect.right - rect.left;
    const int32 height = rect.bottom - rect.top;

    RHI::SwapChainDesc desc{};
    desc.width = static_cast<uint32_t>(width);
    desc.height = static_cast<uint32_t>(height);
    desc.format = RHI::Format::BGRA8_UNorm;
    desc.bufferCount = 3;
    desc.vSync = true;
    desc.windowHandle = nativeWindowHandle;

    auto swapChain = m_Device->CreateSwapChain(desc);
    if (!swapChain) {
        SetError("CreateRenderContext failed: CreateSwapChain returned nullptr.");
        return nullptr;
    }

    auto context = std::make_unique<D3D12RenderContext>(
        m_Device.get(), std::move(swapChain), width, height);
    context->Init();
    if (!context->IsInitialized()) {
        SetError(context->GetLastError().empty()
                     ? "CreateRenderContext failed: command list initialization failed."
                     : context->GetLastError());
        return nullptr;
    }
    m_ContextCreated = true;
    return context;
#else
    (void)nativeWindowHandle;
    SetError(std::string("CreateRenderContext ") + kUnsupported);
    return nullptr;
#endif
}

std::shared_ptr<Shader> D3D12GraphicsFactory::CreateShader(
    const std::string& vertexPath, const std::string& fragmentPath) {
    (void)vertexPath; (void)fragmentPath;
    SetError(std::string("CreateShader ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<Shader> D3D12GraphicsFactory::CreateShaderFromStages(
    const std::vector<ShaderStage>& stages) {
    (void)stages;
    SetError(std::string("CreateShaderFromStages ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<Texture> D3D12GraphicsFactory::CreateTexture(
    const std::string& path) {
    (void)path;
    SetError(std::string("CreateTexture ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<VertexBuffer> D3D12GraphicsFactory::CreateVertexBuffer(
    float* vertices, uint32 size) {
    (void)vertices; (void)size;
    SetError(std::string("CreateVertexBuffer ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<IndexBuffer> D3D12GraphicsFactory::CreateIndexBuffer(
    uint32* indices, uint32 count) {
    (void)indices; (void)count;
    SetError(std::string("CreateIndexBuffer ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<VertexArray> D3D12GraphicsFactory::CreateVertexArray() {
    SetError(std::string("CreateVertexArray ") + kUnsupported);
    return nullptr;
}

std::shared_ptr<RHI::IRHIVertexBuffer> D3D12GraphicsFactory::CreateVertexBuffer_RHI(
    const void* data, size_t size, uint32 stride) {
    m_LastError.clear();
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!IsReady()) {
        SetError("CreateVertexBuffer_RHI failed: D3D12 device is not ready.");
        return nullptr;
    }
    if (!data || size == 0 || stride == 0) {
        SetError("CreateVertexBuffer_RHI failed: invalid data/size/stride.");
        return nullptr;
    }
    RHI::RHIBufferDesc desc{};
    desc.size = size;
    desc.stride = stride;
    desc.memoryUsage = RHI::MemoryUsage::CPU_To_GPU;
    desc.initialData = data;
    auto buffer = m_Device->CreateBuffer(desc);
    if (!buffer) {
        SetError("CreateVertexBuffer_RHI failed: CreateBuffer returned nullptr.");
        return nullptr;
    }
    return std::make_shared<D3D12VertexBuffer>(std::move(buffer), size, stride);
#else
    (void)data; (void)size; (void)stride;
    SetError(std::string("CreateVertexBuffer_RHI ") + kUnsupported);
    return nullptr;
#endif
}

std::shared_ptr<RHI::IRHIIndexBuffer> D3D12GraphicsFactory::CreateIndexBuffer_RHI(
    const uint32* data, uint32 count) {
    m_LastError.clear();
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!IsReady()) {
        SetError("CreateIndexBuffer_RHI failed: D3D12 device is not ready.");
        return nullptr;
    }
    if (!data || count == 0) {
        SetError("CreateIndexBuffer_RHI failed: invalid data/count.");
        return nullptr;
    }
    const size_t size = static_cast<size_t>(count) * sizeof(uint32);
    RHI::RHIBufferDesc desc{};
    desc.size = size;
    desc.stride = sizeof(uint32);
    desc.memoryUsage = RHI::MemoryUsage::CPU_To_GPU;
    desc.initialData = data;
    auto buffer = m_Device->CreateBuffer(desc);
    if (!buffer) {
        SetError("CreateIndexBuffer_RHI failed: CreateBuffer returned nullptr.");
        return nullptr;
    }
    return std::make_shared<D3D12IndexBuffer>(std::move(buffer), size, count);
#else
    (void)data; (void)count;
    SetError(std::string("CreateIndexBuffer_RHI ") + kUnsupported);
    return nullptr;
#endif
}

std::shared_ptr<RHI::IRHIVertexArray> D3D12GraphicsFactory::CreateVertexArray_RHI() {
    m_LastError.clear();
#if ENGINE_D3D12_FACTORY_AVAILABLE
    if (!IsReady()) {
        SetError("CreateVertexArray_RHI failed: D3D12 device is not ready.");
        return nullptr;
    }
    return std::make_shared<D3D12VertexArray>();
#else
    SetError(std::string("CreateVertexArray_RHI ") + kUnsupported);
    return nullptr;
#endif
}

std::shared_ptr<ISpriteBatch> D3D12GraphicsFactory::CreateSpriteBatch(
    IRenderContext& renderContext) {
    (void)renderContext;
    SetError(std::string("CreateSpriteBatch ") + kUnsupported);
    return nullptr;
}

std::unique_ptr<IPrimitiveBatch> D3D12GraphicsFactory::CreatePrimitiveBatch(
    uint32 capacity) {
    (void)capacity;
    SetError(std::string("CreatePrimitiveBatch ") + kUnsupported);
    return nullptr;
}

void D3D12GraphicsFactory::SetMultisampleSamples(int32 samples) {
    if (samples != 0) {
        SetError("SetMultisampleSamples: this D3D12 factory does not implement MSAA; "
                 "samples forced to 0.");
    }
}

int32 D3D12GraphicsFactory::GetMultisampleSamples() const { return 0; }

void D3D12GraphicsFactory::SetAntiAliasingConfig(const AntiAliasingConfig& config) {
    (void)config;
    SetError("SetAntiAliasingConfig: no anti-aliasing mode is implemented by "
             "D3D12GraphicsFactory (Phase A).");
}

AntiAliasingConfig D3D12GraphicsFactory::GetAntiAliasingConfig() const {
    return AntiAliasingConfig{};
}

AntiAliasingCaps D3D12GraphicsFactory::GetAntiAliasingCaps() const {
    AntiAliasingCaps caps{};
    caps.supportsMSAA = false;
    caps.supportsSSAA = false;
    caps.supportsCSAA = false;
    caps.supportsMLAA = false;
    caps.maxSamples = 0;
    caps.hasCoverageExtension = false;
    return caps;
}

std::unique_ptr<GBuffer> D3D12GraphicsFactory::CreateGBuffer(
    IRenderContext& context) {
    (void)context;
    SetError(std::string("CreateGBuffer ") + kUnsupported);
    return nullptr;
}

std::unique_ptr<IUIManager> D3D12GraphicsFactory::CreateUIManager() {
    SetError(std::string("CreateUIManager ") + kUnsupported);
    return nullptr;
}

} // namespace Engine
