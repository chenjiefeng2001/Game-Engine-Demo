#pragma once

/**
 * @file EngineSettings.h
 * @brief 引擎全局设置 — 图形、音频、物理等核心引擎参数
 *
 * 使用 Config 系统管理，内置不可变默认模板。
 * 全局设置通常保存到 "config/engine_settings.json"。
 */

#include "Engine/Core/Config.h"
#include "Engine/Types.h"
#include <filesystem>
#include <string>

namespace Engine {

    class EngineSettings {
    public:
        EngineSettings();
        ~EngineSettings() = default;

        EngineSettings(const EngineSettings&) = delete;
        EngineSettings& operator=(const EngineSettings&) = delete;

        // ── 生命周期 ──

        /** 加载设置（若文件不存在则创建默认模板并保存） */
        bool Load(const std::string& filepath);

        /** 保存当前设置到文件 */
        bool Save(const std::string& filepath) const;

        /** 恢复所有设置为默认值 */
        void RestoreDefaults();

        // ── 图形设置 ──

        struct Graphics {
            int32  windowWidth      = 1280;
            int32  windowHeight     = 720;
            bool   fullscreen       = false;
            bool   vsync            = true;
            int32  targetFPS        = 60;     // 0 = uncapped; runtime clamps [0, 1000]
            int32  drawCallLimit    = 0;      // 0 = unlimited; runtime clamps [0, 100000]
            float  renderScale      = 1.0f;
            float  exposure         = 1.0f;   // Rendered view exposure [0.05, 16]
            bool   enablePostFX     = true;
            int32  shadowMapSize    = 2048;
            int32  msaaSamples      = 4;     // 0=off, else snapped to 2/4/8
            int32  shadowCascades   = 4;     // 1..4 (Application clamps)
            float  shadowDistance   = 100.0f; // view-depth coverage [0, 500]; <=0 = camera far
            int32  fullscreenMonitor = 0;    // 0-based monitor index [0, 15]; out-of-range falls back to primary
        };

        Graphics GetGraphics() const;
        void     SetGraphics(const Graphics& gfx);

        // ── 音频设置 ──

        struct Audio {
            float32 masterVolume    = 1.0f;
            float32 musicVolume     = 0.8f;
            float32 sfxVolume       = 1.0f;
            int32   audioChannels   = 32;
            bool    muted           = false; // persisted master mute state
        };

        Audio GetAudio() const;
        void  SetAudio(const Audio& audio);

        // ── 物理设置 ──

        struct Physics {
            int32   velocityIterations = 8;
            int32   positionIterations = 3;
            float32 gravityScale       = 1.0f;
            /// Fixed simulation step in seconds. Consumed by the 2D/3D
            /// physics runtimes and the editor script fixed-step scheduler;
            /// runtime sanitization clamps it to [1/240, 1/10].
            float32 fixedTimestep      = 1.0f / 60.0f;
            /// Max catch-up steps the editor script scheduler may dispatch in
            /// one frame. 0 (default) derives it from a fixed 4/60 s window,
            /// which yields the historical 4 steps at the 1/60 default and
            /// fewer at larger steps. Explicit values clamp to [1, 16]; each
            /// fixed tick advances physics by one substep.
            int32   maxCatchUpSteps    = 0;
        };

        Physics GetPhysics() const;
        void    SetPhysics(const Physics& physics);

    private:
        Config m_Config;
        Config m_Defaults;

        void BuildDefaults();
    };

    /// Settings hot-reload probe: true when the file's mtime differs
    /// from *lastWrite (updated on detection). Missing/unreadable file
    /// returns false and leaves *lastWrite untouched.
    bool EngineSettingsFileChanged(
        const std::string& path,
        std::filesystem::file_time_type& lastWrite);

} // namespace Engine
