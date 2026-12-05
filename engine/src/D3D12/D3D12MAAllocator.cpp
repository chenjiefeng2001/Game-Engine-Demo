/**
 * @file D3D12MAAllocator.cpp
 * @brief 基于 D3D12 Memory Allocator 的 IGPUMemoryAllocator 真实实现
 *
 * 严格边界：
 *   - 所有 D3D12 / D3D12MA 代码都在 `_WIN32 && ENGINE_HAS_D3D12` 保护下；
 *   - 没有原生设备时所有创建路径返回空分配，Initialize() 返回 false；
 *   - 每个 D3D12MA::Allocation 对应一个稳定的 D3D12MABlock，
 *     GPUAllocation::block 在 Deallocate 之前始终有效。
 */

#include "Engine/Core/RHI/D3D12MAAllocator.h"
#include "Engine/Core/Log.h"
#include "Engine/MemoryTracker.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
#define D3D12MA_D3D12_HEADERS_ALONE 1
#include <d3d12.h>
#include <D3D12MemAlloc.h>
#include <dxgi.h>
#include <wrl.h>
#endif

namespace {

    Engine::Logger s_Log("D3D12MAAllocator");

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)

    constexpr uint64 kHeapAlignment = 64ULL * 1024;
    constexpr uint64 kMaxHeapAlignment = 1ULL << 32;

    uint64 AlignUp64(uint64 value, uint64 alignment) noexcept {
        if (alignment == 0) return value;
        return (value + alignment - 1) / alignment * alignment;
    }

    uint64 NextPowerOfTwo(uint64 value) noexcept {
        if (value <= 1) return 1;
        uint64 result = 1;
        while (result < value && result < kMaxHeapAlignment) result <<= 1;
        return result;
    }

    D3D12_HEAP_TYPE HeapTypeFor(Engine::RHI::MemoryUsage usage) noexcept {
        using Engine::RHI::MemoryUsage;
        switch (usage) {
            case MemoryUsage::GPU_Only:   return D3D12_HEAP_TYPE_DEFAULT;
            case MemoryUsage::CPU_To_GPU: return D3D12_HEAP_TYPE_UPLOAD;
            case MemoryUsage::GPU_To_CPU: return D3D12_HEAP_TYPE_READBACK;
            case MemoryUsage::CPU_Only:   return D3D12_HEAP_TYPE_UPLOAD;
            default:                      return D3D12_HEAP_TYPE_DEFAULT;
        }
    }

    bool IsDepthFormat(DXGI_FORMAT format) noexcept {
        switch (format) {
            case DXGI_FORMAT_D32_FLOAT:
            case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
            case DXGI_FORMAT_D24_UNORM_S8_UINT:
            case DXGI_FORMAT_D16_UNORM:
                return true;
            default:
                return false;
        }
    }

    uint64 CalculateImageSize(const Engine::RHI::ImageDesc& desc) noexcept {
        // 仅用于统计 requestedSize；实际占用由 D3D12MA/驱动决定。
        uint32 bpp = 4;
        uint64 total = 0;
        uint32 w = std::max<uint32>(1, desc.width);
        uint32 h = std::max<uint32>(1, desc.height);
        uint32 d = std::max<uint32>(1, desc.depth);
        for (uint32 mip = 0; mip < std::max<uint32>(1, desc.mipLevels); ++mip) {
            total += static_cast<uint64>(w) * h * d * bpp;
            w = std::max<uint32>(1, w / 2);
            h = std::max<uint32>(1, h / 2);
            d = std::max<uint32>(1, d / 2);
        }
        return total * std::max<uint32>(1, desc.arrayLayers)
                     * std::max<uint32>(1, desc.sampleCount);
    }

    /**
     * @brief 一次 D3D12MA 分配的稳定包装
     *
     * 拥有两个引用：
     *   - m_Allocation：D3D12MA::Allocation 的一个引用；
     *   - m_Resource：ID3D12Resource 的一个额外引用（用于 Map/Unmap）。
     * GPUAllocation::apiResource 持有另一个独立的资源引用，在 Deallocate 中
     * 先于 allocation->Release() 释放。ID3D12Heap* 由 D3D12MA 拥有，不 AddRef。
     */
    class D3D12MABlock final : public Engine::RHI::GPUMemoryBlock {
    public:
        D3D12MABlock(D3D12MA::Allocation* allocation,
                     ID3D12Resource* resource,
                     uint64 size,
                     Engine::RHI::MemoryUsage usage,
                     Engine::RHI::MemoryProperty properties,
                     Engine::RHI::ResourceNature nature,
                     bool supportsMapping,
                     const char* debugTag,
                     uint64 deviceAddress)
            : m_Allocation(allocation)
            , m_Resource(resource)
            , m_Size(size)
            , m_Usage(usage)
            , m_Properties(properties)
            , m_Nature(nature)
            , m_SupportsMapping(supportsMapping)
            , m_DeviceAddress(deviceAddress)
            , m_DebugName(debugTag ? debugTag : "")
        {
            m_Stats.totalBytes = size;
            m_Stats.allocatedBytes = size;
            m_Stats.freeBytes = 0;
            m_Stats.allocationCount = 1;
            m_Stats.maxAllocations = 1;
            m_Stats.properties = properties;
            m_Stats.usage = usage;
            m_Stats.isFullyFree = false;

            // 上传/回读堆在创建时映射整段资源，供调用方直接写入 mappedPtr。
            if (m_SupportsMapping && m_Resource) {
                void* ptr = nullptr;
                if (SUCCEEDED(m_Resource->Map(0, nullptr, &ptr)) && ptr) {
                    m_Mapped = true;
                    m_MappedBase = static_cast<unsigned char*>(ptr);
                    m_MappedOffset = 0;
                    m_MappedSize = m_Size;
                }
            }
        }

        ~D3D12MABlock() override {
            if (m_Mapped && m_Resource) {
                m_Resource->Unmap(0, nullptr);
                m_Mapped = false;
                m_MappedBase = nullptr;
            }
            // 顺序与 D3D12MA 约定一致：资源引用先于 allocation 释放。
            if (m_Resource) {
                m_Resource->Release();
                m_Resource = nullptr;
            }
            if (m_Allocation) {
                m_Allocation->Release();
                m_Allocation = nullptr;
            }
        }

        D3D12MABlock(const D3D12MABlock&) = delete;
        D3D12MABlock& operator=(const D3D12MABlock&) = delete;

        uint64 GetSize() const noexcept override { return m_Size; }
        Engine::RHI::MemoryProperty GetProperties() const noexcept override { return m_Properties; }
        Engine::RHI::MemoryUsage GetUsage() const noexcept override { return m_Usage; }

        void* Map(uint64 offset, uint64 size) override {
            if (!m_SupportsMapping || !m_Resource) return nullptr;
            uint64 mapSize = (size == 0) ? (m_Size > offset ? m_Size - offset : 0) : size;
            if (offset > m_Size || mapSize > m_Size - offset || mapSize == 0) return nullptr;
            if (m_Mapped && m_MappedBase)
                return static_cast<void*>(m_MappedBase + offset);

            void* ptr = nullptr;
            if (FAILED(m_Resource->Map(0, nullptr, &ptr)) || !ptr) return nullptr;
            m_Mapped = true;
            m_MappedBase = static_cast<unsigned char*>(ptr);
            m_MappedOffset = offset;
            m_MappedSize = mapSize;
            return static_cast<void*>(m_MappedBase + offset);
        }

        void Unmap() override {
            if (m_Mapped && m_Resource) m_Resource->Unmap(0, nullptr);
            m_Mapped = false;
            m_MappedBase = nullptr;
            m_MappedOffset = 0;
            m_MappedSize = 0;
        }

        bool IsMapped() const noexcept override { return m_Mapped; }

        // D3D12 UPLOAD/READBACK 为系统一致内存，无需显式 Flush/Invalidate。
        void FlushCPUWrite(uint64, uint64) override {}
        void InvalidateGPUWrite(uint64, uint64) override {}

        uint64 GetDeviceBaseAddr() const noexcept override { return m_DeviceAddress; }
        bool SupportsDeviceAddress() const noexcept override { return true; }

        Engine::RHI::MemoryBlockStats GetStats() const noexcept override { return m_Stats; }
        const char* GetDebugName() const noexcept override { return m_DebugName.c_str(); }

        // ── 后端内部访问 ──
        D3D12MA::Allocation* GetAllocation() const noexcept { return m_Allocation; }
        void* GetMappedBase() const noexcept { return m_MappedBase; }
        Engine::RHI::ResourceNature GetNature() const noexcept { return m_Nature; }

    private:
        D3D12MA::Allocation* m_Allocation = nullptr;
        ID3D12Resource* m_Resource = nullptr;
        uint64 m_Size = 0;
        Engine::RHI::MemoryUsage m_Usage = Engine::RHI::MemoryUsage::GPU_Only;
        Engine::RHI::MemoryProperty m_Properties = Engine::RHI::MemoryProperty::DeviceLocal;
        Engine::RHI::ResourceNature m_Nature = Engine::RHI::ResourceNature::Unknown;
        bool m_SupportsMapping = false;
        bool m_Mapped = false;
        unsigned char* m_MappedBase = nullptr;
        uint64 m_MappedOffset = 0;
        uint64 m_MappedSize = 0;
        uint64 m_DeviceAddress = 0;
        Engine::RHI::MemoryBlockStats m_Stats{};
        std::string m_DebugName;
    };

    struct AllocationParams {
        uint64 requestedSize = 0;
        Engine::RHI::MemoryUsage usage = Engine::RHI::MemoryUsage::GPU_Only;
        Engine::RHI::AllocationStrategy strategy = Engine::RHI::AllocationStrategy::Buddy;
        Engine::RHI::ResourceNature nature = Engine::RHI::ResourceNature::Unknown;
        Engine::RHI::GPUResourceType resourceType = Engine::RHI::GPUResourceType::Unknown;
        const char* debugTag = nullptr;
    };

