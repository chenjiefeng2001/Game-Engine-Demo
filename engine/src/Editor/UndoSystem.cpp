#include "Engine/Editor/UndoSystem.h"
#include <nlohmann/json.hpp>
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/ComponentRegistry_Go.h"
#include "Engine/Core/GameObject/TransformComponent.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Log.h"
#include <algorithm>

namespace Engine {

    // ── 快照应用（GP1-DX S4b）：PropertyChangeCommand 的值域约定 ──
    // json 形如 {"name":str, "position":[x,y,z], "rotation":[x,y,z], "scale":[x,y,z]}
    // 仅包含调用方记录的字段，缺失字段不触碰。
    static void ApplyObjectSnapshot(GameObject* obj, const nlohmann::json& j) {
        if (!obj || !j.is_object()) return;
        auto& xf = obj->GetTransform();
        if (j.contains("name") && j["name"].is_string())
            obj->SetName(j["name"].get<std::string>());
        if (j.contains("active") && j["active"].is_boolean())
            obj->SetActive(j["active"].get<bool>());
        if (j.contains("position") && j["position"].is_array() && j["position"].size() >= 3)
            xf.SetPosition(j["position"][0].get<float>(), j["position"][1].get<float>(), j["position"][2].get<float>());
        if (j.contains("rotation") && j["rotation"].is_array() && j["rotation"].size() >= 3)
            xf.SetRotation(j["rotation"][0].get<float>(), j["rotation"][1].get<float>(), j["rotation"][2].get<float>());
        if (j.contains("scale") && j["scale"].is_array() && j["scale"].size() >= 3)
            xf.SetScale(Vec3(j["scale"][0].get<float>(), j["scale"][1].get<float>(), j["scale"][2].get<float>()));
    }

    // ── 组件数据恢复辅助（9.582）：兼容扁平字段与 {"data":{...}} 两种
    // 序列化形状，并在挂载前应用 enabled 状态。
    static bool ApplySerializedComponentData(Component& component,
                                             const nlohmann::json& data) {
        if (!data.is_object()) return false;
        const nlohmann::json* payload = &data;
        if (data.contains("data") && data["data"].is_object())
            payload = &data["data"];
        const bool deserialized = component.Deserialize(*payload);
        if (data.contains("enabled") && data["enabled"].is_boolean())
            component.SetEnabled(data["enabled"].get<bool>());
        return deserialized;
    }

    // 按稳定契约类型名创建、反序列化并挂载组件；失败关闭返回 nullptr。
    static Component* AttachUndoComponent(GameObject* target,
                                          const std::string& typeName,
                                          const nlohmann::json& data) {
        if (!target || typeName.empty()) return nullptr;
        if (target->GetComponentByName(typeName)) {
            Log::Warn("[Undo] Component {} already exists on object {}",
                      typeName, target->GetID());
            return nullptr;
        }
        auto component = ComponentRegistryGo::Create(typeName);
        if (!component) {
            Log::Warn("[Undo] Cannot restore unregistered component type '{}'",
                      typeName);
            return nullptr;
        }
        if (data.is_object() &&
            !ApplySerializedComponentData(*component, data)) {
            Log::Warn("[Undo] Component {} data deserialize reported failure",
                      typeName);
        }
        return target->Attach(std::move(component));
    }

    // ── 对象节点序列化（9.589）：记录变换、状态、组件、实体 ID 及可选子树 ──
    static nlohmann::json SerializeGameObjectNode(const GameObject& object,
                                                  bool includeChildren) {
        nlohmann::json j;
        j["name"] = object.GetName();
        j["active"] = object.IsActive();
        j["layer"] = object.GetLayer();
        j["entityId"] = object.GetSceneEntityId();
        const auto& xf = object.GetTransform();
        const Vec3 pos = xf.GetPosition();
        const Vec3 rot = xf.GetRotationEuler();
        const Vec3 scale = xf.GetScale();
        j["position"] = { pos.x, pos.y, pos.z };
        j["rotation"] = { rot.x, rot.y, rot.z };
        j["scale"] = { scale.x, scale.y, scale.z };

        nlohmann::json components = nlohmann::json::array();
        object.ForEachComponent([&](const Component& comp) {
            nlohmann::json compJson;
            compJson["type"] = comp.GetTypeDisplayName();
            const char* contractType = comp.GetComponentTypeName();
            compJson["contractType"] = contractType ? contractType : "";
            compJson["typeId"] = typeid(comp).hash_code();
            compJson["enabled"] = comp.IsEnabled();
            comp.Serialize(compJson);
            components.push_back(std::move(compJson));
        });
        j["components"] = std::move(components);

        if (includeChildren) {
            nlohmann::json children = nlohmann::json::array();
            for (const auto& child : object.GetChildren()) {
                if (child)
                    children.push_back(SerializeGameObjectNode(*child, true));
            }
            j["children"] = std::move(children);
        }
        return j;
    }

