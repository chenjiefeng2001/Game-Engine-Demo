#pragma once

/**
 * @file AgentSchema.h
 * @brief Reflection-driven component schema catalog and action registry (9.442).
 *
 * Files:
 *   - AgentSchemaCatalog: strong-typed component field descriptions with
 *     min/max ranges / enum names / required flags; can import fields from an
 *     existing Engine::Reflect::MetaClass.
 *   - AgentActionRegistry: self-describing action descriptors with permission
 *     mask, side-effect flags and textual precondition.
 *
 * Both registries validate on registration and fail closed: invalid names,
 * empty/duplicate fields, non-finite or inverted ranges, missing enum values,
 * unknown permission/side-effect bits and duplicate entries are rejected
 * without mutating the catalog.
 */

#include "Engine/Editor/Reflect.h"
#include "engine_agent/capi.h"
#include "engine_agent/AgentPolicy.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace engine_agent {

inline constexpr size_t kAgentSchemaNameMaxLength = 63;
inline constexpr size_t kAgentSchemaFieldNameMaxLength = 63;
inline constexpr size_t kAgentActionNameMaxLength = 63;
inline constexpr size_t kAgentActionPreconditionMaxLength = 127;
inline constexpr size_t kAgentActionDescriptionMaxLength = 255;
inline constexpr size_t kAgentSchemaMaxFields = 64;

enum class AgentFieldType : uint8_t {
    Float = 0,
    Int = 1,
    Bool = 2,
    Vec2 = 3,
    Vec3 = 4,
    Vec4 = 5,
    Color = 6,
    String = 7,
    Enum = 8,
    AssetRef = 9
};

inline const char* AgentFieldTypeName(AgentFieldType type) {
    switch (type) {
        case AgentFieldType::Float: return "Float";
        case AgentFieldType::Int: return "Int";
        case AgentFieldType::Bool: return "Bool";
        case AgentFieldType::Vec2: return "Vec2";
        case AgentFieldType::Vec3: return "Vec3";
        case AgentFieldType::Vec4: return "Vec4";
        case AgentFieldType::Color: return "Color";
        case AgentFieldType::String: return "String";
        case AgentFieldType::Enum: return "Enum";
        case AgentFieldType::AssetRef: return "AssetRef";
    }
    return "Unknown";
}

inline bool IsValidAgentFieldType(uint8_t type) {
    return type <= static_cast<uint8_t>(AgentFieldType::AssetRef);
}

inline bool IsNumericAgentFieldType(AgentFieldType type) {
    return type == AgentFieldType::Float || type == AgentFieldType::Int;
}

struct AgentSchemaField {
    std::string name;
    AgentFieldType type = AgentFieldType::Float;
    bool hasRange = false;
    double minValue = 0.0;
    double maxValue = 0.0;
    bool required = false;
    std::vector<std::string> enumValues;
};