#endif // _WIN32 && ENGINE_HAS_D3D12

} // namespace

namespace Engine {
namespace RHI {

    struct D3D12MAAllocator::Impl {
        mutable std::mutex mutex;
        GPUMemoryConfig config{};
        std::atomic<bool> ready{false};

#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        void* nativeDevice = nullptr;
        void* nativeAdapter = nullptr;
        uint32_t nativeFlags = 0;
        D3D12MA::Allocator* allocator = nullptr;

        // 键为 D3D12MA::Allocation*；value 拥有该 allocation 与一个资源引用。
        std::unordered_map<D3D12MA::Allocation*, std::unique_ptr<D3D12MABlock>> blocks;
        MemoryStats stats{};
        IGPUMemoryAllocator::OOMCallback oomCallback = nullptr;
        void* oomUserData = nullptr;
        uint64_t frameCounter = 0;
        uint32_t currentFrameIndex = 0;

        bool CreateAllocatorInternal() noexcept {
            if (!nativeDevice) {
                s_Log.Error("D3D12MA requires a native ID3D12Device; InitializeWithD3D12 was not called");
                return false;
            }

            ID3D12Device* device = static_cast<ID3D12Device*>(nativeDevice);
            IDXGIAdapter* adapter = static_cast<IDXGIAdapter*>(nativeAdapter);
            Microsoft::WRL::ComPtr<IDXGIAdapter> adapterFromDevice;
            if (!adapter) {
                // D3D12MA 强制要求 adapter；未提供时从 device 反查，避免伪失败。
                Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
                if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || !dxgiDevice) {
                    s_Log.Error("D3D12MA cannot query IDXGIDevice from the supplied D3D12 device");
                    return false;
                }
                if (FAILED(dxgiDevice->GetAdapter(&adapterFromDevice)) || !adapterFromDevice) {
                    s_Log.Error("D3D12MA cannot query IDXGIAdapter from the supplied D3D12 device");
                    return false;
                }
                adapter = adapterFromDevice.Get();
            }

