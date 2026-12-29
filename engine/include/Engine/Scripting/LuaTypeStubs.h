#pragma once

/**
 * @file LuaTypeStubs.h
 * @brief LuaLS / EmmyLua type stub manifest for the Nova scripting API (U2.2).
 *
 * The manifest is the single source of truth for the generated stub document
 * committed at assets/scripts/engine_api.d.lua. Tests enumerate the live
 * Engine.* table and verify that every registered function is documented,
 * preventing the stubs from drifting away from LuaEngine/ScriptAPI/GameplayAPI.
 * WriteProjectTypes() exports the same document to .nova/types/engine_api.d.lua.
 */

#include <string>
#include <vector>

namespace Engine { namespace Scripting {

    enum class LuaApiStubKind {
        EngineConstant,
        EngineMember,
        GlobalFunction,
        LifecycleCallback,
    };

    struct LuaApiParameter {
        std::string name;
        std::string type;
        bool optional = false;
    };

    struct LuaApiStubEntry {
        LuaApiStubKind kind = LuaApiStubKind::EngineMember;
        std::string domain;      ///< "Engine" or "Engine.log"; empty for globals/callbacks
        std::string name;
        std::vector<LuaApiParameter> parameters;
        std::string returnType;  ///< empty when the function returns no values
        std::string summary;
        std::string constantType;///< only used by EngineConstant entries
    };

    namespace LuaTypeStubs {

        /// Complete manifest of the public script API (current API Contract v2.1).
        const std::vector<LuaApiStubEntry>& GetManifest();

        /// Builds the full LuaLS metadata document (`---@meta`).
        std::string Build();

        /// Writes Build() to path (creating parent directories), replacing any
        /// existing file atomically via a sibling `.tmp` file.
        bool WriteFile(const std::string& path, std::string* error = nullptr);

        /// Exports the stub to <projectRoot>/.nova/types/engine_api.d.lua.
        bool WriteProjectTypes(const std::string& projectRoot,
                               std::string* error = nullptr);

        /// Version stamped into the generated document.
        double GetApiVersion();

    } // namespace LuaTypeStubs

}} // namespace Engine::Scripting
