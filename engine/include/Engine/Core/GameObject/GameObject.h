#pragma once

#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/GameObject/TransformComponent.h"
#include "Engine/Core/RHI/IRenderable.h"
#include "Engine/Core/RHI/RenderCommand.h"
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include <typeinfo>

namespace Engine {

    class SpriteComponent;
    class PhysicsComponent;
    class ISpriteBatch;
    class Shader;
    class IRenderQueue;


class GameObject : public IRenderable {
    public:
        /** 全局自增 ID 生成器 */
        static uint32 GetNextID() { static uint32 s_NextID = 1; return s_NextID++; }

        GameObject();
        explicit GameObject(std::string name);
        virtual ~GameObject();
        virtual void OnCreate();

        virtual void Update(float32 dt);

        virtual void Render() {}

        virtual void OnDestroy();

        // ============================================================
        // 动态组件管理（结构化组件模型的核心 API）
        // ============================================================

        /**
         * @brief 添加组件到对象上
         * @tparam T 组件类型（必须继承自 Component）
         * @param args 构造参数
         * @return 组件指针（若已存在同类型组件则返回已存在的）
         *
         * 使用示例：
         * @code
         *   obj->AddComponent<SpriteComponent>(texture);
         *   obj->AddComponent<PhysicsComponent>()->CreateBody(world, def);
         * @endcode
         */
        template<typename T, typename... Args>
        T* AddComponent(Args&&... args) {
            static_assert(std::is_base_of_v<Component, T>,
                          "T must derive from Component");
            const size_t hash = typeid(T).hash_code();

            // 如果已存在同类型组件，返回当前实例
            auto it = m_Components.find(hash);
            if (it != m_Components.end())
                return static_cast<T*>(it->second.get());

            // 创建新组件
            auto ptr = std::make_shared<T>(std::forward<Args>(args)...);
            T* raw = ptr.get();

            // 设置组件所属对象
            raw->m_Owner = this;
            raw->OnCreate();

            m_Components[hash] = std::move(ptr);
            NotifyComponentLifecycle(*raw, true);
            return raw;
        }

        /**
         * @brief 获取已挂载的组件
         * @tparam T 组件类型
         * @return 组件指针，若不存在则返回 nullptr
         */
        template<typename T>
        T* GetComponent() {
            static_assert(std::is_base_of_v<Component, T>,
                          "T must derive from Component");
            auto it = m_Components.find(typeid(T).hash_code());
            if (it != m_Components.end())
                return static_cast<T*>(it->second.get());
            return nullptr;
        }

        template<typename T>
        const T* GetComponent() const {
            static_assert(std::is_base_of_v<Component, T>,
                          "T must derive from Component");
            auto it = m_Components.find(typeid(T).hash_code());
            if (it != m_Components.end())
                return static_cast<const T*>(it->second.get());
            return nullptr;
        }

        /**
         * @brief 移除已挂载的组件
         * @tparam T 组件类型
         * @return 是否成功移除
         */
        template<typename T>
        bool RemoveComponent() {
            static_assert(std::is_base_of_v<Component, T>,
                          "T must derive from Component");
            auto it = m_Components.find(typeid(T).hash_code());
            if (it != m_Components.end()) {
                NotifyComponentLifecycle(*it->second, false);
                it->second->OnDestroy();
                m_Components.erase(it);
                return true;
            }
            return false;
        }

        /**
         * @brief 检查是否挂载了指定类型的组件
         */
        template<typename T>
        bool HasComponent() const {
            return GetComponent<T>() != nullptr;
        }

        // ── Component Contract（F1-A）：按稳定类型名操作组件 ──

        /**
         * @brief 按稳定契约类型名挂载组件（经 ComponentRegistryGo 工厂创建）。
         *        未知类型返回 nullptr；同类型已存在则返回既有实例（单实例语义）。
         */
        Component* AddComponentByName(const std::string& typeName);

        /** 按稳定契约类型名查询组件；未找到返回 nullptr */
        Component* GetComponentByName(const std::string& typeName) const;

        /** 是否已挂载该稳定契约类型名的组件 */
        bool HasComponentByName(const std::string& typeName) const;

        /** 按稳定契约类型名移除组件（触发 OnDestroy）；未找到返回 false */
        bool RemoveComponentByName(const std::string& typeName);

        /**
         * @brief 挂载一个已构造的组件实例（契约组件还原 / 脚本创建路径）。
         *        同 typeid 已存在则返回既有实例，不入栈新的。设置 owner + OnCreate。
         */
        Component* Attach(std::shared_ptr<Component> comp);

        // ── 组件生命周期监听（F2-B4 Integration Hook）──
        /**
         * 组件生命周期回调：组件成功挂载（attached=true）或即将移除/随 GameObject 销毁
         * （attached=false）时同步触发。默认无监听器（零行为变化）；
         * PhysicsColliderAdapter 借此自动 Bind/Unbind，无需轮询。
         */
        using ComponentLifecycleCallback = std::function<void(Component&, bool attached)>;