            D3D12MA::ALLOCATOR_DESC desc{};
            desc.Flags = nativeFlags
                ? static_cast<D3D12MA::ALLOCATOR_FLAGS>(nativeFlags)
                : static_cast<D3D12MA::ALLOCATOR_FLAGS>(D3D12MA_RECOMMENDED_ALLOCATOR_FLAGS);
            desc.pDevice = device;
            desc.pAdapter = adapter;
            // D3D12MA 要求 PreferredBlockSize == 0 或 [16, 0x10000000000)。
            desc.PreferredBlockSize = (config.deviceLocalBlockSize < 0x10000000000ull)
                ? config.deviceLocalBlockSize : 0;

            D3D12MA::Allocator* newAllocator = nullptr;
            HRESULT hr = D3D12MA::CreateAllocator(&desc, &newAllocator);
            if (FAILED(hr) || !newAllocator) {
                s_Log.Error("D3D12MA::CreateAllocator failed: HRESULT=0x{:08X}",
                            static_cast<uint32_t>(hr));
                return false;
            }
            allocator = newAllocator;
            ready.store(true, std::memory_order_release);
            s_Log.Info("D3D12MA allocator initialized (block={}MB, flags=0x{:X})",
                       static_cast<size_t>(desc.PreferredBlockSize / (1024 * 1024)),
                       static_cast<uint32_t>(desc.Flags));
            return true;
        }

        void ShutdownInternal() noexcept {
            // 必须先释放所有 allocation，再释放 allocator。
            blocks.clear();
            if (allocator) {
                allocator->Release();
                allocator = nullptr;
            }
            nativeDevice = nullptr;
            nativeAdapter = nullptr;
            nativeFlags = 0;
            stats = MemoryStats{};
            frameCounter = 0;
            currentFrameIndex = 0;
            ready.store(false, std::memory_order_release);
        }

