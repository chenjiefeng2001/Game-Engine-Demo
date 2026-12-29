/**
 * @file GameplayAPI.cpp
 * @brief Gameplay Vertical Slice 绑定实现（API Contract v2）
 *
 * 链路验证目标：
 *   OS/Input → IScriptInputProvider → Lua(Engine.input.*)
 *   → handle → ScriptSceneBridge → GameObject/TransformComponent
 *
 * 手写 binding（v2 决策：vertical slice 阶段不引入反射/生成器）。
 */

#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/Component.h"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <unordered_map>
#include <cstring>
#include <cmath>
#include <limits>

namespace Engine {
namespace Scripting {
namespace GameplayAPI {

namespace {

    Logger s_Log("GameplayAPI");

    struct BridgeState {
        Scene* scene = nullptr;
        IScriptInputProvider* input = nullptr;
        std::unordered_map<uint32_t, std::shared_ptr<GameObject>> entities;
        uint32_t nextHandle = 1;
        // 组件句柄 → (实体句柄, 稳定类型名)。实体销毁时对应组件句柄随之失效
        // （查找时以实体仍存活为前提）。
        std::unordered_map<uint32_t, std::pair<uint32_t, std::string>> components;
        uint32_t nextComponentHandle = 1;
    };

    BridgeState& Ctx() {
        static BridgeState ctx;
        return ctx;
    }

    // ── Engine.input.is_down(key) -> bool ──
    int L_InputIsDown(lua_State* L) {
        const char* key = luaL_checkstring(L, 1);
        bool down = false;
        if (Ctx().input) down = Ctx().input->IsKeyDown(key);
        lua_pushboolean(L, down ? 1 : 0);
        return 1;
    }

    // ── Engine.entity.find(name) -> handle|nil ──
    int L_EntityFind(lua_State* L) {
        const char* name = luaL_checkstring(L, 1);
        const uint32_t h = HandleFindByName(name);
        if (h == 0) { lua_pushnil(L); return 1; }
        lua_pushinteger(L, static_cast<lua_Integer>(h));
        return 1;
    }

    // ── Engine.entity.spawn(name) -> handle|nil ──
    int L_EntitySpawn(lua_State* L) {
        const char* name = luaL_checkstring(L, 1);
        const uint32_t h = HandleSpawn(name);
        if (h == 0) { lua_pushnil(L); return 1; }
        lua_pushinteger(L, static_cast<lua_Integer>(h));
        return 1;
    }

    // ── Engine.entity.destroy(handle) -> bool ──
    int L_EntityDestroy(lua_State* L) {
        const auto h = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        lua_pushboolean(L, HandleDestroy(h) ? 1 : 0);
        return 1;
    }

    // ── Engine.transform.get_position(h) -> x,y,z | nil ──
    int L_TransformGetPosition(lua_State* L) {
        const auto h = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        float x, y, z;
        if (!HandleGetPosition(h, x, y, z)) { lua_pushnil(L); return 1; }
        lua_pushnumber(L, x); lua_pushnumber(L, y); lua_pushnumber(L, z);
        return 3;
    }

    // ── Engine.transform.set_position(h,x,y,z) -> bool ──
    int L_TransformSetPosition(lua_State* L) {
        const auto h  = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        lua_pushboolean(L, HandleSetPosition(h, x, y, z) ? 1 : 0);
        return 1;
    }

    // ── Engine.transform.translate(h,dx,dy,dz) -> bool ──
    int L_TransformTranslate(lua_State* L) {
        const auto h  = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const float dx = static_cast<float>(luaL_checknumber(L, 2));
        const float dy = static_cast<float>(luaL_checknumber(L, 3));
        const float dz = static_cast<float>(luaL_checknumber(L, 4));
        lua_pushboolean(L, HandleTranslate(h, dx, dy, dz) ? 1 : 0);
        return 1;
    }

    // ── Engine.transform.get_rotation(h) -> x,y,z (degrees) | nil ──
    int L_TransformGetRotation(lua_State* L) {
        const auto h = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        float x, y, z;
        if (!HandleGetRotation(h, x, y, z)) { lua_pushnil(L); return 1; }
        lua_pushnumber(L, x); lua_pushnumber(L, y); lua_pushnumber(L, z);
        return 3;
    }

    // ── Engine.transform.set_rotation(h,x,y,z) -> bool (degrees) ──
    int L_TransformSetRotation(lua_State* L) {
        const auto h  = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        lua_pushboolean(L, HandleSetRotation(h, x, y, z) ? 1 : 0);
        return 1;
    }

