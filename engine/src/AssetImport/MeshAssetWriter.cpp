#include "MeshAssetWriter.h"

#include <nlohmann/json.hpp>

namespace Engine::AssetImport {

namespace {

using Json = nlohmann::json;

Json Vec3(const float* v) { return Json::array({v[0], v[1], v[2]}); }
Json Vec2(const float* v) { return Json::array({v[0], v[1]}); }
Json Vec4(const float* v) { return Json::array({v[0], v[1], v[2], v[3]}); }
Json Mat16(const float* m) {
    return Json::array({m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8],
                        m[9], m[10], m[11], m[12], m[13], m[14], m[15]});
}
Json TexRef(const TextureReferenceIR& ref) {
    Json j = Json::object({{"present", ref.present},
                           {"imageIndex", ref.present ? static_cast<uint64_t>(ref.imageIndex)
                                                   : 0xFFFFFFFFull}});
    if (!ref.resolvedAssetPath.empty())
        j["assetPath"] = ref.resolvedAssetPath;
    if (ref.texCoord != 0)
        j["texCoord"] = static_cast<uint64_t>(ref.texCoord);
    if (ref.hasUvTransform) {
        j["uvTransform"] = Json::object({
            {"offset", Json::array({ref.uvOffset[0], ref.uvOffset[1]})},
            {"rotation", static_cast<double>(ref.uvRotation)},
            {"scale", Json::array({ref.uvScale[0], ref.uvScale[1]})},
            {"center", Json::array({ref.uvCenter[0], ref.uvCenter[1]})}});
    }
    return j;
}

} // namespace

