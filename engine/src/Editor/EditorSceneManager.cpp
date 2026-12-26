#include "Engine/Editor/EditorSceneManager.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Serializer.h"
#include "Engine/Core/Log.h"

namespace Engine {

    EditorSceneManager::EditorSceneManager() = default;

    EditorSceneManager::~EditorSceneManager() {
        if (m_RuntimeScene) {
            m_RuntimeScene->OnDestroy();
            m_RuntimeScene.reset();
        }
        m_StepRequested = false;
        m_State = EditorState::Edit;
    }

    // ═══════════════════════════════════════════════════════════════
    // PIE (Play-In-Editor) — 双向隔离
    //
    // Play:
    //   1. 检查 m_EditorScene 非空
    //   2. 通过 JSON 序列化 → 反序列化 深度克隆编辑器场景
    //   3. 存储到 m_RuntimeScene（shared_ptr 管理生命周期）
    //   4. 调用 m_PanelSwitchCallback 通知 EngineEditor 切换面板
    //   5. 调用 m_RuntimeScene->OnCreate() 启动物理/脚本
    //
    // Stop:
    //   1. 调用 m_RuntimeScene->OnDestroy()
    //   2. 销毁 m_RuntimeScene（自动释放）
    //   3. 调用 m_PanelSwitchCallback 通知 EngineEditor 切回编辑器场景
    //
    // 结果：
    //   - 编辑器场景在 Play 期间完全不被污染
    //   - Stop 后编辑器场景瞬间恢复原始状态（零开销）
    // ═══════════════════════════════════════════════════════════════

    bool EditorSceneManager::Play() {
        // Fail-closed: only start from Edit (reject Play/Pause restarts).
        if (m_State != EditorState::Edit) return false;
        if (!m_EditorScene) {
            ENGINE_LOG_ERROR("Editor", "Cannot Play: no editor scene set");
            return false;
        }

        ENGINE_LOG_INFO("Editor", "=== PIE Play: cloning scene ===");
        std::shared_ptr<Scene> runtime;
        try {
            const auto json = JsonSerializer::Serialize(*m_EditorScene);
            runtime = std::make_shared<Scene>(
                m_EditorScene->GetName() + " (Runtime)");
            if (!JsonSerializer::Deserialize(*runtime, json)) {
                ENGINE_LOG_ERROR("Editor",
                                 "PIE scene clone deserialize failed");
                return false;
            }
            runtime->OnCreate();
        } catch (const std::exception& e) {
            ENGINE_LOG_ERROR("Editor", "PIE scene clone failed: {}", e.what());
            return false;
        }

        m_RuntimeScene = std::move(runtime);
        m_StepRequested = false;
        m_State = EditorState::Play;

        if (m_PanelSwitchCallback) {
            m_PanelSwitchCallback(m_RuntimeScene.get());
        }
        if (m_StateCallback) {
            m_StateCallback(m_State);
        }

        ENGINE_LOG_INFO("Editor", "=== PIE Play started ===");
        return true;
    }

    void EditorSceneManager::Stop() {
        if (m_State == EditorState::Edit) return;

        ENGINE_LOG_INFO("Editor", "=== PIE Stop ===");

        if (m_RuntimeScene) {
            m_RuntimeScene->OnDestroy();
            m_RuntimeScene.reset();
        }
        m_StepRequested = false;
        m_State = EditorState::Edit;

        if (m_PanelSwitchCallback) {
            m_PanelSwitchCallback(m_EditorScene);
        }
        if (m_StateCallback) {
            m_StateCallback(m_State);
        }

        ENGINE_LOG_INFO("Editor", "=== PIE Stopped, editor scene restored ===");
    }

    void EditorSceneManager::TogglePause() {
        if (m_State == EditorState::Edit) return;
        if (m_State == EditorState::Play) {
            m_State = EditorState::Pause;
            ENGINE_LOG_INFO("Editor", "Scene Paused");
        } else if (m_State == EditorState::Pause) {
            m_State = EditorState::Play;
            ENGINE_LOG_INFO("Editor", "Scene Resumed");
        }
        if (m_StateCallback)
            m_StateCallback(m_State);
    }

    void EditorSceneManager::StepFrame() {
        if (m_State == EditorState::Pause) {
            m_StepRequested = true;
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 场景持久化
    // ═══════════════════════════════════════════════════════════════

    bool EditorSceneManager::SaveSceneToFile(const std::string& filePath) {
        if (!m_EditorScene) {
            ENGINE_LOG_ERROR("Editor", "SaveScene: no scene bound");
            return false;
        }
        return m_EditorScene->SaveToFile(filePath);
    }

    bool EditorSceneManager::LoadSceneFromFile(const std::string& filePath) {
        if (!m_EditorScene) {
            ENGINE_LOG_ERROR("Editor", "LoadScene: no scene bound");
            return false;
        }
        return m_EditorScene->LoadFromFile(filePath);
    }

} // namespace Engine