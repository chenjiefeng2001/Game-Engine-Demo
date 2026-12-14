// ProfilerCore capture export: the Profiler panel's Export button was
// a TODO stub. CaptureToJSON must mirror the FrameSample schema and
// ExportCaptureToJSON must persist it; an empty capture still yields
// a valid document.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "Engine/Debug/ProfilerCore.h"

using namespace Engine::Debug;

namespace {

void RecordTwoFrames(ProfilerCore& profiler) {
    profiler.StartCapture("export-test");
    profiler.BeginFrame(7);
    CPUSample cpu;
    cpu.name = "Update";
    cpu.startTimeMs = 0.5;
    cpu.elapsedMs = 2.25;
    cpu.callCount = 3;
    cpu.depth = 1;
    profiler.RecordCPUSample(cpu);
    GPUSample gpu;
    gpu.passName = "MainPass";
    gpu.elapsedMs = 1.5;
    gpu.drawCalls = 42;
    gpu.vertexCount = 1000;
    gpu.triangleCount = 500;
    gpu.shaderSwitches = 4;
    profiler.RecordGPUSample(gpu);
    PhysicsSample phys;
    phys.activeBodies = 9;
    phys.collisionTests = 100;
    phys.contacts = 5;
    phys.stepTimeMs = 0.75;
    profiler.RecordPhysicsSample(phys);
    MemorySample mem;
    mem.totalHeapBytes = 1ull << 20;
    mem.textureCount = 12;
    profiler.RecordMemorySample(mem);
    profiler.EndFrame();

    profiler.BeginFrame(8);
    profiler.EndFrame();
    profiler.StopCapture();
}

} // namespace

TEST(ProfilerExport, CaptureSerializesAllSampleKinds) {
    ProfilerCore profiler;
    RecordTwoFrames(profiler);
    ASSERT_EQ(profiler.GetCapture().frames.size(), 2u);

    const auto root = nlohmann::json::parse(profiler.CaptureToJSON());
    EXPECT_EQ(root["version"].get<int>(), 1);
    EXPECT_EQ(root["label"].get<std::string>(), "export-test");
    ASSERT_EQ(root["frames"].size(), 2u);

    const auto& f0 = root["frames"][0];
    EXPECT_EQ(f0["frameIndex"].get<uint64_t>(), 7u);
    EXPECT_FLOAT_EQ(f0["cpuTotalMs"].get<float>(), 2.25f);
    EXPECT_FLOAT_EQ(f0["gpuTotalMs"].get<float>(), 1.5f);
    EXPECT_FLOAT_EQ(f0["frameTimeMs"].get<float>(), 3.75f);
    EXPECT_EQ(f0["totalDrawCalls"].get<uint32_t>(), 42u);

    ASSERT_EQ(f0["cpuSamples"].size(), 1u);
    EXPECT_EQ(f0["cpuSamples"][0]["name"].get<std::string>(), "Update");
    EXPECT_EQ(f0["cpuSamples"][0]["callCount"].get<uint32_t>(), 3u);
    EXPECT_EQ(f0["cpuSamples"][0]["depth"].get<uint32_t>(), 1u);

    ASSERT_EQ(f0["gpuSamples"].size(), 1u);
    EXPECT_EQ(f0["gpuSamples"][0]["passName"].get<std::string>(), "MainPass");
    EXPECT_EQ(f0["gpuSamples"][0]["vertexCount"].get<uint32_t>(), 1000u);
    EXPECT_EQ(f0["gpuSamples"][0]["shaderSwitches"].get<uint32_t>(), 4u);

    EXPECT_EQ(f0["physics"]["activeBodies"].get<uint32_t>(), 9u);
    EXPECT_FLOAT_EQ(f0["physics"]["stepTimeMs"].get<float>(), 0.75f);
    EXPECT_EQ(f0["memory"]["totalHeapBytes"].get<uint64_t>(), 1ull << 20);
    EXPECT_EQ(f0["memory"]["textureCount"].get<uint32_t>(), 12u);

    EXPECT_EQ(root["frames"][1]["frameIndex"].get<uint64_t>(), 8u);
}

TEST(ProfilerExport, EmptyCaptureStillExportsValidJson) {
    ProfilerCore profiler;
    const auto root = nlohmann::json::parse(profiler.CaptureToJSON());
    EXPECT_EQ(root["frames"].size(), 0u);
    EXPECT_TRUE(root["label"].get<std::string>().empty());
}

TEST(ProfilerExport, ExportToFileRoundTripsAndReportsFailure) {
    ProfilerCore profiler;
    RecordTwoFrames(profiler);
    const std::string path =
        (std::filesystem::temp_directory_path() /
         "engine_profiler_export.json")
            .string();
    ASSERT_TRUE(profiler.ExportCaptureToJSON(path));

    std::ifstream in(path);
    ASSERT_TRUE(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    const auto root = nlohmann::json::parse(text);
    EXPECT_EQ(root["frames"].size(), 2u);
    EXPECT_EQ(root["frames"][0]["cpuSamples"][0]["name"].get<std::string>(),
              "Update");

    // Unwritable path (parent directory does not exist) reports false.
    const std::string bad =
        (std::filesystem::temp_directory_path() /
         "engine_profiler_no_such_dir" / "x.json")
            .string();
    EXPECT_FALSE(profiler.ExportCaptureToJSON(bad));

    std::error_code ec;
    std::filesystem::remove(path, ec);
}