std::string SerializeMeshAssetJson(const MeshImportIR& ir) {
    Json doc;
    bool hasSkin = !ir.bones.empty() || !ir.animations.empty() ||
                   !ir.morphTargets.empty();
    if (!hasSkin)
        for (const ImportVertex& v : ir.vertices)
            if (v.flags & (kVertexFlagSkinValid | kVertexFlagColorValid |
                           kVertexFlagUv2Valid)) {
                hasSkin = true;
                break;
            }
    doc["format"] = "mesh";
    doc["formatVersion"] =
        hasSkin ? kSkinnedMeshAssetFormatVersion : kMeshAssetFormatVersion;
    doc["sourceFile"] = ir.sourceFile;
    Json verts = Json::array();
    for (const ImportVertex& v : ir.vertices) {
        Json jv = Json::object();
        jv["position"] = Vec3(v.position);
        jv["normal"] = Vec3(v.normal);
        jv["uv0"] = Vec2(v.uv0);
        jv["tangent"] = Vec3(v.tangent);
        jv["flags"] = static_cast<uint64_t>(v.flags);
        if (hasSkin) {
            jv["boneIndices"] = Json::array({
                static_cast<uint64_t>(v.boneIndices[0]),
                static_cast<uint64_t>(v.boneIndices[1]),
                static_cast<uint64_t>(v.boneIndices[2]),
                static_cast<uint64_t>(v.boneIndices[3])});
            jv["boneWeights"] = Json::array({
                static_cast<double>(v.boneWeights[0]),
                static_cast<double>(v.boneWeights[1]),
                static_cast<double>(v.boneWeights[2]),
                static_cast<double>(v.boneWeights[3])});
            if (v.flags & kVertexFlagColorValid) {
                jv["color"] = Json::array({
                    static_cast<double>(v.color[0]),
                    static_cast<double>(v.color[1]),
                    static_cast<double>(v.color[2]),
                    static_cast<double>(v.color[3])});
            }
            if (v.flags & kVertexFlagUv2Valid) {
                jv["uv1"] = Json::array({
                    static_cast<double>(v.uv1[0]),
                    static_cast<double>(v.uv1[1])});
            }
        }
        verts.push_back(jv);
    }
    doc["vertices"] = verts;
    Json indices = Json::array();
    for (const uint32_t i : ir.indices)
        indices.push_back(static_cast<uint64_t>(i));
    doc["indices"] = indices;
    Json prims = Json::array();
    for (const MeshPrimitiveIR& p : ir.primitives) {
        Json jp = Json::object();
        jp["firstIndex"] = static_cast<uint64_t>(p.firstIndex);
        jp["indexCount"] = static_cast<uint64_t>(p.indexCount);
        if (p.materialIndex != 0xFFFFFFFFu) {
            jp["materialIndex"] = static_cast<uint64_t>(p.materialIndex);
        } else {
            jp["materialIndex"] = Json();
        }
        jp["nodeName"] = p.nodeName;
        jp["sourceTransform"] = Mat16(p.sourceTransform);
        prims.push_back(jp);
    }
    doc["primitives"] = prims;
    if (!ir.bones.empty()) {
        Json bones = Json::array();
        for (const BoneIR& bone : ir.bones) {
            Json jb = Json::object();
            jb["name"] = bone.name;
            jb["parent"] = static_cast<int64_t>(bone.parent);
            jb["bindWorld"] = Mat16(bone.bindWorld);
            jb["inverseBind"] = Mat16(bone.inverseBind);
            bones.push_back(jb);
        }
        doc["bones"] = bones;
    }
    if (!ir.animations.empty()) {
        Json clips = Json::array();
        for (const AnimationClipIR& clip : ir.animations) {
            Json jc = Json::object();
            jc["name"] = clip.name;
            jc["duration"] = static_cast<double>(clip.duration);
            Json tracks = Json::array();
            for (const AnimationTrackIR& track : clip.tracks) {
                Json jt = Json::object();
                jt["bone"] = static_cast<int64_t>(track.bone);
                jt["property"] = track.property;
                jt["interpolation"] =
                    track.interpolation == 1 ? "STEP" : "LINEAR";
                Json keys = Json::array();
                for (const auto& key : track.keys) {
                    Json jk = Json::object();
                    jk["time"] = static_cast<double>(key.time);
                    jk["value"] = Vec3(key.value);
                    keys.push_back(jk);
                }
                jt["keys"] = keys;
                tracks.push_back(jt);
            }
            jc["tracks"] = tracks;
            if (!clip.morphTracks.empty()) {
                Json morphTracks = Json::array();
                for (const MorphTrackIR& mtrack : clip.morphTracks) {
                    Json jm = Json::object();
                    jm["target"] = static_cast<int64_t>(mtrack.target);
                    jm["interpolation"] =
                        mtrack.interpolation == 1 ? "STEP" : "LINEAR";
                    Json mkeys = Json::array();
                    for (const auto& key : mtrack.keys) {
                        Json jk = Json::object();
                        jk["time"] = static_cast<double>(key.time);
                        jk["value"] = static_cast<double>(key.value);
                        mkeys.push_back(jk);
                    }
                    jm["keys"] = mkeys;
                    morphTracks.push_back(jm);
                }
                jc["morphTracks"] = morphTracks;
            }
            clips.push_back(jc);
        }
        doc["animations"] = clips;
    }
    if (!ir.morphTargets.empty()) {
        Json targets = Json::array();
        for (const MorphTargetIR& target : ir.morphTargets) {
            Json flat = Json::array();
            for (const auto& delta : target.positionDeltas)
                for (float component : delta)
                    flat.push_back(static_cast<double>(component));
            Json entry = Json::object({{"positions", flat}});
            bool anyNormal = false;
            for (const auto& delta : target.normalDeltas)
                for (float component : delta)
                    anyNormal = anyNormal || component != 0.0f;
            if (anyNormal) {
                Json flatNormals = Json::array();
                for (const auto& delta : target.normalDeltas)
                    for (float component : delta)
                        flatNormals.push_back(static_cast<double>(component));
                entry["normals"] = flatNormals;
            }
            targets.push_back(entry);
        }
        doc["morphTargets"] = targets;
        if (!ir.morphDefaultWeights.empty()) {
            Json defaults = Json::array();
            for (float w : ir.morphDefaultWeights)
                defaults.push_back(static_cast<double>(w));
            doc["morphDefaultWeights"] = defaults;
        }
    }
    Json mats = Json::array();
    for (const MaterialIR& m : ir.materials) {
        mats.push_back(m.name);
    }
    doc["materialNames"] = mats;
    Json images = Json::array();
    for (const TextureImageIR& img : ir.images) {
        Json ji = Json::object({{"uri", img.uri},
                                {"mimeType", img.mimeType}});
        images.push_back(ji);
    }
    doc["imageUris"] = images;
    return doc.dump();
}

std::string SerializeMaterialAssetJson(const MaterialIR& material,
                                       uint32_t slot) {
    Json doc;
    doc["format"] = "material";
    doc["formatVersion"] = kMeshAssetFormatVersion;
    doc["slot"] = static_cast<uint64_t>(slot);
    doc["name"] = material.name;
    doc["baseColorFactor"] = Vec4(material.baseColorFactor);
    doc["metallicFactor"] = static_cast<double>(material.metallicFactor);
    doc["roughnessFactor"] = static_cast<double>(material.roughnessFactor);
    doc["emissiveFactor"] = Vec3(material.emissiveFactor);
    doc["alphaCutoff"] = static_cast<double>(material.alphaCutoff);
    const char* am = "OPAQUE";
    if (material.alphaMode == AlphaModeIR::Mask) am = "MASK";
    else if (material.alphaMode == AlphaModeIR::Blend) am = "BLEND";
    doc["alphaMode"] = am;
    doc["baseColorTexture"] = TexRef(material.baseColor);
    doc["normalTexture"] = TexRef(material.normal);
    doc["occlusionTexture"] = TexRef(material.occlusion);
    doc["emissiveTexture"] = TexRef(material.emissive);
    doc["metallicRoughnessTexture"] = TexRef(material.metallicRoughness);
    return doc.dump();
}

} // namespace Engine::AssetImport