        void OnAllocationFailed(uint64 size, MemoryUsage usage,
                                const char* debugTag, HRESULT hr) noexcept {
            stats.failedAllocations++;
            s_Log.Error("D3D12MA allocation failed ({} bytes, {}, tag={}, HRESULT=0x{:08X})",
                        static_cast<size_t>(size), MemoryUsageName(usage),
                        debugTag ? debugTag : "<none>", static_cast<uint32_t>(hr));
            if (oomCallback) oomCallback(size, usage, debugTag, oomUserData);
        }

        GPUAllocation AdoptAllocation(D3D12MA::Allocation* maAllocation,
                                      ID3D12Resource* resource,
                                      const AllocationParams& params) noexcept {
            GPUAllocation result{};
            if (!maAllocation) return result;

            // CreateResource 通过 ppvResource 返回的资源引用交给 apiResource；
            // 这里额外 AddRef 一份供 D3D12MABlock 的 Map/Unmap 使用。
            if (resource) resource->AddRef();

            std::unique_ptr<D3D12MABlock> block;
            try {
                block.reset(new D3D12MABlock(
                    maAllocation, resource, maAllocation->GetSize(), params.usage,
                    MemoryUsageToProperty(params.usage), params.nature,
                    resource != nullptr, params.debugTag,
                    resource ? resource->GetGPUVirtualAddress() : 0));
                blocks.emplace(maAllocation, std::move(block));
            } catch (...) {
                s_Log.Error("D3D12MA: failed to allocate engine-side block metadata");
                if (resource) resource->Release();
                maAllocation->Release();
                return result;
            }

            D3D12MABlock* blockPtr = static_cast<D3D12MABlock*>(
                blocks.find(maAllocation)->second.get());

            result.block = blockPtr;
            result.offset = maAllocation->GetOffset();
            result.size = maAllocation->GetSize();
            result.requestedSize = params.requestedSize;
            result.alignment = maAllocation->GetAlignment();
            result.usage = params.usage;
            result.properties = MemoryUsageToProperty(params.usage);
            result.strategy = params.strategy;
            result.nature = params.nature;
            result.apiResource = resource;                  // 自有引用，Deallocate 释放
            result.apiMemoryHandle = maAllocation->GetHeap(); // ID3D12Heap*，可为 null
            result.mappedPtr = blockPtr->GetMappedBase();
            result.mappedSize = result.mappedPtr ? result.size : 0;
            result.devicePtr = resource ? resource->GetGPUVirtualAddress() : 0;
            result.resourceType = params.resourceType;
            result.debugTag = params.debugTag; // 不拥有；block 已自行复制

            stats.allocationCount++;
            stats.totalSubAllocations++;
            stats.totalUsed += result.size;
            if (stats.totalUsed > stats.peakUsed) stats.peakUsed = stats.totalUsed;
            if (stats.allocationCount > stats.peakAllocationCount)
                stats.peakAllocationCount = stats.allocationCount;
            if (params.nature == ResourceNature::Linear) {
                stats.linearAllocations++;
                stats.linearBytes += result.size;
            } else if (params.nature == ResourceNature::Image) {
                stats.imageAllocations++;
                stats.imageBytes += result.size;
            }
            MemoryTracker::OnAlloc(MemCategory::GPU, static_cast<size_t>(result.size),
                                   params.debugTag ? params.debugTag : "D3D12MA");
            return result;
        }
#endif // _WIN32 && ENGINE_HAS_D3D12
    };

    // ── 构造 / 初始化 ────────────────────────────────────────────────

    D3D12MAAllocator::D3D12MAAllocator() : m_Impl(new Impl()) {}

    D3D12MAAllocator::~D3D12MAAllocator() { Shutdown(); }

    bool D3D12MAAllocator::Initialize(const GPUMemoryConfig& config) {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        m_Impl->config = config;
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (m_Impl->ready.load(std::memory_order_acquire)) return true; // 仅更新配置
        if (!m_Impl->nativeDevice) {
            s_Log.Error("Initialize() without native device: call InitializeWithD3D12() "
                        "or use CreateGPUMemoryAllocator(backend, config, device, adapter)");
            return false;
        }
        return m_Impl->CreateAllocatorInternal();
#else
        (void)config;
        s_Log.Error("D3D12MA backend is not compiled on this platform");
        return false;
#endif
    }

    void D3D12MAAllocator::Shutdown() {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (!m_Impl->blocks.empty())
            s_Log.Warn("D3D12MA shutdown with {} live allocations; callers must Deallocate first",
                       static_cast<size_t>(m_Impl->blocks.size()));
        m_Impl->ShutdownInternal();
#endif
    }

    bool D3D12MAAllocator::IsReady() const noexcept {
        return m_Impl->ready.load(std::memory_order_acquire);
    }