    // ── 已序列化对象重建（9.277）：删除撤销与创建重做共用 ──
    // 契约组件按稳定类型名经 ComponentRegistryGo 重建并反序列化；
    // 变换、启用状态、父级、兄弟索引与子节点树恢复。返回新实体的场景 ID
    // （失败 0）。preferredId（9.280）：优先恢复原实体 ID，使撤销/重做链
    // 中的父级引用（以及后续命令记录的 ID）保持稳定；ID 被占用时退回新 ID。
    static uint64 RestoreSerializedObject(Scene* scene, const nlohmann::json& data,
                                          uint64 parentId, int siblingIndex,
                                          uint64 preferredId = 0) {
        if (!scene || !data.is_object()) return 0;
        auto obj = std::make_shared<GameObject>(
            data.value("name", std::string("Restored")));
        ApplyObjectSnapshot(obj.get(), data);
        if (data.contains("layer")) obj->SetLayer(data["layer"]);
        if (data.contains("components") && data["components"].is_array()) {
            for (const auto& c : data["components"]) {
                if (!c.is_object()) continue;
                const std::string contractType =
                    c.value("contractType", std::string());
                if (contractType.empty() ||
                    !ComponentRegistryGo::IsRegistered(contractType))
                    continue;
                auto comp = ComponentRegistryGo::Create(contractType);
                if (!comp) continue;
                // Two serialization conventions exist: components that
                // write into {"type","data"} (scene serializer shape)
                // and components that write fields at the top level
                // (Collider). Accept both.
                if (c.contains("data") && c["data"].is_object()) {
                    comp->Deserialize(c["data"]);
                } else {
                    comp->Deserialize(c);
                }
                if (c.contains("enabled")) comp->SetEnabled(c["enabled"]);
                obj->Attach(std::move(comp));
            }
        }
        std::string error;
        bool added = false;
        if (preferredId != 0) {
            // Restored entities are single nodes (components only), so a
            // failed AddEntity leaves no partial registration behind.
            obj->SetSceneEntityId(preferredId);
            added = scene->AddEntity(obj, parentId, &error);
            if (!added) {
                Log::Warn("[Undo] Preferred entity id {} unavailable ({}); "
                          "assigning a new one", preferredId, error);
                obj->SetSceneEntityId(0);
            }
        }
        if (!added && !scene->AddEntity(obj, parentId, &error)) {
            Log::Error("[Undo] Restore failed: {}", error);
            return 0;
        }
        const uint64 newId = obj->GetSceneEntityId();
        if (siblingIndex >= 0) {
            (void)scene->SetEntitySiblingIndex(newId, siblingIndex, &error);
        }
        if (data.contains("children") && data["children"].is_array()) {
            int childIndex = 0;
            for (const auto& childData : data["children"]) {
                if (!childData.is_object()) continue;
                const uint64 childPreferred =
                    childData.value("entityId", static_cast<uint64>(0));
                RestoreSerializedObject(scene, childData, newId, childIndex,
                                        childPreferred);
                ++childIndex;
            }
        }
        return newId;
    }

    // ============================================================
    // UndoManager 单例
    // ============================================================
    UndoManager& UndoManager::Get() {
        static UndoManager instance;
        return instance;
    }

    UndoStack& UndoManager::GetSceneStack(const std::string& sceneName) {
        return m_SceneStacks[sceneName];
    }

