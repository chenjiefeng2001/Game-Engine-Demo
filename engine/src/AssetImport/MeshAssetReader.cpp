#include "MeshAssetReader.h"

#include "MeshAssetWriter.h"
#include "ImportLimits.h"
#include "ImportDiagnostic.h"
#include "MeshImportIR.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>
#include <set>

namespace Engine::AssetImport {

namespace {

using Json = nlohmann::json;

MeshAssetReadResult Fail(const char* code, const std::string& detail) {
    MeshAssetReadResult r;
    r.ok = false;
    r.error = std::string(code) + ": " + detail;
    return r;
}

bool ReadU32Strict(const Json& j, uint32_t* out) {
    if (j.is_number_unsigned()) {
        const auto v = j.get<uint64_t>();
        if (v > 0xFFFFFFFFull) return false;
        *out = static_cast<uint32_t>(v);
        return true;
    }
    if (j.is_number_integer()) {
        const auto v = j.get<int64_t>();
        if (v < 0 || v > 0xFFFFFFFFll) return false;
        *out = static_cast<uint32_t>(v);
        return true;
    }
    return false;
}

bool ReadFloatStrict(const Json& j, float* out) {
    if (!j.is_number()) return false;
    const double v = j.get<double>();
    if (!std::isfinite(v)) return false;
    const float f = static_cast<float>(v);
    if (!std::isfinite(f)) return false; // overflow to inf
    *out = f;
    return true;
}

bool ReadFloatArray(const Json& j, float* out, size_t count) {
    if (!j.is_array() || j.size() != count) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!ReadFloatStrict(j[i], &out[i])) return false;
    }
    return true;
}

bool ReadStringArray(const Json& j, std::vector<std::string>* out) {
    if (!j.is_array()) return false;
    out->clear();
    out->reserve(j.size());
    for (const auto& item : j) {
        if (!item.is_string()) return false;
        out->push_back(item.get<std::string>());
    }
    return true;
}

const std::set<std::string>& AllowedRootKeys() {
    static const std::set<std::string> keys = {
        "format", "formatVersion", "sourceFile", "vertices", "indices",
        "primitives", "materialNames", "imageUris", "bones", "animations",
        "morphTargets", "morphDefaultWeights"};
    return keys;
}

} // namespace

