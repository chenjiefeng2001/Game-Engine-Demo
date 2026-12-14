#include "MaterialAssetReader.h"

#include "MeshAssetWriter.h"
#include "ImportDiagnostic.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <set>

namespace Engine::AssetImport {

namespace {

using Json = nlohmann::json;

MaterialAssetReadResult Fail(const char* code, const std::string& detail) {
    MaterialAssetReadResult r;
    r.ok = false;
    r.error = std::string(code) + ": " + detail;
    return r;
}

bool ReadU32(const Json& j, uint32_t* out) {
    if (j.is_number_unsigned()) {
        const auto v = j.get<uint64_t>();
        if (v > 0xFFFFFFFFull) return false;
        *out = static_cast<uint32_t>(v);
        return true;
    }
    if (j.is_number_integer()) {
        const auto v = j.get<int64_t>();
        if (v < 0) return false;
        *out = static_cast<uint32_t>(v);
        return true;
    }
    return false;
}

bool ReadFloat(const Json& j, float* out) {
    if (!j.is_number()) return false;
    const double v = j.get<double>();
    if (!std::isfinite(v)) return false;
    const float f = static_cast<float>(v);
    if (!std::isfinite(f)) return false;
    *out = f;
    return true;
}

bool ReadFloatArray(const Json& j, float* out, size_t count) {
    if (!j.is_array() || j.size() != count) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!ReadFloat(j[i], &out[i])) return false;
    }
    return true;
}

bool ReadTextureRef(const Json& j, MaterialTextureRef* out,
                    const char* where) {
    if (!j.is_object()) return false;
    static const std::set<std::string> keys = {"present", "imageIndex",
                                               "assetPath", "uvTransform",
                                               "texCoord"};
    for (const auto& item : j.items()) {
        if (keys.find(item.key()) == keys.end()) return false;
    }
    bool present = false;
    if (!j.contains("present") || !j["present"].is_boolean()) return false;
    present = j["present"].get<bool>();
    out->present = present;
    if (!present) return true;
    if (!j.contains("imageIndex") || !ReadU32(j["imageIndex"], &out->imageIndex))
        return false;
    if (j.contains("assetPath")) {
        if (!j["assetPath"].is_string()) return false;
        out->assetPath = j["assetPath"].get<std::string>();
    }
    if (j.contains("texCoord")) {
        if (!ReadU32(j["texCoord"], &out->texCoord) || out->texCoord > 2)
            return false;
    }
    if (j.contains("uvTransform")) {
        const Json& uv = j["uvTransform"];
        if (!uv.is_object()) return false;
        static const std::set<std::string> uvKeys = {
            "offset", "rotation", "scale", "center"};
        for (const auto& item : uv.items())
            if (uvKeys.find(item.key()) == uvKeys.end()) return false;
        const auto readPair = [&](const char* field, float* dst) {
            if (!uv.contains(field)) return true;
            const Json& arr = uv[field];
            if (!arr.is_array() || arr.size() != 2) return false;
            for (int i = 0; i < 2; ++i) {
                if (!arr[i].is_number()) return false;
                dst[i] = arr[i].get<float>();
                if (!std::isfinite(dst[i])) return false;
            }
            return true;
        };
        if (!readPair("offset", out->uvOffset) ||
            !readPair("scale", out->uvScale) ||
            !readPair("center", out->uvCenter))
            return false;
        if (uv.contains("rotation")) {
            if (!uv["rotation"].is_number()) return false;
            out->uvRotation = uv["rotation"].get<float>();
            if (!std::isfinite(out->uvRotation)) return false;
        }
        out->hasUvTransform = true;
    }
    return true;
}

} // namespace

