#include "MeshRuntimeLoader.h"

#include "MeshAssetReader.h"
#include "MeshUploadAdapter.h"

#include "Engine/Core/Content/RevisionStore.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "MeshImportIR.h"

#include <cstring>
#include <unordered_set>
#include "Engine/Core/RHI/TextureGpuResource.h"
#include "Engine/Core/Renderer/Mesh.h"

namespace Engine {

namespace {

MeshRuntimeStatus MapResolveStatus(Content::MeshResolveStatus status) {
    switch (status) {
    case Content::MeshResolveStatus::Ok:
        return MeshRuntimeStatus::Ready;
    case Content::MeshResolveStatus::NotCommitted:
        return MeshRuntimeStatus::NotCommitted;
    case Content::MeshResolveStatus::CommittedManifestInvalid:
        return MeshRuntimeStatus::MissingAsset;
    case Content::MeshResolveStatus::InvalidGuid:
        return MeshRuntimeStatus::InvalidAsset;
    case Content::MeshResolveStatus::MissingAsset:
        return MeshRuntimeStatus::MissingAsset;
    case Content::MeshResolveStatus::UnsupportedAssetType:
        return MeshRuntimeStatus::UnsupportedAssetType;
    case Content::MeshResolveStatus::PathRejected:
        return MeshRuntimeStatus::InvalidAsset;
    case Content::MeshResolveStatus::AssetBytesUnreadable:
        return MeshRuntimeStatus::MissingAsset;
    }
    return MeshRuntimeStatus::InvalidAsset;
}

MeshRuntimeLoadResult Fail(MeshRuntimeLoadResult result,
                           MeshRuntimeStatus status, std::string error) {
    result.ok = false;
    result.status = status;
    result.error = std::move(error);
    result.mesh.reset();
    result.skeleton.reset();
    result.skinnedMesh.reset();
    result.morphs.reset();
    result.asset.reset();
    result.animations.clear();
    result.binding.reset();
    return result;
}

} // namespace

MeshRuntimeLoadResult LoadMeshRuntimeAsset(
    const ResourceGUID& guid, Engine::Content::MeshAssetResolver& resolver,
    MeshRenderer& renderer, TextureGpuCache& textureCache,
    IGraphicsFactory& factory) {
    MeshRuntimeLoadResult result;
    result.guid = guid;

    const Content::MeshAssetResolveResult resolved = resolver.Resolve(guid);
    if (!resolved.ok) {
        return Fail(std::move(result), MapResolveStatus(resolved.status),
                    resolved.error);
    }
    result.revision = resolved.revision;
    result.assetPath = resolved.assetPath;
    result.absolutePath = resolved.absolutePath;

    const AssetImport::MeshAssetReadResult read =
        AssetImport::ReadMeshAssetJson(resolved.bytes);
    if (!read.ok) {
        return Fail(std::move(result), MeshRuntimeStatus::ReaderFailure,
                    read.error);
    }
    const AssetImport::MeshUploadInputResult upload =
        AssetImport::BuildMeshUploadInput(read.mesh);
    if (!upload.ok) {
        return Fail(std::move(result), MeshRuntimeStatus::InvalidAsset,
                    upload.error);
    }

    // S2 skeleton build: bones arrive in weight-index order; duplicate
    // names are disambiguated so Skeleton's name map cannot collapse two
    // bones into one index.
    if (!read.mesh.bones.empty()) {
        auto skeleton = std::make_shared<Skeleton>();
        std::unordered_set<std::string> usedNames;
        for (const auto& bone : read.mesh.bones) {
            std::string name = bone.name.empty()
                                   ? "bone"
                                   : bone.name;
            if (!usedNames.insert(name).second) {
                std::string candidate;
                int suffix = 1;
                do {
                    candidate = name + "#" + std::to_string(suffix++);
                } while (!usedNames.insert(candidate).second);
                name = candidate;
            }
            Mat4 bindWorld;
            std::memcpy(bindWorld.data, bone.bindWorld, sizeof(float) * 16);
            const int32_t added =
                skeleton->AddBone(Bone(name, bone.parent, bindWorld));
            if (added != static_cast<int32_t>(skeleton->GetBoneCount()) - 1) {
                return Fail(std::move(result),
                            MeshRuntimeStatus::InvalidAsset,
                            "SKIN_BONE_ADD_FAILED: " + resolved.assetPath);
            }
        }
        for (const auto& vertex : read.mesh.vertices) {
            if (!(vertex.flags & AssetImport::kVertexFlagSkinValid))
                continue;
            for (uint32_t boneIndex : vertex.boneIndices) {
                if (boneIndex >= read.mesh.bones.size()) {
                    return Fail(std::move(result),
                                MeshRuntimeStatus::InvalidAsset,
                                "SKIN_BONE_INDEX_OUT_OF_RANGE: " +
                                    resolved.assetPath);
                }
            }
        }
        std::vector<SkinnedVertex> skinnedVertices;
        skinnedVertices.reserve(read.mesh.vertices.size());
        for (const auto& vertex : read.mesh.vertices) {
            SkinnedVertex sv;
            sv.position = Vec3(vertex.position[0], vertex.position[1],
                               vertex.position[2]);
            sv.normal = Vec3(vertex.normal[0], vertex.normal[1],
                             vertex.normal[2]);
            sv.texCoord = Vec2(vertex.uv0[0], vertex.uv0[1]);
            sv.tangent = Vec4(vertex.tangent[0], vertex.tangent[1],
                              vertex.tangent[2],
                              (vertex.flags &
                                   AssetImport::kVertexFlagTangentNegHanded) != 0
                                  ? -1.0f
                                  : 1.0f);
            sv.color = Vec4(vertex.color[0], vertex.color[1],
                            vertex.color[2], vertex.color[3]);
            sv.uv1 = Vec2(vertex.uv1[0], vertex.uv1[1]);
            sv.uv2 = Vec2(vertex.uv2[0], vertex.uv2[1]);
            for (int c = 0; c < 4; ++c) {
                sv.boneIndices[c] = vertex.boneIndices[c];
                sv.boneWeights[c] = vertex.boneWeights[c];
            }
            skinnedVertices.push_back(sv);
        }
        result.skeleton = skeleton;
        result.skinnedMesh =
            std::make_shared<SkinnedMesh>(std::move(skinnedVertices),
                                          read.mesh.indices);

    }

    if (!read.mesh.morphTargets.empty()) {
        auto morphs = std::make_shared<MorphSet>();
        morphs->targetCount = static_cast<uint32_t>(std::min<size_t>(
            read.mesh.morphTargets.size(), MorphSet::kMaxTargets));
        morphs->vertexCount =
            static_cast<uint32_t>(read.mesh.vertices.size());
        morphs->deltas.resize(
            static_cast<size_t>(morphs->targetCount) * morphs->vertexCount);
        bool anyNormals = false;
        bool anyTangents = false;
        for (uint32_t t = 0; t < morphs->targetCount; ++t) {
            anyNormals = anyNormals ||
                         read.mesh.morphTargets[t].normalDeltas.size() ==
                             morphs->vertexCount;
            anyTangents = anyTangents ||
                          read.mesh.morphTargets[t].tangentDeltas.size() ==
                              morphs->vertexCount;
        }
        if (anyNormals) {
            morphs->normalDeltas.assign(
                static_cast<size_t>(morphs->targetCount) *
                    morphs->vertexCount,
                Vec3(0.0f, 0.0f, 0.0f));
        }
        if (anyTangents) {
            morphs->tangentDeltas.assign(
                static_cast<size_t>(morphs->targetCount) *
                    morphs->vertexCount,
                Vec3(0.0f, 0.0f, 0.0f));
        }
        for (uint32_t t = 0; t < morphs->targetCount; ++t) {
            const auto& target = read.mesh.morphTargets[t];
            if (target.deltas.size() != morphs->vertexCount)
                continue;
            for (uint32_t vi = 0; vi < morphs->vertexCount; ++vi) {
                const auto& d = target.deltas[vi];
                morphs->deltas[static_cast<size_t>(t) * morphs->vertexCount +
                               vi] = Vec3(d[0], d[1], d[2]);
            }
            if (morphs->HasNormalDeltas() &&
                target.normalDeltas.size() == morphs->vertexCount) {
                for (uint32_t vi = 0; vi < morphs->vertexCount; ++vi) {
                    const auto& d = target.normalDeltas[vi];
                    morphs->normalDeltas[
                        static_cast<size_t>(t) * morphs->vertexCount + vi] =
                        Vec3(d[0], d[1], d[2]);
                }
            }
            if (morphs->HasTangentDeltas() &&
                target.tangentDeltas.size() == morphs->vertexCount) {
                for (uint32_t vi = 0; vi < morphs->vertexCount; ++vi) {
                    const auto& d = target.tangentDeltas[vi];
                    morphs->tangentDeltas[
                        static_cast<size_t>(t) * morphs->vertexCount + vi] =
                        Vec3(d[0], d[1], d[2]);
                }
            }
            if (t < read.mesh.morphDefaultWeights.size())
                morphs->defaultWeights[t] =
                    read.mesh.morphDefaultWeights[t];
        }
        if (morphs->IsValid())
            result.morphs = std::move(morphs);
    }
        // S4 clips: track names use the skeleton's deduplicated bone
        // names ("<Bone>.<property>"), values are absolute local TRS
        // (position units, rotation euler degrees, scale) — exactly
        // what AnimationPose::EvaluateFromTimeline consumes. Timelines
        // stay paused (Stopped): the editor scrub channel Seeks them,
        // and no transport auto-plays them in edit mode.
        for (size_t ci = 0; ci < read.mesh.animations.size(); ++ci) {
            const auto& clip = read.mesh.animations[ci];
            auto timeline = std::make_shared<AnimationLocalTimeline>(
                clip.name.empty() ? "clip" + std::to_string(ci) : clip.name);
            timeline->SetDuration(clip.duration);
            bool anyTrack = false;
            for (const auto& track : clip.tracks) {
                if (track.keys.empty())
                    continue;
                if (!result.skeleton)
                    continue;
                if (track.bone < 0 ||
                    track.bone >= static_cast<int32_t>(result.skeleton->GetBoneCount())) {
                    return Fail(std::move(result),
                                MeshRuntimeStatus::InvalidAsset,
                                "ANIMATION_BONE_INDEX_OUT_OF_RANGE: " +
                                    resolved.assetPath);
                }
                const std::string& boneName =
                    result.skeleton->GetBone(track.bone).name;
                AnimationTrack& target =
                    timeline->AddFloatTrack(boneName + "." + track.property);
                target.SetPropertyType(AnimationPropertyType::Vec3);
                if (track.interpolation == 1)
                    target.SetInterpolation(AnimationInterpolation::Step);
                for (const auto& key : track.keys) {
                    target.AddKeyFrame(KeyFrameVec3{
                        key.time,
                        Vec3(key.value[0], key.value[1], key.value[2])});
                }
                anyTrack = true;
            }
            for (const auto& mtrack : clip.morphTracks) {
                if (mtrack.keys.empty() || mtrack.target < 0 ||
                    mtrack.target >=
                        static_cast<int32_t>(MorphSet::kMaxTargets))
                    continue;
                AnimationTrack& mtarget = timeline->AddFloatTrack(
                    "$morph" + std::to_string(mtrack.target));
                if (mtrack.interpolation == 1)
                    mtarget.SetInterpolation(AnimationInterpolation::Step);
                for (const auto& key : mtrack.keys)
                    mtarget.AddKeyFrame(
                        KeyFrameFloat{key.time, key.value});
                anyTrack = true;
            }
            if (anyTrack)
                result.animations.push_back(std::move(timeline));
        }


    AssetImport::MaterialAssetIo io;
    io.readBytes = [&resolver](const std::string& path,
                               std::vector<uint8_t>& out) {
        return resolver.ReadProjectFile(path, out);
    };
    io.toAbsolutePath = [&resolver](const std::string& path) {
        return resolver.AbsoluteProjectPath(path);
    };
    AssetImport::MaterialBindingBuildOptions bindingOptions;
    bindingOptions.textureCache = &textureCache;
    bindingOptions.factory = &factory;
    const AssetImport::MeshMaterialBindingResult binding =
        AssetImport::BuildMeshMaterialBinding(
            resolved.assetPath, read.mesh.materialNames,
            resolver.CommittedEntries(), io, bindingOptions);
    if (!binding.ok) {
        const bool textureFailure =
            binding.stage == AssetImport::MaterialBindingFailureStage::TextureAsset ||
            binding.stage == AssetImport::MaterialBindingFailureStage::GpuUpload;
        return Fail(std::move(result),
                    textureFailure ? MeshRuntimeStatus::TextureBindingFailure
                                   : MeshRuntimeStatus::MaterialBindingFailure,
                    binding.error);
    }

    auto cpuMesh = std::make_shared<Mesh>();
    cpuMesh->SetVertices(upload.input.vertices);
    cpuMesh->SetIndices(upload.input.indices);
    std::vector<MeshSpan> cpuSpans;
    cpuSpans.reserve(upload.input.spans.size());
    for (size_t i = 0; i < upload.input.spans.size(); ++i) {
        const MeshGpuSpan& span = upload.input.spans[i];
        MeshSpan cpuSpan;
        cpuSpan.firstIndex = span.firstIndex;
        cpuSpan.indexCount = span.indexCount;
        cpuSpan.materialIndex = span.materialIndex;
        if (i < read.mesh.primitives.size()) {
            const auto& primitive = read.mesh.primitives[i];
            if (primitive.firstIndex == span.firstIndex &&
                primitive.indexCount == span.indexCount) {
                cpuSpan.nodeName = primitive.nodeName;
                for (int k = 0; k < 16; ++k)
                    cpuSpan.sourceTransform[static_cast<size_t>(k)] =
                        primitive.sourceTransform[k];
            }
        }
        cpuSpans.push_back(std::move(cpuSpan));
    }
    cpuMesh->SetSpans(cpuSpans);
    cpuMesh->SetVertexFlags(upload.input.vertexFlags);
    const std::shared_ptr<const MeshGpuResource> gpu =
        renderer.EnsureGpuMesh(cpuMesh, MeshComponent::FoldGuid(guid));
    if (!gpu) {
        return Fail(std::move(result), MeshRuntimeStatus::GPUUploadFailure,
                    "GPU_UPLOAD_FAILURE: " + resolved.assetPath);
    }
    if (resolver.CurrentCommittedRevision() != resolved.revision) {
        return Fail(std::move(result), MeshRuntimeStatus::NotCommitted,
                    "NOT_COMMITTED: revision changed during load");
    }

    result.ok = true;
    result.status = MeshRuntimeStatus::Ready;
    result.asset = std::make_shared<AssetImport::MeshAsset>(read.mesh);
    result.mesh = std::move(cpuMesh);
    result.key = gpu->Key();
    result.binding = binding.binding;
    result.spanCount = static_cast<uint32_t>(upload.input.spans.size());
    result.materialSlotCount = binding.binding->slotCount;
    result.warnings = binding.binding->warnings;
    return result;
}

} // namespace Engine