    // ── Engine.transform.get_scale(h) -> x,y,z | nil ──
    int L_TransformGetScale(lua_State* L) {
        const auto h = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        float x, y, z;
        if (!HandleGetScale(h, x, y, z)) { lua_pushnil(L); return 1; }
        lua_pushnumber(L, x); lua_pushnumber(L, y); lua_pushnumber(L, z);
        return 3;
    }

    // ── Engine.transform.set_scale(h,x,y,z) -> bool ──
    int L_TransformSetScale(lua_State* L) {
        const auto h  = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        lua_pushboolean(L, HandleSetScale(h, x, y, z) ? 1 : 0);
        return 1;
    }

    // ── Component Contract（F1-E）：Engine.component.* 通用组件 API ──
    //   不堆 Engine.camera.* 特化；组件经稳定类型名 + 反射属性读写。

    /// 解析组件句柄：返回实体 GameObject*（仍存活）与组件指针分别写回。
    static bool ResolveComponent(uint32_t compH, GameObject** outObj,
                                 Component** outComp) {
        auto& c = Ctx();
        auto it = c.components.find(compH);
        if (it == c.components.end()) return false;
        auto eIt = c.entities.find(it->second.first);
        if (eIt == c.entities.end()) return false;
        GameObject* obj = eIt->second.get();
        if (!obj) return false;
        Component* comp = obj->GetComponentByName(it->second.second);
        if (!comp) return false;
        *outObj = obj;
        *outComp = comp;
        return true;
    }

    /// 登记（或复用）实体上某类型组件的句柄
    static uint32_t EnsureComponentHandle(GameObject* obj, const char* type) {
        auto& c = Ctx();
        uint32_t entityH = 0;
        for (auto& [eh, o] : c.entities)
            if (o.get() == obj) { entityH = eh; break; }
        if (entityH == 0) return 0;
        for (auto& [ch, kv] : c.components) {
            if (kv.first == entityH && kv.second == type) return ch;
        }
        const uint32_t ch = c.nextComponentHandle++;
        c.components[ch] = { entityH, type };
        return ch;
    }

    /// 清除该实体的所有组件句柄（Destroy 实体内调用，避免悬垂）
    static void EvictComponentHandles(uint32_t entityH) {
        auto& c = Ctx();
        for (auto it = c.components.begin(); it != c.components.end();) {
            if (it->second.first == entityH) it = c.components.erase(it);
            else ++it;
        }
    }

    /// 反射属性索引按名查找
    static int FindPropIndex(Component* comp, const char* name) {
        const size_t n = comp->GetPropertyCount();
        for (size_t i = 0; i < n; ++i) {
            ComponentPropertyDesc d; comp->GetPropertyDesc(i, &d);
            if (d.name && std::strcmp(d.name, name) == 0)
                return static_cast<int>(i);
        }
        return -1;
    }

    // ── Lua Engine.component.* → 共享 C++ API ──
    int L_ComponentAdd(lua_State* L) {
        const auto eh = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* type = luaL_checkstring(L, 2);
        lua_pushboolean(L, ComponentAdd(eh, type ? type : "") ? 1 : 0);
        return 1;
    }

    int L_ComponentHas(lua_State* L) {
        const auto eh = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* type = luaL_checkstring(L, 2);
        lua_pushboolean(L, ComponentHas(eh, type ? type : "") ? 1 : 0);
        return 1;
    }

    int L_ComponentGet(lua_State* L) {
        const auto eh = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* type = luaL_checkstring(L, 2);
        const uint32_t ch = ComponentGet(eh, type ? type : "");
        if (ch == 0) { lua_pushnil(L); return 1; }
        lua_pushinteger(L, static_cast<lua_Integer>(ch));
        return 1;
    }

    int L_ComponentRemove(lua_State* L) {
        const auto eh = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* type = luaL_checkstring(L, 2);
        lua_pushboolean(L, ComponentRemove(eh, type ? type : "") ? 1 : 0);
        return 1;
    }

    int L_ComponentGetNumber(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        double value = 0.0;
        if (!prop || !ComponentGetNumber(ch, prop, value)) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushnumber(L, value);
        return 1;
    }

