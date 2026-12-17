// GPUProfiler (9.285): the deprecated generic profiler must not
// fabricate GPU times. Without a backend query pool it reports no
// support and leaves timestamps invalid; real numbers can only be
// injected through RecordPassTime by a backend that owns a query pool.

#include <gtest/gtest.h>

#include "Engine/Core/RHI/GPUProfiler.h"

using namespace Engine::RHI;

TEST(GPUProfilerHonesty, NoBackendMeansNoSupportAndNoFakeTimes) {
    GPUProfiler profiler;
    EXPECT_FALSE(profiler.IsSupported());
    EXPECT_FALSE(profiler.Initialize()) << "no query pool -> not supported";

    profiler.BeginPass("GBuffer");
    profiler.EndPass();
    profiler.EndFrame();

    EXPECT_FLOAT_EQ(profiler.GetPassTime("GBuffer"), 0.0f);
    // Unsupported: nothing is even recorded (no names with fake times).
    EXPECT_TRUE(profiler.GetAllTimestamps().empty());
}

TEST(GPUProfilerHonesty, RecordPassTimeInjectsRealBackendValues) {
    GPUProfiler profiler;
    profiler.Initialize();
    profiler.BeginPass("Lighting");

    profiler.RecordPassTime("Lighting", 1.25f);
    EXPECT_FLOAT_EQ(profiler.GetPassTime("Lighting"), 1.25f);
    bool sawValid = false;
    for (const GPUTimestamp& ts : profiler.GetAllTimestamps()) {
        if (ts.name == "Lighting" && ts.valid) sawValid = true;
    }
    EXPECT_TRUE(sawValid);
    EXPECT_FLOAT_EQ(profiler.GetPassTime("Missing"), 0.0f);

    // Non-finite / negative values are rejected, not stored.
    profiler.RecordPassTime("Lighting", -1.0f);
    EXPECT_FLOAT_EQ(profiler.GetPassTime("Lighting"), 1.25f);
}
