/**
 * @file D3D12Device.cpp
 * @brief D3D12 设备实现 — IRHIDevice 完整实现
 *
 * 策略：
 *   - 固定图形/计算根签名；着色器字节码由 D3D12ShaderRegistry 按 StringID 解析
 *   - 每个命令列表拥有独立的 allocator 与 command list，用 fence 安全复用
 *   - D3D12MA 管理显存；资源先于 allocation 释放
 *   - RTV/DSV 为 CPU 堆空闲表；SRV 为 shader-visible 堆按帧分片
 *   - 设备移除检测；Present / WaitIdle / 提交路径快速失败
 */

#include "Engine/Core/RHI/D3D12IRHIDevice.h"
#include "Engine/Core/RHI/D3D12ShaderRegistry.h"
#include "Engine/Core/RHI/PSOCache.h"
#include "Engine/Core/Log.h"

#define D3D12MA_D3D12_HEADERS_ALONE 1
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <D3D12MemAlloc.h>
#include <dxgi1_5.h>
#include <dxgidebug.h>
#include <dxgiformat.h>
#include <wrl.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace Engine { namespace RHI {

static DXGI_FORMAT FormatToDXGI(Format fmt);
static Format FormatToFormat(DXGI_FORMAT fmt);

// ── 工具 ─────────────────────────────────────────────────────────────

namespace {

bool Failed(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return false;
    Log::Error("[D3D12] {} failed: HRESULT=0x{:08X}", what,
               static_cast<uint32_t>(hr));
    return true;
}

D3D12_RESOURCE_STATES ToD3D12State(ResourceState state) {
    switch (state) {
        case ResourceState::RenderTarget:   return D3D12_RESOURCE_STATE_RENDER_TARGET;
        case ResourceState::DepthStencil:   return D3D12_RESOURCE_STATE_DEPTH_WRITE;
        case ResourceState::ShaderResource:
            return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                 | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        case ResourceState::UnorderedAccess: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        case ResourceState::CopySource:     return D3D12_RESOURCE_STATE_COPY_SOURCE;
        case ResourceState::CopyDest:       return D3D12_RESOURCE_STATE_COPY_DEST;
        case ResourceState::Present:        return D3D12_RESOURCE_STATE_PRESENT;
        default:                            return D3D12_RESOURCE_STATE_COMMON;
    }
}

uint32_t AlignUp(uint32_t value, uint32_t alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

} // namespace

// ── PipelineState ─────────────────────────────────────────────────────

struct D3D12PipelineState::Impl {
    ComPtr<ID3D12PipelineState> pso;
    ComPtr<ID3D12RootSignature> rootSignature;
    bool isCompute = false;
};
D3D12PipelineState::D3D12PipelineState() : m_Impl(std::make_unique<Impl>()) {}
D3D12PipelineState::~D3D12PipelineState() = default;

// ── Buffer ────────────────────────────────────────────────────────────

struct D3D12Buffer::Impl {
    ComPtr<ID3D12Resource> resource;
    D3D12MA::Allocation* allocation{nullptr};
    GPUAllocation gpuAlloc;
    uint64_t size{0};
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddress{0};
    void* mappedPtr{nullptr};
    bool supportsUav{false};
    /// Current resource state (9.295): buffers need it for readback and
    /// UAV transitions just like textures do.
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};

    ~Impl() {
        // D3D12MA 要求先释放 resource，再释放 allocation。
        // 成员析构是逆序的，所以必须在此显式按顺序处理。
        mappedPtr = nullptr;
        resource.Reset();
        if (allocation) {
            allocation->Release();
            allocation = nullptr;
        }
    }
};
D3D12Buffer::D3D12Buffer() : m_Impl(std::make_unique<Impl>()) {}
D3D12Buffer::~D3D12Buffer() = default;
uint64_t D3D12Buffer::GetSize() const noexcept { return m_Impl->size; }
const GPUAllocation& D3D12Buffer::GetAllocation() const noexcept { return m_Impl->gpuAlloc; }
void* D3D12Buffer::GetNativeResource() const { return m_Impl->resource.Get(); }
ID3D12Resource* D3D12Buffer::GetD3D12Resource() const { return m_Impl->resource.Get(); }
uint64_t D3D12Buffer::GetGPUAddress() const { return m_Impl->gpuAddress; }
void* D3D12Buffer::GetMappedPtr() const noexcept { return m_Impl->mappedPtr; }

// ── Texture ───────────────────────────────────────────────────────────

struct D3D12Texture::Impl {
    ComPtr<ID3D12Resource> resource;
    D3D12MA::Allocation* allocation{nullptr};
    uint32_t width{0}, height{0};
    Format format{Format::Unknown};
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};
    bool ownsResource{false};       // false 表示交换链后备缓冲，由交换链持有
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{0};
    D3D12_CPU_DESCRIPTOR_HANDLE dsv{0};
    bool hasRtv{false}, hasDsv{false};

    ~Impl() {
        resource.Reset();
        if (allocation) {
            allocation->Release();
            allocation = nullptr;
        }
    }
};
D3D12Texture::D3D12Texture() : m_Impl(std::make_unique<Impl>()) {}
D3D12Texture::~D3D12Texture() = default;
uint32_t D3D12Texture::GetWidth() const noexcept { return m_Impl->width; }
uint32_t D3D12Texture::GetHeight() const noexcept { return m_Impl->height; }
Format D3D12Texture::GetFormat() const noexcept { return m_Impl->format; }
void* D3D12Texture::GetNativeResource() const { return m_Impl->resource.Get(); }

// ── CommandList ───────────────────────────────────────────────────────

struct D3D12CommandList::Impl {
    // Allocator FIRST: members are destroyed in reverse order, so the
    // command list below is released BEFORE its allocator. D3D12
    // requires that order; violating it crashes in the driver during
    // teardown (9.311).
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> cmdList;
    ComPtr<ID3D12DescriptorHeap> visibleHeap;
    uint32_t* frameHeapOffset{nullptr};
    uint32_t descriptorsPerFrame{0};
    uint32_t localHeapOffset{0};
    uint32_t descriptorSize{0};
    // 9.343: compute descriptor tables reserve 8-slot blocks so slot/binding
    // maps directly to uN / tN shader registers instead of overwriting one table.
    static constexpr uint32_t kComputeTableSlots = 8;
    static constexpr uint32_t kNoTable = 0xFFFFFFFFu;
    uint32_t computeUavTable = kNoTable;
    uint32_t computeSrvTable = kNoTable;
    bool isRecording{false};
    bool currentIsCompute{false};
    std::function<bool()> deviceLost;
    ComPtr<ID3D12Device> visibleHeapDevice;
    IRHICommandQueue* queue{nullptr};
    ID3D12Fence* queueFence{nullptr};
    HANDLE queueFenceEvent{nullptr};
    uint64_t lastSubmittedFence{0};
    ComPtr<ID3D12CommandSignature> indirectDrawSignature;
    ComPtr<ID3D12RootSignature> graphicsRootSignature;
    ComPtr<ID3D12RootSignature> computeRootSignature;
    std::function<D3D12_CPU_DESCRIPTOR_HANDLE(IRHITexture*)> getRtv;
    std::function<D3D12_CPU_DESCRIPTOR_HANDLE(IRHITexture*)> getDsv;
    std::function<void(IRHITexture*, D3D12_RESOURCE_STATES, ID3D12GraphicsCommandList*)> transition;
    IRHITexture* boundColor[4] = {};
    uint32_t boundColorCount{0};

    // 计算 uniform：root param 2 的 16 个 32-bit 常量。
    std::array<float, 32> computeConstants{};
    std::unordered_map<std::string, uint32_t> computeUniformSlots;
    uint32_t nextComputeSlot{0};

    // GPU 时间戳查询（借用设备持有的 query heap 与 readback buffer）。
    ID3D12QueryHeap* timestampHeap{nullptr};
    ID3D12Resource* timestampReadback{nullptr};
    uint64_t timestampFrequency{0};
    uint32_t pendingTimestamps{0};

    // 9.361: release the command list before its descriptor heap, root
    // signatures, device references and allocator. Member reverse-destruction
    // alone would release later-declared helper COM objects before cmdList.
    ~Impl() { cmdList.Reset(); }
};
D3D12CommandList::D3D12CommandList() : m_Impl(std::make_unique<Impl>()) {}
D3D12CommandList::~D3D12CommandList() = default;

void D3D12CommandList::Begin() {
    auto& impl = *m_Impl;
    if (impl.isRecording || !impl.cmdList || !impl.allocator) return;
    if (impl.deviceLost && impl.deviceLost()) return;

    if (impl.lastSubmittedFence && impl.queueFence && impl.queueFenceEvent) {
        if (impl.queueFence->GetCompletedValue() < impl.lastSubmittedFence) {
            impl.queueFence->SetEventOnCompletion(impl.lastSubmittedFence, impl.queueFenceEvent);
            WaitForSingleObject(impl.queueFenceEvent, INFINITE);
        }
    }

    if (Failed(impl.allocator->Reset(), "Reset command allocator")) return;
    if (Failed(impl.cmdList->Reset(impl.allocator.Get(), nullptr), "Reset command list")) return;
    impl.isRecording = true;
    impl.localHeapOffset = 0;
    impl.computeUavTable = Impl::kNoTable;
    impl.computeSrvTable = Impl::kNoTable;
    impl.computeConstants.fill(0.f);
    impl.computeUniformSlots.clear();
    impl.nextComputeSlot = 0;
    impl.pendingTimestamps = 0;

    if (impl.visibleHeap) {
        ID3D12DescriptorHeap* heaps[] = { impl.visibleHeap.Get() };
        impl.cmdList->SetDescriptorHeaps(1, heaps);
    }
    if (impl.graphicsRootSignature)
        impl.cmdList->SetGraphicsRootSignature(impl.graphicsRootSignature.Get());
    if (impl.computeRootSignature)
        impl.cmdList->SetComputeRootSignature(impl.computeRootSignature.Get());
    impl.currentIsCompute = false;
}

void D3D12CommandList::End() {
    if (!m_Impl->isRecording) return;
    auto& impl = *m_Impl;
    if (impl.pendingTimestamps > 0 && impl.timestampHeap && impl.timestampReadback) {
        // READBACK 堆资源保持 COPY_DEST 状态，解析后由 ResolveTimestampSpan 映射读取。
        impl.cmdList->ResolveQueryData(
            impl.timestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, 0,
            impl.pendingTimestamps, impl.timestampReadback, 0);
    }
    Failed(impl.cmdList->Close(), "Close command list");
    impl.isRecording = false;
}

void D3D12CommandList::Submit() {
    if (m_Impl->isRecording) End();
    if (!m_Impl->queue) return;
    IRHICommandList* self = this;
    m_Impl->queue->ExecuteCommandLists(1, &self);
}

void D3D12CommandList::Reset() { m_Impl->isRecording = false; }

void D3D12CommandList::SetPipelineState(IRHIPipelineState* pso) {
    auto* d3dPso = static_cast<D3D12PipelineState*>(pso);
    if (!d3dPso || !d3dPso->m_Impl->pso || !m_Impl->cmdList) return;
    m_Impl->cmdList->SetPipelineState(d3dPso->m_Impl->pso.Get());
    m_Impl->currentIsCompute = d3dPso->m_Impl->isCompute;
    if (m_Impl->currentIsCompute) {
        if (m_Impl->computeRootSignature)
            m_Impl->cmdList->SetComputeRootSignature(m_Impl->computeRootSignature.Get());
    } else if (m_Impl->graphicsRootSignature) {
        m_Impl->cmdList->SetGraphicsRootSignature(m_Impl->graphicsRootSignature.Get());
    }
}