    int L_ComponentSetNumber(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        const double value = luaL_checknumber(L, 3);
        const bool ok = prop && ComponentSetNumber(ch, prop, value);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    int L_ComponentGetBool(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        bool value = false;
        if (!prop || !ComponentGetBool(ch, prop, value)) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushboolean(L, value ? 1 : 0);
        return 1;
    }

    int L_ComponentSetBool(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        const int value = lua_toboolean(L, 3);
        const bool ok = prop && ComponentSetBool(ch, prop, value != 0);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    int L_ComponentGetString(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        std::string value;
        if (!prop || !ComponentGetString(ch, prop, value)) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushlstring(L, value.data(), value.size());
        return 1;
    }

    int L_ComponentSetString(lua_State* L) {
        const auto ch = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        const char* prop = luaL_checkstring(L, 2);
        const char* value = luaL_checkstring(L, 3);
        const bool ok =
            prop && ComponentSetString(ch, prop, value ? value : "");
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    void SetSubtable(lua_State* L, const char* domain, const luaL_Reg* funcs) {
        lua_getglobal(L, "Engine");
        if (!lua_istable(L, -1)) {           // RegisterDomains 先于 ScriptAPI::RegisterAll 时兜底
            lua_pop(L, 1);
            lua_newtable(L);
            lua_setglobal(L, "Engine");
            lua_getglobal(L, "Engine");
        }
        lua_newtable(L);
        luaL_setfuncs(L, funcs, 0);
        lua_setfield(L, -2, domain);
        lua_pop(L, 1);                       // 弹 Engine 表
    }

} // namespace

// ── 上下文注入 ─────────────────────────────────────────

void SetScene(Scene* scene) {
    auto& c = Ctx();
    if (c.scene != scene) {
        // A different scene invalidates every entity/component handle from
        // the old world; stale shared_ptrs must never leak across worlds.
        // Keep the monotonic allocators advancing so a stale handle cached by
        // a script (_PERSIST) cannot alias an entity spawned in the new world.
        c.entities.clear();
        c.components.clear();
    }
    c.scene = scene;
}

bool HasScene() { return Ctx().scene != nullptr; }

void SetInputProvider(IScriptInputProvider* provider) {
    Ctx().input = provider;
}

bool InputIsKeyDown(const std::string& keyName) {
    auto& c = Ctx();
    return c.input != nullptr && !keyName.empty() &&
           c.input->IsKeyDown(keyName.c_str());
}

void Reset() {
    Ctx().scene = nullptr;
    Ctx().input = nullptr;
    Ctx().entities.clear();
    Ctx().components.clear();
    Ctx().nextHandle = 1;
    Ctx().nextComponentHandle = 1;
}

// ── 句柄操作 ───────────────────────────────────────────

uint32_t HandleFindByName(const std::string& name) {
    auto& c = Ctx();
    uint32_t found = 0;
    for (auto& [h, obj] : c.entities) {
        if (obj && obj->GetName() == name &&
            (found == 0 || h < found)) {
            found = h;
        }
    }
    return found;
}

uint32_t HandleSpawn(const std::string& name) {
    auto& c = Ctx();
    if (!c.scene) return 0;
    auto obj = std::make_shared<GameObject>(name.empty() ? "entity" : name);
    c.scene->AddObject(obj);
    const uint32_t h = c.nextHandle++;
    c.entities[h] = std::move(obj);
    return h;
}

uint32_t HandleAdopt(std::shared_ptr<GameObject> obj) {
    auto& c = Ctx();
    if (!c.scene || !obj) return 0;
    for (const auto& [h, existing] : c.entities) {
        if (existing.get() == obj.get()) return h;
    }
    // 已在场景中的对象直接登记句柄；否则加入场景
    bool inScene = false;
    for (auto& o : c.scene->GetObjects())
        if (o.get() == obj.get()) { inScene = true; break; }
    if (!inScene) c.scene->AddObject(obj);
    const uint32_t h = c.nextHandle++;
    c.entities[h] = std::move(obj);
    return h;
}

std::string HandleGetName(uint32_t h) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    return it != c.entities.end() && it->second
        ? it->second->GetName() : std::string();
}

bool HandleDestroy(uint32_t handle) {
    auto& c = Ctx();
    auto it = c.entities.find(handle);
    if (it == c.entities.end()) return false;
    if (c.scene) c.scene->RemoveObject(it->second.get());
    EvictComponentHandles(handle);
    c.entities.erase(it);
    return true;
}

bool HandleGetPosition(uint32_t h, float& x, float& y, float& z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    const Vec3 p = it->second->GetTransform().GetPosition();
    x = p.x; y = p.y; z = p.z;
    return true;
}

bool HandleSetPosition(uint32_t h, float x, float y, float z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    it->second->GetTransform().SetPosition(x, y, z);
    return true;
}

bool HandleTranslate(uint32_t h, float dx, float dy, float dz) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    const Vec3 p = it->second->GetTransform().GetPosition();
    it->second->GetTransform().SetPosition(p.x + dx, p.y + dy, p.z + dz);
    return true;
}

bool HandleGetRotation(uint32_t h, float& x, float& y, float& z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    const Vec3 e = it->second->GetTransform().GetRotationEuler();
    x = e.x; y = e.y; z = e.z;
    return true;
}

bool HandleSetRotation(uint32_t h, float x, float y, float z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    it->second->GetTransform().SetRotationEuler(Vec3(x, y, z));
    return true;
}

bool HandleGetScale(uint32_t h, float& x, float& y, float& z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    const Vec3 s = it->second->GetTransform().GetScale();
    x = s.x; y = s.y; z = s.z;
    return true;
}

bool HandleSetScale(uint32_t h, float x, float y, float z) {
    auto& c = Ctx();
    auto it = c.entities.find(h);
    if (it == c.entities.end()) return false;
    it->second->GetTransform().SetScale(Vec3(x, y, z));
    return true;
}

uint32_t HandleCount() { return static_cast<uint32_t>(Ctx().entities.size()); }

// ── 组件句柄操作（Lua/WASM 共享）──

uint32_t ComponentAdd(uint32_t entityHandle, const std::string& typeName) {
    if (typeName.empty()) return 0;
    auto& c = Ctx();
    auto it = c.entities.find(entityHandle);
    if (it == c.entities.end() || !it->second) return 0;
    Component* comp = it->second->AddComponentByName(typeName.c_str());
    return comp ? 1u : 0u;
}

bool ComponentHas(uint32_t entityHandle, const std::string& typeName) {
    if (typeName.empty()) return false;
    auto& c = Ctx();
    auto it = c.entities.find(entityHandle);
    return it != c.entities.end() && it->second &&
           it->second->HasComponentByName(typeName.c_str());
}

uint32_t ComponentGet(uint32_t entityHandle, const std::string& typeName) {
    if (!ComponentHas(entityHandle, typeName)) return 0;
    auto& c = Ctx();
    auto it = c.entities.find(entityHandle);
    if (it == c.entities.end() || !it->second) return 0;
    return EnsureComponentHandle(it->second.get(), typeName.c_str());
}

bool ComponentRemove(uint32_t entityHandle, const std::string& typeName) {
    if (typeName.empty()) return false;
    auto& c = Ctx();
    auto it = c.entities.find(entityHandle);
    if (it == c.entities.end() || !it->second) return false;
    const bool removed =
        it->second->RemoveComponentByName(typeName.c_str());
    if (removed) {
        for (auto jt = c.components.begin(); jt != c.components.end();) {
            if (jt->second.first == entityHandle &&
                jt->second.second == typeName) {
                jt = c.components.erase(jt);
            } else {
                ++jt;
            }
        }
    }
    return removed;
}

ComponentPropertyKind ComponentPropertyKindOf(
    uint32_t componentHandle, const std::string& propName) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return ComponentPropertyKind::Invalid;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return ComponentPropertyKind::Invalid;
    ComponentPropertyValue value;
    if (!comp->GetPropertyValue(static_cast<size_t>(index), &value)) {
        return ComponentPropertyKind::Invalid;
    }
    switch (value.type) {
        case ComponentValueType::Float:
        case ComponentValueType::Int:
            return ComponentPropertyKind::Number;
        case ComponentValueType::Bool:
            return ComponentPropertyKind::Bool;
        case ComponentValueType::String:
            return ComponentPropertyKind::String;
        default:
            return ComponentPropertyKind::Invalid;
    }
}

bool ComponentGetNumber(uint32_t componentHandle,
                        const std::string& propName, double& out) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyValue value;
    if (!comp->GetPropertyValue(static_cast<size_t>(index), &value)) {
        return false;
    }
    if (value.type == ComponentValueType::Float) {
        out = static_cast<double>(value.floatValue);
        return true;
    }
    if (value.type == ComponentValueType::Int) {
        out = static_cast<double>(value.intValue);
        return true;
    }
    return false;
}

bool ComponentSetNumber(uint32_t componentHandle,
                        const std::string& propName, double value) {
    if (!std::isfinite(value)) return false;
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyDesc desc;
    if (!comp->GetPropertyDesc(static_cast<size_t>(index), &desc)) {
        return false;
    }
    ComponentPropertyValue encoded;
    if (desc.type == ComponentValueType::Float) {
        encoded.type = ComponentValueType::Float;
        encoded.floatValue = static_cast<float>(value);
    } else if (desc.type == ComponentValueType::Int) {
        if (value < static_cast<double>(std::numeric_limits<int32_t>::min()) ||
            value > static_cast<double>(std::numeric_limits<int32_t>::max())) {
            return false;
        }
        encoded.type = ComponentValueType::Int;
        encoded.intValue = static_cast<int32_t>(value);
    } else {
        return false;
    }
    return comp->SetPropertyValue(static_cast<size_t>(index), encoded);
}

bool ComponentGetBool(uint32_t componentHandle,
                      const std::string& propName, bool& out) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyValue value;
    if (!comp->GetPropertyValue(static_cast<size_t>(index), &value) ||
        value.type != ComponentValueType::Bool) {
        return false;
    }
    out = value.boolValue;
    return true;
}

bool ComponentSetBool(uint32_t componentHandle,
                      const std::string& propName, bool value) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyDesc desc;
    if (!comp->GetPropertyDesc(static_cast<size_t>(index), &desc) ||
        desc.type != ComponentValueType::Bool) {
        return false;
    }
    ComponentPropertyValue encoded;
    encoded.type = ComponentValueType::Bool;
    encoded.boolValue = value;
    return comp->SetPropertyValue(static_cast<size_t>(index), encoded);
}

