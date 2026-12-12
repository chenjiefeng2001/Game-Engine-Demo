#include "Engine/Core/RHI/MeshRuntimeScene.h"

#include "AssetImport/MaterialRuntimeBinding.h"
#include "AssetImport/MeshRuntimeLoader.h"

#include "Engine/Animation/SkinningComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RHI/TextureGpuResource.h"
#include "Engine/Core/Scene/Scene.h"

#include <iterator>
#include <set>
#include <unordered_map>
#include <vector>

namespace Engine {

namespace {

const std::string KeyOf(const ResourceGUID& guid) { return guid.ToHex(); }

std::string JoinWarnings(const std::vector<std::string>& warnings) {
    std::string joined;
    for (const std::string& w : warnings) {
        if (!joined.empty()) joined += "\n";
        joined += w;
    }
    return joined;
}

void CollectMeshComponents(
    GameObject& object,
    std::unordered_map<std::string, std::vector<MeshComponent*>>& out,
    std::vector<MeshComponent*>& unbound,
    std::vector<MeshComponent*>& all) {
    if (auto* mc = object.GetComponent<MeshComponent>()) {
        all.push_back(mc);
        if (mc->HasMeshGuid()) out[KeyOf(mc->GetMeshGuid())].push_back(mc);
        else unbound.push_back(mc);
    }
    for (const auto& child : object.GetChildren()) {
        if (child) CollectMeshComponents(*child, out, unbound, all);
    }
}

} // namespace

void MeshRuntimeScene::SetDependencies(Content::MeshAssetResolver* resolver,
                                       MeshRenderer* renderer,
                                       TextureGpuCache* textureCache,
                                       IGraphicsFactory* factory) {
    m_Resolver = resolver;
    m_Renderer = renderer;
    m_TextureCache = textureCache;
    m_Factory = factory;
}

bool MeshRuntimeScene::HasDependencies() const {
    return m_Resolver && m_Renderer && m_TextureCache && m_Factory;
}

AssetImport::MeshMaterialBindingResult
MeshRuntimeScene::BuildPreviewMaterialBinding(const std::string& materialPath) {
    AssetImport::MeshMaterialBindingResult failed;
    failed.ok = false;
    failed.stage = AssetImport::MaterialBindingFailureStage::InvalidInput;
    if (!HasDependencies()) {
        failed.error = "material preview: runtime dependencies unavailable";
        return failed;
    }
    if (materialPath.empty()) {
        failed.error = "material preview: path is empty";
        return failed;
    }

    AssetImport::MaterialAssetIo io;
    io.readBytes = [this](const std::string& path,
                          std::vector<uint8_t>& out) {
        return m_Resolver->ReadProjectFile(path, out);
    };
    io.toAbsolutePath = [this](const std::string& path) {
        return m_Resolver->AbsoluteProjectPath(path);
    };
    AssetImport::MaterialBindingBuildOptions options;
    options.textureCache = m_TextureCache;
    options.factory = m_Factory;
    return AssetImport::BuildSingleMaterialBinding(
        materialPath, m_Resolver->CommittedEntries(), io, options);
}

MeshRuntimeScene::SyncStats MeshRuntimeScene::Sync(Scene& scene) {
    SyncStats stats;
    if (!HasDependencies()) return stats;

    // S2: attach (or refresh) the skinning binding on the component's
    // owner whenever the committed mesh carries a skeleton. The draw
    // path stays static until S3; the bind pose already drives the
    // skeleton overlay (bit 11).
    const auto attachSkinning =
        [](MeshComponent* mc, const Entry& entry) {
            if (!mc)
                return;
            GameObject* owner = mc->GetOwner();
            if (!owner)
                return;
            auto* skin = owner->GetComponent<SkinningComponent>();
            if (!entry.skeleton || !entry.skinnedMesh) {
                if (entry.morphs && entry.morphs->IsValid()) {
                    // Morph-only asset: runtime component carries the
                    // morph set + first clip without any skeleton.
                    if (!skin) {
                        skin = owner->AddComponent<SkinningComponent>();
                        if (skin)
                            skin->SetRuntimeAttached(true);
                    }
                    if (skin) {
                        if (skin->GetMorphSet() != entry.morphs)
                            skin->SetMorphSet(entry.morphs);
                        skin->SetRuntimeAttached(true);
                        if (!skin->GetAnimation() &&
                            !entry.animations.empty())
                            skin->SetAnimation(entry.animations.front());
                        skin->EvaluatePose();
                    }
                    return;
                }
                // The committed mesh stopped being skinned: detach a
                // runtime-attached component so the stale skinned mesh
                // is not drawn over the new static one. User-authored
                // components are never removed here.
                if (skin && skin->IsRuntimeAttached())
                    owner->RemoveComponent<SkinningComponent>();
                return;
            }
            if (!skin) {
                skin = owner->AddComponent<SkinningComponent>();
                if (skin)
                    skin->SetRuntimeAttached(true);
            }
            if (skin && skin->GetSkeleton() != entry.skeleton) {
                skin->SetSkeleton(entry.skeleton);
                skin->SetSkinnedMesh(entry.skinnedMesh);
                skin->SetMorphSet(entry.morphs);
                skin->SetRuntimeAttached(true);
                // S4: attach the first clip (paused — editor scrub seeks
                // it; there is no play transport in the editor yet).
                skin->SetAnimation(entry.animations.empty()
                                       ? nullptr
                                       : entry.animations.front());
            } else if (skin && !skin->GetAnimation() &&
                       !entry.animations.empty()) {
                skin->SetAnimation(entry.animations.front());
            }
            if (skin && skin->GetMorphSet() != entry.morphs)
                skin->SetMorphSet(entry.morphs);
        };

    std::unordered_map<std::string, std::vector<MeshComponent*>> components;
    std::vector<MeshComponent*> unbound;
    std::vector<MeshComponent*> all;
    for (const auto& object : scene.GetObjects()) {
        if (object) CollectMeshComponents(*object, components, unbound, all);
    }
    for (MeshComponent* mc : unbound) mc->SetRuntimeUnbound();
    for (const auto& [key, list] : components)
        stats.components += static_cast<uint32_t>(list.size());

    std::set<std::string> referenced;
    const int64_t currentRevision = m_Resolver->CurrentCommittedRevision();

    for (const auto& [key, list] : components) {
        referenced.insert(key);
        const ResourceGUID guid = list.front()->GetMeshGuid();

        auto existing = m_Entries.find(key);
        if (existing != m_Entries.end() &&
            existing->second.revision == currentRevision) {
            // Session mesh edits mutate vertex payloads in place; the
            // digest-keyed GPU resource rolls to a new key. Rebind so
            // material binding follows the edited payload.
            if (auto gpu = m_Renderer->EnsureGpuMesh(
                    existing->second.mesh,
                    MeshComponent::FoldGuid(guid));
                gpu && !(gpu->Key() == existing->second.key)) {
                existing->second.key = gpu->Key();
                m_Renderer->SetMeshMaterialBinding(existing->second.key,
                                                   existing->second.binding);
            }
            for (MeshComponent* mc : list) {
                mc->SetRuntimeReady(guid, existing->second.revision,
                                    existing->second.assetPath,
                                    existing->second.mesh,
                                    existing->second.spanCount,
                                    existing->second.materialSlotCount,
                                    existing->second.warnings);
                attachSkinning(mc, existing->second);
            }
            m_Failures.erase(key);
            ++stats.reused;
            continue;
        }

        const auto failed = m_Failures.find(key);
        if (failed != m_Failures.end() &&
            failed->second.revision == currentRevision) {
            for (MeshComponent* mc : list) {
                mc->SetRuntimeFailure(guid, failed->second.status,
                                      failed->second.error, currentRevision);
            }
            ++stats.failed;
            continue;
        }

        MeshRuntimeLoadResult loaded = LoadMeshRuntimeAsset(
            guid, *m_Resolver, *m_Renderer, *m_TextureCache, *m_Factory);
        if (!loaded.ok) {
            m_Failures[key] = Failure{loaded.status, loaded.error,
                                      currentRevision};
            for (MeshComponent* mc : list) {
                mc->SetRuntimeFailure(guid, loaded.status, loaded.error,
                                      currentRevision);
            }
            ++stats.failed;
            continue;
        }

        if (existing != m_Entries.end() &&
            !(existing->second.key == loaded.key)) {
            (void)m_Renderer->RemoveMeshGpuResource(existing->second.key);
        }
        Entry entry;
        entry.guid = guid;
        entry.revision = loaded.revision;
        entry.assetPath = loaded.assetPath;
        entry.mesh = loaded.mesh;
        entry.skeleton = loaded.skeleton;
        entry.skinnedMesh = loaded.skinnedMesh;
        entry.morphs = loaded.morphs;
        entry.asset = loaded.asset;
        entry.animations = loaded.animations;
        entry.key = loaded.key;
        entry.binding = loaded.binding;
        entry.spanCount = loaded.spanCount;
        entry.materialSlotCount = loaded.materialSlotCount;
        entry.warnings = JoinWarnings(loaded.warnings);
        m_Renderer->SetMeshMaterialBinding(entry.key, entry.binding);
        m_Entries[key] = entry;
        m_Failures.erase(key);
        for (MeshComponent* mc : list) {
            mc->SetRuntimeReady(guid, entry.revision, entry.assetPath,
                                entry.mesh, entry.spanCount,
                                entry.materialSlotCount, entry.warnings);
            attachSkinning(mc, entry);
        }
        ++stats.loaded;
    }

    for (auto it = m_Entries.begin(); it != m_Entries.end();) {
        if (referenced.count(it->first) == 0) {
            (void)m_Renderer->RemoveMeshGpuResource(it->second.key);
            it = m_Entries.erase(it);
            ++stats.removed;
        } else {
            ++it;
        }
    }
    for (auto it = m_Failures.begin(); it != m_Failures.end();) {
        it = referenced.count(it->first) == 0 ? m_Failures.erase(it)
                                               : std::next(it);
    }

    ReconcileMaterialOverrides(all, stats);
    return stats;
}

void MeshRuntimeScene::ReconcileMaterialOverrides(
    const std::vector<MeshComponent*>& components, SyncStats& stats) {
    if (!m_Resolver) return;
    const int64_t currentRevision = m_Resolver->CurrentCommittedRevision();

    std::set<std::string> referenced;
    for (MeshComponent* mc : components) {
        if (!mc) continue;
        if (!mc->HasMaterialGuid()) {
            mc->ClearMaterialOverride();
            continue;
        }
        const ResourceGUID guid = mc->GetMaterialGuid();
        const std::string key = KeyOf(guid);
        referenced.insert(key);

        const auto existing = m_MaterialEntries.find(key);
        if (existing != m_MaterialEntries.end() &&
            existing->second.revision == currentRevision) {
            mc->SetMaterialOverride(existing->second.binding);
            continue;
        }

        const auto failed = m_MaterialFailures.find(key);
        if (failed != m_MaterialFailures.end() &&
            failed->second.revision == currentRevision) {
            mc->SetMaterialOverrideError(failed->second.error);
            continue;
        }

        const Content::MeshAssetResolveResult resolved =
            m_Resolver->ResolveAs(guid, Content::AssetType::Material);
        if (!resolved.ok) {
            m_MaterialFailures[key] =
                Failure{MeshRuntimeStatus::MaterialBindingFailure,
                        resolved.error, currentRevision};
            mc->SetMaterialOverrideError(resolved.error);
            ++stats.materialsFailed;
            continue;
        }

        AssetImport::MaterialAssetIo io;
        io.readBytes = [this](const std::string& path,
                              std::vector<uint8_t>& out) {
            return m_Resolver->ReadProjectFile(path, out);
        };
        io.toAbsolutePath = [this](const std::string& path) {
            return m_Resolver->AbsoluteProjectPath(path);
        };
        AssetImport::MaterialBindingBuildOptions options;
        options.textureCache = m_TextureCache;
        options.factory = m_Factory;
        AssetImport::MeshMaterialBindingResult built =
            AssetImport::BuildSingleMaterialBinding(
                resolved.assetPath, m_Resolver->CommittedEntries(), io,
                options);
        if (!built.ok) {
            m_MaterialFailures[key] =
                Failure{MeshRuntimeStatus::MaterialBindingFailure,
                        built.error, currentRevision};
            mc->SetMaterialOverrideError(built.error);
            ++stats.materialsFailed;
            continue;
        }

        MaterialEntry entry;
        entry.guid = guid;
        entry.revision = currentRevision;
        entry.binding = built.binding;
        m_MaterialEntries[key] = entry;
        m_MaterialFailures.erase(key);
        mc->SetMaterialOverride(entry.binding);
        ++stats.materialsLoaded;
    }

    for (auto it = m_MaterialEntries.begin(); it != m_MaterialEntries.end();) {
        if (referenced.count(it->first) == 0) {
            it = m_MaterialEntries.erase(it);
            ++stats.materialsRemoved;
        } else {
            ++it;
        }
    }
    for (auto it = m_MaterialFailures.begin(); it != m_MaterialFailures.end();) {
        it = referenced.count(it->first) == 0 ? m_MaterialFailures.erase(it)
                                               : std::next(it);
    }
}

void MeshRuntimeScene::Unload() {
    if (m_Renderer) {
        for (const auto& [key, entry] : m_Entries)
            (void)m_Renderer->RemoveMeshGpuResource(entry.key);
    }
    m_Entries.clear();
    m_Failures.clear();
    m_MaterialEntries.clear();
    m_MaterialFailures.clear();
}

const MeshRuntimeScene::Entry* MeshRuntimeScene::FindForTesting(
    const ResourceGUID& guid) const {
    const auto it = m_Entries.find(KeyOf(guid));
    return it == m_Entries.end() ? nullptr : &it->second;
}

const MeshRuntimeScene::Failure* MeshRuntimeScene::FindFailureForTesting(
    const ResourceGUID& guid) const {
    const auto it = m_Failures.find(KeyOf(guid));
    return it == m_Failures.end() ? nullptr : &it->second;
}

} // namespace Engine