void D3D12CommandList::SetVertexBuffer(uint32 slot, IRHIBuffer* buf, uint32 stride, uint32 off) {
    auto* d = static_cast<D3D12Buffer*>(buf);
    if (!d || !d->GetD3D12Resource()) return;
    D3D12_VERTEX_BUFFER_VIEW view = {};
    view.BufferLocation = d->GetGPUAddress() + off;
    view.StrideInBytes = stride;
    view.SizeInBytes = stride ? static_cast<UINT>(d->GetSize() - off) : 0;
    m_Impl->cmdList->IASetVertexBuffers(slot, 1, &view);
}

void D3D12CommandList::SetIndexBuffer(IRHIBuffer* buf, uint32 offset) {
    auto* d = static_cast<D3D12Buffer*>(buf);
    if (!d || !d->GetD3D12Resource()) return;
    D3D12_INDEX_BUFFER_VIEW view = {};
    view.BufferLocation = d->GetGPUAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(d->GetSize() - offset);
    view.Format = DXGI_FORMAT_R32_UINT;
    m_Impl->cmdList->IASetIndexBuffer(&view);
}

void D3D12CommandList::SetPrimitiveTopology(PrimitiveTopology topo) {
    D3D_PRIMITIVE_TOPOLOGY native = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    switch (topo) {
        case PrimitiveTopology::TriangleList:   native = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST; break;
        case PrimitiveTopology::LineList:       native = D3D_PRIMITIVE_TOPOLOGY_LINELIST; break;
        case PrimitiveTopology::PointList:      native = D3D_PRIMITIVE_TOPOLOGY_POINTLIST; break;
        case PrimitiveTopology::TriangleStrip:  native = D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; break;
    }
    m_Impl->cmdList->IASetPrimitiveTopology(native);
}

void D3D12CommandList::DrawIndexed(uint32 idxCount, uint32 startIdx, uint32 baseVtx) {
    m_Impl->cmdList->DrawIndexedInstanced(idxCount, 1, startIdx, baseVtx, 0);
}
void D3D12CommandList::DrawIndexedInstanced(uint32 idxCount, uint32 instanceCount,
                                           uint32 startIdx, uint32 baseVtx,
                                           uint32 startInstance) {
    if (!m_Impl->cmdList || instanceCount == 0) return;
    m_Impl->cmdList->DrawIndexedInstanced(idxCount, instanceCount, startIdx,
                                         baseVtx, startInstance);
}
void D3D12CommandList::Draw(uint32 vtxCount, uint32 startVtx) {
    m_Impl->cmdList->DrawInstanced(vtxCount, 1, startVtx, 0);
}
void D3D12CommandList::DrawIndexedIndirect(IRHIBuffer* buf, uint32 off) {
    auto* d = static_cast<D3D12Buffer*>(buf);
    if (!d || !m_Impl->cmdList) return;
    if (!m_Impl->indirectDrawSignature) {
        D3D12_INDIRECT_ARGUMENT_DESC argDesc = {};
        argDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        D3D12_COMMAND_SIGNATURE_DESC sigDesc = {};
        sigDesc.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
        sigDesc.NumArgumentDescs = 1;
        sigDesc.pArgumentDescs = &argDesc;
        ComPtr<ID3D12Device> rawDevice;
        if (SUCCEEDED(m_Impl->cmdList->GetDevice(IID_PPV_ARGS(&rawDevice))))
            rawDevice->CreateCommandSignature(
                &sigDesc, nullptr, IID_PPV_ARGS(&m_Impl->indirectDrawSignature));
    }
    if (m_Impl->indirectDrawSignature) {
        m_Impl->cmdList->ExecuteIndirect(
            m_Impl->indirectDrawSignature.Get(), 1, d->GetD3D12Resource(), off, nullptr, 0);
    }
}

void D3D12CommandList::SetViewport(const Viewport& vp) {
    D3D12_VIEWPORT view = { vp.x, vp.y, vp.width, vp.height, vp.minDepth, vp.maxDepth };
    m_Impl->cmdList->RSSetViewports(1, &view);
}
void D3D12CommandList::SetScissorRect(const Rect& rect) {
    D3D12_RECT scissor = {
        static_cast<LONG>(rect.x), static_cast<LONG>(rect.y),
        static_cast<LONG>(rect.x + rect.width), static_cast<LONG>(rect.y + rect.height) };
    m_Impl->cmdList->RSSetScissorRects(1, &scissor);
}

void D3D12CommandList::ResourceBarrier(uint32 count, const ResourceBarrierDesc* barriers) {
    if (!m_Impl->cmdList || !barriers) return;
    for (uint32 i = 0; i < count; ++i) {
        const auto& desc = barriers[i];
        ID3D12Resource* resource = nullptr;
        if (desc.texture) {
            resource = static_cast<ID3D12Resource*>(
                static_cast<D3D12Texture*>(desc.texture)->GetNativeResource());
        } else if (desc.buffer) {
            resource = static_cast<D3D12Buffer*>(desc.buffer)->GetD3D12Resource();
        }
        if (!resource) continue;

        D3D12_RESOURCE_BARRIER barrier = {};
        switch (desc.type) {
            case ResourceBarrierDesc::Type::Transition:
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = resource;
                barrier.Transition.StateBefore = ToD3D12State(desc.stateBefore);
                barrier.Transition.StateAfter = ToD3D12State(desc.stateAfter);
                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                if (desc.texture)
                    static_cast<D3D12Texture*>(desc.texture)->m_Impl->state =
                        barrier.Transition.StateAfter;
                else if (desc.buffer)
                    static_cast<D3D12Buffer*>(desc.buffer)->m_Impl->state =
                        barrier.Transition.StateAfter;
                break;
            case ResourceBarrierDesc::Type::UAV:
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                barrier.UAV.pResource = resource;
                break;
            case ResourceBarrierDesc::Type::Aliasing:
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
                barrier.Aliasing.pResourceBefore = resource;
                barrier.Aliasing.pResourceAfter = resource;
                break;
        }
        m_Impl->cmdList->ResourceBarrier(1, &barrier);
    }
}

void D3D12CommandList::SetConstantBuffer(uint32 set, uint32, IRHIBuffer* buffer,
                                         uint64_t offset, uint64_t) {
    auto* d = static_cast<D3D12Buffer*>(buffer);
    if (!d || !d->GetD3D12Resource()) return;
    if (m_Impl->currentIsCompute)
        m_Impl->cmdList->SetComputeRootConstantBufferView(set, d->GetGPUAddress() + offset);
    else
        m_Impl->cmdList->SetGraphicsRootConstantBufferView(set, d->GetGPUAddress() + offset);
}

