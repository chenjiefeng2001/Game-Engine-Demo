#include "Engine/Audio/AudioSystem.h"
#include "Engine/Core/Log.h"
#include <algorithm>
#include <cmath>

namespace {
    Engine::Logger s_Log("AudioSystem");
}

// OpenAL 头文件（用于绑定缓冲区和查询播放状态）
#include <AL/al.h>
#include <AL/alc.h>

namespace Engine { namespace Audio {

    // ============================================================
    // 内部：一次性音效跟踪条目
    // ============================================================
    struct OneShotEntry {
        std::shared_ptr<IAudioSource> source;
        AudioClip*                    clip = nullptr;  // 仅引用，不拥有
        // canonical 路径创建的 IAudioBuffer（须活过整个播放期，回收时
        // 在销毁源之后显式 DestroyBuffer）；legacy 裸绑定路径为 nullptr。
        std::shared_ptr<IAudioBuffer> buffer;
    };

    // 回收一条 one-shot：先停源、销毁源，再销毁其 buffer（顺序不可反）。
    void ReclaimOneShot(IAudioEngine& engine, OneShotEntry& entry) {
        if (entry.source) {
            (void)entry.source->Stop();
            engine.DestroySource(entry.source.get());
        }
        if (entry.buffer) {
            engine.DestroyBuffer(entry.buffer.get());
            entry.buffer.reset();
        }
    }

    // 全局活跃列表
    static std::vector<OneShotEntry> s_ActiveOneShots;
    static int32 s_MaxActiveOneShots = 0;

    // ============================================================
    // Bus gains
    // ============================================================

    float EffectiveBusGain(float volume, float busGain) {
        const float v = std::isfinite(volume)
                            ? std::clamp(volume, 0.0f, 1.0f)
                            : 1.0f;
        const float g = std::isfinite(busGain)
                            ? std::clamp(busGain, 0.0f, 1.0f)
                            : 1.0f;
        return v * g;
    }

    // ============================================================
    // PlayOneShot — 播放一次性音效
    // ============================================================

    void PlayOneShot(IAudioEngine& engine, AudioClip& clip,
                     AudioBus bus, const AudioBusGains& gains,
                     const Vec3& position, float volume) {
        (void)TryPlayOneShot(engine, clip, bus, gains, position, volume);
    }

    bool TryPlayOneShot(IAudioEngine& engine, AudioClip& clip,
                        AudioBus bus, const AudioBusGains& gains,
                        const Vec3& position, float volume) {
        return TryPlayOneShot(engine, clip, position,
                              EffectiveBusGain(volume, gains.Gain(bus)));
    }

    void PlayOneShot(IAudioEngine& engine, AudioClip& clip,
                     const Vec3& position, float volume) {
        (void)TryPlayOneShot(engine, clip, position, volume);
    }

    bool TryPlayOneShot(IAudioEngine& engine, AudioClip& clip,
                        const Vec3& position, float volume) {
        if (!clip.IsValid()) {
            s_Log.Error("[Audio::PlayOneShot] AudioClip is not valid");
            return false;
        }
        if (s_MaxActiveOneShots > 0 &&
            static_cast<int32>(s_ActiveOneShots.size()) >=
                s_MaxActiveOneShots) {
            s_Log.Warn("[Audio::PlayOneShot] channel limit reached ({})",
                       s_MaxActiveOneShots);
            return false;
        }

        // 创建临时音源
        auto source = engine.CreateSource();
        if (!source) {
            s_Log.Error("[Audio::PlayOneShot] Failed to create audio source");
            return false;
        }

        // 先设属性（位置/循环/音量/音调与缓冲区绑定无关；先行设置使
        // 绑定失败路径上音量也已落到源上，便于测试替身观测）。
        source->SetPosition(position);
        source->SetLooping(false);
        source->SetVolume(EffectiveBusGain(volume, 1.0f));
        source->SetPitch(1.0f);

        // canonical 路径（clip 保留了 PCM 时）：engine.CreateBuffer +
        // IAudioSource::Play，全程走接口。buffer 由条目持有至回收。
        if (clip.HasPcmData()) {
            auto buffer = engine.CreateBuffer(clip.GetPcmData(),
                                              clip.GetPcmSize(), clip.GetInfo());
            if (!buffer) {
                s_Log.Error("[Audio::PlayOneShot] Failed to create audio buffer");
                engine.DestroySource(source.get());
                return false;
            }
            if (source->Play(buffer) != AudioStatus::Ok) {
                s_Log.Error("[Audio::PlayOneShot] Failed to play buffer (status {})",
                            static_cast<int>(source->GetLastStatus()));
                engine.DestroyBuffer(buffer.get());
                engine.DestroySource(source.get());
                return false;
            }
            s_ActiveOneShots.push_back(
                {std::move(source), &clip, std::move(buffer)});
            return true;
        }

        // legacy 路径：绑定 AudioClip 的裸 OpenAL 缓冲区
        ALuint bufferHandle = clip.GetBufferHandle();
        ALuint sourceHandle = source->GetNativeHandle();
        alSourcei(sourceHandle, AL_BUFFER, static_cast<ALint>(bufferHandle));

        ALenum err = alGetError();
        if (err != AL_NO_ERROR) {
            s_Log.Error("[Audio::PlayOneShot] Failed to bind buffer (error: {})", err);
            engine.DestroySource(source.get());
            return false;
        }

        // 直接调用 OpenAL 播放（buffer 已通过 alSourcei 绑定，
        // 不能传 nullptr 给 IAudioSource::Play，它会在 !buffer 处拒绝）
        alSourcePlay(sourceHandle);
        ALenum playErr = alGetError();
        if (playErr != AL_NO_ERROR) {
            s_Log.Error("[Audio::PlayOneShot] Failed to play (error: {})", playErr);
            engine.DestroySource(source.get());
            return false;
        }

        // 加入跟踪列表
        s_ActiveOneShots.push_back({std::move(source), &clip, nullptr});
        return true;
    }

    // ============================================================
    // UpdateOneShots — 回收已完成的音源
    // ============================================================

    void UpdateOneShots(IAudioEngine& engine) {
        if (s_ActiveOneShots.empty()) return;

        auto it = s_ActiveOneShots.begin();
        while (it != s_ActiveOneShots.end()) {
            bool finished = false;

            if (!it->source) {
                finished = true;
            } else {
                // 查询播放状态
                PlayState state = it->source->GetState();
                if (state == PlayState::Stopped || state == PlayState::Initial) {
                    finished = true;
                }
            }

            if (finished) {
                ReclaimOneShot(engine, *it);
                it = s_ActiveOneShots.erase(it);
            } else {
                ++it;
            }
        }
    }

    // ============================================================
    // StopAllOneShots — 停止并回收所有
    // ============================================================

    void StopAllOneShots(IAudioEngine& engine) {
        for (auto& entry : s_ActiveOneShots) {
            ReclaimOneShot(engine, entry);
        }
        s_ActiveOneShots.clear();
    }

    // ============================================================
    // GetActiveOneShotCount — 当前活跃数量
    // ============================================================

    int32 GetActiveOneShotCount() {
        return static_cast<int32>(s_ActiveOneShots.size());
    }

    void SetMaxActiveOneShots(int32 maxChannels) {
        s_MaxActiveOneShots = (std::max)(0, maxChannels);
    }

    int32 GetMaxActiveOneShots() {
        return s_MaxActiveOneShots;
    }

}} // namespace Engine::Audio