    void UndoManager::RemoveSceneStack(const std::string& sceneName) {
        m_SceneStacks.erase(sceneName);
    }

    void UndoManager::RecordPropertyChange(GameObject* target,
                                            const std::string& propName,
                                            const nlohmann::json& oldValue,
                                            const nlohmann::json& newValue) {
        auto cmd = std::make_unique<PropertyChangeCommand>(target, propName, oldValue, newValue);
        auto& mgr = Get();
        if (!mgr.m_ActiveScene.empty())
            mgr.m_SceneStacks[mgr.m_ActiveScene].PushCommand(std::move(cmd));
        else
            mgr.m_GlobalStack.PushCommand(std::move(cmd));
    }

    void UndoManager::RecordCreateObject(Scene* scene,
                                          std::shared_ptr<GameObject> object,
                                          GameObject* parent) {
        auto cmd = std::make_unique<CreateGameObjectCommand>(scene, object, parent);
        auto& mgr = Get();
        mgr.m_GlobalStack.PushCommand(std::move(cmd));
    }

    void UndoManager::RecordDeleteObject(Scene* scene, GameObject* object) {
        auto cmd = std::make_unique<DeleteGameObjectCommand>(scene, object);
        auto& mgr = Get();
        mgr.m_GlobalStack.PushCommand(std::move(cmd));
    }

    void UndoManager::RecordAddComponent(GameObject* target,
                                          const std::string& componentType,
                                          const nlohmann::json& componentData) {
        auto cmd = std::make_unique<AddComponentCommand>(target, componentType, componentData);
        auto& mgr = Get();
        mgr.m_GlobalStack.PushCommand(std::move(cmd));
    }

    void UndoManager::RecordRemoveComponent(GameObject* target,
                                             size_t componentTypeId,
                                             const std::string& componentTypeName,
                                             const nlohmann::json& componentData) {
        auto cmd = std::make_unique<RemoveComponentCommand>(target, componentTypeId,
                                                             componentTypeName, componentData);
        auto& mgr = Get();
        mgr.m_GlobalStack.PushCommand(std::move(cmd));
    }

    void UndoManager::OpenGroup(const std::string& label) {
        Get().m_GlobalStack.OpenGroup(label);
    }

    void UndoManager::CloseGroup() {
        Get().m_GlobalStack.CloseGroup();
    }

    bool UndoManager::IsInGroup() {
        return Get().m_GlobalStack.IsInGroup();
    }

    // ============================================================
    // PropertyChangeCommand
    // ============================================================
    PropertyChangeCommand::PropertyChangeCommand(GameObject* target,
                                                  std::string propertyName,
                                                  nlohmann::json oldValue,
                                                  nlohmann::json newValue)
        : m_ObjectID(target ? target->GetID() : 0)
        , m_ObjectName(target ? target->GetName() : "Unknown")
        , m_PropertyName(std::move(propertyName))
        , m_OldValue(std::move(oldValue))
        , m_NewValue(std::move(newValue)) {}

    const char* PropertyChangeCommand::GetDescription() const {
        static std::string desc;
        desc = "Modify " + m_ObjectName + "." + m_PropertyName;
        return desc.c_str();
    }

    GameObject* PropertyChangeCommand::FindTarget() const {
        // GP1-DX S4b：经宿主注入的解析回调把持久 ID 解析回活指针
        // （此前为返回 nullptr 的桩，命令永不生效）
        return UndoManager::Get().ResolveObject(m_ObjectID);
    }

    void PropertyChangeCommand::Execute() {
        auto* obj = FindTarget();
        if (!obj) {
            Log::Info("[Undo] Cannot execute PropertyChange: object {} not found", m_ObjectID);
            return;
        }
        ApplyObjectSnapshot(obj, m_NewValue);
        Log::Info("[Undo] Execute: {}.{}", m_ObjectName, m_PropertyName);
    }

    void PropertyChangeCommand::Undo() {
        auto* obj = FindTarget();
        if (!obj) {
            Log::Info("[Undo] Cannot undo PropertyChange: object {} not found", m_ObjectID);
            return;
        }
        ApplyObjectSnapshot(obj, m_OldValue);
        Log::Info("[Undo] Undo: {}.{}", m_ObjectName, m_PropertyName);
    }

