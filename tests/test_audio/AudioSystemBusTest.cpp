// AudioSystem bus gains (9.220) + canonical one-shot path (9.221):
// EffectiveBusGain pure semantics; PlayOneShot volume/bus overloads
// land the effective gain on the created source (recorded by a fake
// engine); clips retaining decoded PCM play through
// CreateBuffer -> IAudioSource::Play with the buffer owned by the
// tracking entry and destroyed on reclaim. Clip loading needs a real
// OpenAL context, so a real OpenALAudioEngine provides it; the
// playback engine under test is a recording fake.

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>
#include <vector>

#include "Engine/Audio/AudioSystem.h"
#include "Engine/Core/Audio/AudioClip.h"
#include "Engine/OpenAL/OpenALAudioEngine.h"

using namespace Engine;
using namespace Engine::Audio;

namespace {

void AppendU32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
}

void AppendU16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
}

void AppendTag(std::vector<uint8_t>& v, const char* tag) {
    for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(tag[i]));
}

std::vector<uint8_t> MakeWav16(uint16_t channels, uint32_t sampleRate,
                               uint32_t frameCount) {
    const uint16_t bitsPerSample = 16;
    const uint16_t blockAlign =
        static_cast<uint16_t>(channels * bitsPerSample / 8);
    const uint32_t byteRate = sampleRate * blockAlign;
    const uint32_t dataBytes = frameCount * blockAlign;
    std::vector<uint8_t> w;
    AppendTag(w, "RIFF");
    AppendU32(w, 36u + dataBytes);
    AppendTag(w, "WAVE");
    AppendTag(w, "fmt ");
    AppendU32(w, 16u);
    AppendU16(w, 1u);
    AppendU16(w, channels);
    AppendU32(w, sampleRate);
    AppendU32(w, byteRate);
    AppendU16(w, blockAlign);
    AppendU16(w, bitsPerSample);
    AppendTag(w, "data");
    AppendU32(w, dataBytes);
    for (uint32_t i = 0; i < dataBytes; ++i) w.push_back(0);
    return w;
}

class FakeBuffer final : public IAudioBuffer {
public:
    explicit FakeBuffer(const AudioClipInfo& info) : m_Info(info) {}
    AudioStatus Load(const void*, int32, const AudioClipInfo&) override {
        return AudioStatus::Ok;
    }
    AudioClipInfo GetInfo() const override { return m_Info; }
    int32 GetDataSize() const override { return m_Info.dataSize; }
    AudioStatus GetLastStatus() const override { return AudioStatus::Ok; }
    void Invalidate() override {}
    bool IsOwnedBy(const void*) const override { return true; }
    uint32 GetNativeHandle() const override { return 0; }

private:
    AudioClipInfo m_Info;
};

class FakeSource final : public IAudioSource {
public:
    AudioStatus Play(std::shared_ptr<IAudioBuffer> buffer) override {
        playedBuffer = std::move(buffer);
        ++playCalls;
        playState = PlayState::Playing;
        return AudioStatus::Ok;
    }
    AudioStatus Stop() override { return AudioStatus::Ok; }
    AudioStatus Pause() override { return AudioStatus::Ok; }
    AudioStatus Resume() override { return AudioStatus::Ok; }
    PlayState GetState() const override { return playState; }
    bool IsPlaying() const override { return false; }
    AudioStatus GetLastStatus() const override { return AudioStatus::Ok; }
    AudioStatus SetPosition(const Vec3& p) override {
        position = p;
        ++setPositionCalls;
        return AudioStatus::Ok;
    }
    Vec3 GetPosition() const override { return position; }
    AudioStatus SetVelocity(const Vec3&) override { return AudioStatus::Ok; }
    Vec3 GetVelocity() const override { return Vec3(0.0f, 0.0f, 0.0f); }
    AudioStatus SetVolume(float32 v) override {
        volume = v;
        ++setVolumeCalls;
        return AudioStatus::Ok;
    }
    float32 GetVolume() const override { return volume; }
    AudioStatus SetPitch(float32 p) override {
        pitch = p;
        return AudioStatus::Ok;
    }
    float32 GetPitch() const override { return pitch; }
    AudioStatus SetLooping(bool l) override {
        looping = l;
        return AudioStatus::Ok;
    }
    bool IsLooping() const override { return looping; }
    AudioStatus SetAttenuation(AttenuationMode, float32, float32) override {
        return AudioStatus::Ok;
    }
    float32 GetPlaybackPosition() const override { return 0.0f; }
    AudioStatus SetPlaybackPosition(float32) override { return AudioStatus::Ok; }
    void Invalidate() override {}
    bool IsOwnedBy(const void*) const override { return true; }
    uint32 GetNativeHandle() const override { return 0; }

    Vec3 position{9.0f, 9.0f, 9.0f};
    float32 volume = -1.0f;
    float32 pitch = -1.0f;
    bool looping = true;
    PlayState playState = PlayState::Initial;
    std::shared_ptr<IAudioBuffer> playedBuffer;
    int playCalls = 0;
    int setPositionCalls = 0;
    int setVolumeCalls = 0;
};