void D3D12CommandList::SetShaderResource(uint32 set, uint32 binding,
                                         IRHITexture* texture) {
    (void)set; // D3D12 fixed layout: compute SRV table is root parameter 2.
    auto& impl = *m_Impl;
    if (!impl.cmdList || !texture || !impl.visibleHeap) return;
    auto* d3dTex = static_cast<D3D12Texture*>(texture);
    if (!d3dTex->GetNativeResource()) return;

    uint32_t slot = 0;
    if (impl.currentIsCompute) {
        if (binding >= Impl::kComputeTableSlots) {
            Log::Warn("[D3D12] compute SRV binding {} exceeds {} slots",
                      binding, Impl::kComputeTableSlots);
            return;
        }
        if (impl.computeSrvTable == Impl::kNoTable) {
            if (impl.localHeapOffset + Impl::kComputeTableSlots >
                impl.descriptorsPerFrame) {
                Log::Error("[D3D12] shader-visible descriptor ring exhausted this frame");
                return;
            }
            impl.computeSrvTable =
                (impl.frameHeapOffset ? *impl.frameHeapOffset : 0) +
                impl.localHeapOffset;
            impl.localHeapOffset += Impl::kComputeTableSlots;
            D3D12_GPU_DESCRIPTOR_HANDLE table =
                impl.visibleHeap->GetGPUDescriptorHandleForHeapStart();
            table.ptr += static_cast<SIZE_T>(impl.computeSrvTable) *
                         impl.descriptorSize;
            impl.cmdList->SetComputeRootDescriptorTable(2, table);
        }
        slot = impl.computeSrvTable + binding;
    } else {
        if (impl.localHeapOffset >= impl.descriptorsPerFrame) {
            Log::Error("[D3D12] shader-visible descriptor ring exhausted this frame");
            return;
        }
        slot = (impl.frameHeapOffset ? *impl.frameHeapOffset : 0)
               + impl.localHeapOffset++;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpu =
        impl.visibleHeap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(slot) * impl.descriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = FormatToDXGI(d3dTex->GetFormat());
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;

    if (!impl.visibleHeapDevice)
        impl.cmdList->GetDevice(IID_PPV_ARGS(&impl.visibleHeapDevice));
    if (!impl.visibleHeapDevice) return;
    impl.visibleHeapDevice->CreateShaderResourceView(
        static_cast<ID3D12Resource*>(d3dTex->GetNativeResource()), &srvDesc, cpu);

    if (impl.transition)
        impl.transition(texture,
                        ToD3D12State(ResourceState::ShaderResource), impl.cmdList.Get());

    if (!impl.currentIsCompute) {
        D3D12_GPU_DESCRIPTOR_HANDLE gpu =
            impl.visibleHeap->GetGPUDescriptorHandleForHeapStart();
        gpu.ptr += static_cast<SIZE_T>(slot) * impl.descriptorSize;
        impl.cmdList->SetGraphicsRootDescriptorTable(1, gpu);
    }
}

void D3D12CommandList::BeginRendering(const RenderTargetDesc& desc) {
    auto& impl = *m_Impl;
    if (!impl.cmdList || desc.colorCount == 0) return;
    impl.boundColorCount = std::min<uint32_t>(desc.colorCount, 4);
    for (uint32_t i = 0; i < impl.boundColorCount; ++i)
        impl.boundColor[i] = desc.color[i];
    if (impl.getRtv) {
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[4] = {};
        for (uint32 i = 0; i < desc.colorCount && i < 4; ++i) {
            if (!desc.color[i]) continue;
            if (impl.transition)
                impl.transition(desc.color[i],
                                ToD3D12State(ResourceState::RenderTarget), impl.cmdList.Get());
            rtvs[i] = impl.getRtv(desc.color[i]);
        }
        D3D12_CPU_DESCRIPTOR_HANDLE* dsv = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = { 0 };
        if (desc.depth && impl.getDsv) {
            if (impl.transition)
                impl.transition(desc.depth,
                                ToD3D12State(ResourceState::DepthStencil), impl.cmdList.Get());
            dsvHandle = impl.getDsv(desc.depth);
            dsv = &dsvHandle;
        }
        impl.cmdList->OMSetRenderTargets(desc.colorCount, rtvs, FALSE, dsv);
    }
    if (desc.clear) {
        for (uint32 i = 0; i < desc.colorCount && i < 4; ++i) {
            if (!desc.color[i]) continue;
            D3D12_CPU_DESCRIPTOR_HANDLE handle = impl.getRtv
                ? impl.getRtv(desc.color[i]) : D3D12_CPU_DESCRIPTOR_HANDLE{ 0 };
            if (handle.ptr) impl.cmdList->ClearRenderTargetView(handle, desc.clearColor, 0, nullptr);
        }
        if (desc.depth && impl.getDsv) {
            D3D12_CPU_DESCRIPTOR_HANDLE handle = impl.getDsv(desc.depth);
            if (handle.ptr) {
                impl.cmdList->ClearDepthStencilView(handle, D3D12_CLEAR_FLAG_DEPTH,
                                                    desc.depthClearValue, 0, 0, nullptr);
            }
        }
    }
}

void D3D12CommandList::EndRendering() {
    auto& impl = *m_Impl;
    // 交换链后备缓冲必须在 Present 之前回到 PRESENT 状态；离屏纹理保持原状态，
    // 避免打断后续 pass 的资源连续性。
    for (uint32_t i = 0; i < impl.boundColorCount; ++i) {
        auto* texture = static_cast<D3D12Texture*>(impl.boundColor[i]);
        if (!texture || texture->m_Impl->ownsResource) continue;
        if (impl.transition)
            impl.transition(impl.boundColor[i], D3D12_RESOURCE_STATE_PRESENT,
                            impl.cmdList.Get());
    }
    impl.boundColorCount = 0;
}

void D3D12CommandList::Dispatch(uint32_t gx, uint32_t gy, uint32_t gz) {
    if (m_Impl->nextComputeSlot > 0) {
        m_Impl->cmdList->SetComputeRoot32BitConstants(
            3, static_cast<UINT>(m_Impl->computeConstants.size()),
            m_Impl->computeConstants.data(), 0);
    }
    m_Impl->cmdList->Dispatch(gx, gy, gz);
}
void D3D12CommandList::SetUnorderedAccess(uint32 slot, IRHIBuffer* buffer) {
    auto& impl = *m_Impl;
    auto* d = static_cast<D3D12Buffer*>(buffer);
    if (!d || !d->GetD3D12Resource() || !impl.visibleHeap) return;
    if (slot >= Impl::kComputeTableSlots) {
        Log::Warn("[D3D12] compute UAV slot {} exceeds {} slots", slot,
                  Impl::kComputeTableSlots);
        return;
    }
    if (!d->m_Impl->supportsUav) {
        Log::Warn("[D3D12] SetUnorderedAccess buffer was not created with "
                  "UAV-capable GPU_Only usage");
        return;
    }
    if (impl.computeUavTable == Impl::kNoTable) {
        if (impl.localHeapOffset + Impl::kComputeTableSlots >
            impl.descriptorsPerFrame) {
            Log::Error("[D3D12] shader-visible descriptor ring exhausted this frame");
            return;
        }
        impl.computeUavTable =
            (impl.frameHeapOffset ? *impl.frameHeapOffset : 0) +
            impl.localHeapOffset;
        impl.localHeapOffset += Impl::kComputeTableSlots;
        D3D12_GPU_DESCRIPTOR_HANDLE table =
            impl.visibleHeap->GetGPUDescriptorHandleForHeapStart();
        table.ptr += static_cast<SIZE_T>(impl.computeUavTable) *
                     impl.descriptorSize;
        impl.cmdList->SetComputeRootDescriptorTable(1, table);
    }
    const uint32_t index = impl.computeUavTable + slot;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu =
        impl.visibleHeap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(index) * impl.descriptorSize;

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
    uav.Format = DXGI_FORMAT_R32_TYPELESS;
    uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uav.Buffer.FirstElement = 0;
    uav.Buffer.NumElements = static_cast<UINT>(d->GetSize() / 4);
    uav.Buffer.StructureByteStride = 0;
    uav.Buffer.CounterOffsetInBytes = 0;
    // R32_TYPELESS buffer views are "raw" (RWByteAddressBuffer);
    // without this flag the descriptor is malformed and the driver can
    // drop the device on dispatch (9.295).
    uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;

    if (d->m_Impl->state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        D3D12_RESOURCE_BARRIER transition = {};
        transition.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        transition.Transition.pResource = d->GetD3D12Resource();
        transition.Transition.StateBefore = d->m_Impl->state;
        transition.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        transition.Transition.Subresource =
            D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        impl.cmdList->ResourceBarrier(1, &transition);
        d->m_Impl->state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }

    if (!impl.visibleHeapDevice)
        impl.cmdList->GetDevice(IID_PPV_ARGS(&impl.visibleHeapDevice));
    if (!impl.visibleHeapDevice) return;
    impl.visibleHeapDevice->CreateUnorderedAccessView(
        d->GetD3D12Resource(), nullptr, &uav, cpu);
}

uint32_t D3D12CommandList::AllocateComputeUniform(const char* name, uint32_t count) {
    auto& impl = *m_Impl;
    if (!name || count == 0 || impl.nextComputeSlot + count > impl.computeConstants.size())
        return kInvalidTimestamp;
    const auto found = impl.computeUniformSlots.find(name);
    if (found != impl.computeUniformSlots.end()) return found->second;
    const uint32_t slot = impl.nextComputeSlot;
    impl.nextComputeSlot += count;
    impl.computeUniformSlots.emplace(name, slot);
    return slot;
}

void D3D12CommandList::SetComputeFloat(const char* name, float value) {
    const uint32_t slot = AllocateComputeUniform(name, 1);
    if (slot != kInvalidTimestamp) m_Impl->computeConstants[slot] = value;
}
void D3D12CommandList::SetComputeVec3(const char* name, float x, float y, float z) {
    const uint32_t slot = AllocateComputeUniform(name, 4); // HLSL cbuffer vec4 对齐
    if (slot == kInvalidTimestamp) return;
    m_Impl->computeConstants[slot] = x;
    m_Impl->computeConstants[slot + 1] = y;
    m_Impl->computeConstants[slot + 2] = z;
    m_Impl->computeConstants[slot + 3] = 0.f;
}
void D3D12CommandList::SetComputeInt(const char* name, int32_t value) {
    const uint32_t slot = AllocateComputeUniform(name, 1);
    if (slot == kInvalidTimestamp) return;
    float encoded = 0.f;
    memcpy(&encoded, &value, sizeof(encoded));
    m_Impl->computeConstants[slot] = encoded;
}
void D3D12CommandList::SetComputeMat4(const char* name,
                                      const float* columnMajor16) {
    if (!name || !columnMajor16) return;
    const uint32_t slot = AllocateComputeUniform(name, 16);
    if (slot == kInvalidTimestamp) return;
    memcpy(&m_Impl->computeConstants[slot], columnMajor16,
           16 * sizeof(float));
}

uint32_t D3D12CommandList::WriteTimestamp() {
    auto& impl = *m_Impl;
    if (!impl.timestampHeap || impl.pendingTimestamps >= 64)
        return kInvalidTimestamp;
    const uint32_t slot = impl.pendingTimestamps++;
    impl.cmdList->EndQuery(impl.timestampHeap, D3D12_QUERY_TYPE_TIMESTAMP, slot);
    return slot;
}

bool D3D12CommandList::ResolveTimestampSpan(uint32 beginIdx, uint32 endIdx, double& outMs) {
    auto& impl = *m_Impl;
    outMs = 0.0;
    if (beginIdx >= impl.pendingTimestamps || endIdx >= impl.pendingTimestamps
        || !impl.timestampReadback || !impl.timestampFrequency)
        return false;
    if (impl.lastSubmittedFence && impl.queueFence
        && impl.queueFence->GetCompletedValue() < impl.lastSubmittedFence) {
        if (!impl.queueFenceEvent) return false;
        impl.queueFence->SetEventOnCompletion(impl.lastSubmittedFence, impl.queueFenceEvent);
        WaitForSingleObject(impl.queueFenceEvent, INFINITE);
    }
    void* mapped = nullptr;
    if (FAILED(impl.timestampReadback->Map(0, nullptr, &mapped)) || !mapped) return false;
    const auto* values = static_cast<const uint64_t*>(mapped);
    const uint64_t begin = values[beginIdx];
    const uint64_t end = values[endIdx];
    impl.timestampReadback->Unmap(0, nullptr);
    if (end <= begin) return false;
    outMs = static_cast<double>(end - begin) * 1000.0
          / static_cast<double>(impl.timestampFrequency);
    return true;
}

void D3D12CommandList::ResetTimestamps() {
    m_Impl->pendingTimestamps = 0;
}

CommandListType D3D12CommandList::GetType() const noexcept { return CommandListType::Direct; }
ID3D12GraphicsCommandList* D3D12CommandList::GetNativeCommandList() {
    return m_Impl->cmdList.Get();
}

// ── Queue ─────────────────────────────────────────────────────────────

struct D3D12Queue::Impl {
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> fence;
    uint64_t fenceValue{0};
    HANDLE fenceEvent{nullptr};
    QueueType type{QueueType::Graphics};
    std::function<bool()> isDeviceLost;
};
D3D12Queue::D3D12Queue() : m_Impl(std::make_unique<Impl>()) {}
D3D12Queue::~D3D12Queue() {
    if (m_Impl->fenceEvent) CloseHandle(m_Impl->fenceEvent);
    // Explicit order: queue before its fence, both while the device is alive.
    m_Impl->queue.Reset();
    m_Impl->fence.Reset();
}
void D3D12Queue::ExecuteCommandLists(uint32 count, IRHICommandList** lists) {
    if (m_Impl->isDeviceLost && m_Impl->isDeviceLost()) return;
    if (!m_Impl->queue || !lists) return;
    std::vector<ID3D12CommandList*> native;
    native.reserve(count);
    for (uint32 i = 0; i < count; ++i) {
        if (!lists[i]) continue;
        native.push_back(static_cast<D3D12CommandList*>(lists[i])->GetNativeCommandList());
    }
    if (native.empty()) return;
    m_Impl->queue->ExecuteCommandLists(static_cast<UINT>(native.size()), native.data());
    if (!m_Impl->fence) return;
    const uint64_t value = ++m_Impl->fenceValue;
    Failed(m_Impl->queue->Signal(m_Impl->fence.Get(), value), "Signal queue fence");
    for (uint32 i = 0; i < count; ++i) {
        if (lists[i]) static_cast<D3D12CommandList*>(lists[i])->m_Impl->lastSubmittedFence = value;
    }
}
void D3D12Queue::WaitIdle() {
    if (!m_Impl->fence) return;
    if (!m_Impl->fenceEvent)
        m_Impl->fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    const uint64_t value = ++m_Impl->fenceValue;
    if (Failed(m_Impl->queue->Signal(m_Impl->fence.Get(), value), "Signal WaitIdle fence")) return;
    if (m_Impl->fence->GetCompletedValue() < value) {
        m_Impl->fence->SetEventOnCompletion(value, m_Impl->fenceEvent);
        WaitForSingleObject(m_Impl->fenceEvent, INFINITE);
    }
}
QueueType D3D12Queue::GetType() const noexcept { return m_Impl->type; }

// ── Device Impl ───────────────────────────────────────────────────────

struct D3D12Device::Impl {
    ComPtr<ID3D12Device5> device;
    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Debug> debugController;
    ComPtr<ID3D12CommandQueue> graphicsQueue;
    ComPtr<ID3D12CommandQueue> computeQueue;
    ComPtr<ID3D12CommandQueue> copyQueue;
    std::unique_ptr<D3D12Queue> graphicsQueueWrapper;
    std::unique_ptr<D3D12Queue> computeQueueWrapper;
    std::unique_ptr<D3D12Queue> copyQueueWrapper;

    ComPtr<IDXGISwapChain3> swapChain;
    uint32_t swapChainWidth{0}, swapChainHeight{0};
    DXGI_FORMAT swapChainFormat{DXGI_FORMAT_B8G8R8A8_UNORM};
    uint32_t bufferCount{3};
    std::vector<ComPtr<ID3D12Resource>> backBuffers;
    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    uint32_t rtvDescriptorSize{0};
    std::vector<uint32_t> freeRtv;
    uint32_t usedRtv{0};
    uint32_t rtvCapacity{0};
    bool vSync{true};
    bool allowTearing{false};

    ComPtr<ID3D12DescriptorHeap> dsvHeap;
    uint32_t dsvDescriptorSize{0};
    std::vector<uint32_t> freeDsv;
    uint32_t usedDsv{0};
    uint32_t dsvCapacity{0};

    std::mutex descriptorMutex;

    ComPtr<ID3D12QueryHeap> timestampHeap;
    ComPtr<ID3D12Resource> timestampReadback;
    uint64_t timestampFrequency{0};

    ComPtr<ID3D12Fence> fence;
    std::vector<uint64_t> fenceValues;
    uint64_t fenceCounter{0};
    HANDLE fenceEvent{nullptr};
    uint32_t frameIndex{0};

    std::vector<ComPtr<ID3D12CommandAllocator>> cmdAllocators;

    D3D12MA::Allocator* vmaAllocator{nullptr};
    ComPtr<ID3D12PipelineLibrary> pipelineLibrary;
    std::string pipelineCachePath;
    static constexpr const char* kCacheFileName = "engine.psocache";
    ComPtr<ID3D12RootSignature> globalRootSignature;
    ComPtr<ID3D12RootSignature> computeRootSignature;

    static constexpr uint32_t kVisibleHeapSize = 4096;
    ComPtr<ID3D12DescriptorHeap> cbvSrvUavHeap;
    uint32_t cbvSrvUavDescriptorSize{0};
    uint32_t descriptorsPerFrame{kVisibleHeapSize / 3};

    bool deviceLost{false};
    std::string deviceLostReason;

    bool initialized{false};
    std::string deviceName;
    HWND hwnd{nullptr};

    bool CreateRootSignatures();
    bool CreateDescriptorHeaps(uint32_t backBufferCount);
    void LoadPipelineCache();
    void SavePipelineCache();
    bool CheckDeviceLost();
    void LogValidationErrors();

    D3D12_CPU_DESCRIPTOR_HANDLE AllocateRtv();
    D3D12_CPU_DESCRIPTOR_HANDLE AllocateDsv();
    void ReleaseRtv(D3D12_CPU_DESCRIPTOR_HANDLE handle);
    void ReleaseDsv(D3D12_CPU_DESCRIPTOR_HANDLE handle);
};

// ── Descriptor helpers ────────────────────────────────────────────────

void D3D12Device::Impl::LogValidationErrors() {
    ComPtr<ID3D12InfoQueue> infoQueue;
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&infoQueue)))) return;
    const UINT64 count = infoQueue->GetNumStoredMessages();
    for (UINT64 i = 0; i < std::min<UINT64>(count, 8); ++i) {
        SIZE_T size = 0;
        if (FAILED(infoQueue->GetMessageA(i, nullptr, &size)) || size == 0) continue;
        std::vector<uint8_t> buffer(size);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
        if (SUCCEEDED(infoQueue->GetMessageA(i, message, &size)) && message->pDescription) {
            Log::Error("[D3D12 validation] {}", message->pDescription);
        }
    }
    infoQueue->ClearStoredMessages();
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::Impl::AllocateRtv() {
    std::lock_guard<std::mutex> lock(descriptorMutex);
    uint32_t index;
    if (!freeRtv.empty()) {
        index = freeRtv.back();
        freeRtv.pop_back();
    } else if (usedRtv < rtvCapacity) {
        index = usedRtv++;
    } else {
        Log::Error("[D3D12] RTV heap exhausted");
        return { 0 };
    }
    D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(index) * rtvDescriptorSize;
    return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::Impl::AllocateDsv() {
    std::lock_guard<std::mutex> lock(descriptorMutex);
    uint32_t index;
    if (!freeDsv.empty()) {
        index = freeDsv.back();
        freeDsv.pop_back();
    } else if (usedDsv < dsvCapacity) {
        index = usedDsv++;
    } else {
        Log::Error("[D3D12] DSV heap exhausted");
        return { 0 };
    }
    D3D12_CPU_DESCRIPTOR_HANDLE handle = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(index) * dsvDescriptorSize;
    return handle;
}

void D3D12Device::Impl::ReleaseRtv(D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    if (!handle.ptr || !rtvDescriptorSize) return;
    const auto start = rtvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
    if (handle.ptr < start) return;
    const uint32_t index = static_cast<uint32_t>((handle.ptr - start) / rtvDescriptorSize);
    if (index < usedRtv) {
        std::lock_guard<std::mutex> lock(descriptorMutex);
        freeRtv.push_back(index);
    }
}
void D3D12Device::Impl::ReleaseDsv(D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    if (!handle.ptr || !dsvDescriptorSize) return;
    const auto start = dsvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
    if (handle.ptr < start) return;
    const uint32_t index = static_cast<uint32_t>((handle.ptr - start) / dsvDescriptorSize);
    if (index < usedDsv) {
        std::lock_guard<std::mutex> lock(descriptorMutex);
        freeDsv.push_back(index);
    }
}

bool D3D12Device::Impl::CheckDeviceLost() {
    if (deviceLost) return true;
    if (!device) return false;
    const HRESULT reason = device->GetDeviceRemovedReason();
    if (reason != S_OK) {
        deviceLost = true;
        deviceLostReason = "device removed: HRESULT=0x"
            + std::to_string(static_cast<uint32_t>(reason));
        Log::Error("[D3D12] {}", deviceLostReason);
        // DRED: last completed GPU op per command list + page fault VA.
        ComPtr<ID3D12DeviceRemovedExtendedData> dred;
        if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dred)))) {
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT crumbs{};
            if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput(&crumbs))) {
                for (auto* node = crumbs.pHeadAutoBreadcrumbNode; node;
                     node = node->pNext) {
                    const UINT last = node->pLastBreadcrumbValue
                                          ? *node->pLastBreadcrumbValue : 0;
                    Log::Error("[D3D12 DRED] cmdlist '{}' via queue '{}': "
                               "completed {}/{} ops, last op {}",
                               node->pCommandListDebugNameA
                                   ? node->pCommandListDebugNameA : "?",
                               node->pCommandQueueDebugNameA
                                   ? node->pCommandQueueDebugNameA : "?",
                               last, node->BreadcrumbCount,
                               node->pCommandHistory && node->BreadcrumbCount
                                   ? static_cast<int>(node->pCommandHistory[
                                         last > 0 ? last - 1 : 0])
                                   : -1);
                }
            }
            D3D12_DRED_PAGE_FAULT_OUTPUT fault{};
            if (SUCCEEDED(dred->GetPageFaultAllocationOutput(&fault))) {
                Log::Error("[D3D12 DRED] page fault VA 0x{:X}",
                           static_cast<uint64>(fault.PageFaultVA));
            }
        }
        // A poisoned pipeline cache is a plausible cause of the removal:
        // drop it so the next run regenerates a clean one.
        if (pipelineLibrary && !pipelineCachePath.empty()) {
            std::error_code ec;
            fs::remove(pipelineCachePath, ec);
            if (!ec)
                Log::Warn("[D3D12] device removed; pipeline cache deleted "
                          "(regenerated on the next run)");
        }
        return true;
    }
    return false;
}