    bool PropertyChangeCommand::TryMerge(const UndoCommand* previous) {
        auto* prev = dynamic_cast<const PropertyChangeCommand*>(previous);
        if (!prev) return false;

        // 同一对象的同一属性可以合并
        if (prev->m_ObjectID == m_ObjectID && prev->m_PropertyName == m_PropertyName) {
            // 保留最旧的旧值和最新的新值
            m_OldValue = prev->m_OldValue;
            return true;
        }
        return false;
    }

    std::vector<uint64> PropertyChangeCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // TransformChangeCommand（多对象变换；gizmo 拖拽一次入栈）
    // ============================================================
    TransformChangeCommand::TransformChangeCommand(std::vector<Entry> entries)
        : m_Entries(std::move(entries)) {}

    TransformChangeCommand::Entry TransformChangeCommand::Capture(GameObject& object) {
        Entry entry;
        entry.objectID = object.GetID();
        entry.objectName = object.GetName();
        auto& xf = object.GetTransform();
        const Vec3 pos = xf.GetPosition();
        const Vec3 rot = xf.GetRotationEuler();
        const Vec3 scale = xf.GetScale();
        entry.oldValue = {
            {"name", entry.objectName},
            {"position", {pos.x, pos.y, pos.z}},
            {"rotation", {rot.x, rot.y, rot.z}},
            {"scale", {scale.x, scale.y, scale.z}}};
        entry.newValue = entry.oldValue;
        return entry;
    }

    const char* TransformChangeCommand::GetDescription() const {
        static std::string desc;
        desc = "Transform " + std::to_string(m_Entries.size()) +
               (m_Entries.size() == 1 ? " object" : " objects");
        return desc.c_str();
    }

    void TransformChangeCommand::Apply(bool toNew) {
        auto& manager = UndoManager::Get();
        for (const Entry& entry : m_Entries) {
            GameObject* obj = manager.ResolveObject(entry.objectID);
            if (!obj) {
                Log::Info("[Undo] Cannot apply transform change: object {} not found",
                          entry.objectID);
                continue;
            }
            ApplyObjectSnapshot(obj, toNew ? entry.newValue : entry.oldValue);
        }
    }

    void TransformChangeCommand::Execute() { Apply(true); }
    void TransformChangeCommand::Undo() { Apply(false); }

    std::vector<uint64> TransformChangeCommand::GetAffectedObjectIDs() const {
        std::vector<uint64> ids;
        ids.reserve(m_Entries.size());
        for (const Entry& entry : m_Entries) ids.push_back(entry.objectID);
        return ids;
    }

    // ============================================================
    // MeshGeometryChangeCommand (9.336)
    // ============================================================
    MeshGeometryChangeCommand::MeshGeometryChangeCommand(
        uint64 objectID, std::string objectName, MeshGeometryData before,
        MeshGeometryData after)
        : m_ObjectID(objectID)
        , m_ObjectName(std::move(objectName))
        , m_Before(std::move(before))
        , m_After(std::move(after)) {}

    const char* MeshGeometryChangeCommand::GetDescription() const {
        static std::string desc;
        desc = "Edit Mesh " + m_ObjectName;
        return desc.c_str();
    }

    void MeshGeometryChangeCommand::Apply(const MeshGeometryData& data) {
        GameObject* object = UndoManager::Get().ResolveObject(m_ObjectID);
        if (!object) return;
        auto* meshComp = object->GetComponent<MeshComponent>();
        auto mesh = meshComp ? meshComp->GetMesh() : nullptr;
        if (!mesh) return;
        RestoreMeshGeometry(*mesh, data);
    }

    void MeshGeometryChangeCommand::Execute() { Apply(m_After); }
    void MeshGeometryChangeCommand::Undo() { Apply(m_Before); }