MeshAssetReadResult ReadMeshAssetJson(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) {
        return Fail(kCodeMeshAssetParse, "empty asset bytes");
    }
    Json doc;
    try {
        doc = Json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& e) {
        return Fail(kCodeMeshAssetParse, std::string("JSON parse failed: ") + e.what());
    }
    if (!doc.is_object()) {
        return Fail(kCodeMeshAssetParse, "root must be a JSON object");
    }
    for (const auto& item : doc.items()) {
        if (AllowedRootKeys().find(item.key()) == AllowedRootKeys().end()) {
            return Fail(kCodeMeshAssetParse,
                        "unknown top-level field '" + item.key() + "'");
        }
    }
    if (!doc.contains("format") || !doc["format"].is_string() ||
        doc["format"].get<std::string>() != "mesh") {
        return Fail(kCodeMeshAssetParse, "format is not \"mesh\"");
    }
    if (!doc.contains("formatVersion")) {
        return Fail(kCodeMeshAssetUnsupportedVersion,
                    "formatVersion missing");
    }
    uint32_t version = 0;
    if (!ReadU32Strict(doc["formatVersion"], &version)) {
        return Fail(kCodeMeshAssetUnsupportedVersion,
                    "formatVersion is not an unsigned integer");
    }
    if (version != kMeshAssetFormatVersion &&
        version != kSkinnedMeshAssetFormatVersion) {
        return Fail(kCodeMeshAssetUnsupportedVersion,
                    "unsupported formatVersion " + std::to_string(version));
    }

    MeshAsset out;
    out.formatVersion = version;

    if (!doc.contains("sourceFile") || !doc["sourceFile"].is_string()) {
        return Fail(kCodeMeshAssetInvalid, "sourceFile must be a string");
    }
    out.sourceFile = doc["sourceFile"].get<std::string>();

    // ── vertices ─────────────────────────────────────────────────────────
    if (!doc.contains("vertices") || !doc["vertices"].is_array()) {
        return Fail(kCodeMeshAssetInvalid, "vertices must be an array");
    }
    const auto& verts = doc["vertices"];
    if (verts.size() > kMaxTotalVertices) {
        return Fail(kCodeMeshAssetInvalid, "vertex count exceeds limit");
    }
    out.vertices.reserve(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        const Json& v = verts[i];
        const std::string where = "vertices[" + std::to_string(i) + "]";
        if (!v.is_object()) {
            return Fail(kCodeMeshAssetInvalid, where + " must be an object");
        }
        static const std::set<std::string> vkeys = {
            "position", "normal", "uv0", "tangent", "flags",
            "boneIndices", "boneWeights", "color", "uv1", "uv2"};
        for (const auto& item : v.items()) {
            if (vkeys.find(item.key()) == vkeys.end()) {
                return Fail(kCodeMeshAssetInvalid,
                            where + " has unknown field '" + item.key() + "'");
            }
        }
        MeshAssetVertex vertex;
        if (!v.contains("position") ||
            !ReadFloatArray(v["position"], vertex.position, 3)) {
            return Fail(kCodeMeshAssetInvalid, where + ".position invalid");
        }
        if (!v.contains("normal") ||
            !ReadFloatArray(v["normal"], vertex.normal, 3)) {
            return Fail(kCodeMeshAssetInvalid, where + ".normal invalid");
        }
        if (!v.contains("uv0") || !ReadFloatArray(v["uv0"], vertex.uv0, 2)) {
            return Fail(kCodeMeshAssetInvalid, where + ".uv0 invalid");
        }
        if (!v.contains("tangent") ||
            !ReadFloatArray(v["tangent"], vertex.tangent, 3)) {
            return Fail(kCodeMeshAssetInvalid, where + ".tangent invalid");
        }
        uint32_t flags = 0;
        if (!v.contains("flags") || !ReadU32Strict(v["flags"], &flags)) {
            return Fail(kCodeMeshAssetInvalid, where + ".flags invalid");
        }
        constexpr uint32_t kKnownFlags =
            kVertexFlagNormalValid | kVertexFlagTangentValid |
            kVertexFlagUvValid | kVertexFlagSkinValid |
            kVertexFlagColorValid | kVertexFlagUv2Valid |
            kVertexFlagUv3Valid | kVertexFlagTangentNegHanded;
        if (flags > kKnownFlags) {
            return Fail(kCodeMeshAssetInvalid, where + ".flags has unknown bits");
        }
        vertex.flags = static_cast<uint8_t>(flags);
        const bool hasBones = v.contains("boneIndices");
        const bool hasWeights = v.contains("boneWeights");
        if (hasBones != hasWeights) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".boneIndices/.boneWeights must appear together");
        }
        if ((vertex.flags & kVertexFlagSkinValid) != 0 && !hasBones) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".flags claims skinning without bone arrays");
        }
        if (hasBones) {
            const Json& boneIdx = v["boneIndices"];
            const Json& boneW = v["boneWeights"];
            bool bonesOk = boneIdx.is_array() && boneIdx.size() == 4 &&
                           boneW.is_array() && boneW.size() == 4;
            if (bonesOk) {
                for (size_t c = 0; c < 4; ++c) {
                    uint32_t boneIndex = 0;
                    if (!ReadU32Strict(boneIdx[c], &boneIndex) ||
                        !boneW[c].is_number()) {
                        bonesOk = false;
                        break;
                    }
                    vertex.boneIndices[c] = boneIndex;
                    vertex.boneWeights[c] = boneW[c].get<float>();
                }
            }
            if (!bonesOk) {
                return Fail(kCodeMeshAssetInvalid,
                            where + ".boneIndices/.boneWeights invalid");
            }
        }
        const bool hasColor = v.contains("color");
        if ((vertex.flags & kVertexFlagColorValid) != 0 && !hasColor) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".flags claims color without color array");
        }
        if (hasColor) {
            if (!ReadFloatArray(v["color"], vertex.color, 4)) {
                return Fail(kCodeMeshAssetInvalid,
                            where + ".color invalid");
            }
            vertex.flags = static_cast<uint8_t>(vertex.flags |
                                                 kVertexFlagColorValid);
        }
        const bool hasUv1 = v.contains("uv1");
        if ((vertex.flags & kVertexFlagUv2Valid) != 0 && !hasUv1) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".flags claims uv1 without uv1 array");
        }
        if (hasUv1) {
            if (!ReadFloatArray(v["uv1"], vertex.uv1, 2)) {
                return Fail(kCodeMeshAssetInvalid, where + ".uv1 invalid");
            }
            vertex.flags = static_cast<uint8_t>(vertex.flags |
                                                 kVertexFlagUv2Valid);
        }
        const bool hasUv2 = v.contains("uv2");
        if ((vertex.flags & kVertexFlagUv3Valid) != 0 && !hasUv2) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".flags claims uv2 without uv2 array");
        }
        if (hasUv2) {
            if (!ReadFloatArray(v["uv2"], vertex.uv2, 2)) {
                return Fail(kCodeMeshAssetInvalid, where + ".uv2 invalid");
            }
            vertex.flags = static_cast<uint8_t>(vertex.flags |
                                                 kVertexFlagUv3Valid);
        }
        out.vertices.push_back(vertex);
    }

    // ── indices ──────────────────────────────────────────────────────────
    if (!doc.contains("indices") || !doc["indices"].is_array()) {
        return Fail(kCodeMeshAssetInvalid, "indices must be an array");
    }
    const auto& idx = doc["indices"];
    if (idx.size() > kMaxTotalVertices * 3ull) {
        return Fail(kCodeMeshAssetInvalid, "index count exceeds limit");
    }
    out.indices.reserve(idx.size());
    for (size_t i = 0; i < idx.size(); ++i) {
        uint32_t value = 0;
        if (!ReadU32Strict(idx[i], &value)) {
            return Fail(kCodeMeshAssetInvalid,
                        "indices[" + std::to_string(i) + "] invalid");
        }
        if (value >= out.vertices.size()) {
            return Fail(kCodeMeshAssetInvalid,
                        "indices[" + std::to_string(i) +
                            "] out of vertex range");
        }
        out.indices.push_back(value);
    }
    if (out.indices.size() % 3 != 0) {
        return Fail(kCodeMeshAssetInvalid,
                    "index count is not a multiple of 3 (TRIANGLES only)");
    }

    // ── materialNames ────────────────────────────────────────────────────
    if (!doc.contains("materialNames") ||
        !ReadStringArray(doc["materialNames"], &out.materialNames)) {
        return Fail(kCodeMeshAssetInvalid,
                    "materialNames must be an array of strings");
    }
    if (out.materialNames.size() > kMaxMaterials) {
        return Fail(kCodeMeshAssetInvalid, "materialNames exceeds limit");
    }

    // ── primitives ───────────────────────────────────────────────────────
    if (!doc.contains("primitives") || !doc["primitives"].is_array()) {
        return Fail(kCodeMeshAssetInvalid, "primitives must be an array");
    }
    const auto& prims = doc["primitives"];
    if (prims.size() > kMaxPrimitives) {
        return Fail(kCodeMeshAssetInvalid, "primitives exceeds limit");
    }
    out.primitives.reserve(prims.size());
    uint64_t prevEnd = 0;
    for (size_t i = 0; i < prims.size(); ++i) {
        const Json& p = prims[i];
        const std::string where = "primitives[" + std::to_string(i) + "]";
        if (!p.is_object()) {
            return Fail(kCodeMeshAssetInvalid, where + " must be an object");
        }
        static const std::set<std::string> pkeys = {
            "firstIndex", "indexCount", "materialIndex", "nodeName",
            "sourceTransform"};
        for (const auto& item : p.items()) {
            if (pkeys.find(item.key()) == pkeys.end()) {
                return Fail(kCodeMeshAssetInvalid,
                            where + " has unknown field '" + item.key() + "'");
            }
        }
        MeshAssetSpan span;
        uint32_t firstIndex = 0, indexCount = 0;
        if (!p.contains("firstIndex") ||
            !ReadU32Strict(p["firstIndex"], &firstIndex)) {
            return Fail(kCodeMeshAssetInvalid, where + ".firstIndex invalid");
        }
        if (!p.contains("indexCount") ||
            !ReadU32Strict(p["indexCount"], &indexCount) || indexCount == 0) {
            return Fail(kCodeMeshAssetInvalid, where + ".indexCount invalid");
        }
        const uint64_t end =
            static_cast<uint64_t>(firstIndex) + static_cast<uint64_t>(indexCount);
        if (end > out.indices.size()) {
            return Fail(kCodeMeshAssetInvalid, where + " exceeds index range");
        }
        if (static_cast<uint64_t>(firstIndex) < prevEnd) {
            return Fail(kCodeMeshAssetInvalid, where + " overlaps previous span");
        }
        prevEnd = end;
        span.firstIndex = firstIndex;
        span.indexCount = indexCount;
        if (!p.contains("materialIndex")) {
            return Fail(kCodeMeshAssetInvalid, where + ".materialIndex missing");
        }
        if (p["materialIndex"].is_null()) {
            span.materialIndex = 0xFFFFFFFFu;
        } else {
            uint32_t mi = 0;
            if (!ReadU32Strict(p["materialIndex"], &mi) ||
                mi >= out.materialNames.size()) {
                return Fail(kCodeMeshAssetInvalid,
                            where + ".materialIndex out of range");
            }
            span.materialIndex = mi;
        }
        if (!p.contains("nodeName") || !p["nodeName"].is_string()) {
            return Fail(kCodeMeshAssetInvalid, where + ".nodeName invalid");
        }
        span.nodeName = p["nodeName"].get<std::string>();
        if (!p.contains("sourceTransform") ||
            !ReadFloatArray(p["sourceTransform"], span.sourceTransform, 16)) {
            return Fail(kCodeMeshAssetInvalid,
                        where + ".sourceTransform invalid");
        }
        out.primitives.push_back(std::move(span));
    }
    // Structural consistency: empty index stream implies no spans; spans
    // without indices are rejected above (end > size would fire).
    if (out.indices.empty() && !out.primitives.empty()) {
        return Fail(kCodeMeshAssetInvalid, "primitives without indices");
    }

    // ── bones (v2, optional) ─────────────────────────────────────────────
    if (doc.contains("bones")) {
        if (version < kSkinnedMeshAssetFormatVersion) {
            return Fail(kCodeMeshAssetInvalid,
                        "bones require formatVersion 2");
        }
        const Json& bones = doc["bones"];
        if (!bones.is_array() || bones.size() > kMaxTotalVertices) {
            return Fail(kCodeMeshAssetInvalid, "bones must be a bounded array");
        }
        out.bones.reserve(bones.size());
        for (size_t i = 0; i < bones.size(); ++i) {
            const Json& b = bones[i];
            const std::string where = "bones[" + std::to_string(i) + "]";
            if (!b.is_object()) {
                return Fail(kCodeMeshAssetInvalid, where + " must be an object");
            }
            static const std::set<std::string> bkeys = {
                "name", "parent", "bindWorld", "inverseBind"};
            for (const auto& item : b.items()) {
                if (bkeys.find(item.key()) == bkeys.end()) {
                    return Fail(kCodeMeshAssetInvalid,
                                where + " has unknown field '" + item.key() + "'");
                }
            }
            MeshAssetBone bone;
            if (!b.contains("name") || !b["name"].is_string()) {
                return Fail(kCodeMeshAssetInvalid, where + ".name invalid");
            }
            bone.name = b["name"].get<std::string>();
            int64_t parent = 0;
            if (!b.contains("parent") || !b["parent"].is_number_integer() ||
                (parent = b["parent"].get<int64_t>()) < -1 ||
                parent >= static_cast<int64_t>(bones.size()) ||
                parent == static_cast<int64_t>(i)) {
                return Fail(kCodeMeshAssetInvalid, where + ".parent invalid");
            }
            bone.parent = static_cast<int32_t>(parent);
            if (!b.contains("bindWorld") ||
                !ReadFloatArray(b["bindWorld"], bone.bindWorld, 16) ||
                !b.contains("inverseBind") ||
                !ReadFloatArray(b["inverseBind"], bone.inverseBind, 16)) {
                return Fail(kCodeMeshAssetInvalid,
                            where + ".bindWorld/.inverseBind invalid");
            }
            out.bones.push_back(std::move(bone));
        }
    }

    // ── morphTargets (v2, optional) ──────────────────────────────────────
    if (doc.contains("morphTargets")) {
        if (version < kSkinnedMeshAssetFormatVersion) {
            return Fail(kCodeMeshAssetInvalid,
                        "morphTargets require formatVersion 2");
        }
        const Json& targets = doc["morphTargets"];
        if (!targets.is_array() || targets.size() > 8) {
            return Fail(kCodeMeshAssetInvalid,
                        "morphTargets must be a bounded array");
        }
        for (size_t ti = 0; ti < targets.size(); ++ti) {
            const Json& targetJson = targets[ti];
            const std::string where =
                "morphTargets[" + std::to_string(ti) + "]";
            if (!targetJson.is_object() ||
                !targetJson.contains("positions") ||
                !targetJson["positions"].is_array() ||
                targetJson["positions"].size() != out.vertices.size() * 3) {
                return Fail(kCodeMeshAssetInvalid,
                            where + " positions must align with vertices");
            }
            MeshAssetMorphTarget target;
            target.deltas.reserve(out.vertices.size());
            const Json& flat = targetJson["positions"];
            for (size_t vi = 0; vi < out.vertices.size(); ++vi) {
                std::array<float, 3> delta{};
                bool finite = true;
                for (int c = 0; c < 3; ++c) {
                    const Json& component = flat[vi * 3 + c];
                    if (!component.is_number()) {
                        return Fail(kCodeMeshAssetInvalid,
                                    where + " positions must be numbers");
                    }
                    delta[static_cast<size_t>(c)] =
                        component.get<float>();
                    finite = finite && std::isfinite(delta[static_cast<size_t>(c)]);
                }
                if (!finite) {
                    return Fail(kCodeMeshAssetInvalid,
                                where + " positions must be finite");
                }
                target.deltas.push_back(delta);
            }
            if (targetJson.contains("normals")) {
                const Json& flatNormals = targetJson["normals"];
                if (!flatNormals.is_array() ||
                    flatNormals.size() != out.vertices.size() * 3) {
                    return Fail(kCodeMeshAssetInvalid,
                                where + " normals must align with vertices");
                }
                target.normalDeltas.reserve(out.vertices.size());
                for (size_t vi = 0; vi < out.vertices.size(); ++vi) {
                    std::array<float, 3> delta{};
                    bool finite = true;
                    for (int c = 0; c < 3; ++c) {
                        const Json& component = flatNormals[vi * 3 + c];
                        if (!component.is_number()) {
                            return Fail(kCodeMeshAssetInvalid,
                                        where + " normals must be numbers");
                        }
                        delta[static_cast<size_t>(c)] =
                            component.get<float>();
                        finite = finite &&
                                 std::isfinite(delta[static_cast<size_t>(c)]);
                    }
                    if (!finite) {
                        return Fail(kCodeMeshAssetInvalid,
                                    where + " normals must be finite");
                    }
                    target.normalDeltas.push_back(delta);
                }
            }
            if (targetJson.contains("tangents")) {
                const Json& flatTangents = targetJson["tangents"];
                if (!flatTangents.is_array() ||
                    flatTangents.size() != out.vertices.size() * 3) {
                    return Fail(kCodeMeshAssetInvalid,
                                where + " tangents must align with vertices");
                }
                target.tangentDeltas.reserve(out.vertices.size());
                for (size_t vi = 0; vi < out.vertices.size(); ++vi) {
                    std::array<float, 3> delta{};
                    bool finite = true;
                    for (int c = 0; c < 3; ++c) {
                        const Json& component = flatTangents[vi * 3 + c];
                        if (!component.is_number()) {
                            return Fail(kCodeMeshAssetInvalid,
                                        where + " tangents must be numbers");
                        }
                        delta[static_cast<size_t>(c)] =
                            component.get<float>();
                        finite = finite &&
                                 std::isfinite(delta[static_cast<size_t>(c)]);
                    }
                    if (!finite) {
                        return Fail(kCodeMeshAssetInvalid,
                                    where + " tangents must be finite");
                    }
                    target.tangentDeltas.push_back(delta);
                }
            }
            out.morphTargets.push_back(std::move(target));
        }
        if (doc.contains("morphDefaultWeights")) {
            const Json& defaults = doc["morphDefaultWeights"];
            if (!defaults.is_array() || defaults.size() > 8) {
                return Fail(kCodeMeshAssetInvalid,
                            "morphDefaultWeights must be a bounded array");
            }
            for (const auto& entry : defaults) {
                if (!entry.is_number() ||
                    !std::isfinite(entry.get<float>())) {
                    return Fail(kCodeMeshAssetInvalid,
                                "morphDefaultWeights must be finite numbers");
                }
                out.morphDefaultWeights.push_back(entry.get<float>());
            }
        }
    }

    // ── animations (v2, optional) ────────────────────────────────────────
    if (doc.contains("animations")) {
        if (version < kSkinnedMeshAssetFormatVersion) {
            return Fail(kCodeMeshAssetInvalid,
                        "animations require formatVersion 2");
        }
        const Json& clips = doc["animations"];
        if (!clips.is_array() || clips.size() > 256) {
            return Fail(kCodeMeshAssetInvalid,
                        "animations must be a bounded array");
        }
        for (size_t ci = 0; ci < clips.size(); ++ci) {
            const Json& clipJson = clips[ci];
            const std::string where = "animations[" + std::to_string(ci) + "]";
            if (!clipJson.is_object() ||
                !clipJson.contains("name") || !clipJson["name"].is_string() ||
                !clipJson.contains("duration") ||
                !clipJson["duration"].is_number() ||
                !clipJson.contains("tracks") || !clipJson["tracks"].is_array()) {
                return Fail(kCodeMeshAssetInvalid, where + " invalid");
            }
            MeshAssetAnimation clip;
            clip.name = clipJson["name"].get<std::string>();
            clip.duration = clipJson["duration"].get<float>();
            if (!std::isfinite(clip.duration) || clip.duration < 0.0f) {
                return Fail(kCodeMeshAssetInvalid, where + ".duration invalid");
            }
            const Json& tracks = clipJson["tracks"];
            for (size_t ti = 0; ti < tracks.size(); ++ti) {
                const Json& trackJson = tracks[ti];
                const std::string trackWhere =
                    where + ".tracks[" + std::to_string(ti) + "]";
                if (!trackJson.is_object() ||
                    !trackJson.contains("bone") ||
                    !trackJson["bone"].is_number_integer() ||
                    !trackJson.contains("property") ||
                    !trackJson["property"].is_string() ||
                    !trackJson.contains("keys") ||
                    !trackJson["keys"].is_array()) {
                    return Fail(kCodeMeshAssetInvalid, trackWhere + " invalid");
                }
                MeshAssetAnimationTrack track;
                const int64_t boneIndex = trackJson["bone"].get<int64_t>();
                if (boneIndex < 0 ||
                    boneIndex >= static_cast<int64_t>(out.bones.size())) {
                    return Fail(kCodeMeshAssetInvalid,
                                trackWhere + ".bone out of range");
                }
                track.bone = static_cast<int32_t>(boneIndex);
                track.property = trackJson["property"].get<std::string>();
                if (track.property != "position" &&
                    track.property != "rotation" &&
                    track.property != "scale") {
                    return Fail(kCodeMeshAssetInvalid,
                                trackWhere + ".property invalid");
                }
                if (trackJson.contains("interpolation")) {
                    if (!trackJson["interpolation"].is_string()) {
                        return Fail(kCodeMeshAssetInvalid,
                                    trackWhere + ".interpolation invalid");
                    }
                    const std::string mode =
                        trackJson["interpolation"].get<std::string>();
                    if (mode == "STEP") {
                        track.interpolation = 1;
                    } else if (mode != "LINEAR") {
                        return Fail(kCodeMeshAssetInvalid,
                                    trackWhere + ".interpolation invalid");
                    }
                }
                const Json& keys = trackJson["keys"];
                if (keys.size() > kMaxTotalVertices) {
                    return Fail(kCodeMeshAssetInvalid,
                                trackWhere + ".keys exceeds limit");
                }
                for (const auto& keyJson : keys) {
                    if (!keyJson.is_object() || !keyJson.contains("time") ||
                        !keyJson["time"].is_number() ||
                        !keyJson.contains("value")) {
                        return Fail(kCodeMeshAssetInvalid,
                                    trackWhere + ".keys[] invalid");
                    }
                    MeshAssetAnimationTrack::Key key;
                    const float time = keyJson["time"].get<float>();
                    if (!std::isfinite(time) || time < 0.0f ||
                        !ReadFloatArray(keyJson["value"], key.value, 3)) {
                        return Fail(kCodeMeshAssetInvalid,
                                    trackWhere + ".keys[] invalid");
                    }
                    key.time = time;
                    bool finite = true;
                    for (float v : key.value) finite = finite && std::isfinite(v);
                    if (!finite) {
                        return Fail(kCodeMeshAssetInvalid,
                                    trackWhere + ".keys[] invalid");
                    }
                    track.keys.push_back(key);
                }
                clip.tracks.push_back(std::move(track));
            }
            if (clipJson.contains("morphTracks")) {
                const Json& morphTracks = clipJson["morphTracks"];
                if (!morphTracks.is_array()) {
                    return Fail(kCodeMeshAssetInvalid,
                                where + ".morphTracks invalid");
                }
                for (size_t mi = 0; mi < morphTracks.size(); ++mi) {
                    const Json& mtrackJson = morphTracks[mi];
                    const std::string mwhere =
                        where + ".morphTracks[" + std::to_string(mi) + "]";
                    if (!mtrackJson.is_object() ||
                        !mtrackJson.contains("target") ||
                        !mtrackJson["target"].is_number_integer() ||
                        !mtrackJson.contains("keys") ||
                        !mtrackJson["keys"].is_array() ||
                        mtrackJson["keys"].size() > kMaxTotalVertices) {
                        return Fail(kCodeMeshAssetInvalid,
                                    mwhere + " invalid");
                    }
                    MeshAssetMorphTrack mtrack;
                    const int64_t targetIndex =
                        mtrackJson["target"].get<int64_t>();
                    if (targetIndex < 0 ||
                        targetIndex >=
                            static_cast<int64_t>(out.morphTargets.size())) {
                        return Fail(kCodeMeshAssetInvalid,
                                    mwhere + ".target out of range");
                    }
                    mtrack.target = static_cast<int32_t>(targetIndex);
                    if (mtrackJson.contains("interpolation")) {
                        if (!mtrackJson["interpolation"].is_string()) {
                            return Fail(kCodeMeshAssetInvalid,
                                        mwhere + ".interpolation invalid");
                        }
                        const std::string mode =
                            mtrackJson["interpolation"].get<std::string>();
                        if (mode == "STEP") {
                            mtrack.interpolation = 1;
                        } else if (mode != "LINEAR") {
                            return Fail(kCodeMeshAssetInvalid,
                                        mwhere + ".interpolation invalid");
                        }
                    }
                    for (const auto& keyJson : mtrackJson["keys"]) {
                        if (!keyJson.is_object() ||
                            !keyJson.contains("time") ||
                            !keyJson["time"].is_number() ||
                            !keyJson.contains("value") ||
                            !keyJson["value"].is_number()) {
                            return Fail(kCodeMeshAssetInvalid,
                                        mwhere + ".keys[] invalid");
                        }
                        MeshAssetMorphTrack::Key key;
                        key.time = keyJson["time"].get<float>();
                        key.value = keyJson["value"].get<float>();
                        if (!std::isfinite(key.time) || key.time < 0.0f ||
                            !std::isfinite(key.value)) {
                            return Fail(kCodeMeshAssetInvalid,
                                        mwhere + ".keys[] invalid");
                        }
                        mtrack.keys.push_back(key);
                    }
                    clip.morphTracks.push_back(std::move(mtrack));
                }
            }
            out.animations.push_back(std::move(clip));
        }
    }

    // ── imageUris ────────────────────────────────────────────────────────
    if (!doc.contains("imageUris") || !doc["imageUris"].is_array()) {
        return Fail(kCodeMeshAssetInvalid, "imageUris must be an array");
    }
    const auto& imgs = doc["imageUris"];
    if (imgs.size() > kMaxImages) {
        return Fail(kCodeMeshAssetInvalid, "imageUris exceeds limit");
    }
    out.images.reserve(imgs.size());
    for (size_t i = 0; i < imgs.size(); ++i) {
        const Json& im = imgs[i];
        const std::string where = "imageUris[" + std::to_string(i) + "]";
        if (!im.is_object()) {
            return Fail(kCodeMeshAssetInvalid, where + " must be an object");
        }
        static const std::set<std::string> ikeys = {"uri", "mimeType"};
        for (const auto& item : im.items()) {
            if (ikeys.find(item.key()) == ikeys.end()) {
                return Fail(kCodeMeshAssetInvalid,
                            where + " has unknown field '" + item.key() + "'");
            }
        }
        MeshAssetImageRef ref;
        if (!im.contains("uri") || !im["uri"].is_string() ||
            !im.contains("mimeType") || !im["mimeType"].is_string()) {
            return Fail(kCodeMeshAssetInvalid, where + " requires uri/mimeType strings");
        }
        ref.uri = im["uri"].get<std::string>();
        ref.mimeType = im["mimeType"].get<std::string>();
        out.images.push_back(std::move(ref));
    }

    MeshAssetReadResult result;
    result.ok = true;
    result.mesh = std::move(out);
    return result;
}

} // namespace Engine::AssetImport
