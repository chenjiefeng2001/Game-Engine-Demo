/**
 * @file JobSystemStressTest.cpp
 * @brief JobSystem 压力 + Data Race 测试
 *
 * 测试重点：
 * - 1000 任务分派完整性
 * - ParallelFor 并行正确性
 * - 无死锁
 */
#include <gtest/gtest.h>
#include "Engine/Core/JobSystem.h"
#include <atomic>
#include <chrono>

using namespace Engine;

class JobSystemTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        JobSystem::Init(0); // 自动检测核心数
    }

    static void TearDownTestSuite() {
        JobSystem::Shutdown();
    }
};

TEST_F(JobSystemTest, Dispatch1000Tasks) {
    auto* js = JobSystem::Get();
    ASSERT_NE(js, nullptr);

    constexpr int kTaskCount = 1000;
    std::atomic<int32> counter{0};

    for (int i = 0; i < kTaskCount; ++i) {
        js->Schedule([&counter](uint32) {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    js->WaitAll();
    EXPECT_EQ(counter.load(), kTaskCount);
}

TEST_F(JobSystemTest, ParallelForSummation) {
    auto* js = JobSystem::Get();
    constexpr int kSize = 10000;
    std::vector<int> data(kSize, 1);

    std::atomic<int64> sum{0};
    JobHandle handle = js->ParallelFor(0, kSize, [&](int32 i) {
        sum.fetch_add(data[i], std::memory_order_relaxed);
    });

    js->Wait(handle);
    EXPECT_EQ(sum.load(), kSize);
}

TEST_F(JobSystemTest, ParallelForPartialRange) {
    auto* js = JobSystem::Get();
    std::atomic<int32> count{0};

    JobHandle handle = js->ParallelFor(10, 20, [&](int32 i) {
        ASSERT_GE(i, 10);
        ASSERT_LT(i, 20);
        count.fetch_add(1, std::memory_order_relaxed);
    });

    js->Wait(handle);
    EXPECT_EQ(count.load(), 10);
}

TEST_F(JobSystemTest, DependencyRunsAfterPrerequisite) {
    auto* js = JobSystem::Get();
    std::atomic<bool> prereqDone{false};
    std::atomic<bool> dependentSawPrereq{false};
    JobHandle prereq = js->Schedule([&](uint32) {
        prereqDone.store(true, std::memory_order_release);
    });
    JobHandle dependent = js->Schedule(
        [&](uint32) {
            dependentSawPrereq.store(
                prereqDone.load(std::memory_order_acquire),
                std::memory_order_release);
        },
        prereq);
    js->Wait(dependent);
    EXPECT_TRUE(dependentSawPrereq.load());
}

TEST_F(JobSystemTest, DependencyChainPreservesOrder) {
    auto* js = JobSystem::Get();
    std::atomic<int> seq{0};
    std::atomic<int> orderA{-1}, orderB{-1}, orderC{-1};
    JobHandle a = js->Schedule([&](uint32) {
        orderA.store(seq.fetch_add(1), std::memory_order_relaxed);
    });
    JobHandle b = js->Schedule(
        [&](uint32) {
            orderB.store(seq.fetch_add(1), std::memory_order_relaxed);
        },
        a);
    JobHandle c = js->Schedule(
        [&](uint32) {
            orderC.store(seq.fetch_add(1), std::memory_order_relaxed);
        },
        b);
    js->Wait(c);
    EXPECT_LT(orderA.load(), orderB.load());
    EXPECT_LT(orderB.load(), orderC.load());
}

TEST_F(JobSystemTest, ScheduleWithCompletedDependencyRuns) {
    auto* js = JobSystem::Get();
    JobHandle done = js->Schedule([](uint32) {});
    js->Wait(done);
    ASSERT_TRUE(js->IsCompleted(done));
    std::atomic<int32> ran{0};
    JobHandle next = js->Schedule(
        [&](uint32) { ran.fetch_add(1, std::memory_order_relaxed); },
        done);
    js->Wait(next);
    EXPECT_EQ(ran.load(), 1);
}

TEST_F(JobSystemTest, ParallelForWithCompletedDependencyCompletes) {
    // Regression: ParallelFor used to hang forever when its dependency
    // was already complete (batches never enqueued).
    auto* js = JobSystem::Get();
    JobHandle done = js->Schedule([](uint32) {});
    js->Wait(done);
    ASSERT_TRUE(js->IsCompleted(done));
    std::atomic<int32> count{0};
    JobHandle handle = js->ParallelFor(
        0, 100,
        [&](int32) { count.fetch_add(1, std::memory_order_relaxed); },
        done);
    js->Wait(handle);
    EXPECT_EQ(count.load(), 100);
}

TEST_F(JobSystemTest, ParallelForWithPendingDependencyWaits) {
    auto* js = JobSystem::Get();
    std::atomic<bool> depDone{false};
    std::atomic<int32> violations{0};
    JobHandle dep = js->Schedule([&](uint32) {
        depDone.store(true, std::memory_order_release);
    });
    JobHandle handle = js->ParallelFor(
        0, 200,
        [&](int32) {
            if (!depDone.load(std::memory_order_acquire))
                violations.fetch_add(1, std::memory_order_relaxed);
        },
        dep);
    js->Wait(handle);
    EXPECT_EQ(violations.load(), 0);
}

TEST_F(JobSystemTest, ParallelForEmptyRangeIsInvalidNoop) {
    auto* js = JobSystem::Get();
    std::atomic<int32> calls{0};
    JobHandle empty = js->ParallelFor(
        5, 5, [&](int32) { calls.fetch_add(1, std::memory_order_relaxed); });
    EXPECT_FALSE(empty.IsValid());
    EXPECT_TRUE(js->IsCompleted(empty));
    js->Wait(empty); // must return immediately
    JobHandle reversed = js->ParallelFor(
        10, 3,
        [&](int32) { calls.fetch_add(1, std::memory_order_relaxed); });
    EXPECT_FALSE(reversed.IsValid());
    EXPECT_EQ(calls.load(), 0);
}

TEST_F(JobSystemTest, ParallelForExactCoverage) {
    auto* js = JobSystem::Get();
    constexpr int kSize = 1000;
    std::vector<std::atomic<int32>> hits(kSize);
    for (auto& h : hits) h.store(0, std::memory_order_relaxed);
    JobHandle handle = js->ParallelFor(0, kSize, [&](int32 i) {
        hits[static_cast<size_t>(i)].fetch_add(1,
                                               std::memory_order_relaxed);
    });
    js->Wait(handle);
    for (int i = 0; i < kSize; ++i)
        ASSERT_EQ(hits[static_cast<size_t>(i)].load(), 1) << "index " << i;
}

TEST_F(JobSystemTest, HandlesAreUniqueAndInvalidIsCompleted) {
    auto* js = JobSystem::Get();
    EXPECT_TRUE(js->IsCompleted(JobHandle::Invalid));
    js->Wait(JobHandle::Invalid); // must return immediately
    JobHandle a = js->Schedule([](uint32) {});
    JobHandle b = js->Schedule([](uint32) {});
    EXPECT_TRUE(a.IsValid());
    EXPECT_TRUE(b.IsValid());
    EXPECT_NE(a.id, b.id);
    js->WaitAll();
}

TEST_F(JobSystemTest, PendingDrainsToZeroAfterWaitAll) {
    auto* js = JobSystem::Get();
    const uint32 completedBefore = js->GetCompletedJobCount();
    for (int i = 0; i < 50; ++i)
        js->Schedule([](uint32) {});
    js->WaitAll();
    EXPECT_EQ(js->GetPendingJobCount(), 0u);
    EXPECT_GT(js->GetCompletedJobCount(), completedBefore);
}

TEST_F(JobSystemTest, NoDeadlockWithMultipleDispatches) {
    auto* js = JobSystem::Get();

    // 连续分派多个批次，验证不会死锁
    for (int batch = 0; batch < 10; ++batch) {
        std::atomic<int32> counter{0};
        for (int j = 0; j < 100; ++j) {
            js->Schedule([&counter](uint32) {
                counter.fetch_add(1, std::memory_order_relaxed);
            });
        }
        js->WaitAll();
        EXPECT_EQ(counter.load(), 100);
    }
}