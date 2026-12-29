#pragma once

/**
 * @file EditorPreferencesTools.h
 * @brief Pure validation/draft helpers for the editor Preferences window (9.596).
 *
 * Preferences used to edit file-static pending copies directly, never clamped
 * or validated anything, ignored Save() failures, and left the dialog showing
 * stale unsaved values after closing it with the title-bar X.  The ranges below
 * mirror the runtime clamps already applied by Application / PhysicsRuntime
 * (window width [320, 16384], window height [200, 16384], target FPS
 * [0, 1000], draw call limit [0, 100000], render scale [0.25, 2.0], shadow map [256, 8192], shadow
 * distance [0, 500], cascades [1, 4], fullscreen monitor [0, 15],
 * MSAA snapped to 0/2/4/8, audio
 * volumes [0, 1], audio channels 1..512, physics iterations
 * [1, 128], gravity scale [0, 10], fixed timestep [1/240, 1/10], catch-up
 * steps [0, 16]) so what the dialog shows is exactly what the runtime will
 * honour.
 *
 * All helpers are fail-closed: non-finite floats fall back to defaults and
 * out-of-range integers are clamped before a draft is displayed or saved.
 */

#include "Engine/Core/EngineSettings.h"

#include <algorithm>
#include <cmath>

namespace Engine {

/// Default settings file used by both MainMenuBar and EngineEditor.
inline constexpr const char* kEditorPreferencesPath =
    "assets/config/engine_settings.json";

/// Per-instance pending Preferences draft (never shared across editors).
struct EditorPreferencesDraft {
    EngineSettings::Graphics graphics;
    EngineSettings::Audio audio;
    EngineSettings::Physics physics;
};

inline EngineSettings::Graphics SanitizeEditorGraphicsPreferences(
    EngineSettings::Graphics gfx) {
    const EngineSettings::Graphics defaults;
    gfx.windowWidth = std::clamp(gfx.windowWidth, 320, 16384);
    gfx.windowHeight = std::clamp(gfx.windowHeight, 200, 16384);
    gfx.targetFPS = std::clamp(gfx.targetFPS, 0, 1000);  // 0 = uncapped
    gfx.drawCallLimit = std::clamp(gfx.drawCallLimit, 0, 100000);
    if (!std::isfinite(gfx.renderScale) || gfx.renderScale <= 0.0f) {
        gfx.renderScale = defaults.renderScale;
    } else {
        gfx.renderScale = std::clamp(gfx.renderScale, 0.25f, 2.0f);
    }
    if (!std::isfinite(gfx.exposure)) {
        gfx.exposure = defaults.exposure;
    } else {
        gfx.exposure = std::clamp(gfx.exposure, 0.05f, 16.0f);
    }
    gfx.shadowMapSize = std::clamp(gfx.shadowMapSize, 256, 8192);
    gfx.msaaSamples = gfx.msaaSamples >= 8   ? 8
                      : gfx.msaaSamples >= 4 ? 4
                      : gfx.msaaSamples >= 2 ? 2
                                             : 0;
    gfx.shadowCascades = std::clamp(gfx.shadowCascades, 1, 4);
    if (!std::isfinite(gfx.shadowDistance)) {
        gfx.shadowDistance = defaults.shadowDistance;
    } else {
        gfx.shadowDistance = std::clamp(gfx.shadowDistance, 0.0f, 500.0f);
    }
    gfx.fullscreenMonitor = std::clamp(gfx.fullscreenMonitor, 0, 15);
    return gfx;
}

inline EngineSettings::Audio SanitizeEditorAudioPreferences(
    EngineSettings::Audio audio) {
    const EngineSettings::Audio defaults;
    const auto volume = [](float value, float fallback) {
        return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : fallback;
    };
    audio.masterVolume = volume(audio.masterVolume, defaults.masterVolume);
    audio.musicVolume = volume(audio.musicVolume, defaults.musicVolume);
    audio.sfxVolume = volume(audio.sfxVolume, defaults.sfxVolume);
    audio.audioChannels =
        audio.audioChannels > 0 ? std::min(audio.audioChannels, 512)
                                : defaults.audioChannels;
    return audio;
}

inline EngineSettings::Physics SanitizeEditorPhysicsPreferences(
    EngineSettings::Physics physics) {
    const EngineSettings::Physics defaults;
    physics.velocityIterations = std::clamp(physics.velocityIterations, 1, 128);
    physics.positionIterations = std::clamp(physics.positionIterations, 1, 128);
    if (!std::isfinite(physics.gravityScale)) {
        physics.gravityScale = defaults.gravityScale;
    } else {
        physics.gravityScale = std::clamp(physics.gravityScale, 0.0f, 10.0f);
    }
    if (!std::isfinite(physics.fixedTimestep)) {
        physics.fixedTimestep = defaults.fixedTimestep;
    } else {
        physics.fixedTimestep =
            std::clamp(physics.fixedTimestep, 1.0f / 240.0f, 0.1f);
    }
    physics.maxCatchUpSteps = std::clamp(physics.maxCatchUpSteps, 0, 16);
    return physics;
}

inline EditorPreferencesDraft SanitizeEditorPreferences(
    EngineSettings::Graphics graphics,
    EngineSettings::Audio audio,
    EngineSettings::Physics physics) {
    EditorPreferencesDraft draft;
    draft.graphics = SanitizeEditorGraphicsPreferences(graphics);
    draft.audio = SanitizeEditorAudioPreferences(audio);
    draft.physics = SanitizeEditorPhysicsPreferences(physics);
    return draft;
}

/// Reads and sanitizes the three sections from an EngineSettings snapshot.
inline EditorPreferencesDraft LoadEditorPreferencesDraft(
    const EngineSettings& settings) {
    return SanitizeEditorPreferences(settings.GetGraphics(), settings.GetAudio(),
                                     settings.GetPhysics());
}

/// Sanitizes @p draft, writes it into @p settings, and returns the clean draft.
inline EditorPreferencesDraft ApplyEditorPreferencesDraft(
    EngineSettings& settings,
    const EditorPreferencesDraft& draft) {
    const EditorPreferencesDraft clean = SanitizeEditorPreferences(
        draft.graphics, draft.audio, draft.physics);
    settings.SetGraphics(clean.graphics);
    settings.SetAudio(clean.audio);
    settings.SetPhysics(clean.physics);
    return clean;
}

}  // namespace Engine
