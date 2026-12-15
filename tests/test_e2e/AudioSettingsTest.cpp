// Application::SanitizeAudioSettings (production audio wiring):
// finite volumes clamp to [0,1], non-finite fall back to per-field
// defaults, channels fall back to 32 when non-positive and clamp
// to <= 512.

#include <gtest/gtest.h>

#include <limits>

#include "Engine/Application.h"

using namespace Engine;

namespace {
EngineSettings::Audio Sanitize(const EngineSettings::Audio& in) {
    return Application::SanitizeAudioSettings(in);
}
} // namespace

TEST(AudioSettingsSanitize, DefaultsPassThrough) {
    EngineSettings::Audio in;
    const EngineSettings::Audio out = Sanitize(in);
    EXPECT_FLOAT_EQ(out.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(out.musicVolume, 0.8f);
    EXPECT_FLOAT_EQ(out.sfxVolume, 1.0f);
    EXPECT_EQ(out.audioChannels, 32);
}

TEST(AudioSettingsSanitize, VolumesClampToUnitInterval) {
    EngineSettings::Audio in;
    in.masterVolume = 1.5f;
    in.musicVolume = -0.25f;
    in.sfxVolume = 0.5f;
    const EngineSettings::Audio out = Sanitize(in);
    EXPECT_FLOAT_EQ(out.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(out.musicVolume, 0.0f);
    EXPECT_FLOAT_EQ(out.sfxVolume, 0.5f);
}

TEST(AudioSettingsSanitize, NonFiniteVolumesFallBackPerField) {
    EngineSettings::Audio in;
    in.masterVolume = std::numeric_limits<float32>::quiet_NaN();
    in.musicVolume = std::numeric_limits<float32>::infinity();
    in.sfxVolume = -std::numeric_limits<float32>::infinity();
    const EngineSettings::Audio out = Sanitize(in);
    EXPECT_FLOAT_EQ(out.masterVolume, 1.0f);
    EXPECT_FLOAT_EQ(out.musicVolume, 0.8f);
    EXPECT_FLOAT_EQ(out.sfxVolume, 1.0f);
}

TEST(AudioSettingsSanitize, ChannelsFallbackAndClamp) {
    EngineSettings::Audio in;
    in.audioChannels = 0;
    EXPECT_EQ(Sanitize(in).audioChannels, 32);
    in.audioChannels = -7;
    EXPECT_EQ(Sanitize(in).audioChannels, 32);
    in.audioChannels = 64;
    EXPECT_EQ(Sanitize(in).audioChannels, 64);
    in.audioChannels = 100000;
    EXPECT_EQ(Sanitize(in).audioChannels, 512);
}
