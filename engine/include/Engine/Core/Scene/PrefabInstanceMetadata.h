#pragma once

/**
 * @file PrefabInstanceMetadata.h
 * @brief Prefab instance value model anchored at a Scene entity root.
 *
 * Kept out of Scene.h so Scene.h no longer pulls the prefab/JSON value model
 * (PrefabOverride.h / PrefabReconciliation.h -> nlohmann/json.hpp) into every
 * translation unit that only manages scene entities.
 */

#include "Engine/Core/Resources/ResourceGUID.h"
#include "Engine/Core/Content/PrefabOverride.h"
#include "Engine/Core/Content/PrefabReconciliation.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine {

    struct PrefabInstanceMetadata {
        ResourceGUID prefabGuid;
        int64_t sourceRevision = 0;
        std::string sourceDigest;
        std::string sourcePath;
        bool legacySourceIdentity = false;
        std::unordered_map<uint64, uint64> localToScene;
        std::vector<Content::PrefabOverrideRecord> overrides;
        Content::PrefabSyncState syncState = Content::PrefabSyncState::Clean;
        std::optional<Content::PrefabReconciliationState> reconciliation;
    };

} // namespace Engine