class FakeEngine final : public IAudioEngine {
public:
    bool Init() override { return true; }
    AudioStatus Shutdown() override { return AudioStatus::Ok; }
    bool IsInitialized() const override { return true; }
    AudioEngineState GetState() const override { return AudioEngineState::Ready; }
    AudioStatus GetLastStatus() const override { return AudioStatus::Ok; }
    std::shared_ptr<IAudioBuffer> CreateBuffer(const void*, int32 size,
                                               const AudioClipInfo& info) override {
        ++createBufferCalls;
        lastBufferSize = size;
        lastBufferInfo = info;
        return std::make_shared<FakeBuffer>(info);
    }
    AudioStatus DestroyBuffer(IAudioBuffer*) override {
        ++destroyBufferCalls;
        return AudioStatus::Ok;
    }
    std::shared_ptr<IAudioSource> CreateSource() override {
        ++createSourceCalls;
        lastSource = std::make_shared<FakeSource>();
        return lastSource;
    }
    AudioStatus DestroySource(IAudioSource*) override {
        ++destroySourceCalls;
        return AudioStatus::Ok;
    }
    AudioStatus SetListenerPosition(const Vec3&) override { return AudioStatus::Ok; }
    Vec3 GetListenerPosition() const override { return Vec3(0.0f, 0.0f, 0.0f); }
    AudioStatus SetListenerOrientation(const Vec3&, const Vec3&) override {
        return AudioStatus::Ok;
    }
    AudioStatus SetListenerVolume(float32) override { return AudioStatus::Ok; }
    AudioStatus SetMasterVolume(float32) override { return AudioStatus::Ok; }
    float32 GetMasterVolume() const override { return 1.0f; }
    AudioStatus SetDistanceModel(AttenuationMode) override { return AudioStatus::Ok; }
    AudioStatus Update() override { return AudioStatus::Ok; }
    void* GetNativeDevice() const override { return nullptr; }
    void* GetNativeContext() const override { return nullptr; }

    int createSourceCalls = 0;
    int destroySourceCalls = 0;
    int createBufferCalls = 0;
    int destroyBufferCalls = 0;
    int32 lastBufferSize = -1;
    AudioClipInfo lastBufferInfo{};
    std::shared_ptr<FakeSource> lastSource;
};

} // namespace