// ── Root signatures & heaps ───────────────────────────────────────────

bool D3D12Device::Impl::CreateRootSignatures() {
    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ShaderRegister = 0;
    sampler.RegisterSpace = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_DESCRIPTOR_RANGE srvRange = {};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 8;
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 1;

    D3D12_ROOT_PARAMETER params[3] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &srvRange;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[2].Constants.ShaderRegister = 1;
    params[2].Constants.RegisterSpace = 0;
    params[2].Constants.Num32BitValues = 16;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC desc = {};
    desc.NumParameters = 3;
    desc.pParameters = params;
    desc.NumStaticSamplers = 1;
    desc.pStaticSamplers = &sampler;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> serialized, error;
    if (Failed(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                                           &serialized, &error),
               "Serialize graphics root signature")) return false;
    if (Failed(device->CreateRootSignature(0, serialized->GetBufferPointer(),
                                           serialized->GetBufferSize(),
                                           IID_PPV_ARGS(&globalRootSignature)),
               "Create graphics root signature")) return false;

    D3D12_DESCRIPTOR_RANGE uavRange = {};
    uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    uavRange.NumDescriptors = 8;
    uavRange.BaseShaderRegister = 0;
    uavRange.RegisterSpace = 0;

    // 9.343: compute SRV table (t0..t7) is separate from UAVs (u0..u7)
    // and root constants move to parameter 3. The previous single UAV table
    // made sampled textures impossible and each bind overwrote the last.
    D3D12_DESCRIPTOR_RANGE computeSrvRange = {};
    computeSrvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    computeSrvRange.NumDescriptors = 8;
    computeSrvRange.BaseShaderRegister = 0;
    computeSrvRange.RegisterSpace = 0;

    D3D12_ROOT_PARAMETER computeParams[4] = {};
    computeParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    computeParams[0].Descriptor.ShaderRegister = 0;
    computeParams[0].Descriptor.RegisterSpace = 0;
    computeParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    computeParams[1].DescriptorTable.NumDescriptorRanges = 1;
    computeParams[1].DescriptorTable.pDescriptorRanges = &uavRange;
    computeParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    computeParams[2].DescriptorTable.NumDescriptorRanges = 1;
    computeParams[2].DescriptorTable.pDescriptorRanges = &computeSrvRange;
    computeParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    computeParams[3].Constants.ShaderRegister = 1;
    computeParams[3].Constants.RegisterSpace = 0;
    computeParams[3].Constants.Num32BitValues = 32;

    D3D12_ROOT_SIGNATURE_DESC computeDesc = {};
    computeDesc.NumParameters = 4;
    computeDesc.pParameters = computeParams;
    computeDesc.NumStaticSamplers = 1;
    computeDesc.pStaticSamplers = &sampler;
    computeDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    if (Failed(D3D12SerializeRootSignature(&computeDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                           &serialized, &error),
               "Serialize compute root signature")) return false;
    if (Failed(device->CreateRootSignature(0, serialized->GetBufferPointer(),
                                           serialized->GetBufferSize(),
                                           IID_PPV_ARGS(&computeRootSignature)),
               "Create compute root signature")) return false;
    return true;
}

bool D3D12Device::Impl::CreateDescriptorHeaps(uint32_t backBufferCount) {
    // 后备缓冲 RTV + 通用 RTV 池。
    rtvCapacity = backBufferCount + 128;
    rtvHeap.Reset();
    freeRtv.clear();
    usedRtv = 0;
    D3D12_DESCRIPTOR_HEAP_DESC rtv = {};
    rtv.NumDescriptors = rtvCapacity;
    rtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (Failed(device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&rtvHeap)),
               "Create RTV heap")) return false;
    rtvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    dsvCapacity = 32;
    D3D12_DESCRIPTOR_HEAP_DESC dsv = {};
    dsv.NumDescriptors = dsvCapacity;
    dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (Failed(device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&dsvHeap)),
               "Create DSV heap")) return false;
    dsvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    freeDsv.clear();
    usedDsv = 0;

    if (!cbvSrvUavHeap) {
        D3D12_DESCRIPTOR_HEAP_DESC visible = {};
        visible.NumDescriptors = kVisibleHeapSize;
        visible.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        visible.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (Failed(device->CreateDescriptorHeap(&visible, IID_PPV_ARGS(&cbvSrvUavHeap)),
                   "Create shader-visible heap")) return false;
        cbvSrvUavDescriptorSize =
            device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        descriptorsPerFrame = kVisibleHeapSize / std::max<uint32_t>(bufferCount, 1);
    }
    return true;
}

// ── PSO library cache ─────────────────────────────────────────────────

void D3D12Device::Impl::LoadPipelineCache() {
    if (!device) return;
    // Diagnosis/escape hatch (9.309): the pipeline library is a binary
    // cache; a corrupt one has poisoned the device (DRIVER_INTERNAL_ERROR).
    const char* disableEnv = std::getenv("ENGINE_D3D12_NO_PSO_CACHE");
    if (disableEnv && disableEnv[0] == '1') {
        device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&pipelineLibrary));
        return;
    }
    std::ifstream file(pipelineCachePath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&pipelineLibrary));
        return;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> blob(static_cast<size_t>(size));
    if (size > 0 && file.read(reinterpret_cast<char*>(blob.data()), size)) {
        if (Failed(device->CreatePipelineLibrary(blob.data(), blob.size(),
                                                  IID_PPV_ARGS(&pipelineLibrary)),
                   "Load pipeline library")) {
            // Unusable cache: drop it so the next run starts clean.
            file.close();
            std::error_code ec;
            fs::remove(pipelineCachePath, ec);
            Log::Warn("[D3D12] pipeline cache rejected and deleted: {}",
                      pipelineCachePath);
            device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&pipelineLibrary));
        }
    } else {
        device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&pipelineLibrary));
    }
}