        /** 注册组件生命周期监听器，返回监听器 ID（供移除） */
        uint32 AddComponentLifecycleListener(ComponentLifecycleCallback cb);

        /** 按 ID 移除组件生命周期监听器 */
        void RemoveComponentLifecycleListener(uint32 listenerId);

        // ── 组件迭代（供序列化器等外部模块遍历所有组件） ──
        /** 遍历所有已挂载的组件 */
        void ForEachComponent(std::function<void(Component&)> callback) {
            for (auto& [hash, comp] : m_Components) {
                (void)hash;
                if (comp) callback(*comp);
            }
        }
        void ForEachComponent(std::function<void(const Component&)> callback) const {
            for (const auto& [hash, comp] : m_Components) {
                (void)hash;
                if (comp) callback(*comp);
            }
        }

        // ============================================================
        // 便捷方法（向后兼容，旧代码无需改动）
        // ============================================================

        TransformComponent& GetTransform() noexcept { return m_Transform; }
        const TransformComponent& GetTransform() const noexcept { return m_Transform; }

        /**
         * @brief 获取精灵组件（便捷方法，等价于 GetComponent<SpriteComponent>）
         *
         * 若不存在则自动添加并返回默认实例。
         * 此设计确保 ->GetSprite().SetColor(...) 等旧代码无需预先 AddComponent。
         */
        class SpriteComponent& GetSprite();
        const class SpriteComponent* GetSprite() const;
        bool HasSprite() const noexcept;

        /**
         * @brief 获取物理组件（便捷方法，等价于 GetComponent<PhysicsComponent>）
         */
        class PhysicsComponent& GetPhysics();
        const class PhysicsComponent* GetPhysics() const;
        bool HasPhysics() const noexcept;

        // ============================================================
        // 通用属性
        // ============================================================

        void SetName(const std::string& name) { m_Name = name; }
        const std::string& GetName() const noexcept { return m_Name; }

        // ── 唯一标识 ──
        uint32 GetID() const noexcept { return m_ID; }

        uint64 GetSceneEntityId() const noexcept { return m_SceneEntityId; }
        void SetSceneEntityId(uint64 id) noexcept { m_SceneEntityId = id; }

        void MarkTransformDirtyRecursive();

        void SetActive(bool active) { m_Active = active; }
        bool IsActive() const noexcept { return m_Active; }
        bool IsActiveInHierarchy() const;
        /// 析构期间为 true（供 Adapter 在组件 detach 回调中避免重建 body）。
        bool IsBeingDestroyed() const noexcept { return m_BeingDestroyed; }

        // ── 可见性层级（Layer 系统，对应 ViewportConfig::VisibilityMask） ──
        void SetLayer(uint32 layer) { m_Layer = layer; }
        uint32 GetLayer() const noexcept { return m_Layer; }
        void SetLayerMask(uint32 mask) { m_LayerMask = mask; }
        uint32 GetLayerMask() const noexcept { return m_LayerMask; }

        // ── IRenderable ──
        void CollectRenderCommands(IRenderQueue& queue) override;

        // ── 层级 ──
        void SetParent(GameObject* parent);
        GameObject* GetParent() const noexcept { return m_Parent; }

        void AddChild(std::shared_ptr<GameObject> child);
        bool RemoveChild(GameObject* child);
        bool MoveChildToIndex(GameObject* child, size_t index);
        GameObject* FindChild(const std::string& name);
        const GameObject* FindChild(const std::string& name) const;
        const std::vector<std::shared_ptr<GameObject>>& GetChildren() const noexcept {
            return m_Children;
        }

        void SubmitSprite(ISpriteBatch& batch);

    protected:
        uint32 m_ID = 0;              ///< 唯一标识符（用于 Picking 和序列化）
        uint64 m_SceneEntityId = 0;   ///< Persistent Scene Composition identity.
        std::string m_Name;

        TransformComponent  m_Transform;   // 每个 GameObject 都有的内置变换

        uint32 m_Layer = 0;          ///< 渲染层级（0=Default, 1=UI, 2=Effects...）
        uint32 m_LayerMask = 0xFFFFFFFF; ///< 自身可见性掩码（默认全可见）
        bool m_Active = true;
        bool m_BeingDestroyed = false;

        GameObject* m_Parent = nullptr;
        std::vector<std::shared_ptr<GameObject>> m_Children;

        // 动态组件存储（type_index → Component）
        std::unordered_map<size_t, std::shared_ptr<Component>> m_Components;

        // 组件生命周期监听器（F2-B4；默认空，零行为变化）
        std::vector<std::pair<uint32, ComponentLifecycleCallback>> m_ComponentLifecycleListeners;
        uint32 m_NextListenerId = 1;

        /** 同步通知全部监听器（监听器可增删，迭代用副本） */
        void NotifyComponentLifecycle(Component& comp, bool attached);
    };

} // namespace Engine