    std::vector<uint64> MeshGeometryChangeCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // CreateGameObjectCommand
    // ============================================================
    CreateGameObjectCommand::CreateGameObjectCommand(Scene* scene,
                                                      std::shared_ptr<GameObject> object,
                                                      GameObject* parent)
        : m_Scene(scene)
        , m_ObjectID(object ? object->GetID() : 0)
        , m_ObjectName(object ? object->GetName() : "Unknown")
        // Prefer the object's own parent: callers commonly pass none
        // even when the object is already parented in the scene.
        , m_ParentID(object && object->GetParent()
                         ? object->GetParent()->GetSceneEntityId()
                         : (parent ? parent->GetSceneEntityId() : 0))
        , m_EntityId(object ? object->GetSceneEntityId() : 0) {
        if (object) {
            // 序列化对象基本信息、变换与契约组件用于撤销/重做重建
            m_SerializedData = SerializeGameObjectNode(*object, false);
        }
    }

    const char* CreateGameObjectCommand::GetDescription() const {
        static std::string desc;
        desc = "Create " + m_ObjectName;
        return desc.c_str();
    }

    void CreateGameObjectCommand::Execute() {
        if (!m_Scene) return;
        Log::Info("[Undo] Execute: Create {}", m_ObjectName);
        // 从序列化数据重建对象（含契约组件；重做产生的新 ID 被记录，
        // 以便再次撤销时删对的实体）
        m_RestoredID = RestoreSerializedObject(m_Scene, m_SerializedData,
                                              m_ParentID, -1, m_EntityId);
    }

    void CreateGameObjectCommand::Undo() {
        if (!m_Scene) return;
        Log::Info("[Undo] Undo: Create {}", m_ObjectName);
        // 重做后撤销：删重做新建的实体；否则删最初的实体。
        const uint64 target = m_RestoredID != 0 ? m_RestoredID : m_EntityId;
        auto* obj = m_Scene->FindByEntityId(target);
        if (obj) m_Scene->RemoveObject(obj);
        m_RestoredID = 0;
    }

    std::vector<uint64> CreateGameObjectCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // DeleteGameObjectCommand
    // ============================================================
    DeleteGameObjectCommand::DeleteGameObjectCommand(Scene* scene, GameObject* object)
        : m_Scene(scene)
        , m_ObjectID(object ? object->GetID() : 0)
        , m_ObjectName(object ? object->GetName() : "Unknown")
        , m_EntityId(object ? object->GetSceneEntityId() : 0) {
        if (object) {
            // 删除整棵子树：序列化变换/组件/实体 ID 与所有后代节点
            m_SerializedData = SerializeGameObjectNode(*object, true);
            // Scene entity ID (not the component-level GameObject ID):
            // restoration reparents through Scene::SetEntityParent.
            m_ParentID = object->GetParent()
                             ? object->GetParent()->GetSceneEntityId()
                             : 0;

            // 记录在父级子对象列表（或无父级时的场景根列表）中的索引
            if (object->GetParent()) {
                const auto& siblings = object->GetParent()->GetChildren();
                for (size_t i = 0; i < siblings.size(); ++i) {
                    if (siblings[i].get() == object) {
                        m_SiblingIndex = static_cast<int>(i);
                        break;
                    }
                }
            } else if (scene) {
                const auto& roots = scene->GetObjects();
                for (size_t i = 0; i < roots.size(); ++i) {
                    if (roots[i].get() == object) {
                        m_SiblingIndex = static_cast<int>(i);
                        break;
                    }
                }
            }
        }
    }

    const char* DeleteGameObjectCommand::GetDescription() const {
        static std::string desc;
        desc = "Delete " + m_ObjectName;
        return desc.c_str();
    }

    void DeleteGameObjectCommand::Execute() {
        if (!m_Scene) return;
        Log::Info("[Undo] Execute: Delete {}", m_ObjectName);
        // 撤销后重做的对象是新 ID：优先删它，否则删最初的实体。
        // 场景实体 ID 用 FindByEntityId（FindByID 是组件级 ID）。
        const uint64 target = m_RestoredID != 0 ? m_RestoredID : m_EntityId;
        auto* obj = m_Scene->FindByEntityId(target);
        if (obj) m_Scene->RemoveObject(obj);
        m_RestoredID = 0;
    }