inline bool ValidateAgentSchemaField(const AgentSchemaField& field,
                                     std::string* error = nullptr) {
    auto fail = [error](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (field.name.empty() || field.name.size() > kAgentSchemaFieldNameMaxLength)
        return fail("field name must be 1..63 characters");
    if (!IsValidAgentFieldType(static_cast<uint8_t>(field.type)))
        return fail("invalid field type");
    if (field.hasRange) {
        if (!IsNumericAgentFieldType(field.type))
            return fail("range is only valid for Float/Int fields");
        if (!std::isfinite(field.minValue) ||
            !std::isfinite(field.maxValue) || field.minValue > field.maxValue) {
            return fail("invalid numeric range");
        }
    }
    if (field.type == AgentFieldType::Enum) {
        if (field.enumValues.empty()) return fail("enum field needs values");
        std::unordered_set<std::string> seen;
        for (const std::string& value : field.enumValues) {
            if (value.empty() || value.size() > kAgentSchemaFieldNameMaxLength)
                return fail("invalid enum value");
            if (!seen.insert(value).second)
                return fail("duplicate enum value");
        }
    } else if (!field.enumValues.empty()) {
        return fail("enum values only allowed for Enum fields");
    }
    return true;
}

struct AgentComponentSchema {
    std::string name;
    std::vector<AgentSchemaField> fields;
};

inline bool ValidateAgentComponentSchema(const AgentComponentSchema& schema,
                                         std::string* error = nullptr) {
    auto fail = [error](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (schema.name.empty() || schema.name.size() > kAgentSchemaNameMaxLength)
        return fail("component name must be 1..63 characters");
    if (schema.fields.size() > kAgentSchemaMaxFields)
        return fail("too many fields");
    std::unordered_set<std::string> names;
    for (const AgentSchemaField& field : schema.fields) {
        if (!ValidateAgentSchemaField(field, error)) return false;
        if (!names.insert(field.name).second)
            return fail("duplicate field name");
    }
    return true;
}

enum AgentActionSideEffects : uint32_t {
    AGENT_SIDE_EFFECT_NONE = 0,
    AGENT_SIDE_EFFECT_SCENE_MUTATION = 1u << 0,
    AGENT_SIDE_EFFECT_ASSET_MUTATION = 1u << 1,
    AGENT_SIDE_EFFECT_FILE_WRITE = 1u << 2,
    AGENT_SIDE_EFFECT_RUNTIME_STATE = 1u << 3,
    AGENT_SIDE_EFFECT_EXTERNAL_IO = 1u << 4,
    AGENT_SIDE_EFFECT_ALL = AGENT_SIDE_EFFECT_SCENE_MUTATION |
                            AGENT_SIDE_EFFECT_ASSET_MUTATION |
                            AGENT_SIDE_EFFECT_FILE_WRITE |
                            AGENT_SIDE_EFFECT_RUNTIME_STATE |
                            AGENT_SIDE_EFFECT_EXTERNAL_IO
};

struct AgentActionDescriptor {
    std::string name;
    uint32_t permissionMask = ENGINE_AGENT_PERMISSION_READ_ONLY;
    uint32_t sideEffects = AGENT_SIDE_EFFECT_NONE;
    std::string precondition;
    std::string description;
};

inline bool ValidateAgentActionDescriptor(
    const AgentActionDescriptor& action, std::string* error = nullptr) {
    auto fail = [error](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (action.name.empty() || action.name.size() > kAgentActionNameMaxLength)
        return fail("action name must be 1..63 characters");
    if (!ValidateAgentPermissionMask(action.permissionMask) ||
        action.permissionMask == 0) {
        return fail("action permission mask must be non-zero and known");
    }
    if ((action.sideEffects & ~static_cast<uint32_t>(AGENT_SIDE_EFFECT_ALL)) !=
        0) {
        return fail("unknown action side effect flags");
    }
    if (action.precondition.size() > kAgentActionPreconditionMaxLength)
        return fail("action precondition too long");
    if (action.description.size() > kAgentActionDescriptionMaxLength)
        return fail("action description too long");
    return true;
}

class AgentSchemaCatalog {
public:
    bool RegisterComponent(AgentComponentSchema schema,
                           std::string* error = nullptr) {
        if (!ValidateAgentComponentSchema(schema, error)) return false;
        if (FindComponent(schema.name) != nullptr) {
            if (error) *error = "duplicate component schema";
            return false;
        }
        m_Components.push_back(std::move(schema));
        return true;
    }

    bool ImportReflectClass(const std::string& componentName,
                            const Engine::Reflect::MetaClass& meta,
                            std::string* error = nullptr) {
        AgentComponentSchema schema;
        schema.name = componentName;
        for (const Engine::Reflect::FieldDesc& desc : meta.GetFields()) {
            AgentSchemaField field;
            field.name = desc.name;
            switch (desc.type) {
                case Engine::Reflect::FieldType::Float:
                    field.type = AgentFieldType::Float;
                    break;
                case Engine::Reflect::FieldType::Int:
                case Engine::Reflect::FieldType::UInt32:
                    field.type = AgentFieldType::Int;
                    break;
                case Engine::Reflect::FieldType::Bool:
                    field.type = AgentFieldType::Bool;
                    break;
                case Engine::Reflect::FieldType::Vec2:
                    field.type = AgentFieldType::Vec2;
                    break;
                case Engine::Reflect::FieldType::Vec3:
                    field.type = AgentFieldType::Vec3;
                    break;
                case Engine::Reflect::FieldType::Vec4:
                case Engine::Reflect::FieldType::Color:
                    field.type = AgentFieldType::Vec4;
                    break;
                case Engine::Reflect::FieldType::ColorRGB:
                    field.type = AgentFieldType::Vec3;
                    break;
                case Engine::Reflect::FieldType::String:
                case Engine::Reflect::FieldType::AssetRef:
                    field.type = AgentFieldType::String;
                    break;
                case Engine::Reflect::FieldType::Enum:
                    field.type = AgentFieldType::Enum;
                    break;
                default:
                    if (error) *error = "unsupported reflect field type";
                    return false;
            }
            if (IsNumericAgentFieldType(field.type) &&
                desc.range.min < desc.range.max) {
                field.hasRange = true;
                field.minValue = desc.range.min;
                field.maxValue = desc.range.max;
            }
            if (field.type == AgentFieldType::Enum) {
                if (!desc.enumAttr.names || desc.enumAttr.count <= 0) {
                    if (error) *error = "reflect enum has no names";
                    return false;
                }
                for (int i = 0; i < desc.enumAttr.count; ++i) {
                    if (!desc.enumAttr.names[i] ||
                        desc.enumAttr.names[i][0] == '\0') {
                        if (error) *error = "reflect enum name is empty";
                        return false;
                    }
                    field.enumValues.emplace_back(desc.enumAttr.names[i]);
                }
            }
            schema.fields.push_back(std::move(field));
        }
        return RegisterComponent(std::move(schema), error);
    }

    const AgentComponentSchema* FindComponent(const std::string& name) const {
        for (const AgentComponentSchema& schema : m_Components) {
            if (schema.name == name) return &schema;
        }
        return nullptr;
    }

    const AgentComponentSchema* GetComponent(size_t index) const {
        return index < m_Components.size() ? &m_Components[index] : nullptr;
    }

    size_t ComponentCount() const { return m_Components.size(); }

private:
    std::vector<AgentComponentSchema> m_Components;
};

class AgentActionRegistry {
public:
    bool RegisterAction(AgentActionDescriptor action,
                        std::string* error = nullptr) {
        if (!ValidateAgentActionDescriptor(action, error)) return false;
        if (FindAction(action.name) != nullptr) {
            if (error) *error = "duplicate action";
            return false;
        }
        m_Actions.push_back(std::move(action));
        return true;
    }

    const AgentActionDescriptor* FindAction(const std::string& name) const {
        for (const AgentActionDescriptor& action : m_Actions) {
            if (action.name == name) return &action;
        }
        return nullptr;
    }

    const AgentActionDescriptor* GetAction(size_t index) const {
        return index < m_Actions.size() ? &m_Actions[index] : nullptr;
    }

    size_t ActionCount() const { return m_Actions.size(); }

private:
    std::vector<AgentActionDescriptor> m_Actions;
};

inline void RegisterBuiltInAgentCatalog(AgentSchemaCatalog& catalog,
                                        AgentActionRegistry& registry) {
    AgentComponentSchema transform;
    transform.name = "Transform";
    AgentSchemaField position;
    position.name = "position";
    position.type = AgentFieldType::Vec3;
    position.required = true;
    AgentSchemaField rotation;
    rotation.name = "rotation";
    rotation.type = AgentFieldType::Vec3;
    AgentSchemaField scale;
    scale.name = "scale";
    scale.type = AgentFieldType::Vec3;
    scale.required = true;
    transform.fields = {position, rotation, scale};
    (void)catalog.RegisterComponent(std::move(transform));

    auto addAction = [&registry](const char* name, uint32_t permissions,
                                 uint32_t sideEffects, const char* precondition,
                                 const char* description) {
        AgentActionDescriptor action;
        action.name = name;
        action.permissionMask = permissions;
        action.sideEffects = sideEffects;
        action.precondition = precondition;
        action.description = description;
        (void)registry.RegisterAction(std::move(action));
    };
    addAction("create_entity",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION,
              "not preempted; entity budget available",
              "Create an entity slot and return a strong-typed handle.");
    addAction("destroy_entity",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION,
              "not preempted; live entity handle; entity budget available",
              "Destroy a live entity handle.");
    addAction("begin_transaction",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION,
              "no active transaction; not preempted",
              "Begin a bounded authoring transaction.");
    addAction("commit_transaction",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION, "active transaction",
              "Commit the active authoring transaction.");
    addAction("cancel_transaction",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION, "active transaction",
              "Cancel the active authoring transaction.");
    addAction("record_entity_modifications",
              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
              AGENT_SIDE_EFFECT_SCENE_MUTATION,
              "active transaction; not preempted; within entity budget",
              "Account for modified entities in the active transaction.");
    addAction("record_step_time",
              ENGINE_AGENT_PERMISSION_RUNTIME_PLAY,
              AGENT_SIDE_EFFECT_RUNTIME_STATE,
              "not preempted; within step time budget",
              "Record a deterministic step duration for budget enforcement.");
    addAction("validate_path", ENGINE_AGENT_PERMISSION_FILE_IO,
              AGENT_SIDE_EFFECT_EXTERNAL_IO,
              "project root configured; path inside sandbox",
              "Validate a path against the explicit project-root sandbox.");
    addAction("set_project_root", ENGINE_AGENT_PERMISSION_READ_ONLY,
              AGENT_SIDE_EFFECT_NONE, "absolute existing directory",
              "Configure the explicit project root for path validation.");
    addAction("configure_stepper", ENGINE_AGENT_PERMISSION_RUNTIME_PLAY,
              AGENT_SIDE_EFFECT_RUNTIME_STATE,
              "not preempted; 0 < fixed_dt <= 1",
              "Configure deterministic headless stepping seed and fixed dt.");
    addAction("step_frames", ENGINE_AGENT_PERMISSION_RUNTIME_PLAY,
              AGENT_SIDE_EFFECT_RUNTIME_STATE,
              "configured stepper; frames > 0; not preempted",
              "Advance deterministic headless simulation by N frames.");
}

}  // namespace engine_agent