    bool D3D12MAAllocator::InitializeWithD3D12(void* device, void* adapter, uint32_t flags) {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (!device) {
            s_Log.Error("InitializeWithD3D12 requires a non-null ID3D12Device");
            return false;
        }
        if (m_Impl->ready.load(std::memory_order_acquire)) m_Impl->ShutdownInternal();
        m_Impl->nativeDevice = device;
        m_Impl->nativeAdapter = adapter;
        m_Impl->nativeFlags = flags;
        return m_Impl->CreateAllocatorInternal();
#else
        (void)device; (void)adapter; (void)flags;
        s_Log.Error("InitializeWithD3D12 unavailable: D3D12MA backend is not compiled");
        return false;
#endif
    }

    // ── 模式 A：CreateBuffer / CreateImage ──────────────────────────

    GPUAllocation D3D12MAAllocator::CreateBuffer(
        const BufferDesc& desc, MemoryUsage usage, AllocationStrategy strategy,
        GPUResourceType resourceType, const char* debugTag)
    {
        GPUAllocation result{};
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (desc.size == 0) return result;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        if (!m_Impl->ready.load(std::memory_order_acquire) || !m_Impl->allocator) return result;

        D3D12MA::ALLOCATION_DESC allocDesc{};
        allocDesc.HeapType = HeapTypeFor(usage);

        D3D12_RESOURCE_DESC resourceDesc{};
        resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        resourceDesc.Width = AlignUp64(desc.size, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
        resourceDesc.Height = 1;
        resourceDesc.DepthOrArraySize = 1;
        resourceDesc.MipLevels = 1;
        resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
        resourceDesc.SampleDesc.Count = 1;
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        // BufferDesc::usageFlags 是后端解释的 D3D12_RESOURCE_FLAGS 掩码。
        resourceDesc.Flags = static_cast<D3D12_RESOURCE_FLAGS>(desc.usageFlags);

        const D3D12_RESOURCE_STATES initialState =
            (allocDesc.HeapType == D3D12_HEAP_TYPE_DEFAULT)
                ? D3D12_RESOURCE_STATE_COMMON
                : D3D12_RESOURCE_STATE_GENERIC_READ;

        ID3D12Resource* resource = nullptr;
        D3D12MA::Allocation* allocation = nullptr;
        HRESULT hr = m_Impl->allocator->CreateResource(
            &allocDesc, &resourceDesc, initialState, nullptr, &allocation,
            IID_ID3D12Resource, reinterpret_cast<void**>(&resource));
        if (FAILED(hr) || !allocation || !resource) {
            if (resource) resource->Release();
            if (allocation) allocation->Release();
            m_Impl->OnAllocationFailed(desc.size, usage, debugTag, hr);
            return result;
        }

        AllocationParams params{};
        params.requestedSize = desc.size;
        params.usage = usage;
        params.strategy = strategy;
        params.nature = ResourceNature::Linear;
        params.resourceType = resourceType;
        params.debugTag = debugTag;
        result = m_Impl->AdoptAllocation(allocation, resource, params);

        if (result.IsValid() && desc.initialData) {
            if (result.mappedPtr) {
                std::memcpy(result.mappedPtr, desc.initialData,
                            static_cast<size_t>((std::min)(desc.size, result.size)));
            } else {
                s_Log.Warn("CreateBuffer: initialData ignored for non-CPU-visible buffer "
                           "(upload requires an external command list)");
            }
        }
#else
        (void)desc; (void)usage; (void)strategy; (void)resourceType; (void)debugTag;
#endif
        return result;
    }

    GPUAllocation D3D12MAAllocator::CreateImage(
        const ImageDesc& desc, MemoryUsage usage, AllocationStrategy strategy,
        GPUResourceType resourceType, const char* debugTag)
    {
        GPUAllocation result{};
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (desc.width == 0 || desc.height == 0) return result;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        if (!m_Impl->ready.load(std::memory_order_acquire) || !m_Impl->allocator) return result;

        D3D12MA::ALLOCATION_DESC allocDesc{};
        allocDesc.HeapType = HeapTypeFor(usage);

        const bool is3D = (desc.depth > 1 && desc.arrayLayers <= 1);
        D3D12_RESOURCE_DESC resourceDesc{};
        resourceDesc.Dimension = is3D ? D3D12_RESOURCE_DIMENSION_TEXTURE3D
                                      : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        resourceDesc.Width = desc.width;
        resourceDesc.Height = desc.height;
        resourceDesc.DepthOrArraySize = static_cast<UINT16>(std::max<uint32>(
            1, is3D ? desc.depth : desc.arrayLayers));
        resourceDesc.MipLevels = static_cast<UINT16>(std::max<uint32>(1, desc.mipLevels));
        // ImageDesc::format / usageFlags 由后端解释：直接映射为 DXGI_FORMAT / RESOURCE_FLAGS。
        resourceDesc.Format = static_cast<DXGI_FORMAT>(desc.format);
        resourceDesc.SampleDesc.Count = std::clamp<uint32_t>(desc.sampleCount, 1, 16);
        resourceDesc.SampleDesc.Quality = 0;
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        resourceDesc.Flags = static_cast<D3D12_RESOURCE_FLAGS>(desc.usageFlags);

        D3D12_CLEAR_VALUE clearValue{};
        clearValue.Format = resourceDesc.Format;
        D3D12_CLEAR_VALUE* pClear = nullptr;
        if (IsDepthFormat(resourceDesc.Format)) {
            clearValue.DepthStencil.Depth = 1.0f;
            clearValue.DepthStencil.Stencil = 0;
            pClear = &clearValue;
        } else if (resourceDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) {
            clearValue.Color[3] = 1.0f;
            pClear = &clearValue;
        }

        ID3D12Resource* resource = nullptr;
        D3D12MA::Allocation* allocation = nullptr;
        HRESULT hr = m_Impl->allocator->CreateResource(
            &allocDesc, &resourceDesc, D3D12_RESOURCE_STATE_COMMON, pClear,
            &allocation, IID_ID3D12Resource, reinterpret_cast<void**>(&resource));
        if (FAILED(hr) || !allocation || !resource) {
            if (resource) resource->Release();
            if (allocation) allocation->Release();
            m_Impl->OnAllocationFailed(CalculateImageSize(desc), usage, debugTag, hr);
            return result;
        }

        AllocationParams params{};
        params.requestedSize = CalculateImageSize(desc);
        params.usage = usage;
        params.strategy = strategy;
        params.nature = ResourceNature::Image;
        params.resourceType = resourceType;
        params.debugTag = debugTag;
        result = m_Impl->AdoptAllocation(allocation, resource, params);
#else
        (void)desc; (void)usage; (void)strategy; (void)resourceType; (void)debugTag;
#endif
        return result;
    }

    // ── 模式 B：纯内存分配 ──────────────────────────────────────────

    GPUAllocation D3D12MAAllocator::Allocate(
        uint64 size, uint64 alignment, MemoryUsage usage, uint32 memoryTypeBits,
        AllocationStrategy strategy, ResourceNature nature,
        GPUResourceType resourceType, const char* debugTag)
    {
        GPUAllocation result{};
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        (void)memoryTypeBits; // D3D12 无 Vulkan 风格的 memoryTypeBits 掩码
        if (size == 0) return result;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        if (!m_Impl->ready.load(std::memory_order_acquire) || !m_Impl->allocator) return result;
        if (nature == ResourceNature::Unknown) nature = GPUResourceTypeToNature(resourceType);

        const uint64 allocAlignment = std::max<uint64>(
            kHeapAlignment, NextPowerOfTwo(alignment == 0 ? kHeapAlignment : alignment));
        D3D12_RESOURCE_ALLOCATION_INFO info{};
        info.SizeInBytes = AlignUp64(size, kHeapAlignment);
        info.Alignment = allocAlignment;

        D3D12MA::ALLOCATION_DESC allocDesc{};
        allocDesc.HeapType = HeapTypeFor(usage);
        const D3D12_RESOURCE_HEAP_TIER tier = m_Impl->allocator->GetD3D12Options().ResourceHeapTier;
        switch (nature) {
            case ResourceNature::Linear:
                allocDesc.ExtraHeapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
                break;
            case ResourceNature::Image:
                // Tier1 无法在同一堆中混放 RT/DS 与普通纹理；
                // 此处保守选择非 RT/DS 纹理堆，RT/DS 请使用 CreateImage。
                allocDesc.ExtraHeapFlags = (tier == D3D12_RESOURCE_HEAP_TIER_1)
                    ? D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES
                    : D3D12_HEAP_FLAG_NONE;
                break;
            default:
                allocDesc.ExtraHeapFlags = (tier == D3D12_RESOURCE_HEAP_TIER_1)
                    ? D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS
                    : D3D12_HEAP_FLAG_NONE;
                break;
        }

        D3D12MA::Allocation* allocation = nullptr;
        HRESULT hr = m_Impl->allocator->AllocateMemory(&allocDesc, &info, &allocation);
        if (FAILED(hr) || !allocation) {
            if (allocation) allocation->Release();
            m_Impl->OnAllocationFailed(size, usage, debugTag, hr);
            return result;
        }

        AllocationParams params{};
        params.requestedSize = size;
        params.usage = usage;
        params.strategy = strategy;
        params.nature = nature;
        params.resourceType = resourceType;
        params.debugTag = debugTag;
        result = m_Impl->AdoptAllocation(allocation, nullptr, params);
#else
        (void)size; (void)alignment; (void)usage; (void)memoryTypeBits; (void)strategy;
        (void)nature; (void)resourceType; (void)debugTag;
#endif
        return result;
    }

    void D3D12MAAllocator::Deallocate(GPUAllocation& allocation) {
        if (!allocation.IsValid()) return;
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        D3D12MABlock* block = static_cast<D3D12MABlock*>(allocation.block);
        if (!block) return;
        D3D12MA::Allocation* maAllocation = block->GetAllocation();
        auto it = m_Impl->blocks.find(maAllocation);
        if (it == m_Impl->blocks.end()) {
            s_Log.Warn("Deallocate: allocation does not belong to this D3D12MA allocator");
            return;
        }

        // 先释放 GPUAllocation 自有的资源引用，再释放 allocation（含 block 内资源引用）。
        if (allocation.apiResource) {
            static_cast<ID3D12Resource*>(allocation.apiResource)->Release();
            allocation.apiResource = nullptr;
        }
        m_Impl->blocks.erase(it);

        MemoryTracker::OnFree(MemCategory::GPU, static_cast<size_t>(allocation.size));
        if (m_Impl->stats.totalUsed >= allocation.size)
            m_Impl->stats.totalUsed -= allocation.size;
        else
            m_Impl->stats.totalUsed = 0;
        if (m_Impl->stats.allocationCount > 0) m_Impl->stats.allocationCount--;
        if (allocation.nature == ResourceNature::Linear) {
            if (m_Impl->stats.linearAllocations > 0) m_Impl->stats.linearAllocations--;
            m_Impl->stats.linearBytes = m_Impl->stats.linearBytes > allocation.size
                ? m_Impl->stats.linearBytes - allocation.size : 0;
        } else if (allocation.nature == ResourceNature::Image) {
            if (m_Impl->stats.imageAllocations > 0) m_Impl->stats.imageAllocations--;
            m_Impl->stats.imageBytes = m_Impl->stats.imageBytes > allocation.size
                ? m_Impl->stats.imageBytes - allocation.size : 0;
        }
        allocation = GPUAllocation{};
#else
        (void)allocation;
#endif
    }

    // ── 一致性控制 ──────────────────────────────────────────────────

    void D3D12MAAllocator::FlushAllocation(const GPUAllocation& allocation,
                                           uint64 offset, uint64 size) {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (allocation.block)
            static_cast<D3D12MABlock*>(allocation.block)->FlushCPUWrite(offset, size);
#else
        (void)allocation; (void)offset; (void)size;
#endif
    }

    void D3D12MAAllocator::InvalidateAllocation(const GPUAllocation& allocation,
                                                uint64 offset, uint64 size) {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (allocation.block)
            static_cast<D3D12MABlock*>(allocation.block)->InvalidateGPUWrite(offset, size);
#else
        (void)allocation; (void)offset; (void)size;
#endif
    }

    // ── 内存块管理 ──────────────────────────────────────────────────

    void D3D12MAAllocator::Defragment() {
        // D3D12MA 的 defragmentation 会替换 Allocation/资源并改变所有 GPU 地址，
        // 需要调用方同步重建引用；此接口没有该协作信息，因此诚实地不执行。
        s_Log.Warn("Defragment: D3D12MA defragmentation requires coordinated resource "
                   "recreation; no-op");
    }

    void D3D12MAAllocator::Trim() {
        // D3D12MA 在 allocation 释放时自动回收空 heap；没有显式 Trim API。
        s_Log.Debug("Trim: D3D12MA releases empty heap blocks automatically; no-op");
    }

    void D3D12MAAllocator::EndFrame() {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        bool doTrim = false;
        {
            std::lock_guard<std::mutex> lock(m_Impl->mutex);
            if (!m_Impl->ready.load(std::memory_order_acquire) || !m_Impl->allocator) return;
            m_Impl->allocator->SetCurrentFrameIndex(m_Impl->currentFrameIndex);
            const uint32 fif = std::max<uint32_t>(1, m_Impl->config.framesInFlight);
            m_Impl->currentFrameIndex = (m_Impl->currentFrameIndex + 1) % fif;
            m_Impl->frameCounter++;
            doTrim = m_Impl->config.trimFrameInterval > 0 &&
                     (m_Impl->frameCounter % m_Impl->config.trimFrameInterval) == 0;
        }
        if (doTrim) Trim();
#endif
    }

    // ── 统计 ────────────────────────────────────────────────────────

    MemoryStats D3D12MAAllocator::GetStats() const {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        MemoryStats s = m_Impl->stats;
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        if (m_Impl->allocator) {
            D3D12MA::TotalStatistics total{};
            m_Impl->allocator->CalculateStatistics(&total);
            const D3D12MA::Statistics& stats = total.Total.Stats;
            s.totalAllocated = stats.BlockBytes;
            s.totalFree = stats.BlockBytes > stats.AllocationBytes
                ? stats.BlockBytes - stats.AllocationBytes : 0;
            s.blockCount = stats.BlockCount;
            // D3D12MA 不暴露“完全空闲块”计数。
            s.fullyFreeBlockCount = 0;
            s.allocationCount = stats.AllocationCount;
            if (stats.BlockBytes > 0)
                s.internalFragmentation = static_cast<float>(stats.BlockBytes - stats.AllocationBytes)
                                          / static_cast<float>(stats.BlockBytes);
            if (s.totalAllocated > m_Impl->stats.peakAllocated)
                m_Impl->stats.peakAllocated = s.totalAllocated;
            if (s.blockCount > m_Impl->stats.peakBlockCount)
                m_Impl->stats.peakBlockCount = s.blockCount;
            if (s.allocationCount > m_Impl->stats.peakAllocationCount)
                m_Impl->stats.peakAllocationCount = s.allocationCount;
            s.peakAllocated = m_Impl->stats.peakAllocated;
            s.peakBlockCount = m_Impl->stats.peakBlockCount;
            s.peakAllocationCount = m_Impl->stats.peakAllocationCount;
        }
#endif
        return s;
    }

    std::string D3D12MAAllocator::DumpStats() const {
        const MemoryStats s = GetStats();
        char buf[640];
        snprintf(buf, sizeof(buf),
            "D3D12MAAllocator:\n"
            "  Total: %zu MB (peak: %zu MB)\n"
            "  Used:  %zu MB (peak: %zu MB), Free: %zu MB\n"
            "  Blocks: %u (peak: %u, free: %u)\n"
            "  Allocs: %zu (peak: %zu, failed: %zu)\n"
            "  Linear: %zu allocs (%zu MB), Image: %zu allocs (%zu MB)\n"
            "  Fragmentation: %.1f%%",
            static_cast<size_t>(s.totalAllocated / (1024 * 1024)),
            static_cast<size_t>(s.peakAllocated / (1024 * 1024)),
            static_cast<size_t>(s.totalUsed / (1024 * 1024)),
            static_cast<size_t>(s.peakUsed / (1024 * 1024)),
            static_cast<size_t>(s.totalFree / (1024 * 1024)),
            s.blockCount, s.peakBlockCount, s.fullyFreeBlockCount,
            static_cast<size_t>(s.allocationCount),
            static_cast<size_t>(s.peakAllocationCount),
            static_cast<size_t>(s.failedAllocations),
            static_cast<size_t>(s.linearAllocations),
            static_cast<size_t>(s.linearBytes / (1024 * 1024)),
            static_cast<size_t>(s.imageAllocations),
            static_cast<size_t>(s.imageBytes / (1024 * 1024)),
            s.internalFragmentation * 100.0f);
        return buf;
    }

    void D3D12MAAllocator::LogStats() const { s_Log.Info("{}", DumpStats()); }

    void D3D12MAAllocator::SetOOMCallback(OOMCallback callback, void* userData) {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        m_Impl->oomCallback = callback;
        m_Impl->oomUserData = userData;
#else
        (void)callback; (void)userData;
#endif
    }

    std::vector<MemoryBlockStats> D3D12MAAllocator::GetPerBlockStats() const {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        std::vector<MemoryBlockStats> result;
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        result.reserve(m_Impl->blocks.size());
        for (const auto& entry : m_Impl->blocks)
            result.push_back(entry.second->GetStats());
#endif
        return result;
    }

    void D3D12MAAllocator::UpdateConfig(const GPUMemoryConfig& config) {
        std::lock_guard<std::mutex> lock(m_Impl->mutex);
        m_Impl->config = config;
    }

    const GPUMemoryConfig& D3D12MAAllocator::GetConfig() const noexcept {
        return m_Impl->config;
    }

    // ── 平台入口 ────────────────────────────────────────────────────

    bool HasD3D12MASupport() noexcept {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        return true;
#else
        return false;
#endif
    }

    std::unique_ptr<IGPUMemoryAllocator> CreateD3D12MAAllocator() {
#if defined(_WIN32) && defined(ENGINE_HAS_D3D12)
        return std::unique_ptr<IGPUMemoryAllocator>(new D3D12MAAllocator());
#else
        s_Log.Warn("CreateD3D12MAAllocator: backend not compiled on this platform");
        return nullptr;
#endif
    }

} // namespace RHI
} // namespace Engine
