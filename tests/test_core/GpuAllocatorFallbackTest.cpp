// Fallback GPU allocator: Defragment was a no-op log stub, pool slots
// were never returned to the free list on Deallocate, bump live-counts
// never decremented, and preset pool blocks were double-owned by both
// the pool and m_Blocks (double-free at teardown). These tests pin
// the repaired behaviors headlessly (pure CPU allocator).

#include <gtest/gtest.h>

#include "Engine/Core/RHI/GPUAllocatorFactory.h"

using namespace Engine::RHI;

namespace {

GPUMemoryConfig SmallConfig() {
    GPUMemoryConfig cfg;
    cfg.deviceLocalBlockSize = 64 * 1024;
    cfg.hostVisibleBlockSize = 64 * 1024;
    cfg.framesInFlight = 2;
    cfg.trimFrameInterval = 0; // no periodic trim interference
    return cfg;
}

GPUAllocation BumpAlloc(IGPUMemoryAllocator& alloc, uint64 size) {
    return alloc.Allocate(size, 256, MemoryUsage::GPU_Only, 0,
                          AllocationStrategy::Bump);
}

} // namespace

TEST(GpuAllocatorFallback, BumpFrontierRewindsAfterReleaseAndDefrag) {
    auto alloc =
        CreateGPUMemoryAllocator(AllocatorBackend::Fallback, SmallConfig());
    ASSERT_NE(alloc, nullptr);

    auto a = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(a.IsValid());
    const uint64 firstOffset = a.offset;
    auto b = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(b.IsValid());
    EXPECT_GT(b.offset, firstOffset);

    alloc->Deallocate(a);
    alloc->Deallocate(b);
    alloc->Defragment();

    auto c = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(c.IsValid());
    EXPECT_EQ(c.offset, firstOffset);

    alloc->Deallocate(c);
}

TEST(GpuAllocatorFallback, BumpFrontierHeldByLiveAllocations) {
    auto alloc =
        CreateGPUMemoryAllocator(AllocatorBackend::Fallback, SmallConfig());
    ASSERT_NE(alloc, nullptr);

    auto a = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(a.IsValid());
    const uint64 firstOffset = a.offset;
    auto b = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(b.IsValid());

    alloc->Deallocate(a);
    alloc->Defragment(); // b still live: frontier must not rewind

    auto c = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(c.IsValid());
    EXPECT_GT(c.offset, b.offset);

    alloc->Deallocate(b);
    alloc->Deallocate(c);
    alloc->Defragment();
    auto d = BumpAlloc(*alloc, 4096);
    ASSERT_TRUE(d.IsValid());
    EXPECT_EQ(d.offset, firstOffset);
}

TEST(GpuAllocatorFallback, PoolSlotRecyclesAfterDeallocate) {
    GPUMemoryConfig cfg = SmallConfig();
    cfg.poolPresets = {{GPUResourceType::Buffer_Static, 256, 4}};
    auto alloc = CreateGPUMemoryAllocator(AllocatorBackend::Fallback, cfg);
    ASSERT_NE(alloc, nullptr);

    const auto poolAlloc = [&]() {
        return alloc->Allocate(128, 256, MemoryUsage::GPU_Only, 0,
                               AllocationStrategy::Pool,
                               ResourceNature::Unknown,
                               GPUResourceType::Buffer_Static, "t");
    };
    auto a = poolAlloc();
    ASSERT_TRUE(a.IsValid());
    void* slot = a.mappedPtr;
    ASSERT_NE(slot, nullptr);
    alloc->Deallocate(a);

    auto b = poolAlloc();
    ASSERT_TRUE(b.IsValid());
    EXPECT_EQ(b.mappedPtr, slot);
    alloc->Deallocate(b);
}

TEST(GpuAllocatorFallback, PresetPoolStatsAndCleanShutdown) {
    {
        GPUMemoryConfig cfg = SmallConfig();
        cfg.poolPresets = {{GPUResourceType::Buffer_Static, 256, 4}};
        auto alloc =
            CreateGPUMemoryAllocator(AllocatorBackend::Fallback, cfg);
        ASSERT_NE(alloc, nullptr);
        const auto stats = alloc->GetStats();
        // The preset pool block (256*4 bytes) is accounted exactly once.
        EXPECT_GE(stats.blockCount, 1u);
        EXPECT_EQ(stats.totalAllocated, 1024u);
    } // destruction must not double-free the preset pool block
    SUCCEED();
}