    void DeleteGameObjectCommand::Undo() {
        if (!m_Scene) return;
        Log::Info("[Undo] Undo: Delete {}", m_ObjectName);
        // 无损重建（9.589）：变换、契约组件、启用状态、父级、兄弟索引
        // 以及整棵后代子树。
        m_RestoredID = RestoreSerializedObject(m_Scene, m_SerializedData,
                                              m_ParentID, m_SiblingIndex,
                                              m_EntityId);
    }

    std::vector<uint64> DeleteGameObjectCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // ReparentObjectCommand (9.590)
    // ============================================================
    ReparentObjectCommand::ReparentObjectCommand(
        Scene* scene, uint64 entityId, uint64 oldParentId, int oldIndex,
        uint64 newParentId, int newIndex)
        : m_Scene(scene)
        , m_EntityId(entityId)
        , m_OldParentId(oldParentId)
        , m_NewParentId(newParentId)
        , m_OldIndex(oldIndex)
        , m_NewIndex(newIndex) {}

    const char* ReparentObjectCommand::GetDescription() const {
        return "Reparent Object";
    }

    bool ReparentObjectCommand::Apply(uint64 parentId, int index) {
        if (!m_Scene || m_EntityId == 0) return false;
        if (!m_Scene->FindByEntityId(m_EntityId)) return false;
        std::string error;
        if (!m_Scene->SetEntityParent(m_EntityId, parentId,
                                      ReparentMode::KeepLocal, &error)) {
            Log::Info("[Undo] Reparent failed: {}", error);
            return false;
        }
        if (index >= 0) {
            (void)m_Scene->SetEntitySiblingIndex(m_EntityId, index, &error);
        }
        return true;
    }

    void ReparentObjectCommand::Execute() { Apply(m_NewParentId, m_NewIndex); }
    void ReparentObjectCommand::Undo() { Apply(m_OldParentId, m_OldIndex); }

    std::vector<uint64> ReparentObjectCommand::GetAffectedObjectIDs() const {
        return {m_EntityId};
    }

    // ============================================================
    // AddComponentCommand
    // ============================================================
    AddComponentCommand::AddComponentCommand(GameObject* target,
                                              const std::string& componentType,
                                              nlohmann::json componentData)
        : m_ObjectID(target ? target->GetID() : 0)
        , m_ComponentType(componentType)
        , m_ComponentData(std::move(componentData))
        , m_ComponentTypeId(std::hash<std::string>{}(componentType)) {}

    const char* AddComponentCommand::GetDescription() const {
        static std::string desc;
        desc = "Add " + m_ComponentType;
        return desc.c_str();
    }

    void AddComponentCommand::Execute() {
        GameObject* target = UndoManager::Get().ResolveObject(m_ObjectID);
        if (!target) {
            Log::Info("[Undo] Cannot execute AddComponent: object {} not found",
                      m_ObjectID);
            return;
        }
        if (AttachUndoComponent(target, m_ComponentType, m_ComponentData)) {
            Log::Info("[Undo] Execute: Add {} to object {}", m_ComponentType,
                      m_ObjectID);
        }
    }

    void AddComponentCommand::Undo() {
        GameObject* target = UndoManager::Get().ResolveObject(m_ObjectID);
        if (!target) {
            Log::Info("[Undo] Cannot undo AddComponent: object {} not found",
                      m_ObjectID);
            return;
        }
        if (!target->GetComponentByName(m_ComponentType)) return;
        if (target->RemoveComponentByName(m_ComponentType)) {
            Log::Info("[Undo] Undo: Add {} to object {}", m_ComponentType,
                      m_ObjectID);
        }
    }

    std::vector<uint64> AddComponentCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // RemoveComponentCommand
    // ============================================================
    RemoveComponentCommand::RemoveComponentCommand(GameObject* target,
                                                    size_t componentTypeId,
                                                    const std::string& componentTypeName,
                                                    nlohmann::json componentData)
        : m_ObjectID(target ? target->GetID() : 0)
        , m_ComponentTypeId(componentTypeId)
        , m_ComponentTypeName(componentTypeName)
        , m_ComponentData(std::move(componentData)) {}