void D3D12Device::Impl::SavePipelineCache() {
    if (!pipelineLibrary) return;
    const char* disableEnv = std::getenv("ENGINE_D3D12_NO_PSO_CACHE");
    if (disableEnv && disableEnv[0] == '1') return;
    constexpr SIZE_T kInitialSize = 1024 * 1024;
    std::vector<uint8_t> buffer(kInitialSize);
    if (FAILED(pipelineLibrary->Serialize(buffer.data(), buffer.size()))) return;
    // Atomic write (9.309): a crash mid-write used to leave a truncated
    // library that poisoned every later run (device removal at PSO
    // creation). Write the temp file fully, then rename over the target.
    const std::string tempPath = pipelineCachePath + ".tmp";
    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) return;
        file.write(reinterpret_cast<const char*>(buffer.data()),
                   static_cast<std::streamsize>(buffer.size()));
        file.flush();
        if (!file.good()) {
            file.close();
            std::error_code ec;
            fs::remove(tempPath, ec);
            return;
        }
    }
    std::error_code ec;
    fs::rename(tempPath, pipelineCachePath, ec);
    if (ec) {
        fs::remove(pipelineCachePath, ec);
        ec.clear();
        fs::rename(tempPath, pipelineCachePath, ec);
        if (ec) {
            Log::Warn("[D3D12] pipeline cache not saved: {}", ec.message());
            fs::remove(tempPath, ec);
        }
    }
}

// ── Device lifecycle ──────────────────────────────────────────────────

D3D12Device::D3D12Device() : m_Impl(std::make_unique<Impl>()) {}
D3D12Device::~D3D12Device() { Shutdown(); }

bool D3D12Device::Initialize(void* windowHandle, uint32_t width, uint32_t height) {
    if (m_Impl->initialized) return true;
    m_Impl->hwnd = static_cast<HWND>(windowHandle);

#if defined(_DEBUG)
    // Debug layer is opt-in (ENGINE_D3D12_DEBUG_LAYER=1), mirroring the
    // Vulkan validation switch: it adds heavy overhead, and NVIDIA's UMD
    // was observed to crash intermittently at device teardown with it on.
    const char* debugLayerEnv = std::getenv("ENGINE_D3D12_DEBUG_LAYER");
    if (debugLayerEnv && debugLayerEnv[0] == '1' &&
        SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&m_Impl->debugController)))) {
        m_Impl->debugController->EnableDebugLayer();
        // GPU-based validation is expensive; separate opt-in for
        // device-removal diagnosis (9.309).
        const char* gbvEnv = std::getenv("ENGINE_D3D12_GBV");
        if (gbvEnv && gbvEnv[0] == '1') {
            ComPtr<ID3D12Debug1> debug1;
            if (SUCCEEDED(m_Impl->debugController.As(&debug1))) {
                debug1->SetEnableGPUBasedValidation(TRUE);
                std::fprintf(stderr, "[D3D12] GPU-based validation enabled\n");
            }
        }
        // DRED must be configured before device creation; breadcrumbs are
        // dumped when the device is found removed (CheckDeviceLost).
        ComPtr<ID3D12DeviceRemovedExtendedDataSettings> dredSettings;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dredSettings)))) {
            dredSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            dredSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            std::fprintf(stderr, "[D3D12] DRED auto-breadcrumbs + page fault enabled\n");
        }
    }
#endif

    if (Failed(CreateDXGIFactory1(IID_PPV_ARGS(&m_Impl->factory)), "CreateDXGIFactory1"))
        return false;

    ComPtr<IDXGIAdapter1> adapter;
    for (uint32_t i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> candidate;
        if (m_Impl->factory->EnumAdapters1(i, &candidate) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        candidate->GetDesc1(&desc);
        // WARP is the software adapter: usable for diagnosis (a green
        // WARP run isolates physical-driver issues), never the default.
        const char* warpEnv = std::getenv("ENGINE_D3D12_WARP");
        const bool warpRequested = warpEnv && warpEnv[0] == '1';
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && !warpRequested) continue;
        if (SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_12_0,
                                        IID_PPV_ARGS(&m_Impl->device)))
            || SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_11_0,
                                           IID_PPV_ARGS(&m_Impl->device)))) {
            adapter = candidate;
            m_Impl->deviceName = "D3D12 (Hardware)";
            break;
        }
    }
    if (!m_Impl->device || !adapter) {
        Log::Error("[D3D12] no hardware adapter could create a D3D12 device");
        return false;
    }
    if (m_Impl->CheckDeviceLost()) return false;

    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (Failed(m_Impl->device->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_Impl->graphicsQueue)),
               "Create graphics queue")) return false;
    qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    if (Failed(m_Impl->device->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_Impl->computeQueue)),
               "Create compute queue")) return false;
    qd.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    if (Failed(m_Impl->device->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_Impl->copyQueue)),
               "Create copy queue")) return false;

    D3D12MA::ALLOCATOR_DESC ad = {};
    ad.pDevice = m_Impl->device.Get();
    ad.pAdapter = adapter.Get();
    if (Failed(D3D12MA::CreateAllocator(&ad, &m_Impl->vmaAllocator),
               "Create D3D12MA allocator")) return false;

    m_Impl->bufferCount = 3;
    m_Impl->fenceValues.assign(m_Impl->bufferCount, 0);
    m_Impl->cmdAllocators.resize(m_Impl->bufferCount);
    for (uint32_t i = 0; i < m_Impl->bufferCount; ++i) {
        if (Failed(m_Impl->device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                     IID_PPV_ARGS(&m_Impl->cmdAllocators[i])),
                   "Create command allocator")) return false;
    }
    if (Failed(m_Impl->device->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                           IID_PPV_ARGS(&m_Impl->fence)),
               "Create frame fence")) return false;
    m_Impl->fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);

    // 时间戳查询：可选能力，失败时 WriteTimestamp 返回 kInvalidTimestamp。
    if (SUCCEEDED(m_Impl->graphicsQueue->GetTimestampFrequency(&m_Impl->timestampFrequency))
        && m_Impl->timestampFrequency > 0) {
        D3D12_QUERY_HEAP_DESC queryHeap{};
        queryHeap.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        queryHeap.Count = 64;
        if (SUCCEEDED(m_Impl->device->CreateQueryHeap(
                &queryHeap, IID_PPV_ARGS(&m_Impl->timestampHeap)))) {
            D3D12_HEAP_PROPERTIES readbackProps{};
            readbackProps.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC readbackDesc{};
            readbackDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            readbackDesc.Width = queryHeap.Count * sizeof(uint64_t);
            readbackDesc.Height = 1;
            readbackDesc.DepthOrArraySize = 1;
            readbackDesc.MipLevels = 1;
            readbackDesc.Format = DXGI_FORMAT_UNKNOWN;
            readbackDesc.SampleDesc.Count = 1;
            readbackDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            m_Impl->device->CreateCommittedResource(
                &readbackProps, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                IID_PPV_ARGS(&m_Impl->timestampReadback));
        }
    }

    if (!m_Impl->CreateRootSignatures()) return false;
    if (!m_Impl->CreateDescriptorHeaps(m_Impl->bufferCount)) return false;

    m_Impl->pipelineCachePath = fs::current_path().string() + "/" + Impl::kCacheFileName;
    m_Impl->LoadPipelineCache();

    auto configureQueue = [this](std::unique_ptr<D3D12Queue>& wrapper,
                                 const ComPtr<ID3D12CommandQueue>& queue, QueueType type) {
        wrapper = std::make_unique<D3D12Queue>();
        auto& impl = *wrapper->m_Impl;
        impl.queue = queue;
        impl.type = type;
        impl.isDeviceLost = [this] { return m_Impl->deviceLost; };
        Failed(m_Impl->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&impl.fence)),
               "Create queue fence");
        impl.fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    };
    configureQueue(m_Impl->graphicsQueueWrapper, m_Impl->graphicsQueue, QueueType::Graphics);
    configureQueue(m_Impl->computeQueueWrapper, m_Impl->computeQueue, QueueType::Compute);
    configureQueue(m_Impl->copyQueueWrapper, m_Impl->copyQueue, QueueType::Transfer);

    // 标记必须在建交换链之前：CreateSwapChain 亦要求设备处于已初始化状态。
    m_Impl->initialized = true;
    if (windowHandle && width > 0 && height > 0) {
        SwapChainDesc sc{};
        sc.width = width;
        sc.height = height;
        sc.format = Format::BGRA8_UNorm;
        sc.bufferCount = m_Impl->bufferCount;
        sc.windowHandle = windowHandle;
        if (!CreateSwapChain(sc))
            Log::Error("[D3D12] swap chain creation failed; device stays headless");
    }

    m_Impl->initialized = true;
    Log::Info("[D3D12] device initialized: {}", m_Impl->deviceName);
    return true;
}