MaterialAssetReadResult ReadMaterialAssetJson(
    const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return Fail(kCodeMaterialAssetParse, "empty bytes");
    Json doc;
    try {
        doc = Json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& e) {
        return Fail(kCodeMaterialAssetParse,
                    std::string("JSON parse failed: ") + e.what());
    }
    if (!doc.is_object()) return Fail(kCodeMaterialAssetParse, "root not object");

    static const std::set<std::string> rootKeys = {
        "format", "formatVersion", "slot", "name", "baseColorFactor",
        "metallicFactor", "roughnessFactor", "emissiveFactor", "alphaCutoff",
        "alphaMode", "baseColorTexture", "normalTexture", "occlusionTexture",
        "emissiveTexture", "metallicRoughnessTexture", "unlit",
        "specularFactor", "emissiveStrength", "specularColorFactor",
        "specularTexture", "specularColorTexture", "ior",
        "clearcoatFactor", "clearcoatRoughnessFactor",
        "clearcoatNormalScale", "clearcoatTexture",
        "clearcoatRoughnessTexture", "clearcoatNormalTexture",
        "doubleSided", "sheenColorFactor", "sheenRoughnessFactor",
        "sheenColorTexture", "sheenRoughnessTexture",
        "anisotropyStrength", "anisotropyRotation", "anisotropyTexture",
        "iridescenceFactor", "iridescenceIor",
        "iridescenceThicknessMinimum", "iridescenceThicknessMaximum",
        "iridescenceTexture", "iridescenceThicknessTexture",
        "transmissionFactor", "transmissionTexture", "thicknessFactor",
        "thicknessTexture", "attenuationColor", "attenuationDistance"};
    for (const auto& item : doc.items()) {
        if (rootKeys.find(item.key()) == rootKeys.end())
            return Fail(kCodeMaterialAssetParse,
                        "unknown top-level field '" + item.key() + "'");
    }
    if (!doc.contains("format") || !doc["format"].is_string() ||
        doc["format"].get<std::string>() != "material")
        return Fail(kCodeMaterialAssetParse, "format is not \"material\"");
    MaterialAsset out;
    if (!doc.contains("formatVersion") ||
        !ReadU32(doc["formatVersion"], &out.formatVersion))
        return Fail(kCodeMaterialAssetUnsupportedVersion,
                    "formatVersion missing/invalid");
    if (out.formatVersion != kMaterialAssetFormatVersion)
        return Fail(kCodeMaterialAssetUnsupportedVersion,
                    "unsupported formatVersion " +
                        std::to_string(out.formatVersion));
    if (!doc.contains("slot") || !ReadU32(doc["slot"], &out.slot))
        return Fail(kCodeMaterialAssetInvalid, "slot invalid");
    if (!doc.contains("name") || !doc["name"].is_string())
        return Fail(kCodeMaterialAssetInvalid, "name invalid");
    out.name = doc["name"].get<std::string>();
    if (!doc.contains("baseColorFactor") ||
        !ReadFloatArray(doc["baseColorFactor"], out.baseColorFactor, 4))
        return Fail(kCodeMaterialAssetInvalid, "baseColorFactor invalid");
    if (!doc.contains("metallicFactor") ||
        !ReadFloat(doc["metallicFactor"], &out.metallicFactor))
        return Fail(kCodeMaterialAssetInvalid, "metallicFactor invalid");
    if (!doc.contains("roughnessFactor") ||
        !ReadFloat(doc["roughnessFactor"], &out.roughnessFactor))
        return Fail(kCodeMaterialAssetInvalid, "roughnessFactor invalid");
    if (!doc.contains("emissiveFactor") ||
        !ReadFloatArray(doc["emissiveFactor"], out.emissiveFactor, 3))
        return Fail(kCodeMaterialAssetInvalid, "emissiveFactor invalid");
    if (!doc.contains("alphaCutoff") ||
        !ReadFloat(doc["alphaCutoff"], &out.alphaCutoff))
        return Fail(kCodeMaterialAssetInvalid, "alphaCutoff invalid");
    if (doc.contains("doubleSided")) {
        if (!doc["doubleSided"].is_boolean())
            return Fail(kCodeMaterialAssetInvalid, "doubleSided invalid");
        out.doubleSided = doc["doubleSided"].get<bool>();
    }
    std::string alpha;
    if (!doc.contains("alphaMode") || !doc["alphaMode"].is_string())
        return Fail(kCodeMaterialAssetInvalid, "alphaMode invalid");
    alpha = doc["alphaMode"].get<std::string>();
    if (alpha == "OPAQUE") out.alphaMode = 0;
    else if (alpha == "MASK") out.alphaMode = 1;
    else if (alpha == "BLEND") out.alphaMode = 2;
    else return Fail(kCodeMaterialAssetInvalid,
                     "unknown alphaMode '" + alpha + "'");
    if (doc.contains("unlit")) {
        if (!doc["unlit"].is_boolean())
            return Fail(kCodeMaterialAssetInvalid, "unlit invalid");
        out.unlit = doc["unlit"].get<bool>();
    }
    if (doc.contains("specularFactor") &&
        !ReadFloat(doc["specularFactor"], &out.specularFactor))
        return Fail(kCodeMaterialAssetInvalid, "specularFactor invalid");
    if (doc.contains("emissiveStrength") &&
        !ReadFloat(doc["emissiveStrength"], &out.emissiveStrength))
        return Fail(kCodeMaterialAssetInvalid, "emissiveStrength invalid");
    if (doc.contains("ior") && !ReadFloat(doc["ior"], &out.ior))
        return Fail(kCodeMaterialAssetInvalid, "ior invalid");
    if (doc.contains("clearcoatFactor") &&
        !ReadFloat(doc["clearcoatFactor"], &out.clearcoatFactor))
        return Fail(kCodeMaterialAssetInvalid, "clearcoatFactor invalid");
    if (doc.contains("clearcoatRoughnessFactor") &&
        !ReadFloat(doc["clearcoatRoughnessFactor"],
                   &out.clearcoatRoughnessFactor))
        return Fail(kCodeMaterialAssetInvalid,
                    "clearcoatRoughnessFactor invalid");
    if (doc.contains("clearcoatNormalScale") &&
        !ReadFloat(doc["clearcoatNormalScale"], &out.clearcoatNormalScale))
        return Fail(kCodeMaterialAssetInvalid,
                    "clearcoatNormalScale invalid");

    if (!ReadTextureRef(doc.contains("baseColorTexture")
                            ? doc["baseColorTexture"]
                            : Json::object(),
                        &out.baseColor, "baseColorTexture"))
        return Fail(kCodeMaterialAssetInvalid, "baseColorTexture invalid");
    if (!ReadTextureRef(doc.contains("normalTexture")
                            ? doc["normalTexture"]
                            : Json::object(),
                        &out.normal, "normalTexture"))
        return Fail(kCodeMaterialAssetInvalid, "normalTexture invalid");
    if (!ReadTextureRef(doc.contains("occlusionTexture")
                            ? doc["occlusionTexture"]
                            : Json::object(),
                        &out.occlusion, "occlusionTexture"))
        return Fail(kCodeMaterialAssetInvalid, "occlusionTexture invalid");
    if (!ReadTextureRef(doc.contains("emissiveTexture")
                            ? doc["emissiveTexture"]
                            : Json::object(),
                        &out.emissive, "emissiveTexture"))
        return Fail(kCodeMaterialAssetInvalid, "emissiveTexture invalid");
    if (!ReadTextureRef(doc.contains("metallicRoughnessTexture")
                            ? doc["metallicRoughnessTexture"]
                            : Json::object(),
                        &out.metallicRoughness, "metallicRoughnessTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "metallicRoughnessTexture invalid");
    // Specular slots are optional for backward compatibility: assets
    // written before they existed simply have no specular references.
    if (doc.contains("specularTexture") &&
        !ReadTextureRef(doc["specularTexture"], &out.specularTexture,
                        "specularTexture"))
        return Fail(kCodeMaterialAssetInvalid, "specularTexture invalid");
    if (doc.contains("specularColorTexture") &&
        !ReadTextureRef(doc["specularColorTexture"],
                        &out.specularColorTexture, "specularColorTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "specularColorTexture invalid");
    if (doc.contains("specularColorFactor") &&
        !ReadFloatArray(doc["specularColorFactor"],
                        out.specularColorFactor, 3))
        return Fail(kCodeMaterialAssetInvalid, "specularColorFactor invalid");
    // Clearcoat slots are optional for backward compatibility (same
    // rationale as the specular slots above).
    if (doc.contains("clearcoatTexture") &&
        !ReadTextureRef(doc["clearcoatTexture"], &out.clearcoatTexture,
                        "clearcoatTexture"))
        return Fail(kCodeMaterialAssetInvalid, "clearcoatTexture invalid");
    if (doc.contains("clearcoatRoughnessTexture") &&
        !ReadTextureRef(doc["clearcoatRoughnessTexture"],
                        &out.clearcoatRoughnessTexture,
                        "clearcoatRoughnessTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "clearcoatRoughnessTexture invalid");
    if (doc.contains("clearcoatNormalTexture") &&
        !ReadTextureRef(doc["clearcoatNormalTexture"],
                        &out.clearcoatNormalTexture, "clearcoatNormalTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "clearcoatNormalTexture invalid");
    if (doc.contains("sheenColorTexture") &&
        !ReadTextureRef(doc["sheenColorTexture"], &out.sheenColorTexture,
                        "sheenColorTexture"))
        return Fail(kCodeMaterialAssetInvalid, "sheenColorTexture invalid");
    if (doc.contains("sheenRoughnessTexture") &&
        !ReadTextureRef(doc["sheenRoughnessTexture"],
                        &out.sheenRoughnessTexture, "sheenRoughnessTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "sheenRoughnessTexture invalid");
    if (doc.contains("sheenColorFactor") &&
        !ReadFloatArray(doc["sheenColorFactor"], out.sheenColorFactor, 3))
        return Fail(kCodeMaterialAssetInvalid, "sheenColorFactor invalid");
    if (doc.contains("sheenRoughnessFactor") &&
        !ReadFloat(doc["sheenRoughnessFactor"], &out.sheenRoughnessFactor))
        return Fail(kCodeMaterialAssetInvalid, "sheenRoughnessFactor invalid");
    if (doc.contains("anisotropyTexture") &&
        !ReadTextureRef(doc["anisotropyTexture"], &out.anisotropyTexture,
                        "anisotropyTexture"))
        return Fail(kCodeMaterialAssetInvalid, "anisotropyTexture invalid");
    if (doc.contains("iridescenceTexture") &&
        !ReadTextureRef(doc["iridescenceTexture"], &out.iridescenceTexture,
                        "iridescenceTexture"))
        return Fail(kCodeMaterialAssetInvalid, "iridescenceTexture invalid");
    if (doc.contains("iridescenceThicknessTexture") &&
        !ReadTextureRef(doc["iridescenceThicknessTexture"],
                        &out.iridescenceThicknessTexture,
                        "iridescenceThicknessTexture"))
        return Fail(kCodeMaterialAssetInvalid,
                    "iridescenceThicknessTexture invalid");
    if (doc.contains("iridescenceFactor") &&
        !ReadFloat(doc["iridescenceFactor"], &out.iridescenceFactor))
        return Fail(kCodeMaterialAssetInvalid, "iridescenceFactor invalid");
    if (doc.contains("iridescenceIor") &&
        !ReadFloat(doc["iridescenceIor"], &out.iridescenceIor))
        return Fail(kCodeMaterialAssetInvalid, "iridescenceIor invalid");
    if (doc.contains("iridescenceThicknessMinimum") &&
        !ReadFloat(doc["iridescenceThicknessMinimum"],
                   &out.iridescenceThicknessMinimum))
        return Fail(kCodeMaterialAssetInvalid,
                    "iridescenceThicknessMinimum invalid");
    if (doc.contains("iridescenceThicknessMaximum") &&
        !ReadFloat(doc["iridescenceThicknessMaximum"],
                   &out.iridescenceThicknessMaximum))
        return Fail(kCodeMaterialAssetInvalid,
                    "iridescenceThicknessMaximum invalid");
    if (doc.contains("transmissionFactor") &&
        !ReadFloat(doc["transmissionFactor"], &out.transmissionFactor))
        return Fail(kCodeMaterialAssetInvalid, "transmissionFactor invalid");
    if (doc.contains("thicknessFactor") &&
        !ReadFloat(doc["thicknessFactor"], &out.thicknessFactor))
        return Fail(kCodeMaterialAssetInvalid, "thicknessFactor invalid");
    if (doc.contains("attenuationColor") &&
        !ReadFloatArray(doc["attenuationColor"], out.attenuationColor, 3))
        return Fail(kCodeMaterialAssetInvalid, "attenuationColor invalid");
    if (doc.contains("attenuationDistance") &&
        !ReadFloat(doc["attenuationDistance"], &out.attenuationDistance))
        return Fail(kCodeMaterialAssetInvalid, "attenuationDistance invalid");
    if (doc.contains("transmissionTexture") &&
        !ReadTextureRef(doc["transmissionTexture"], &out.transmissionTexture,
                        "transmissionTexture"))
        return Fail(kCodeMaterialAssetInvalid, "transmissionTexture invalid");
    if (doc.contains("thicknessTexture") &&
        !ReadTextureRef(doc["thicknessTexture"], &out.thicknessTexture,
                        "thicknessTexture"))
        return Fail(kCodeMaterialAssetInvalid, "thicknessTexture invalid");
    if (doc.contains("anisotropyStrength") &&
        !ReadFloat(doc["anisotropyStrength"], &out.anisotropyStrength))
        return Fail(kCodeMaterialAssetInvalid, "anisotropyStrength invalid");
    if (doc.contains("anisotropyRotation") &&
        !ReadFloat(doc["anisotropyRotation"], &out.anisotropyRotation))
        return Fail(kCodeMaterialAssetInvalid, "anisotropyRotation invalid");

    MaterialAssetReadResult result;
    result.ok = true;
    result.material = std::move(out);
    return result;
}

} // namespace Engine::AssetImport