    const char* RemoveComponentCommand::GetDescription() const {
        static std::string desc;
        desc = "Remove " + m_ComponentTypeName;
        return desc.c_str();
    }

    void RemoveComponentCommand::Execute() {
        GameObject* target = UndoManager::Get().ResolveObject(m_ObjectID);
        if (!target) {
            Log::Info("[Undo] Cannot execute RemoveComponent: object {} not found",
                      m_ObjectID);
            return;
        }
        if (m_ComponentTypeName.empty()) {
            Log::Warn("[Undo] RemoveComponent missing stable type name");
            return;
        }
        if (target->RemoveComponentByName(m_ComponentTypeName)) {
            Log::Info("[Undo] Execute: Remove {} from object {}",
                      m_ComponentTypeName, m_ObjectID);
        } else {
            Log::Warn("[Undo] RemoveComponent: {} not found on object {}",
                      m_ComponentTypeName, m_ObjectID);
        }
    }

    void RemoveComponentCommand::Undo() {
        GameObject* target = UndoManager::Get().ResolveObject(m_ObjectID);
        if (!target) {
            Log::Info("[Undo] Cannot undo RemoveComponent: object {} not found",
                      m_ObjectID);
            return;
        }
        if (AttachUndoComponent(target, m_ComponentTypeName, m_ComponentData)) {
            Log::Info("[Undo] Undo: Remove {} from object {}", m_ComponentTypeName,
                      m_ObjectID);
        }
    }

    std::vector<uint64> RemoveComponentCommand::GetAffectedObjectIDs() const {
        return {m_ObjectID};
    }

    // ============================================================
    // SnapshotCommand
    // ============================================================
    SnapshotCommand::SnapshotCommand(const std::string& description,
                                      std::function<void()> applySnapshot)
        : m_Description(description) {
        // applySnapshot 参数保留用于兼容
        (void)applySnapshot;
    }

    void SnapshotCommand::SetBeforeSnapshot(nlohmann::json before) {
        m_BeforeSnapshot = std::move(before);
    }

    void SnapshotCommand::SetAfterSnapshot(nlohmann::json after) {
        m_AfterSnapshot = std::move(after);
    }

    void SnapshotCommand::SetApplyCallback(
        std::function<void(const nlohmann::json&)> cb) {
        m_ApplyCallback = std::move(cb);
    }

    const char* SnapshotCommand::GetDescription() const {
        return m_Description.c_str();
    }

    void SnapshotCommand::Execute() {
        if (m_ApplyCallback && !m_AfterSnapshot.is_null())
            m_ApplyCallback(m_AfterSnapshot);
    }

    void SnapshotCommand::Undo() {
        if (m_ApplyCallback && !m_BeforeSnapshot.is_null())
            m_ApplyCallback(m_BeforeSnapshot);
    }

    namespace {
        /// Executes grouped child commands in order and undoes them in
        /// reverse order as a single undo step.
        class CompoundUndoCommand : public UndoCommand {
        public:
            CompoundUndoCommand(std::string description,
                                std::vector<std::unique_ptr<UndoCommand>> children)
                : m_Description(std::move(description)),
                  m_Children(std::move(children)) {}

            const char* GetDescription() const override {
                return m_Description.c_str();
            }

            void Execute() override {
                for (auto& child : m_Children) {
                    if (child) child->Execute();
                }
            }

            void Undo() override {
                for (size_t i = m_Children.size(); i-- > 0;) {
                    if (m_Children[i]) m_Children[i]->Undo();
                }
            }

            std::vector<uint64> GetAffectedObjectIDs() const override {
                std::vector<uint64> result;
                for (const auto& child : m_Children) {
                    if (!child) continue;
                    const auto ids = child->GetAffectedObjectIDs();
                    for (uint64 id : ids) {
                        if (std::find(result.begin(), result.end(), id) ==
                            result.end())
                            result.push_back(id);
                    }
                }
                return result;
            }

        private:
            std::string m_Description;
            std::vector<std::unique_ptr<UndoCommand>> m_Children;
        };
    } // namespace