TEST(AudioBusGain, EffectiveBusGainClampsAndFallsBack) {
    EXPECT_FLOAT_EQ(EffectiveBusGain(0.5f, 0.4f), 0.2f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(1.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(5.0f, 2.0f), 1.0f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(2.0f, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(-1.0f, 0.5f), 0.0f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(0.5f, -0.25f), 0.0f);
    const float nan = std::numeric_limits<float32>::quiet_NaN();
    EXPECT_FLOAT_EQ(EffectiveBusGain(nan, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(0.5f, nan), 0.5f);
    EXPECT_FLOAT_EQ(EffectiveBusGain(std::numeric_limits<float32>::infinity(),
                                     0.25f),
                    0.25f);
}

TEST(AudioBusGain, DefaultsMirrorSettingsTemplate) {
    const AudioBusGains gains;
    EXPECT_FLOAT_EQ(gains.Gain(AudioBus::Music), 0.8f);
    EXPECT_FLOAT_EQ(gains.Gain(AudioBus::Sfx), 1.0f);
}

TEST(AudioSystemBus, PlayOneShotLandsVolumeAndBusGainOnSource) {
    OpenALAudioEngine realEngine;
    if (!realEngine.Init()) {
        GTEST_SKIP() << "OpenAL device unavailable; clip load skipped";
    }
    AudioClip clip;
    const std::vector<uint8_t> wav = MakeWav16(1, 44100, 2205);
    ASSERT_TRUE(clip.LoadFromMemory(wav.data(), wav.size(), "wav"));
    ASSERT_TRUE(clip.IsValid());

    FakeEngine fake;

    // Plain volume overload.
    PlayOneShot(fake, clip, Vec3(1.0f, 2.0f, 3.0f), 0.25f);
    ASSERT_NE(fake.lastSource, nullptr);
    EXPECT_FLOAT_EQ(fake.lastSource->volume, 0.25f);
    EXPECT_FLOAT_EQ(fake.lastSource->position.x, 1.0f);
    EXPECT_FLOAT_EQ(fake.lastSource->position.y, 2.0f);
    EXPECT_FLOAT_EQ(fake.lastSource->position.z, 3.0f);
    EXPECT_FALSE(fake.lastSource->looping);
    EXPECT_FLOAT_EQ(fake.lastSource->pitch, 1.0f);

    // Bus overload: sfx gain 0.4 x volume 0.5 = 0.2.
    AudioBusGains gains;
    gains.sfx = 0.4f;
    PlayOneShot(fake, clip, AudioBus::Sfx, gains, Vec3(), 0.5f);
    ASSERT_NE(fake.lastSource, nullptr);
    EXPECT_FLOAT_EQ(fake.lastSource->volume, 0.2f);

    // Bus overload: music default gain 0.8 x volume 1.0 = 0.8.
    PlayOneShot(fake, clip, AudioBus::Music, AudioBusGains{}, Vec3(), 1.0f);
    ASSERT_NE(fake.lastSource, nullptr);
    EXPECT_FLOAT_EQ(fake.lastSource->volume, 0.8f);

    // Invalid clip: no source created.
    AudioClip emptyClip;
    const int before = fake.createSourceCalls;
    PlayOneShot(fake, emptyClip, Vec3(), 1.0f);
    PlayOneShot(fake, emptyClip, AudioBus::Sfx, gains, Vec3(), 1.0f);
    EXPECT_EQ(fake.createSourceCalls, before);

    // Canonical plays above tracked entries; stop them all so the
    // process-global list is clean for later suites.
    StopAllOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), 0);

    clip.Release(); // while the engine context is still current
    realEngine.Shutdown();
}

TEST(AudioSystemBus, OneShotChannelLimitCapsConcurrentVoices) {
    OpenALAudioEngine realEngine;
    if (!realEngine.Init()) {
        GTEST_SKIP() << "OpenAL device unavailable; clip load skipped";
    }
    AudioClip clip;
    const std::vector<uint8_t> wav = MakeWav16(1, 44100, 2205);
    ASSERT_TRUE(clip.LoadFromMemory(wav.data(), wav.size(), "wav"));
    ASSERT_TRUE(clip.IsValid());

    FakeEngine fake;
    const int32 baseline = GetActiveOneShotCount();
    SetMaxActiveOneShots(1);
    EXPECT_EQ(GetMaxActiveOneShots(), 1);
    EXPECT_TRUE(TryPlayOneShot(fake, clip, Vec3(), 0.5f));
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 1);
    const int createdAfterFirst = fake.createSourceCalls;
    EXPECT_FALSE(TryPlayOneShot(fake, clip, Vec3(), 0.5f));
    EXPECT_EQ(fake.createSourceCalls, createdAfterFirst);
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 1);
    AudioClip emptyClip;
    SetMaxActiveOneShots(0);
    EXPECT_FALSE(TryPlayOneShot(fake, emptyClip, Vec3(), 0.5f));

    // Finished one-shot reclaim frees a slot for the next voice.
    SetMaxActiveOneShots(1);
    ASSERT_NE(fake.lastSource, nullptr);
    fake.lastSource->playState = PlayState::Stopped;
    UpdateOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), baseline);
    EXPECT_TRUE(TryPlayOneShot(fake, clip, Vec3(), 0.5f));
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 1);

    SetMaxActiveOneShots(0);
    EXPECT_EQ(GetMaxActiveOneShots(), 0);
    EXPECT_TRUE(TryPlayOneShot(fake, clip, Vec3(), 0.5f));
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 2);
    StopAllOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), baseline);

    clip.Release();
    realEngine.Shutdown();
}

TEST(AudioSystemBus, CanonicalPlayOneShotUsesEngineBufferAndReclaims) {
    OpenALAudioEngine realEngine;
    if (!realEngine.Init()) {
        GTEST_SKIP() << "OpenAL device unavailable; clip load skipped";
    }
    AudioClip clip;
    const std::vector<uint8_t> wav = MakeWav16(1, 44100, 2205);
    ASSERT_TRUE(clip.LoadFromMemory(wav.data(), wav.size(), "wav"));
    ASSERT_TRUE(clip.IsValid());
    ASSERT_TRUE(clip.HasPcmData());
    ASSERT_EQ(clip.GetPcmSize(), 4410); // 2205 frames x mono16

    FakeEngine fake;
    const int32 baseline = GetActiveOneShotCount();

    PlayOneShot(fake, clip, Vec3(), 0.5f);
    ASSERT_EQ(fake.createBufferCalls, 1);
    EXPECT_EQ(fake.lastBufferSize, 4410);
    EXPECT_EQ(fake.lastBufferInfo.sampleRate, 44100);
    ASSERT_NE(fake.lastSource, nullptr);
    EXPECT_EQ(fake.lastSource->playCalls, 1);
    EXPECT_NE(fake.lastSource->playedBuffer, nullptr);
    EXPECT_FLOAT_EQ(fake.lastSource->volume, 0.5f);
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 1);

    // Still playing: UpdateOneShots keeps it.
    UpdateOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), baseline + 1);
    EXPECT_EQ(fake.destroyBufferCalls, 0);

    // Finished: reclaimed with buffer destroyed after the source.
    fake.lastSource->playState = PlayState::Stopped;
    UpdateOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), baseline);
    EXPECT_EQ(fake.destroyBufferCalls, 1);

    // StopAll path also destroys the buffer.
    PlayOneShot(fake, clip, Vec3(), 1.0f);
    ASSERT_EQ(GetActiveOneShotCount(), baseline + 1);
    StopAllOneShots(fake);
    EXPECT_EQ(GetActiveOneShotCount(), baseline);
    EXPECT_EQ(fake.destroyBufferCalls, 2);

    clip.Release();
    realEngine.Shutdown();
}