std::shared_ptr<IRHIBuffer> D3D12Device::CreateBuffer(const RHIBufferDesc& desc) {
    auto buffer = std::make_shared<D3D12Buffer>();
    if (!m_Impl->initialized || !m_Impl->vmaAllocator || m_Impl->CheckDeviceLost())
        return nullptr;
    if (desc.size == 0) return nullptr;

    const bool dynamic = desc.memoryUsage == MemoryUsage::CPU_To_GPU
                      || desc.memoryUsage == MemoryUsage::CPU_Only;
    D3D12MA::ALLOCATION_DESC allocDesc = {};
    allocDesc.HeapType = dynamic ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC resource = {};
    resource.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resource.Width = AlignUp(static_cast<uint32_t>(desc.size), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    resource.Height = 1;
    resource.DepthOrArraySize = 1;
    resource.MipLevels = 1;
    resource.Format = DXGI_FORMAT_UNKNOWN;
    resource.SampleDesc.Count = 1;
    resource.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    // 9.295: without ALLOW_UNORDERED_ACCESS a buffer cannot back a UAV at
    // all (CreateUnorderedAccessView on it is invalid). Upload-heap
    // buffers stay without the flag (they cannot be UAVs anyway).
    if (!dynamic) resource.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    D3D12MA::Allocation* allocation = nullptr;
    if (Failed(m_Impl->vmaAllocator->CreateResource(
            &allocDesc, &resource,
            dynamic ? D3D12_RESOURCE_STATE_GENERIC_READ
                    : D3D12_RESOURCE_STATE_COMMON,
            nullptr, &allocation, IID_NULL, nullptr),
               "Create buffer resource")) return nullptr;

    buffer->m_Impl->allocation = allocation;
    buffer->m_Impl->resource = allocation->GetResource();
    buffer->m_Impl->size = desc.size;
    buffer->m_Impl->gpuAddress = allocation->GetResource()->GetGPUVirtualAddress();
    buffer->m_Impl->supportsUav = !dynamic;
    // Upload-heap resources must stay in GENERIC_READ; default-heap
    // buffers start in COMMON (freely transitionable).
    buffer->m_Impl->state = dynamic ? D3D12_RESOURCE_STATE_GENERIC_READ
                                    : D3D12_RESOURCE_STATE_COMMON;

    if (dynamic && desc.initialData) {
        void* mapped = nullptr;
        if (SUCCEEDED(allocation->GetResource()->Map(0, nullptr, &mapped)) && mapped) {
            memcpy(mapped, desc.initialData, static_cast<size_t>(desc.size));
            allocation->GetResource()->Unmap(0, nullptr);
        }
    } else if (desc.initialData && !dynamic) {
        // 静态缓冲通过临时上传堆一次性拷贝。
        D3D12MA::ALLOCATION_DESC uploadDesc{};
        uploadDesc.HeapType = D3D12_HEAP_TYPE_UPLOAD;
        D3D12MA::Allocation* upload = nullptr;
        if (SUCCEEDED(m_Impl->vmaAllocator->CreateResource(
                &uploadDesc, &resource, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                &upload, IID_NULL, nullptr))) {
            void* mapped = nullptr;
            if (SUCCEEDED(upload->GetResource()->Map(0, nullptr, &mapped)) && mapped) {
                memcpy(mapped, desc.initialData, static_cast<size_t>(desc.size));
                upload->GetResource()->Unmap(0, nullptr);
                auto cmd = CreateCommandList(CommandListType::Direct);
                if (cmd) {
                    cmd->Begin();
                    D3D12_RESOURCE_BARRIER before = {};
                    before.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    before.Transition.pResource = allocation->GetResource();
                    before.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                    before.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                    auto* nativeCmd = static_cast<D3D12CommandList*>(cmd.get())
                                          ->GetNativeCommandList();
                    nativeCmd->ResourceBarrier(1, &before);
                    nativeCmd->CopyBufferRegion(
                        allocation->GetResource(), 0, upload->GetResource(), 0, desc.size);
                    D3D12_RESOURCE_BARRIER after = before;
                    after.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                    after.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    nativeCmd->ResourceBarrier(1, &after);
                    cmd->End();
                    cmd->Submit();
                }
            }
            upload->Release();
        }
    }
    return buffer;
}

std::shared_ptr<IRHITexture> D3D12Device::CreateTexture(const TextureDesc& desc) {
    auto texture = std::make_shared<D3D12Texture>();
    if (!m_Impl->initialized || !m_Impl->vmaAllocator || m_Impl->CheckDeviceLost())
        return nullptr;
    if (desc.width == 0 || desc.height == 0) return nullptr;

    const bool isDepth = desc.format == Format::D32_Float;
    const bool isRenderTarget = !isDepth;

    D3D12MA::ALLOCATION_DESC allocDesc{};
    allocDesc.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC resource = {};
    resource.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resource.Width = desc.width;
    resource.Height = desc.height;
    resource.DepthOrArraySize = static_cast<UINT16>(std::max<uint32_t>(desc.depth, 1));
    resource.MipLevels = static_cast<UINT16>(std::max<uint32_t>(desc.mipLevels, 1));
    resource.Format = FormatToDXGI(desc.format);
    resource.SampleDesc.Count = 1;
    resource.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    resource.Flags = isDepth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL
                             : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_CLEAR_VALUE clear = {};
    clear.Format = resource.Format;
    if (isDepth) {
        clear.DepthStencil.Depth = 1.0f;
        clear.DepthStencil.Stencil = 0;
    } else {
        clear.Color[3] = 1.0f;
    }

    D3D12MA::Allocation* allocation = nullptr;
    if (Failed(m_Impl->vmaAllocator->CreateResource(
            &allocDesc, &resource, D3D12_RESOURCE_STATE_COMMON, &clear,
            &allocation, IID_NULL, nullptr), "Create texture resource")) return nullptr;

    texture->m_Impl->allocation = allocation;
    texture->m_Impl->resource = allocation->GetResource();
    texture->m_Impl->width = desc.width;
    texture->m_Impl->height = desc.height;
    texture->m_Impl->format = desc.format;
    texture->m_Impl->state = D3D12_RESOURCE_STATE_COMMON;
    texture->m_Impl->ownsResource = true;
    return texture;
}

static DXGI_FORMAT MapInputFormat(Format fmt) {
    switch (fmt) {
        case Format::R32_Float:    return DXGI_FORMAT_R32_FLOAT;
        case Format::RGB32_Float:  return DXGI_FORMAT_R32G32B32_FLOAT;
        case Format::RGBA32_Float: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Format::RGBA8_UNorm:  return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8_UNorm:  return DXGI_FORMAT_B8G8R8A8_UNORM;
        default:                   return DXGI_FORMAT_UNKNOWN;
    }
}

static const char* SemanticForLocation(uint32 location) {
    switch (location) {
        case 0: return "POSITION";
        case 1: return "COLOR";
        case 2: return "TEXCOORD";
        case 3: return "NORMAL";
        default: return "TEXCOORD";
    }
}

std::shared_ptr<IRHIPipelineState> D3D12Device::CreateGraphicsPSO(const GraphicsPSODesc& desc) {
    const uint64_t hash = desc.GetHash();
    if (auto cached = PSOCache::Get().Find<GraphicsPSODesc>(hash)) return cached;
    if (!m_Impl->initialized || !m_Impl->globalRootSignature || m_Impl->CheckDeviceLost())
        return nullptr;

    auto pso = std::make_shared<D3D12PipelineState>();
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {};
    pd.pRootSignature = m_Impl->globalRootSignature.Get();

    auto& registry = D3D12ShaderRegistry::Get();
    if (const auto* vs = registry.Find(desc.vertexShader, ShaderStageType::Vertex))
        pd.VS = *vs;
    if (const auto* ps = registry.Find(desc.pixelShader, ShaderStageType::Fragment))
        pd.PS = *ps;
    if (!pd.VS.pShaderBytecode || !pd.PS.pShaderBytecode) {
        Log::Error("[D3D12] graphics shader resolution failed");
        return nullptr;
    }

    std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
    elements.reserve(desc.vertexInput.attributes.size());
    for (const auto& attr : desc.vertexInput.attributes) {
        D3D12_INPUT_ELEMENT_DESC element = {};
        element.SemanticName = SemanticForLocation(attr.location);
        // 每个 location 对应一个独立语义名，因此语义索引恒为 0。
        element.SemanticIndex = 0;
        element.Format = MapInputFormat(attr.format);
        element.InputSlot = attr.binding;
        element.AlignedByteOffset = attr.offset;
        element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        element.InstanceDataStepRate = 0;
        elements.push_back(element);
    }
    pd.InputLayout.pInputElementDescs = elements.empty() ? nullptr : elements.data();
    pd.InputLayout.NumElements = static_cast<UINT>(elements.size());

    pd.BlendState.AlphaToCoverageEnable = FALSE;
    pd.BlendState.IndependentBlendEnable = FALSE;
    for (UINT i = 0; i < 8; ++i) {
        auto& target = pd.BlendState.RenderTarget[i];
        const bool enabled = i == 0 && desc.blend.enable;
        target.BlendEnable = enabled ? TRUE : FALSE;
        target.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        target.BlendOp = D3D12_BLEND_OP_ADD;
        target.SrcBlendAlpha = D3D12_BLEND_ONE;
        target.DestBlendAlpha = D3D12_BLEND_ZERO;
        target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }

    pd.RasterizerState.FillMode = desc.rasterizer.fillMode == FillMode::Wireframe
        ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = desc.rasterizer.cullMode == CullMode::Back
        ? D3D12_CULL_MODE_BACK
        : desc.rasterizer.cullMode == CullMode::Front ? D3D12_CULL_MODE_FRONT
                                                     : D3D12_CULL_MODE_NONE;
    pd.RasterizerState.FrontCounterClockwise = desc.rasterizer.frontCCW ? TRUE : FALSE;
    pd.RasterizerState.DepthBias = desc.rasterizer.depthBias;
    pd.RasterizerState.SlopeScaledDepthBias = desc.rasterizer.slopeScaledDepthBias;
    pd.RasterizerState.DepthClipEnable = TRUE;

    pd.DepthStencilState.DepthEnable = desc.depthStencil.depthTest ? TRUE : FALSE;
    pd.DepthStencilState.DepthWriteMask = desc.depthStencil.depthWrite
        ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pd.SampleMask = UINT_MAX;

    switch (desc.topology) {
        case PrimitiveTopology::LineList:      pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE; break;
        case PrimitiveTopology::PointList:     pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT; break;
        case PrimitiveTopology::TriangleStrip:
        case PrimitiveTopology::TriangleList:
        default:                               pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; break;
    }

    pd.NumRenderTargets = std::min<uint32_t>(desc.rtvCount, 8);
    for (uint32_t i = 0; i < pd.NumRenderTargets; ++i)
        pd.RTVFormats[i] = FormatToDXGI(desc.rtvFormats[i]);
    if (pd.NumRenderTargets == 0) {
        pd.NumRenderTargets = 1;
        pd.RTVFormats[0] = DXGI_FORMAT_B8G8R8A8_UNORM;
    }
    pd.DSVFormat = desc.dsvFormat == Format::Unknown
        ? DXGI_FORMAT_UNKNOWN : FormatToDXGI(desc.dsvFormat);
    pd.SampleDesc.Count = std::max<uint32_t>(desc.sampleCount, 1);

    if (m_Impl->pipelineLibrary) {
        const std::wstring name = L"pso_" + std::to_wstring(hash);
        if (SUCCEEDED(m_Impl->pipelineLibrary->LoadGraphicsPipeline(
                name.c_str(), &pd, IID_PPV_ARGS(&pso->m_Impl->pso)))) {
            pso->m_Impl->rootSignature = m_Impl->globalRootSignature;
            PSOCache::Get().Store<GraphicsPSODesc>(hash, pso);
            return pso;
        }
    }
    if (Failed(m_Impl->device->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso->m_Impl->pso)),
               "Create graphics pipeline state")) {
        m_Impl->LogValidationErrors();
        return nullptr;
    }
    if (m_Impl->pipelineLibrary) {
        const std::wstring name = L"pso_" + std::to_wstring(hash);
        m_Impl->pipelineLibrary->StorePipeline(name.c_str(), pso->m_Impl->pso.Get());
    }
    pso->m_Impl->rootSignature = m_Impl->globalRootSignature;
    PSOCache::Get().Store<GraphicsPSODesc>(hash, pso);
    return pso;
}

std::shared_ptr<IRHIPipelineState> D3D12Device::CreateComputePSO(const ComputePSODesc& desc) {
    const uint64_t hash = desc.GetHash();
    if (auto cached = PSOCache::Get().Find<ComputePSODesc>(hash)) return cached;
    if (!m_Impl->initialized || !m_Impl->computeRootSignature || m_Impl->CheckDeviceLost())
        return nullptr;

    auto pso = std::make_shared<D3D12PipelineState>();
    pso->m_Impl->isCompute = true;
    const auto* cs = D3D12ShaderRegistry::Get().Find(desc.computeShader, ShaderStageType::Compute);
    if (!cs || !cs->pShaderBytecode) {
        Log::Error("[D3D12] compute shader resolution failed");
        return nullptr;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
    pd.pRootSignature = m_Impl->computeRootSignature.Get();
    pd.CS = *cs;
    if (Failed(m_Impl->device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso->m_Impl->pso)),
               "Create compute pipeline state")) return nullptr;
    pso->m_Impl->rootSignature = m_Impl->computeRootSignature;
    PSOCache::Get().Store<ComputePSODesc>(hash, pso);
    return pso;
}

std::unique_ptr<IRHICommandList> D3D12Device::CreateCommandList(CommandListType) {
    if (!m_Impl->initialized || m_Impl->CheckDeviceLost()) return nullptr;
    auto commandList = std::make_unique<D3D12CommandList>();
    auto& impl = *commandList->m_Impl;

    if (Failed(m_Impl->device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&impl.allocator)),
               "Create per-list allocator")) return nullptr;
    if (Failed(m_Impl->device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, impl.allocator.Get(), nullptr,
            IID_PPV_ARGS(&impl.cmdList)), "Create per-list command list")) return nullptr;
    impl.cmdList->Close();

    impl.visibleHeap = m_Impl->cbvSrvUavHeap;
    impl.frameHeapOffset = &m_Impl->frameIndex;
    impl.descriptorsPerFrame = m_Impl->descriptorsPerFrame;
    impl.descriptorSize = m_Impl->cbvSrvUavDescriptorSize;
    impl.graphicsRootSignature = m_Impl->globalRootSignature;
    impl.computeRootSignature = m_Impl->computeRootSignature;
    impl.queue = m_Impl->graphicsQueueWrapper.get();
    impl.queueFence = m_Impl->graphicsQueueWrapper->m_Impl->fence.Get();
    impl.queueFenceEvent = m_Impl->graphicsQueueWrapper->m_Impl->fenceEvent;
    impl.deviceLost = [this] { return m_Impl->deviceLost; };
    impl.timestampHeap = m_Impl->timestampHeap.Get();
    impl.timestampReadback = m_Impl->timestampReadback.Get();
    impl.timestampFrequency = m_Impl->timestampFrequency;
    impl.getRtv = [this](IRHITexture* t) { return GetTextureRtv(t); };
    impl.getDsv = [this](IRHITexture* t) { return GetTextureDsv(t); };
    impl.transition = [this](IRHITexture* t, D3D12_RESOURCE_STATES state,
                             ID3D12GraphicsCommandList* list) {
        TransitionTexture(t, state, list);
    };
    return commandList;
}