    // ============================================================
    // UndoStack
    // ============================================================
    void UndoStack::PushCommand(std::unique_ptr<UndoCommand> command) {
        if (!command) return;

        if (m_GroupLevel > 0) {
            // 在动作组内：先尝试合并，否则加入组。TryMerge 把旧命令的
            // 旧值并入新命令（保留最新新值），因此合并成功后要用新命令
            // 替换组尾，而不是丢弃新命令。
            if (!m_GroupCommands.empty()) {
                auto& last = m_GroupCommands.back();
                if (command->TryMerge(last.get())) {
                    last = std::move(command);
                    return;
                }
            }
            m_GroupCommands.push_back(std::move(command));
            return;
        }

        PushInternal(std::move(command));
    }

    void UndoStack::PushInternal(std::unique_ptr<UndoCommand> command) {
        // 尝试与栈顶合并。PropertyChangeCommand::TryMerge 在新命令上保留
        // 最旧旧值 + 最新新值，所以必须用合并后的新命令替换栈顶；否则
        // 最新修改会被直接丢弃。任何新操作同样会清空重做栈。
        if (!m_UndoStack.empty()) {
            auto& last = m_UndoStack.back();
            if (command->TryMerge(last.get())) {
                last = std::move(command);
                m_RedoStack.clear();
                m_Dirty = true;
                if (m_DirtyCallback)
                    m_DirtyCallback(last->GetAffectedObjectIDs());
                return;
            }
        }

        m_UndoStack.push_back(std::move(command));
        m_Dirty = true;

        // 清空重做栈（新操作使重做失效）
        m_RedoStack.clear();

        // 容量限制
        if (m_UndoStack.size() > m_MaxCommands) {
            m_UndoStack.erase(m_UndoStack.begin());
        }

        // 触发脏标记回调
        if (m_DirtyCallback && !m_UndoStack.empty()) {
            auto affected = m_UndoStack.back()->GetAffectedObjectIDs();
            m_DirtyCallback(affected);
        }
    }

    bool UndoStack::Undo() {
        if (m_UndoStack.empty()) return false;

        // 执行撤销
        auto& cmd = m_UndoStack.back();
        cmd->Undo();

        // 移动到重做栈
        m_RedoStack.push_back(std::move(cmd));
        m_UndoStack.pop_back();
        m_Dirty = true;

        Log::Info("[Undo] Undo performed. Stack: {}/{}", m_UndoStack.size(), m_RedoStack.size());
        return true;
    }

    bool UndoStack::Redo() {
        if (m_RedoStack.empty()) return false;

        auto& cmd = m_RedoStack.back();
        cmd->Execute();

        m_UndoStack.push_back(std::move(cmd));
        m_RedoStack.pop_back();
        m_Dirty = true;

        Log::Info("[Undo] Redo performed. Stack: {}/{}", m_UndoStack.size(), m_RedoStack.size());
        return true;
    }

    void UndoStack::Clear() {
        m_UndoStack.clear();
        m_RedoStack.clear();
        m_Dirty = false;
        m_GroupCommands.clear();
        m_GroupLevel = 0;
    }

    void UndoStack::OpenGroup(const std::string& groupLabel) {
        if (m_GroupLevel == 0) {
            m_GroupLabel = groupLabel;
            m_GroupCommands.clear();
        }
        m_GroupLevel++;
    }

    void UndoStack::CloseGroup() {
        if (m_GroupLevel <= 0) return;

        m_GroupLevel--;
        if (m_GroupLevel == 0) {
            if (!m_GroupCommands.empty()) {
                auto compound = std::make_unique<CompoundUndoCommand>(
                    m_GroupLabel, std::move(m_GroupCommands));
                m_GroupCommands.clear();
                PushInternal(std::move(compound));
            }
            m_GroupLabel.clear();
        }
    }

    std::string UndoStack::GetUndoDescription() const {
        if (m_UndoStack.empty()) return "";
        return m_UndoStack.back()->GetDescription();
    }

    std::string UndoStack::GetRedoDescription() const {
        if (m_RedoStack.empty()) return "";
        return m_RedoStack.back()->GetDescription();
    }

} // namespace Engine