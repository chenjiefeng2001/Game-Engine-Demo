#pragma once

#include "Engine/Animation/AnimationLocalTimeline.h"
#include "Engine/Animation/MorphSet.h"
#include "Engine/Animation/Skeleton.h"
#include "Engine/Animation/SkinnedMesh.h"
#include "Engine/Core/Content/MeshAssetResolver.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/RHI/MeshGpuResource.h"
#include "MaterialRuntimeBinding.h"
#include "MeshAssetReader.h"

#include <memory>
#include <string>
#include <vector>

namespace Engine {

class IGraphicsFactory;
class MeshRenderer;
class TextureGpuCache;

// P6-1B B5-G4: committed Mesh GUID -> CPU mesh + GPU mesh + Material/Texture
// binding. All-or-nothing: on failure no partial payload is returned.
struct MeshRuntimeLoadResult {
    bool ok = false;
    MeshRuntimeStatus status = MeshRuntimeStatus::NotRequested;
    std::string error;
    ResourceGUID guid = ResourceGUID::Null;
    int64_t revision = 0;
    std::string assetPath;
    std::string absolutePath;
    std::shared_ptr<Mesh> mesh;
    // S2: present only when the committed mesh carries a skeleton. The
    // static draw path ignores them until the S3 skinned branch ships;
    // the skeleton overlay (bit 11) already reads the attached pose.
    std::shared_ptr<Skeleton> skeleton;
    std::shared_ptr<SkinnedMesh> skinnedMesh;
    std::shared_ptr<MorphSet> morphs; // dynamic morphs (<=4 targets consumed)
    // Retained reader output for edit writeback (op125): edit ops mirror
    // their mutations into it; saving serializes it back to the asset.
    std::shared_ptr<AssetImport::MeshAsset> asset;
    // S4: source animation clips as scrub-ready timelines (paused; the
    // first is attached to the SkinningComponent, the rest are carried
    // for future clip selection).
    std::vector<std::shared_ptr<AnimationLocalTimeline>> animations;
    MeshGpuResourceKey key;
    std::shared_ptr<const AssetImport::MeshMaterialBinding> binding;
    uint32_t spanCount = 0;
    uint32_t materialSlotCount = 0;
    std::vector<std::string> warnings;
};

MeshRuntimeLoadResult LoadMeshRuntimeAsset(
    const ResourceGUID& guid, Engine::Content::MeshAssetResolver& resolver,
    MeshRenderer& renderer, TextureGpuCache& textureCache,
    IGraphicsFactory& factory);

} // namespace Engine