IRHICommandQueue* D3D12Device::GetQueue(QueueType type) {
    switch (type) {
        case QueueType::Compute: return m_Impl->computeQueueWrapper.get();
        case QueueType::Transfer: return m_Impl->copyQueueWrapper.get();
        case QueueType::Graphics:
        default:                 return m_Impl->graphicsQueueWrapper.get();
    }
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::GetTextureRtv(IRHITexture* texture) {
    auto* tex = static_cast<D3D12Texture*>(texture);
    if (!tex) return { 0 };
    auto& impl = *tex->m_Impl;
    if (impl.hasRtv) return impl.rtv;
    impl.rtv = m_Impl->AllocateRtv();
    if (!impl.rtv.ptr) return { 0 };
    D3D12_RENDER_TARGET_VIEW_DESC view = {};
    view.Format = FormatToDXGI(impl.format);
    view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    m_Impl->device->CreateRenderTargetView(impl.resource.Get(), &view, impl.rtv);
    impl.hasRtv = true;
    return impl.rtv;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::GetTextureDsv(IRHITexture* texture) {
    auto* tex = static_cast<D3D12Texture*>(texture);
    if (!tex) return { 0 };
    auto& impl = *tex->m_Impl;
    if (impl.hasDsv) return impl.dsv;
    impl.dsv = m_Impl->AllocateDsv();
    if (!impl.dsv.ptr) return { 0 };
    D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
    view.Format = FormatToDXGI(impl.format);
    view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    m_Impl->device->CreateDepthStencilView(impl.resource.Get(), &view, impl.dsv);
    impl.hasDsv = true;
    return impl.dsv;
}

void D3D12Device::TransitionTexture(IRHITexture* texture, D3D12_RESOURCE_STATES state,
                                    ID3D12GraphicsCommandList* list) {
    auto* tex = static_cast<D3D12Texture*>(texture);
    if (!tex || !list || !tex->m_Impl->resource) return;
    auto& impl = *tex->m_Impl;
    if (impl.state == state) return;
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = impl.resource.Get();
    barrier.Transition.StateBefore = impl.state;
    barrier.Transition.StateAfter = state;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    list->ResourceBarrier(1, &barrier);
    impl.state = state;
}

bool D3D12Device::ReadbackTexture(IRHITexture* texture,
                                  std::vector<uint8_t>& out) {
    if (!m_Impl->initialized || !m_Impl->device || !texture) return false;
    auto* tex = static_cast<D3D12Texture*>(texture);
    ID3D12Resource* resource = tex->m_Impl->resource.Get();
    if (!resource) return false;
    const UINT w = tex->m_Impl->width;
    const UINT h = tex->m_Impl->height;
    if (w == 0 || h == 0) return false;
    // Row pitch for buffer copies must be 256-byte aligned.
    const UINT64 rowPitch =
        ((static_cast<UINT64>(w) * 4u + 255u) / 256u) * 256u;
    const UINT64 bytes = rowPitch * h;

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bufDesc{};
    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width = bytes;
    bufDesc.Height = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels = 1;
    bufDesc.SampleDesc.Count = 1;
    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    if (FAILED(m_Impl->device->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &bufDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)))) {
        return false;
    }

    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> cmd;
    if (FAILED(m_Impl->device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)))) {
        return false;
    }
    if (FAILED(m_Impl->device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
            IID_PPV_ARGS(&cmd)))) {
        return false;
    }

    const D3D12_RESOURCE_STATES previousState = tex->m_Impl->state;
    TransitionTexture(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, cmd.Get());

    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = resource;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset = 0;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dst.PlacedFootprint.Footprint.Width = w;
    dst.PlacedFootprint.Footprint.Height = h;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(rowPitch);
    cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    // Hand the texture back in the state the caller left it in.
    TransitionTexture(texture, previousState, cmd.Get());

    if (FAILED(cmd->Close())) return false;
    ID3D12CommandList* lists[] = {cmd.Get()};
    m_Impl->graphicsQueue->ExecuteCommandLists(1, lists);
    const uint64_t value = ++m_Impl->fenceCounter;
    if (FAILED(m_Impl->graphicsQueue->Signal(m_Impl->fence.Get(), value)))
        return false;
    if (m_Impl->fence->GetCompletedValue() < value) {
        if (!m_Impl->fenceEvent) {
            m_Impl->fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        }
        m_Impl->fence->SetEventOnCompletion(value, m_Impl->fenceEvent);
        WaitForSingleObject(m_Impl->fenceEvent, INFINITE);
    }

    void* mapped = nullptr;
    D3D12_RANGE readRange{0, static_cast<SIZE_T>(bytes)};
    if (FAILED(readback->Map(0, &readRange, &mapped)) || !mapped) return false;
    out.resize(static_cast<size_t>(w) * h * 4u);
    const auto* srcBytes = static_cast<const uint8_t*>(mapped);
    for (UINT y = 0; y < h; ++y) {
        std::memcpy(out.data() + static_cast<size_t>(y) * w * 4u,
                    srcBytes + static_cast<size_t>(y) * rowPitch,
                    static_cast<size_t>(w) * 4u);
    }
    D3D12_RANGE writtenRange{0, 0};
    readback->Unmap(0, &writtenRange);
    return true;
}

bool D3D12Device::ReadbackBuffer(IRHIBuffer* buffer, uint64_t offset, void* out,
                                 size_t size) {
    if (!m_Impl->initialized || !m_Impl->device || !buffer || !out || size == 0)
        return false;
    auto* d3dBuffer = static_cast<D3D12Buffer*>(buffer);
    ID3D12Resource* source = d3dBuffer->GetD3D12Resource();
    if (!source) return false;
    if (offset + size > d3dBuffer->GetSize()) return false;

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bufDesc{};
    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width = size;
    bufDesc.Height = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels = 1;
    bufDesc.SampleDesc.Count = 1;
    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    if (FAILED(m_Impl->device->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &bufDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)))) {
        return false;
    }

    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> cmd;
    if (FAILED(m_Impl->device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)))) {
        return false;
    }
    if (FAILED(m_Impl->device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
            IID_PPV_ARGS(&cmd)))) {
        return false;
    }
    // UAV writes must complete before the copy reads them.
    if (d3dBuffer->m_Impl->state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        D3D12_RESOURCE_BARRIER uav = {};
        uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uav.UAV.pResource = source;
        cmd->ResourceBarrier(1, &uav);
    }
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = source;
    barrier.Transition.StateBefore = d3dBuffer->m_Impl->state;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.Subresource = 0; // buffers: subresource 0
    cmd->ResourceBarrier(1, &barrier);
    cmd->CopyBufferRegion(readback.Get(), 0, source, offset, size);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    cmd->ResourceBarrier(1, &barrier);
    if (FAILED(cmd->Close())) return false;

    ID3D12CommandList* lists[] = {cmd.Get()};
    m_Impl->graphicsQueue->ExecuteCommandLists(1, lists);
    const uint64_t value = ++m_Impl->fenceCounter;
    if (FAILED(m_Impl->graphicsQueue->Signal(m_Impl->fence.Get(), value)))
        return false;
    if (m_Impl->fence->GetCompletedValue() < value) {
        if (!m_Impl->fenceEvent) {
            m_Impl->fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        }
        m_Impl->fence->SetEventOnCompletion(value, m_Impl->fenceEvent);
        WaitForSingleObject(m_Impl->fenceEvent, INFINITE);
    }

    void* mapped = nullptr;
    D3D12_RANGE readRange{0, size};
    if (FAILED(readback->Map(0, &readRange, &mapped)) || !mapped) return false;
    std::memcpy(out, mapped, size);
    D3D12_RANGE writtenRange{0, 0};
    readback->Unmap(0, &writtenRange);
    return true;
}

void D3D12Device::WaitIdle() {
    if (!m_Impl->initialized || !m_Impl->graphicsQueue || !m_Impl->fence) return;
    if (m_Impl->CheckDeviceLost()) return;
    if (Failed(m_Impl->graphicsQueue->Signal(m_Impl->fence.Get(), ++m_Impl->fenceCounter),
               "Signal frame fence")) return;
    const uint64_t value = m_Impl->fenceCounter;
    if (m_Impl->fence->GetCompletedValue() < value) {
        m_Impl->fence->SetEventOnCompletion(value, m_Impl->fenceEvent);
        WaitForSingleObject(m_Impl->fenceEvent, INFINITE);
    }
}

void D3D12Device::Shutdown() {
    if (!m_Impl->initialized) return;
    // 9.361 teardown gate: drain every queue (not just the graphics frame
    // fence) before releasing any resource, heap, allocator or the device.
    if (!m_Impl->deviceLost) {
        if (m_Impl->graphicsQueueWrapper) m_Impl->graphicsQueueWrapper->WaitIdle();
        if (m_Impl->computeQueueWrapper) m_Impl->computeQueueWrapper->WaitIdle();
        if (m_Impl->copyQueueWrapper) m_Impl->copyQueueWrapper->WaitIdle();
    }
    if (m_Impl->graphicsQueue && m_Impl->fence && !m_Impl->deviceLost) {
        m_Impl->graphicsQueue->Signal(m_Impl->fence.Get(), ++m_Impl->fenceCounter);
        if (m_Impl->fence->GetCompletedValue() < m_Impl->fenceCounter) {
            m_Impl->fence->SetEventOnCompletion(m_Impl->fenceCounter, m_Impl->fenceEvent);
            WaitForSingleObject(m_Impl->fenceEvent, INFINITE);
        }
    }

    PSOCache::Get().Clear();
    m_Impl->SavePipelineCache();

    // 包装器持有队列/栅栏引用，必须先销毁。
    m_Impl->graphicsQueueWrapper.reset();
    m_Impl->computeQueueWrapper.reset();
    m_Impl->copyQueueWrapper.reset();

    for (auto& backBuffer : m_Impl->backBuffers) backBuffer.Reset();
    m_Impl->swapChain.Reset();
    m_Impl->rtvHeap.Reset();
    m_Impl->dsvHeap.Reset();
    m_Impl->cbvSrvUavHeap.Reset();
    m_Impl->globalRootSignature.Reset();
    m_Impl->computeRootSignature.Reset();
    m_Impl->pipelineLibrary.Reset();
    m_Impl->timestampReadback.Reset();
    m_Impl->timestampHeap.Reset();
    m_Impl->cmdAllocators.clear();
    m_Impl->fence.Reset();
    if (m_Impl->fenceEvent) {
        CloseHandle(m_Impl->fenceEvent);
        m_Impl->fenceEvent = nullptr;
    }
    m_Impl->graphicsQueue.Reset();
    m_Impl->computeQueue.Reset();
    m_Impl->copyQueue.Reset();

    // D3D12MA allocator 必须在所有 allocation 之后销毁。
    if (m_Impl->vmaAllocator) {
        m_Impl->vmaAllocator->Release();
        m_Impl->vmaAllocator = nullptr;
    }
    m_Impl->device.Reset();
    m_Impl->factory.Reset();
    m_Impl->debugController.Reset();

    // Leak diagnosis (9.309): report live DXGI/D3D12 objects after the
    // device is gone. Opt-in because the report is verbose.
    const char* reportEnv = std::getenv("ENGINE_DXGI_REPORT_LIVE");
    if (reportEnv && reportEnv[0] == '1') {
        ComPtr<IDXGIDebug1> dxgiDebug;
        if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug)))) {
            dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_DETAIL);
        } else {
            std::fprintf(stderr, "[D3D12] DXGI debug interface unavailable "
                                 "for the live-object report\n");
        }
    }
    m_Impl->initialized = false;
}

