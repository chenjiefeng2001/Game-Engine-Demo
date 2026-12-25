#pragma once

/**
 * @file SceneSerializerV1.h
 * @brief 场景序列化 v1 — Content Pipeline 垂直切片（Ring10-12）
 *
 * 序列化模型（v1 范围红线）：
 *   Entity = { Name, Position(x,y,z), SpriteAssetGUID?, ScriptAssetGUID? }
 *   —— 只存 ID/GUID，永不序列化运行时指针（与 Scripting 句柄原则一致）
 *
 * 加载失败契约（Phase E 显式化，实现不得自行其是）：
 *   | 情形                     | 契约                                   |
 *   |--------------------------|----------------------------------------|
 *   | JSON 解析失败/结构损坏   | Load 失败，返回 err，不产生部分状态      |
 *   | 实体缺 name              | 该实体跳过 + 记入 warnings             |
 *   | Texture GUID 缺失        | 实体照常加载（无 Sprite），记 warning    |
 *   | Script GUID 缺失         | 实体照常加载（无脚本绑定），记 warning  |
 *   | Registry 无法解析路径    | 同"缺失"处理                           |
 */

#include "Engine/Core/Content/ContentAsset.h"
#include "Engine/Core/Resources/ResourceGUID.h"
#include "Engine/Core/Content/PrefabOverride.h"
#include "Engine/Core/Content/PrefabReconciliation.h"
#include "Engine/Core/JsonValue.h"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine {
    class Scene;
    class TextureManager;
}

namespace Engine::Content {

    // ── 快照模型（格式稳定层：与运行时对象解耦）──
    /// 一个已收编的 Contract 组件实例（F1-D，组件化快照）
    /// type = GetComponentTypeName() 稳定字符串；data = Component::Serialize 产出。
    struct SerializedComponent {
        std::string   type;
        JsonValue data = JsonValue::Object();
    };
    struct SerializedPrefabInstance {
        ResourceGUID prefabGuid;
        int64_t sourceRevision = 0;
        std::string sourceDigest;
        std::string sourcePath;
        bool legacySourceIdentity = false;
        std::unordered_map<uint64, uint64> localToScene;
        std::vector<PrefabOverrideRecord> overrides;
        PrefabSyncState syncState = PrefabSyncState::Clean;
        std::optional<PrefabReconciliationState> reconciliation;
    };
    struct SerializedEntity {
        SerializedEntity() = default;
        explicit SerializedEntity(std::string n) : name(std::move(n)) {}
        SerializedEntity(std::string n, float x, float y, float z,
                         ResourceGUID sprite, ResourceGUID script)
            : name(std::move(n)), px(x), py(y), pz(z),
              spriteGuid(sprite), scriptGuid(script) {}
        std::string  name;
        float        px = 0.f, py = 0.f, pz = 0.f;
        // P7-B additive transform fields (v1 optional; old scenes default).
        float        rx = 0.f, ry = 0.f, rz = 0.f, rw = 1.f;
        float        sx = 1.f, sy = 1.f, sz = 1.f;
        ResourceGUID spriteGuid;   // Null = none
        // Additive sprite presentation. Legacy scenes without these fields
        // retain the projection-compatible defaults visible=true/layer=1.
        bool        spriteVisible = true;
        int32_t     spriteLayer = 1;
        ResourceGUID scriptGuid;   // Null = none
        std::vector<SerializedComponent> components;
        uint64       entityId = 0;
        uint64       parentId = 0;
        std::optional<SerializedPrefabInstance> prefabInstance;
        // Additive local activation state. Kept at the end so existing member
        // offsets stay stable; legacy snapshots default to active.
        bool         activeSelf = true;
    };

    struct SceneSnapshot {
        int32_t version = 1;
        std::vector<SerializedEntity> entities;
    };

    // ── 快照 ↔ JSON ──
    nlohmann::json SerializeSnapshot(const SceneSnapshot& snap);
    /// 结构损坏 → false + err；成功 → true（实体级问题走 warnings）
    bool DeserializeSnapshot(const nlohmann::json& j, SceneSnapshot& out,
                             std::string& err);

    // ── Scene 桥接 ──
    /// 从真实 Scene 抽取快照；sprite/script GUID 来自 bindings（按实体名键控）
    struct EntityContentBinding {
        ResourceGUID spriteGuid;
        ResourceGUID scriptGuid;
    };
    SceneSnapshot CaptureScene(
        const Scene& scene,
        const std::vector<EntityContentBinding>& bindings);
    SceneSnapshot CaptureSceneById(
        const Scene& scene,
        const std::unordered_map<uint64, EntityContentBinding>& bindings);

    /// 将快照实例化为真实 GameObjects：
    ///   sprite GUID 可解析 → AddComponent<SpriteComponent>(texMgr, path)
    /// 返回每个实体的内容绑定（供后续保存/脚本生成）
    struct LoadResult {
        bool ok = false;
        std::vector<std::string> warnings;
        std::unordered_map<uint64, EntityContentBinding> bindingsById;
        std::vector<EntityContentBinding> bindings;   // 与加载出的对象一一对应
    };
    /// 可选路径解析器：把注册表里的路径解析为可读文件路径。
    /// 空 = 原样使用（v1 语义）；EditorSession 传入以 ProjectRoot 为锚的解析器。
    using AssetPathResolver = std::function<std::string(const std::string&)>;
    LoadResult InstantiateScene(const SceneSnapshot& snap, Scene& outScene,
                                class TextureManager& texMgr,
                                const ContentRegistry& registry,
                                AssetPathResolver resolveAssetPath = {});

    // ── 文件 IO ──
    bool SaveSnapshotToFile(const SceneSnapshot& snap, const std::string& path);
    bool LoadSnapshotFromFile(const std::string& path, SceneSnapshot& out,
                              std::string& err);

} // namespace Engine::Content
