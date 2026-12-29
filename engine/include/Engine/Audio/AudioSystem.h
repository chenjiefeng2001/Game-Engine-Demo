#pragma once

/**
 * @file AudioSystem.h
 * @brief 音频系统工具 — 快速播放、一次性音效管理
 *
 * 提供便捷的静态方法用于快速播放一次性音效（One-Shot），
 * 播放完成后自动回收音源资源，无需手动管理生命周期。
 *
 * 使用方式：
 * @code
 *   // 一次性播放（最简用法）
 *   Audio::PlayOneShot(engine, clip);
 *
 *   // 带 3D 位置
 *   Audio::PlayOneShot(engine, clip, Vec3(10.0f, 0.0f, 0.0f));
 *
 *   // 每帧更新（回收已播放完的音源）
 *   Audio::UpdateOneShots(engine);
 *
 *   // 停止所有一次性音效
 *   Audio::StopAllOneShots(engine);
 * @endcode
 */

#include "Engine/Core/Audio/IAudioEngine.h"
#include "Engine/Core/Audio/AudioClip.h"
#include <memory>
#include <vector>

namespace Engine { namespace Audio {

    // ── Bus gains ──────────────────────────────────────────────────
    // 与 EngineSettings::Audio 的 musicVolume/sfxVolume 对应的总线增益
    // 载体（默认值与设置模板一致；由调用方——如 Application 的已消毒
    // 设置缓存——注入，AudioSystem 本身不读全局设置）。9.220 起
    // PlayOneShot 可按 bus 乘增益后落到源音量。
    enum class AudioBus : uint8 {
        Music = 0,
        Sfx   = 1,
    };

    struct AudioBusGains {
        float music = 0.8f;
        float sfx   = 1.0f;
        [[nodiscard]] float Gain(AudioBus bus) const {
            return bus == AudioBus::Music ? music : sfx;
        }
    };

    /**
     * @brief 有效增益 = clamp(volume) × clamp(busGain)。
     * 非有限输入回退 1.0（与设置消毒的回退哲学一致）；结果恒在 [0,1]。
     */
    float EffectiveBusGain(float volume, float busGain);

    /**
     * @brief 播放一次性音效（One-Shot）
     * @param engine  音频引擎（必须已 Init）
     * @param clip    音频资源（必须已 LoadFromFile/LoadFromMemory）
     * @param position 世界坐标位置（可选，默认原点）
     * @param volume  播放音量 [0,1]（钳制；默认 1.0）
     *
     * 内部创建临时 IAudioSource，播放后自动加入跟踪列表。
     * 需要调用 UpdateOneShots() 来回收已完成播放的音源。
     *
     * @note 如果 clip 或 engine 无效，静默忽略。
     */
    void PlayOneShot(class IAudioEngine& engine, class AudioClip& clip,
                     const Vec3& position = Vec3(0.0f, 0.0f, 0.0f),
                     float volume = 1.0f);

    /// Same as PlayOneShot but reports whether a source was actually started
    /// (false for invalid clip, channel budget exhaustion, or engine failure).
    bool TryPlayOneShot(class IAudioEngine& engine, class AudioClip& clip,
                        const Vec3& position = Vec3(0.0f, 0.0f, 0.0f),
                        float volume = 1.0f);

    /**
     * @brief 按总线增益播放一次性音效：源音量 = EffectiveBusGain(volume, gains.Gain(bus))
     */
    void PlayOneShot(class IAudioEngine& engine, class AudioClip& clip,
                     AudioBus bus, const AudioBusGains& gains,
                     const Vec3& position = Vec3(0.0f, 0.0f, 0.0f),
                     float volume = 1.0f);

    bool TryPlayOneShot(class IAudioEngine& engine, class AudioClip& clip,
                        AudioBus bus, const AudioBusGains& gains,
                        const Vec3& position = Vec3(0.0f, 0.0f, 0.0f),
                        float volume = 1.0f);

    /**
     * @brief 更新并回收已播放完的一次性音效
     * @param engine 音频引擎（用于销毁已完成的音源）
     *
     * 建议每帧调用一次。内部检查所有活跃的一次性音源状态，
     * 将已播放完毕的自动销毁并回收。
     */
    void UpdateOneShots(class IAudioEngine& engine);

    /**
     * @brief 停止并回收所有活跃的一次性音效
     * @param engine 音频引擎
     */
    void StopAllOneShots(class IAudioEngine& engine);

    /**
     * @brief 获取当前活跃的一次性音效数量
     */
    int32 GetActiveOneShotCount();

    /// Maximum concurrent one-shot voices; 0 = unlimited (default).
    void SetMaxActiveOneShots(int32 maxChannels);
    int32 GetMaxActiveOneShots();

}} // namespace Engine::Audio