// ── Swap chain ────────────────────────────────────────────────────────

struct D3D12SwapChain::Impl {
    D3D12Device* device{nullptr};
    uint32_t idx{0};
    uint32_t count{3};
    std::vector<std::shared_ptr<D3D12Texture>> backBufferTextures;
};
D3D12SwapChain::D3D12SwapChain() : m_Impl(std::make_unique<Impl>()) {}
D3D12SwapChain::~D3D12SwapChain() = default;

std::unique_ptr<IRHISwapChain> D3D12Device::CreateSwapChain(const SwapChainDesc& desc) {
    if (!m_Impl->initialized || !m_Impl->device || !m_Impl->factory || !desc.windowHandle)
        return nullptr;
    if (m_Impl->CheckDeviceLost()) return nullptr;
    if (m_Impl->swapChain) {
        Log::Warn("[D3D12] replacing an existing swap chain; only one presentation target is supported");
        for (auto& buffer : m_Impl->backBuffers) buffer.Reset();
        m_Impl->swapChain.Reset();
    }

    const uint32_t count = std::clamp<uint32_t>(desc.bufferCount, 2, 3);
    DXGI_SWAP_CHAIN_DESC1 sc{};
    sc.Width = desc.width;
    sc.Height = desc.height;
    sc.Format = FormatToDXGI(desc.format);
    sc.SampleDesc.Count = 1;
    sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc.BufferCount = count;
    sc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    BOOL allowTearing = FALSE;
    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(m_Impl->factory.As(&factory5))) {
        factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                      &allowTearing, sizeof(allowTearing));
    }
    const bool wantTearing = !desc.vSync && allowTearing;
    if (wantTearing) sc.Flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

    ComPtr<IDXGISwapChain1> swapChain1;
    if (Failed(m_Impl->factory->CreateSwapChainForHwnd(
            m_Impl->graphicsQueue.Get(), static_cast<HWND>(desc.windowHandle),
            &sc, nullptr, nullptr, &swapChain1), "CreateSwapChainForHwnd")) return nullptr;
    if (Failed(swapChain1.As(&m_Impl->swapChain), "Query IDXGISwapChain3")) return nullptr;
    m_Impl->factory->MakeWindowAssociation(static_cast<HWND>(desc.windowHandle), DXGI_MWA_NO_ALT_ENTER);

    m_Impl->swapChainWidth = desc.width;
    m_Impl->swapChainHeight = desc.height;
    m_Impl->swapChainFormat = sc.Format;
    m_Impl->bufferCount = count;
    m_Impl->vSync = desc.vSync;
    m_Impl->allowTearing = wantTearing;
    m_Impl->fenceValues.assign(count, 0);
    m_Impl->frameIndex = m_Impl->swapChain->GetCurrentBackBufferIndex();

    if (!m_Impl->CreateDescriptorHeaps(count)) return nullptr;

    auto swapChain = std::make_unique<D3D12SwapChain>();
    swapChain->m_Impl->device = this;
    swapChain->m_Impl->count = count;

    m_Impl->backBuffers.resize(count);
    swapChain->m_Impl->backBufferTextures.clear();
    for (uint32_t i = 0; i < count; ++i) {
        if (Failed(m_Impl->swapChain->GetBuffer(i, IID_PPV_ARGS(&m_Impl->backBuffers[i])),
                   "Get swap chain buffer")) return nullptr;
        const D3D12_CPU_DESCRIPTOR_HANDLE handle = m_Impl->AllocateRtv();
        if (!handle.ptr) return nullptr;
        m_Impl->device->CreateRenderTargetView(m_Impl->backBuffers[i].Get(), nullptr, handle);

        auto texture = std::make_shared<D3D12Texture>();
        texture->m_Impl->resource = m_Impl->backBuffers[i];
        texture->m_Impl->width = desc.width;
        texture->m_Impl->height = desc.height;
        texture->m_Impl->format = desc.format;
        texture->m_Impl->ownsResource = false;
        texture->m_Impl->rtv = handle;
        texture->m_Impl->hasRtv = true;
        texture->m_Impl->state = D3D12_RESOURCE_STATE_COMMON;
        swapChain->m_Impl->backBufferTextures.push_back(texture);
    }
    return swapChain;
}

void D3D12SwapChain::Present() {
    if (!m_Impl->device) return;
    auto& device = *m_Impl->device;
    auto& state = *device.m_Impl;
    if (!state.swapChain || state.CheckDeviceLost()) return;

    const uint32_t renderedIndex = state.swapChain->GetCurrentBackBufferIndex();
    if (SUCCEEDED(state.graphicsQueue->Signal(state.fence.Get(), ++state.fenceCounter))) {
        if (renderedIndex < state.fenceValues.size())
            state.fenceValues[renderedIndex] = state.fenceCounter;
    }

    const UINT syncInterval = state.vSync ? 1u : 0u;
    const UINT presentFlags = state.allowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    if (Failed(state.swapChain->Present(syncInterval, presentFlags), "Present")) return;
    if (state.CheckDeviceLost()) return;

    const uint32_t nextIndex = state.swapChain->GetCurrentBackBufferIndex();
    if (nextIndex < state.fenceValues.size()) {
        const uint64_t waitValue = state.fenceValues[nextIndex];
        if (waitValue && state.fence->GetCompletedValue() < waitValue) {
            state.fence->SetEventOnCompletion(waitValue, state.fenceEvent);
            WaitForSingleObject(state.fenceEvent, INFINITE);
        }
    }

    state.frameIndex = nextIndex;
    m_Impl->idx = nextIndex;
}

void D3D12SwapChain::Resize(uint32_t w, uint32_t h) {
    if (!m_Impl->device) return;
    auto& device = *m_Impl->device;
    auto& state = *device.m_Impl;
    if (!state.swapChain || w == 0 || h == 0 || state.CheckDeviceLost()) return;

    device.WaitIdle();
    for (auto& buffer : state.backBuffers) buffer.Reset();
    for (auto& texture : m_Impl->backBufferTextures) {
        if (texture && texture->m_Impl->hasRtv) {
            state.ReleaseRtv(texture->m_Impl->rtv);
            texture->m_Impl->hasRtv = false;
            texture->m_Impl->rtv = { 0 };
        }
    }

    UINT flags = 0;
    if (state.allowTearing) flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    if (Failed(state.swapChain->ResizeBuffers(state.bufferCount, w, h,
                                              state.swapChainFormat, flags),
               "ResizeBuffers")) return;
    state.swapChainWidth = w;
    state.swapChainHeight = h;

    m_Impl->backBufferTextures.clear();
    for (uint32_t i = 0; i < state.bufferCount; ++i) {
        if (Failed(state.swapChain->GetBuffer(i, IID_PPV_ARGS(&state.backBuffers[i])),
                   "Get resized swap chain buffer")) return;
        const D3D12_CPU_DESCRIPTOR_HANDLE handle = state.AllocateRtv();
        if (!handle.ptr) return;
        state.device->CreateRenderTargetView(state.backBuffers[i].Get(), nullptr, handle);

        auto texture = std::make_shared<D3D12Texture>();
        texture->m_Impl->resource = state.backBuffers[i];
        texture->m_Impl->width = w;
        texture->m_Impl->height = h;
        texture->m_Impl->format = FormatToFormat(state.swapChainFormat);
        texture->m_Impl->ownsResource = false;
        texture->m_Impl->rtv = handle;
        texture->m_Impl->hasRtv = true;
        m_Impl->backBufferTextures.push_back(texture);
    }
    m_Impl->count = state.bufferCount;
    state.frameIndex = state.swapChain->GetCurrentBackBufferIndex();
    m_Impl->idx = state.frameIndex;
}

IRHITexture* D3D12SwapChain::GetBackBuffer(uint32_t idx) const {
    return idx < m_Impl->backBufferTextures.size()
        ? m_Impl->backBufferTextures[idx].get() : nullptr;
}
uint32_t D3D12SwapChain::GetCurrentBackBufferIndex() const { return m_Impl->idx; }
uint32_t D3D12SwapChain::GetBufferCount() const { return m_Impl->count; }

// ── Format / factory ──────────────────────────────────────────────────

static DXGI_FORMAT FormatToDXGI(Format fmt) {
    switch (fmt) {
        case Format::RGBA8_UNorm:  return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8_UNorm:  return DXGI_FORMAT_B8G8R8A8_UNORM;
        case Format::R32_Float:    return DXGI_FORMAT_R32_FLOAT;
        case Format::RGB32_Float:  return DXGI_FORMAT_R32G32B32_FLOAT;
        case Format::RGBA32_Float: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Format::D32_Float:    return DXGI_FORMAT_D32_FLOAT;
        default:                   return DXGI_FORMAT_UNKNOWN;
    }
}

static Format FormatToFormat(DXGI_FORMAT fmt) {
    switch (fmt) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8_UNorm;
        case DXGI_FORMAT_D32_FLOAT:      return Format::D32_Float;
        case DXGI_FORMAT_R32_FLOAT:      return Format::R32_Float;
        case DXGI_FORMAT_R32G32B32_FLOAT:   return Format::RGB32_Float;
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return Format::RGBA32_Float;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        default:                         return Format::BGRA8_UNorm;
    }
}

const char* D3D12Device::GetDeviceName() const { return m_Impl->deviceName.c_str(); }

bool D3D12Device::SupportsGpuTimestamps() const {
    return m_Impl->initialized && m_Impl->timestampFrequency > 0
        && m_Impl->timestampHeap && m_Impl->timestampReadback;
}

bool D3D12Device::IsDeviceLost() const noexcept {
    // Query the live state: a cached flag would miss a removal that
    // happened after the last check (the caller's failure may be the
    // first symptom -- e.g. DXGI_ERROR_DEVICE_REMOVED from a PSO create).
    if (!m_Impl->deviceLost && m_Impl->device) {
        m_Impl->CheckDeviceLost();
    }
    return m_Impl->deviceLost;
}
const char* D3D12Device::GetDeviceLostReason() const noexcept {
    return m_Impl->deviceLostReason.c_str();
}
ID3D12RootSignature* D3D12Device::GetGlobalRootSignature() const {
    return m_Impl->globalRootSignature.Get();
}
ID3D12RootSignature* D3D12Device::GetComputeRootSignature() const {
    return m_Impl->computeRootSignature.Get();
}

bool HasD3D12Support() noexcept {
    HMODULE module = LoadLibraryA("d3d12.dll");
    if (!module) return false;
    FreeLibrary(module);
    return true;
}
std::string GetD3D12AdapterInfo() noexcept {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return "D3D12 (adapter unknown)";
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapters1(0, &adapter))) return "D3D12 (adapter unknown)";
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc))) return "D3D12 (adapter unknown)";
    const int utf8Length = WideCharToMultiByte(
        CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
    if (utf8Length <= 1) return "D3D12 (adapter unknown)";
    std::string name(static_cast<size_t>(utf8Length) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1,
                        name.data(), utf8Length, nullptr, nullptr);
    return "D3D12 (" + name + ")";
}
std::unique_ptr<IRHIDevice> CreateD3D12Device() { return std::make_unique<D3D12Device>(); }

}} // namespace Engine::RHI