bool ComponentGetString(uint32_t componentHandle,
                        const std::string& propName, std::string& out) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyValue value;
    if (!comp->GetPropertyValue(static_cast<size_t>(index), &value) ||
        value.type != ComponentValueType::String) {
        return false;
    }
    out = value.stringValue;
    return true;
}

bool ComponentSetString(uint32_t componentHandle,
                        const std::string& propName,
                        const std::string& value) {
    GameObject* obj = nullptr;
    Component* comp = nullptr;
    if (!ResolveComponent(componentHandle, &obj, &comp) ||
        !comp || propName.empty()) {
        return false;
    }
    const int index = FindPropIndex(comp, propName.c_str());
    if (index < 0) return false;
    ComponentPropertyDesc desc;
    if (!comp->GetPropertyDesc(static_cast<size_t>(index), &desc) ||
        desc.type != ComponentValueType::String) {
        return false;
    }
    ComponentPropertyValue encoded;
    encoded.type = ComponentValueType::String;
    encoded.stringValue = value;
    return comp->SetPropertyValue(static_cast<size_t>(index), encoded);
}

// ── 分域注册 ───────────────────────────────────────────

void RegisterDomains(LuaEngine& engine) {
    lua_State* L = engine.GetState();
    if (!L) return;

    static const luaL_Reg inputFuncs[] = {
        { "is_down", L_InputIsDown },
        { nullptr, nullptr },
    };
    static const luaL_Reg entityFuncs[] = {
        { "spawn",  L_EntitySpawn },
        { "find",   L_EntityFind },
        { "destroy",L_EntityDestroy },
        { nullptr, nullptr },
    };
    static const luaL_Reg transformFuncs[] = {
        { "get_position", L_TransformGetPosition },
        { "set_position", L_TransformSetPosition },
        { "translate",    L_TransformTranslate },
        { "get_rotation", L_TransformGetRotation },
        { "set_rotation", L_TransformSetRotation },
        { "get_scale",    L_TransformGetScale },
        { "set_scale",    L_TransformSetScale },
        { nullptr, nullptr },
    };
    static const luaL_Reg componentFuncs[] = {
        { "add",          L_ComponentAdd },
        { "has",          L_ComponentHas },
        { "get",          L_ComponentGet },
        { "remove",       L_ComponentRemove },
        { "get_number",   L_ComponentGetNumber },
        { "set_number",   L_ComponentSetNumber },
        { "get_bool",     L_ComponentGetBool },
        { "set_bool",     L_ComponentSetBool },
        { "get_string",   L_ComponentGetString },
        { "set_string",   L_ComponentSetString },
        { nullptr, nullptr },
    };

    SetSubtable(L, "input",     inputFuncs);
    SetSubtable(L, "entity",    entityFuncs);
    SetSubtable(L, "transform", transformFuncs);
    SetSubtable(L, "component", componentFuncs);

    s_Log.Info("Gameplay domains registered: input/entity/transform/component");
}

} // namespace GameplayAPI
} // namespace Scripting
} // namespace Engine
