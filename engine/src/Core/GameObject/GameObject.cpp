#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/ComponentRegistry_Go.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/Physics/PhysicsComponent.h"
#include "Engine/Core/RHI/IRenderQueue.h"
#include "Engine/Core/Renderer/SpriteBatch.h"
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace Engine {


    GameObject::GameObject()
        : m_ID(GetNextID()), m_Name("GameObject") {
        m_Transform.SetOwner(this);
    }

    GameObject::GameObject(std::string name)
        : m_ID(GetNextID()), m_Name(std::move(name)) {
        m_Transform.SetOwner(this);
    }

    GameObject::~GameObject() {
        m_BeingDestroyed = true;
        // 通知所有组件销毁（含生命周期监听器：先通知再销毁，Adapter 可干净 Unbind）
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            NotifyComponentLifecycle(*comp, false);
            comp->OnDestroy();
        }
        m_Components.clear();
        m_ComponentLifecycleListeners.clear();
        // 递归销毁子对象
        m_Children.clear();
    }

    void GameObject::OnCreate() {
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            if (comp->IsEnabled())
                comp->OnCreate();
        }
    }

    void GameObject::OnDestroy() {
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            if (comp->IsEnabled())
                comp->OnDestroy();
        }
    }

    // ════════════════════════════════════════════
    // 组件生命周期监听（F2-B4 Integration Hook）
    // ════════════════════════════════════════════

    uint32 GameObject::AddComponentLifecycleListener(ComponentLifecycleCallback cb) {
        const uint32 id = m_NextListenerId++;
        m_ComponentLifecycleListeners.emplace_back(id, std::move(cb));
        return id;
    }

    void GameObject::RemoveComponentLifecycleListener(uint32 listenerId) {
        for (auto it = m_ComponentLifecycleListeners.begin();
             it != m_ComponentLifecycleListeners.end(); ++it) {
            if (it->first == listenerId) {
                m_ComponentLifecycleListeners.erase(it);
                return;
            }
        }
    }

    void GameObject::NotifyComponentLifecycle(Component& comp, bool attached) {
        if (m_ComponentLifecycleListeners.empty()) return;
        // 副本迭代：监听器回调内可能增删监听器（如 UnobserveGameObject）
        const auto listeners = m_ComponentLifecycleListeners;
        for (const auto& [id, cb] : listeners) {
            (void)id;
            cb(comp, attached);
        }
    }

    bool GameObject::IsActiveInHierarchy() const {
        if (!m_Active) return false;
        if (m_Parent)  return m_Parent->IsActiveInHierarchy();
        return true;
    }

    void GameObject::SetParent(GameObject* parent) {
        if (m_Parent == parent) return;
        if (parent == this) return;
        for (GameObject* p = parent; p; p = p->m_Parent)
            if (p == this) return;

        // 从旧父级移除
        if (m_Parent) {
            auto& siblings = m_Parent->m_Children;
            auto it = std::remove_if(siblings.begin(), siblings.end(),
                [this](const std::shared_ptr<GameObject>& c) {
                    return c.get() == this;
                });
            if (it != siblings.end())
                siblings.erase(it, siblings.end());
        }

        m_Parent = parent;

        if (m_Parent) {
            // 设置变换层级
            m_Transform.SetParent(&m_Parent->m_Transform);
        } else {
            m_Transform.SetParent(nullptr);
        }
    }

    void GameObject::MarkTransformDirtyRecursive() {
        m_Transform.MarkDirtyOnly();
        for (const auto& child : m_Children)
            if (child) child->MarkTransformDirtyRecursive();
    }

    void GameObject::AddChild(std::shared_ptr<GameObject> child) {
        if (!child) return;

        // 如果已经存在，先移除旧引用
        auto it = std::find(m_Children.begin(), m_Children.end(), child);
        if (it != m_Children.end()) return;

        child->SetParent(this);
        m_Children.push_back(std::move(child));
    }

    bool GameObject::MoveChildToIndex(GameObject* child, size_t index) {
    if (!child) return false;
    const size_t count = m_Children.size();
    auto it = std::find_if(m_Children.begin(), m_Children.end(),
                           [child](const std::shared_ptr<GameObject>& item) {
                               return item.get() == child;
                           });
    if (it == m_Children.end()) return false;
    if (index > count) index = count;
    if (index > 0 && index >= count) index = count - 1;
    auto owned = *it;
    m_Children.erase(it);
    if (index > m_Children.size()) index = m_Children.size();
    m_Children.insert(m_Children.begin() + static_cast<std::ptrdiff_t>(index), owned);
    return true;
}
bool GameObject::RemoveChild(GameObject* child) {
        if (!child) return false;

        auto it = std::find_if(m_Children.begin(), m_Children.end(),
            [child](const std::shared_ptr<GameObject>& c) {
                return c.get() == child;
            });

        if (it == m_Children.end()) return false;

        // 先持有引用再 erase：SetParent 会扫描旧父级 children，
        // 若先 SetParent 后 erase，迭代器已被内部移除失效（双重删除）。
        std::shared_ptr<GameObject> owned = *it;
        m_Children.erase(it);
        child->SetParent(nullptr);
        return true;
    }

    GameObject* GameObject::FindChild(const std::string& name) {
        for (auto& child : m_Children) {
            if (child->GetName() == name)
                return child.get();
        }
        return nullptr;
    }

    const GameObject* GameObject::FindChild(const std::string& name) const {
        for (const auto& child : m_Children) {
            if (child->GetName() == name)
                return child.get();
        }
        return nullptr;
    }

    void GameObject::Update(float32 dt) {
        if (!m_Active) return;

        // 更新所有已启用的组件
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            if (comp->IsEnabled())
                comp->OnUpdate(dt);
        }

        // 递归更新所有子对象
        for (auto& child : m_Children) {
            child->Update(dt);
        }
    }

    void GameObject::CollectRenderCommands(IRenderQueue& queue) {
        if (!m_Active) return;

        // 收集所有组件的渲染命令
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            if (comp->IsEnabled())
                comp->CollectRenderCommands(queue);
        }
    }

    void GameObject::SubmitSprite(ISpriteBatch& batch) {
        if (!m_Active) return;

        // 遍历组件，让每个 SpriteComponent 提交
        for (auto& [hash, comp] : m_Components) {
            (void)hash;
            if (!comp->IsEnabled()) continue;

            // dynamic_cast 检查是否是 SpriteComponent
            auto* sprite = dynamic_cast<SpriteComponent*>(comp.get());
            if (sprite && sprite->IsVisible()) {
                const float32* worldData = m_Transform.GetWorldMatrixData();
                SpriteData data = sprite->ToSpriteData(worldData);
                batch.Draw(data);
            }
        }
    }

    // ============================================================
    // 便捷方法：SpriteComponent
    // ============================================================

    SpriteComponent& GameObject::GetSprite() {
        auto* existing = GetComponent<SpriteComponent>();
        if (existing) return *existing;
        return *AddComponent<SpriteComponent>();
    }

    const SpriteComponent* GameObject::GetSprite() const {
        return GetComponent<SpriteComponent>();
    }

    bool GameObject::HasSprite() const noexcept {
        auto* sprite = GetComponent<SpriteComponent>();
        return sprite != nullptr && (sprite->HasTexture() || sprite->IsVisible());
    }

    // ============================================================
    // 便捷方法：PhysicsComponent
    // ============================================================

    PhysicsComponent& GameObject::GetPhysics() {
        auto* existing = GetComponent<PhysicsComponent>();
        if (existing) return *existing;
        return *AddComponent<PhysicsComponent>();
    }

    const PhysicsComponent* GameObject::GetPhysics() const {
        return GetComponent<PhysicsComponent>();
    }

    bool GameObject::HasPhysics() const noexcept {
        auto* physics = GetComponent<PhysicsComponent>();
        return physics != nullptr && physics->HasBody();
    }

    // ══════════════════════════════════════════════════════
    // Component Contract（F1-A）：按稳定类型名操作组件
    // ══════════════════════════════════════════════════════

    Component* GameObject::Attach(std::shared_ptr<Component> comp) {
        if (!comp) return nullptr;
        const size_t hash = typeid(*comp).hash_code();
        auto it = m_Components.find(hash);
        if (it != m_Components.end())
            return it->second.get();          // 单实例语义：返回既有
        comp->m_Owner = this;
        if (comp->IsEnabled()) comp->OnCreate();
        Component* raw = comp.get();
        m_Components[hash] = std::move(comp);
        NotifyComponentLifecycle(*raw, true);
        return raw;
    }

    Component* GameObject::AddComponentByName(const std::string& typeName) {
        auto comp = ComponentRegistryGo::Create(typeName);
        if (!comp) return nullptr;
        return Attach(std::move(comp));
    }

    Component* GameObject::GetComponentByName(const std::string& typeName) const {
        for (const auto& [hash, comp] : m_Components) {
            (void)hash;
            const char* tn = comp->GetComponentTypeName();
            if (tn && typeName == tn) return comp.get();
        }
        return nullptr;
    }

    bool GameObject::HasComponentByName(const std::string& typeName) const {
        return GetComponentByName(typeName) != nullptr;
    }

    bool GameObject::RemoveComponentByName(const std::string& typeName) {
        for (auto it = m_Components.begin(); it != m_Components.end(); ++it) {
            const char* tn = it->second->GetComponentTypeName();
            if (tn && typeName == tn) {
                NotifyComponentLifecycle(*it->second, false);
                it->second->OnDestroy();
                m_Components.erase(it);
                return true;
            }
        }
        return false;
    }

} // namespace Engine
