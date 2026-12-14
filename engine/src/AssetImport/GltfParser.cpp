#include "GltfParser.h"

#include "AssetFileReader.h"
#include "GlbContainerReader.h"
#include "ImportLimits.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <unordered_map>
#include <unordered_set>

namespace Engine::AssetImport {

namespace {

using Json = nlohmann::json;

constexpr uint32_t kComponentTypeSByte = 5120;
constexpr uint32_t kComponentTypeByte = 5121;
constexpr uint32_t kComponentTypeSShort = 5122;
constexpr uint32_t kComponentTypeUShort = 5123;
constexpr uint32_t kComponentTypeUInt = 5125;
constexpr uint32_t kComponentTypeFloat = 5126;
constexpr uint32_t kPrimitiveModeTriangles = 4;
constexpr uint32_t kPrimitiveModeTriangleStrip = 5;
constexpr uint32_t kPrimitiveModeTriangleFan = 6;
constexpr uint32_t kMaterialNone = 0xFFFFFFFFu;

struct MatCM
{
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct ParserState
{
    const Json* doc = nullptr;
    std::vector<std::vector<uint8_t>> buffers; // external files live here
    const uint8_t* glbBin = nullptr;
    size_t glbBinSize = 0;
    bool glbMode = false;
    std::string sourceDir;
    MeshImportIR* out = nullptr;
    std::vector<ImportDiagnostic>* diag = nullptr;
    size_t totalInstancedVertices = 0;
    uint32_t totalInstancedPrimitives = 0;
    std::unordered_map<uint32_t, MatCM> nodeWorlds;
    bool sawSkinAttributes = false;
    // Materialized (de-interleaved / sparse-applied) accessor payloads,
    // cached by accessor index; inner buffers keep stable heap storage.
    std::vector<std::vector<uint8_t>> materialized;
    std::unordered_map<uint32_t, size_t> materializedByAccessor;

    size_t BufferSize(uint32_t bufferIndex) const {
        if (glbMode && bufferIndex == 0) return glbBinSize;
        return bufferIndex < buffers.size() ? buffers[bufferIndex].size() : 0;
    }
    const uint8_t* BufferData(uint32_t bufferIndex) const {
        if (glbMode && bufferIndex == 0) return glbBin;
        if (glbMode && bufferIndex > 0) return nullptr;
        return bufferIndex < buffers.size() ? buffers[bufferIndex].data() : nullptr;
    }
};

void Diag(ParserState& s, ImportSeverity sev, const char* code,
          const std::string& location, const std::string& message) {
    ImportDiagnostic d;
    d.severity = sev;
    d.code = code;
    d.location = location;
    d.message = message;
    s.diag->push_back(std::move(d));
}

bool HasError(const std::vector<ImportDiagnostic>& d) {
    for (const auto& x : d) {
        if (x.severity == ImportSeverity::Error) return true;
    }
    return false;
}

bool GetU32(const Json& obj, const char* field, uint32_t* out) {
    if (!obj.contains(field)) return false;
    const Json& v = obj[field];
    if (v.is_number_unsigned()) {
        const auto u = v.get<uint64_t>();
        if (u > 0xFFFFFFFFull) return false;
        *out = static_cast<uint32_t>(u);
        return true;
    }
    if (v.is_number_integer()) {
        const auto value = v.get<int64_t>();
        if (value < 0 || value > 0xFFFFFFFFll) return false;
        *out = static_cast<uint32_t>(value);
        return true;
    }
    return false;
}

float GetFloatOr(const Json& obj, const char* field, float fallback) {
    if (!obj.contains(field) || !obj[field].is_number()) return fallback;
    return static_cast<float>(obj[field].get<double>());
}

bool GetString(const Json& obj, const char* field, std::string* out) {
    if (!obj.contains(field) || !obj[field].is_string()) return false;
    *out = obj[field].get<std::string>();
    return true;
}

uint32_t CountOf(const Json& arr) {
    return arr.is_array() ? static_cast<uint32_t>(arr.size()) : 0u;
}

std::string Loc(const char* a, uint32_t i) {
    return std::string(a) + "[" + std::to_string(i) + "]";
}

std::string LocJoin(const std::string& a, const char* b) {
    return a + "." + b;
}

// ── URI rules (contract section 7) ────────────────────────────────────────

enum class UriStatus : uint8_t { Ok, DataUri, Scheme, Traversal, Percent, Invalid };

UriStatus ValidateUri(const std::string& uri) {
    if (uri.empty()) return UriStatus::Invalid;
    if (uri.rfind("data:", 0) == 0) return UriStatus::DataUri;
    if (uri.front() == '/' || uri.front() == '\\') return UriStatus::Traversal;
    for (const char c : uri) {
        if (c == '%') return UriStatus::Percent;
        if (c == '\\') return UriStatus::Traversal;
        if (c == ':') return UriStatus::Scheme;
        if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|' || c == 0) return UriStatus::Invalid;
    }
    size_t start = 0;
    while (true) {
        const size_t sep = uri.find('/', start);
        const size_t end = (sep == std::string::npos) ? uri.size() : sep;
        if (end - start == 2 && uri.compare(start, 2, "..") == 0)
            return UriStatus::Traversal;
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return UriStatus::Ok;
}

void ReportUriFailure(ParserState& s, const std::string& uri,
                      const std::string& location) {
    switch (ValidateUri(uri)) {
        case UriStatus::Ok:
            break;
        case UriStatus::DataUri:
            Diag(s, ImportSeverity::Error, kCodeDataUriUnsupported, location,
                 "data: URIs unsupported in v1 (use GLB bufferViews or same-directory relative URIs): " + uri);
            break;
        case UriStatus::Scheme:
            Diag(s, ImportSeverity::Error, kCodeUriSchemeUnsupported, location,
                 "absolute or scheme URIs are rejected: " + uri);
            break;
        case UriStatus::Traversal:
            Diag(s, ImportSeverity::Error, kCodeUriTraversal, location,
                 "path traversal / backslash URIs are rejected: " + uri);
            break;
        case UriStatus::Percent:
            Diag(s, ImportSeverity::Error, kCodeUriPercentUnsupported, location,
                 "percent-encoded URIs unsupported in v1: " + uri);
            break;
        case UriStatus::Invalid:
        default:
            Diag(s, ImportSeverity::Error, kCodeUriInvalid, location,
                 "empty or invalid characters in URI: " + uri);
            break;
    }
}

bool ReadExternalFile(ParserState& s, const std::string& uri,
                      std::vector<uint8_t>* bytesOut) {
    const std::string loc = "uri=" + uri;
    if (uri.rfind("data:", 0) == 0) {
        if (DecodeDataUri(uri, bytesOut)) return true;
        Diag(s, ImportSeverity::Error, kCodeDataUriUnsupported, loc,
             "malformed data URI: " + uri);
        return false;
    }
    // Percent-encoded relative URIs decode first; the decoded form
    // must still pass the traversal/scheme rules.
    std::string effectiveUri = uri;
    if (uri.find('%') != std::string::npos) {
        std::string decoded;
        if (PercentDecodeUri(uri, &decoded))
            effectiveUri = decoded;
    }
    ReportUriFailure(s, effectiveUri, loc);
    if (HasError(*s.diag)) return false;
    std::string dir = s.sourceDir;
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    const std::string path =
        dir.empty() ? effectiveUri : (dir + "/" + effectiveUri);
    std::ifstream in(path, std::ios::binary);
    if (!in.good()) {
        Diag(s, ImportSeverity::Error, kCodeExternalBufferReadFail, loc,
             "cannot open external file: " + path);
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) {
        Diag(s, ImportSeverity::Error, kCodeExternalBufferReadFail, loc,
             "cannot determine file size: " + path);
        return false;
    }
    if (static_cast<size_t>(size) > kMaxSourceFileBytes) {
        Diag(s, ImportSeverity::Error, kCodeLimitSourceSize, loc,
             "external file exceeds kMaxSourceFileBytes");
        return false;
    }
    in.seekg(0, std::ios::beg);
    bytesOut->resize(static_cast<size_t>(size));
    if (size > 0) {
        in.read(reinterpret_cast<char*>(bytesOut->data()), size);
        if (in.gcount() != size) {
            Diag(s, ImportSeverity::Error, kCodeExternalBufferReadFail, loc,
                 "short read: " + path);
            return false;
        }
    }
    return true;
}

// ── asset header / extensions / global caps ──────────────────────────────

bool ValidateAssetHeader(ParserState& s) {
    const Json& doc = *s.doc;
    if (!doc.contains("asset") || !doc["asset"].is_object()) {
        Diag(s, ImportSeverity::Error, kCodeMissingField, "asset", "asset object missing");
        return false;
    }
    std::string version;
    if (!GetString(doc["asset"], "version", &version) || version != "2.0") {
        Diag(s, ImportSeverity::Error, kCodeBadVersion, "asset.version",
             version.empty() ? "glTF asset.version must be \"2.0\", got: (missing/invalid)"
                             : "glTF asset.version must be \"2.0\", got: " + version);
        return false;
    }
    return true;
}

void ValidateExtensions(ParserState& s) {
    const Json& doc = *s.doc;
    if (doc.contains("extensionsRequired") && doc["extensionsRequired"].is_array()) {
        for (const auto& e : doc["extensionsRequired"]) {
            if (e.is_string() && e.get<std::string>() == "KHR_texture_transform")
                continue; // supported (per-texture UV transform)
            if (e.is_string() && e.get<std::string>() == "KHR_materials_unlit")
                continue; // supported (unlit shading)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_specular")
                continue; // supported (scalar specular factor)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_emissive_strength")
                continue; // supported (emissive strength scalar)
            if (e.is_string() && e.get<std::string>() == "KHR_materials_ior")
                continue; // supported (index of refraction)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_clearcoat")
                continue; // supported (clearcoat layer)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_pbrSpecGloss")
                continue; // supported (scalar conversion)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_sheen")
                continue; // supported (direct sheen term)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_anisotropy")
                continue; // supported (direct anisotropic GGX)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_iridescence")
                continue; // supported (thin-film Fresnel)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_transmission")
                continue; // supported (transmission pass)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_volume")
                continue; // supported (thickness/attenuation)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_mesh_quantization")
                continue; // supported (normalized integer attributes)
            if (e.is_string()) {
                Diag(s, ImportSeverity::Error, kCodeRequiredExtensionUnsupported,
                     "extensionsRequired",
                     "unsupported required glTF extension: " + e.get<std::string>());
            }
        }
    }
    if (doc.contains("extensionsUsed") && doc["extensionsUsed"].is_array()) {
        for (const auto& e : doc["extensionsUsed"]) {
            if (e.is_string() && e.get<std::string>() == "KHR_texture_transform")
                continue; // supported (per-texture UV transform)
            if (e.is_string() && e.get<std::string>() == "KHR_materials_unlit")
                continue; // supported (unlit shading)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_specular")
                continue; // supported (scalar specular factor)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_emissive_strength")
                continue; // supported (emissive strength scalar)
            if (e.is_string() && e.get<std::string>() == "KHR_materials_ior")
                continue; // supported (index of refraction)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_clearcoat")
                continue; // supported (clearcoat layer)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_pbrSpecGloss")
                continue; // supported (scalar conversion)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_sheen")
                continue; // supported (direct sheen term)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_anisotropy")
                continue; // supported (direct anisotropic GGX)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_iridescence")
                continue; // supported (thin-film Fresnel)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_transmission")
                continue; // supported (transmission pass)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_materials_volume")
                continue; // supported (thickness/attenuation)
            if (e.is_string() &&
                e.get<std::string>() == "KHR_mesh_quantization")
                continue; // supported (normalized integer attributes)
            if (e.is_string()) {
                Diag(s, ImportSeverity::Warning, kCodeExtensionIgnored,
                     "extensionsUsed",
                     "extension ignored (no semantic effect in v1): " + e.get<std::string>());
            }
        }
    }
}

void ValidateGlobalCaps(ParserState& s) {
    const Json& doc = *s.doc;
    if (doc.contains("meshes") && CountOf(doc["meshes"]) > kMaxMeshes) {
        Diag(s, ImportSeverity::Error, kCodeLimitMeshes, "meshes",
             "mesh count exceeds kMaxMeshes (" + std::to_string(kMaxMeshes) + ")");
    }
    if (doc.contains("nodes") && CountOf(doc["nodes"]) > kMaxSceneNodes) {
        Diag(s, ImportSeverity::Error, kCodeLimitNodeDepth, "nodes",
             "node count exceeds kMaxSceneNodes");
    }
    if (doc.contains("images") && CountOf(doc["images"]) > kMaxImages) {
        Diag(s, ImportSeverity::Error, kCodeLimitImages, "images",
             "images count exceeds kMaxImages");
    }
}

// ── buffers ──────────────────────────────────────────────────────────────

bool ParseBuffers(ParserState& s) {
    const Json& doc = *s.doc;
    if (!doc.contains("buffers") || !doc["buffers"].is_array() ||
        CountOf(doc["buffers"]) == 0) {
        Diag(s, ImportSeverity::Error, kCodeMissingField, "buffers",
             "buffers array missing or empty");
        return false;
    }
    const uint32_t count = CountOf(doc["buffers"]);
    if (count > kMaxBuffers) {
        Diag(s, ImportSeverity::Error, kCodeLimitBuffers, "buffers",
             "buffer count exceeds kMaxBuffers (" + std::to_string(kMaxBuffers) + ")");
        return false;
    }
    s.buffers.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const Json& b = doc["buffers"][i];
        const std::string loc = Loc("buffers", i);
        if (!b.is_object()) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, loc, "buffer entry is not an object");
            return false;
        }
        uint32_t declared = 0;
        if (!GetU32(b, "byteLength", &declared) || declared == 0) {
            Diag(s, ImportSeverity::Error, kCodeMissingField, LocJoin(loc, "byteLength"),
                 "buffer byteLength missing or zero");
            return false;
        }
        if (s.glbMode && i == 0 && !b.contains("uri")) {
            if (static_cast<size_t>(declared) > s.glbBinSize) {
                Diag(s, ImportSeverity::Error, kCodeBufferViewBounds, loc,
                     "declared buffer byteLength exceeds GLB BIN chunk");
                return false;
            }
            s.buffers[i].assign(s.glbBin, s.glbBin + declared);
            continue;
        }
        std::string uri;
        if (!GetString(b, "uri", &uri)) {
            Diag(s, ImportSeverity::Error, kCodeBufferNoUri, loc,
                 "buffer without uri (only GLB buffer 0 may omit it)");
            return false;
        }
        if (!ReadExternalFile(s, uri, &s.buffers[i])) return false;
        s.out->dependencyFiles.push_back(uri);
        if (static_cast<size_t>(declared) > s.buffers[i].size()) {
            Diag(s, ImportSeverity::Error, kCodeBufferViewBounds, loc,
                 "declared buffer byteLength exceeds actual file bytes");
            return false;
        }
    }
    return true;
}

// ── bufferViews / accessors ──────────────────────────────────────────────

struct AccessorView
{
    const uint8_t* data = nullptr;
    size_t byteCount = 0;
    uint32_t componentType = 0;
    uint32_t componentCount = 0;
    uint32_t count = 0;
    bool normalized = false;
};

uint32_t ComponentSize(uint32_t componentType) {
    switch (componentType) {
        case kComponentTypeSByte:
        case kComponentTypeByte: return 1;
        case kComponentTypeSShort:
        case kComponentTypeUShort: return 2;
        case kComponentTypeUInt: return 4;
        case kComponentTypeFloat: return 4;
        default: return 0;
    }
}

uint32_t ComponentsOf(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16; // inverseBindMatrices accessor type
    return 0;
}

bool ResolveAccessor(ParserState& s, uint32_t accessorIndex, AccessorView* view,
                     const std::string& location, bool allowNormalized = false) {
    const Json& doc = *s.doc;
    if (!doc.contains("accessors") || !doc["accessors"].is_array() ||
        accessorIndex >= CountOf(doc["accessors"])) {
        Diag(s, ImportSeverity::Error, kCodeAccessorBounds, location,
             "accessor index out of range");
        return false;
    }
    const Json& acc = doc["accessors"][accessorIndex];
    if (!acc.is_object()) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, location, "accessor entry is not an object");
        return false;
    }
    uint32_t count = 0;
    if (!GetU32(acc, "count", &count) || count == 0) {
        Diag(s, ImportSeverity::Error, kCodeMissingField, LocJoin(location, "count"),
             "accessor count missing or zero");
        return false;
    }
    uint32_t compType = 0;
    if (!GetU32(acc, "componentType", &compType) || ComponentSize(compType) == 0) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported,
             LocJoin(location, "componentType"), "unknown componentType");
        return false;
    }
    std::string typeStr;
    if (!GetString(acc, "type", &typeStr) || ComponentsOf(typeStr) == 0) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, LocJoin(location, "type"),
             "unknown accessor type");
        return false;
    }
    bool normalizedFlag = false;
    if (acc.contains("normalized") && acc["normalized"].is_boolean() &&
        acc["normalized"].get<bool>() && compType != kComponentTypeFloat) {
        normalizedFlag = true;
        if (!allowNormalized) {
            Diag(s, ImportSeverity::Error, kCodeAttrNormalizedUnsupported,
                 LocJoin(location, "normalized"),
                 "normalized integer accessors unsupported in v1");
            return false;
        }
    }
    const uint32_t comps = ComponentsOf(typeStr);
    const uint32_t compSize = ComponentSize(compType);
    const size_t elemSize = static_cast<size_t>(comps) * compSize;

    // Sparse overlay structure (validated when materializing).
    const bool hasSparse = acc.contains("sparse");
    uint32_t sparseCount = 0;
    uint32_t sparseIndexView = 0xFFFFFFFFu, sparseIndexOffset = 0;
    uint32_t sparseIndexType = 0;
    uint32_t sparseValueView = 0xFFFFFFFFu, sparseValueOffset = 0;
    if (hasSparse) {
        const Json& sparse = acc["sparse"];
        if (!sparse.is_object() ||
            !GetU32(sparse, "count", &sparseCount) || sparseCount == 0 ||
            sparseCount > count) {
            Diag(s, ImportSeverity::Error, kCodeMissingField,
                 LocJoin(location, "sparse.count"),
                 "sparse count missing/zero/exceeds accessor count");
            return false;
        }
        const Json* indices = sparse.contains("indices") &&
                                      sparse["indices"].is_object()
                                  ? &sparse["indices"]
                                  : nullptr;
        const Json* values = sparse.contains("values") &&
                                     sparse["values"].is_object()
                                 ? &sparse["values"]
                                 : nullptr;
        if (!indices || !values ||
            !GetU32(*indices, "bufferView", &sparseIndexView) ||
            !GetU32(*indices, "componentType", &sparseIndexType) ||
            (sparseIndexType != 5121 && sparseIndexType != 5123 &&
             sparseIndexType != 5125) ||
            !GetU32(*values, "bufferView", &sparseValueView)) {
            Diag(s, ImportSeverity::Error, kCodeMissingField,
                 LocJoin(location, "sparse"),
                 "sparse indices/values malformed");
            return false;
        }
        GetU32(*indices, "byteOffset", &sparseIndexOffset);
        GetU32(*values, "byteOffset", &sparseValueOffset);
    }

    const auto cachedIt = s.materializedByAccessor.find(accessorIndex);
    if (cachedIt != s.materializedByAccessor.end()) {
        const std::vector<uint8_t>& owned =
            s.materialized[cachedIt->second];
        view->data = owned.data();
        view->byteCount = owned.size();
        view->componentType = compType;
        view->componentCount = comps;
        view->count = count;
        view->normalized = normalizedFlag;
        return true;
    }

    const bool hasView = acc.contains("bufferView");
    if (!hasView && !hasSparse) {
        Diag(s, ImportSeverity::Error, kCodeMissingField, LocJoin(location, ".bufferView"),
             "bufferView missing");
        return false;
    }

    uint32_t viewIdx = 0;
    uint32_t stride = 0;
    uint32_t viewStartValue = 0;
    size_t byteStart = 0;
    uint32_t viewLen = 0;
    const uint8_t* baseData = nullptr;
    if (hasView) {
        if (!GetU32(acc, "bufferView", &viewIdx)) {
            Diag(s, ImportSeverity::Error, kCodeMissingField, LocJoin(location, ".bufferView"),
                 "bufferView missing");
            return false;
        }
        const Json& doc2 = *s.doc;
        if (!doc2.contains("bufferViews") || !doc2["bufferViews"].is_array() ||
            viewIdx >= CountOf(doc2["bufferViews"])) {
            Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                 LocJoin(location, ".bufferView"), "bufferView index out of range");
            return false;
        }
        const Json& viewJson = doc2["bufferViews"][viewIdx];
        if (!viewJson.is_object()) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, Loc("bufferViews", viewIdx),
                 "bufferView entry is not an object");
            return false;
        }
        uint32_t bufferIdx = 0;
        if (!GetU32(viewJson, "buffer", &bufferIdx)) {
            Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                 Loc("bufferViews", viewIdx), "buffer reference missing");
            return false;
        }
        if (bufferIdx >= s.buffers.size() && !(s.glbMode && bufferIdx == 0)) {
            Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                 Loc("bufferViews", viewIdx), "buffer reference out of range");
            return false;
        }
        uint32_t viewOffset = 0;
        GetU32(viewJson, "byteOffset", &viewOffset);
        viewStartValue = viewOffset;
        if (!GetU32(viewJson, "byteLength", &viewLen) || viewLen == 0) {
            Diag(s, ImportSeverity::Error, kCodeMissingField,
                 LocJoin(Loc("bufferViews", viewIdx), "byteLength"),
                 "byteLength missing or zero");
            return false;
        }
        GetU32(viewJson, "byteStride", &stride);
        const size_t bufSize = s.BufferSize(bufferIdx);
        if (static_cast<uint64_t>(viewOffset) + static_cast<uint64_t>(viewLen) >
            static_cast<uint64_t>(bufSize)) {
            Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                 Loc("bufferViews", viewIdx), "bufferView range exceeds buffer size");
            return false;
        }
        uint32_t accOffset = 0;
        GetU32(acc, "byteOffset", &accOffset);
        byteStart = static_cast<size_t>(viewOffset) + static_cast<size_t>(accOffset);
        if (compSize > 0 && byteStart % compSize != 0) {
            Diag(s, ImportSeverity::Error, kCodeBadAlignment, location,
                 "accessor byteOffset misaligned to component size");
            return false;
        }
        baseData = s.BufferData(bufferIdx);
        view->componentType = compType;
        view->componentCount = comps;
        view->count = count;
        view->normalized = normalizedFlag;
        // Keep accOffset for range math below via byteStart-viewOffset.
        if (!hasSparse && (stride == 0 || stride == elemSize)) {
            const size_t byteLen = static_cast<size_t>(count) * elemSize;
            if (static_cast<uint64_t>(accOffset) + static_cast<uint64_t>(byteLen) >
                static_cast<uint64_t>(viewLen)) {
                Diag(s, ImportSeverity::Error, kCodeAccessorBounds, location,
                     "accessor byte range exceeds bufferView");
                return false;
            }
            view->data = baseData + byteStart;
            view->byteCount = byteLen;
            return true;
        }
    }

    // Materialize: de-interleave and/or apply sparse overlay into a
    // packed owned buffer (cached per accessor).
    if (stride != 0 && stride < elemSize) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, location,
             "byteStride smaller than element size");
        return false;
    }
    if (stride != 0 && compSize > 0 && stride % compSize != 0) {
        Diag(s, ImportSeverity::Error, kCodeBadAlignment, location,
             "byteStride misaligned to component size");
        return false;
    }
    std::vector<uint8_t> owned(static_cast<size_t>(count) * elemSize, 0);
    if (hasView) {
        const size_t strideEff = stride != 0 ? stride : elemSize;
        const uint64_t lastEnd = static_cast<uint64_t>(byteStart) +
                                 static_cast<uint64_t>(count - 1) * strideEff +
                                 elemSize;
        const uint64_t viewWindowEnd =
            static_cast<uint64_t>(viewStartValue) + viewLen;
        if (!baseData || lastEnd > viewWindowEnd) {
            Diag(s, ImportSeverity::Error, kCodeAccessorBounds, location,
                 "accessor byte range exceeds bufferView");
            return false;
        }
        for (uint32_t i = 0; i < count; ++i) {
            std::memcpy(owned.data() + static_cast<size_t>(i) * elemSize,
                        baseData + byteStart +
                            static_cast<size_t>(i) * strideEff,
                        elemSize);
        }
    }
    if (hasSparse) {
        const auto sparseViewBytes = [&](uint32_t viewIndex,
                                         uint32_t byteOffset, size_t need,
                                         const uint8_t** outData,
                                         const char* what) {
            const Json& doc3 = *s.doc;
            if (!doc3.contains("bufferViews") ||
                !doc3["bufferViews"].is_array() || viewIndex >= CountOf(doc3["bufferViews"])) {
                Diag(s, ImportSeverity::Error, kCodeBufferViewBounds, location,
                     std::string(what) + " bufferView out of range");
                return false;
            }
            const Json& vj = doc3["bufferViews"][viewIndex];
            uint32_t bufIdx = 0, vOff = 0, vLen = 0;
            if (!vj.is_object() || !GetU32(vj, "buffer", &bufIdx) ||
                !(bufIdx < s.buffers.size() || (s.glbMode && bufIdx == 0)) ||
                !GetU32(vj, "byteLength", &vLen) || vLen == 0) {
                Diag(s, ImportSeverity::Error, kCodeBufferViewBounds, location,
                     std::string(what) + " bufferView malformed");
                return false;
            }
            GetU32(vj, "byteOffset", &vOff);
            if (static_cast<uint64_t>(byteOffset) + need >
                static_cast<uint64_t>(vLen)) {
                Diag(s, ImportSeverity::Error, kCodeAccessorBounds, location,
                     std::string(what) + " range exceeds bufferView");
                return false;
            }
            const uint8_t* base = s.BufferData(bufIdx);
            if (!base) {
                Diag(s, ImportSeverity::Error, kCodeBufferViewBounds, location,
                     std::string(what) + " buffer data unavailable");
                return false;
            }
            *outData = base + vOff + byteOffset;
            return true;
        };
        const size_t indexSize = sparseIndexType == 5121 ? 1
                                 : sparseIndexType == 5123 ? 2 : 4;
        const uint8_t* indexData = nullptr;
        if (!sparseViewBytes(sparseIndexView, sparseIndexOffset,
                             static_cast<size_t>(sparseCount) * indexSize,
                             &indexData, "sparse indices"))
            return false;
        const uint8_t* valueData = nullptr;
        if (!sparseViewBytes(sparseValueView, sparseValueOffset,
                             static_cast<size_t>(sparseCount) * elemSize,
                             &valueData, "sparse values"))
            return false;
        for (uint32_t k = 0; k < sparseCount; ++k) {
            uint32_t indexValue = 0;
            if (indexSize == 1) {
                indexValue = indexData[k];
            } else if (indexSize == 2) {
                uint16_t raw = 0;
                std::memcpy(&raw, indexData + static_cast<size_t>(k) * 2, 2);
                indexValue = raw;
            } else {
                std::memcpy(&indexValue,
                            indexData + static_cast<size_t>(k) * 4, 4);
            }
            if (indexValue >= count) {
                Diag(s, ImportSeverity::Error, kCodeAccessorBounds, location,
                     "sparse index out of range");
                return false;
            }
            std::memcpy(owned.data() +
                            static_cast<size_t>(indexValue) * elemSize,
                        valueData + static_cast<size_t>(k) * elemSize,
                        elemSize);
        }
    }
    s.materialized.push_back(std::move(owned));
    const size_t slot = s.materialized.size() - 1;
    s.materializedByAccessor[accessorIndex] = slot;
    view->data = s.materialized[slot].data();
    view->byteCount = s.materialized[slot].size();
    view->componentType = compType;
    view->componentCount = comps;
    view->count = count;
    view->normalized = normalizedFlag;
    return true;
}

// JOINTS_0 (unsigned byte/short VEC4) + WEIGHTS_0 (float or normalized
// unsigned VEC4) for the S1 skinning data plumbing. Pairing/count rules
// are enforced by the caller.
bool ResolveSkinAttributes(ParserState& s, uint32_t jointsIndex,
                           uint32_t weightsIndex,
                           std::vector<std::array<uint32_t, 4>>* joints,
                           std::vector<std::array<float, 4>>* weights,
                           uint32_t* outCount,
                           const std::string& location,
                           const char* suffix = "_0") {
    const std::string jointsName = std::string("JOINTS") + suffix;
    const std::string weightsName = std::string("WEIGHTS") + suffix;
    AccessorView jv;
    if (!ResolveAccessor(s, jointsIndex, &jv,
                         LocJoin(location, jointsName.c_str()), true))
        return false;
    if (jv.componentCount != 4 ||
        (jv.componentType != kComponentTypeByte &&
         jv.componentType != kComponentTypeUShort)) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported,
             LocJoin(location, jointsName.c_str()),
             jointsName + " requires unsigned byte/short VEC4");
        return false;
    }
    AccessorView wv;
    if (!ResolveAccessor(s, weightsIndex, &wv,
                         LocJoin(location, weightsName.c_str()), true))
        return false;
    if (wv.componentCount != 4) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported,
             LocJoin(location, weightsName.c_str()),
             weightsName + " requires VEC4");
        return false;
    }
    if (jv.count != wv.count) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, location,
             jointsName + " count differs from " + weightsName);
        return false;
    }
    joints->resize(jv.count);
    weights->resize(wv.count);
    for (uint32_t i = 0; i < jv.count; ++i) {
        if (jv.componentType == kComponentTypeByte) {
            const uint8_t* row = jv.data + static_cast<size_t>(i) * 4;
            for (int c = 0; c < 4; ++c)
                (*joints)[i][c] = row[c];
        } else {
            const uint8_t* row = jv.data + static_cast<size_t>(i) * 8;
            for (int c = 0; c < 4; ++c) {
                uint16_t v = 0;
                std::memcpy(&v, row + c * 2, 2);
                (*joints)[i][c] = v;
            }
        }
        if (wv.componentType == kComponentTypeFloat) {
            std::memcpy((*weights)[i].data(),
                        wv.data + static_cast<size_t>(i) * 16,
                        sizeof(float) * 4);
        } else if (wv.componentType == kComponentTypeByte && wv.normalized) {
            const uint8_t* row = wv.data + static_cast<size_t>(i) * 4;
            for (int c = 0; c < 4; ++c)
                (*weights)[i][c] = row[c] / 255.0f;
        } else if (wv.componentType == kComponentTypeUShort && wv.normalized) {
            const uint8_t* row = wv.data + static_cast<size_t>(i) * 8;
            for (int c = 0; c < 4; ++c) {
                uint16_t v = 0;
                std::memcpy(&v, row + c * 2, 2);
                (*weights)[i][c] = v / 65535.0f;
            }
        } else {
            Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported,
                 LocJoin(location, weightsName.c_str()),
                 weightsName +
                     " requires FLOAT or normalized unsigned components");
            return false;
        }
    }
    *outCount = jv.count;
    return true;
}

template <uint32_t N>
bool ResolveFloatAttribute(ParserState& s, uint32_t accessorIndex,
                           std::vector<float>* out, uint32_t* outCount,
                           const std::string& location) {
    if (accessorIndex == 0xFFFFFFFFu) {
        *outCount = 0;
        return true;
    }
    AccessorView v;
    // Normalized integers (KHR_mesh_quantization) convert to float;
    // plain integers without the normalized flag stay rejected.
    if (!ResolveAccessor(s, accessorIndex, &v, location, true)) return false;
    if (v.componentType != kComponentTypeFloat && !v.normalized) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported, location,
             "attribute requires FLOAT or normalized integer components");
        return false;
    }
    if (v.componentCount != N) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported, location,
             "attribute component count mismatch");
        return false;
    }
    out->resize(static_cast<size_t>(v.count) * N);
    if (v.componentType == kComponentTypeFloat) {
        std::memcpy(out->data(), v.data,
                    static_cast<size_t>(v.count) * N * sizeof(float));
    } else {
        const size_t stride =
            static_cast<size_t>(v.componentCount) *
            ComponentSize(v.componentType);
        for (uint32_t i = 0; i < v.count; ++i) {
            const uint8_t* row = v.data + static_cast<size_t>(i) * stride;
            for (uint32_t c = 0; c < v.componentCount; ++c) {
                float value = 0.0f;
                switch (v.componentType) {
                    case kComponentTypeSByte: {
                        const int8_t raw =
                            static_cast<int8_t>(row[c]);
                        value = std::max(raw / 127.0f, -1.0f);
                        break;
                    }
                    case kComponentTypeByte:
                        value = row[c] / 255.0f;
                        break;
                    case kComponentTypeSShort: {
                        int16_t raw = 0;
                        std::memcpy(&raw, row + c * 2, 2);
                        value = std::max(raw / 32767.0f, -1.0f);
                        break;
                    }
                    case kComponentTypeUShort: {
                        uint16_t raw = 0;
                        std::memcpy(&raw, row + c * 2, 2);
                        value = raw / 65535.0f;
                        break;
                    }
                    default:
                        break;
                }
                (*out)[i * N + c] = value;
            }
        }
    }
    *outCount = v.count;
    return true;
}

// COLOR_0: float VEC3/VEC4 or normalized ubyte/ushort VEC3/VEC4.
bool ResolveColorAttribute(ParserState& s, uint32_t accessorIndex,
                           std::vector<std::array<float, 4>>* out,
                           uint32_t* outCount, const std::string& location,
                           const char* attrName = "COLOR_0") {
    if (accessorIndex == 0xFFFFFFFFu) {
        *outCount = 0;
        return true;
    }
    AccessorView v;
    if (!ResolveAccessor(s, accessorIndex, &v, location, true))
        return false;
    if (v.componentCount != 3 && v.componentCount != 4) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported, location,
             std::string(attrName) + " requires VEC3 or VEC4 components");
        return false;
    }
    if (v.componentType != kComponentTypeFloat &&
        v.componentType != kComponentTypeByte &&
        v.componentType != kComponentTypeUShort) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported, location,
             std::string(attrName) +
                 " requires FLOAT or normalized integer components");
        return false;
    }
    const size_t stride = static_cast<size_t>(v.componentCount) *
                          ComponentSize(v.componentType);
    out->assign(v.count, {1.0f, 1.0f, 1.0f, 1.0f});
    for (uint32_t i = 0; i < v.count; ++i) {
        const uint8_t* row = v.data + static_cast<size_t>(i) * stride;
        for (uint32_t c = 0; c < v.componentCount; ++c) {
            float value = 0.0f;
            if (v.componentType == kComponentTypeFloat) {
                std::memcpy(&value, row + c * 4, 4);
            } else if (v.componentType == kComponentTypeByte) {
                value = static_cast<float>(row[c]) / 255.0f;
            } else {
                uint16_t raw = 0;
                std::memcpy(&raw, row + c * 2, 2);
                value = static_cast<float>(raw) / 65535.0f;
            }
            (*out)[i][c] = value;
        }
    }
    *outCount = v.count;
    return true;
}

bool ResolveIndices(ParserState& s, uint32_t accessorIndex,
                    std::vector<uint32_t>* out, uint32_t* outCount,
                    const std::string& location) {
    if (accessorIndex == 0xFFFFFFFFu) {
        *outCount = 0;
        return true;
    }
    AccessorView v;
    if (!ResolveAccessor(s, accessorIndex, &v, location)) return false;
    if (v.componentCount != 1) {
        Diag(s, ImportSeverity::Error, kCodeAttrComponentUnsupported, location,
             "indices must be SCALAR");
        return false;
    }
    const uint32_t componentSize = ComponentSize(v.componentType);
    out->resize(v.count);
    for (uint32_t i = 0; i < v.count; ++i) {
        uint32_t value = 0;
        std::memcpy(&value, v.data + static_cast<size_t>(i) * componentSize,
                    componentSize);
        (*out)[i] = value;
    }
    *outCount = v.count;
    return true;
}

// ── materials / images / textures ────────────────────────────────────────

bool ParseImageEntry(ParserState& s, const Json& img, const std::string& loc,
                     bool glbMode, TextureImageIR* entry) {
    if (!img.is_object()) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, loc, "image entry is not an object");
        return false;
    }
    const bool hasUri = img.contains("uri");
    const bool hasView = img.contains("bufferView");
    if (hasUri && hasView) {
        Diag(s, ImportSeverity::Error, kCodeTexImageMissing, loc,
             "image declares both uri and bufferView");
        return false;
    }
    if (hasUri) {
        std::string uri;
        GetString(img, "uri", &uri);
        // data: payloads decode into imageBytes downstream; percent
        // forms resolve to their decoded path (validated alike).
        std::string effectiveUri = uri;
        bool preValidated = uri.rfind("data:", 0) == 0;
        if (!preValidated && uri.find('%') != std::string::npos) {
            std::string decoded;
            if (PercentDecodeUri(uri, &decoded)) {
                effectiveUri = decoded;
                preValidated = ValidateUri(decoded) == UriStatus::Ok;
            }
        }
        if (!preValidated) {
            ReportUriFailure(s, effectiveUri, LocJoin(loc, "uri"));
            if (HasError(*s.diag)) return false;
        }
        entry->uri = effectiveUri;
    } else if (hasView) {
        if (!glbMode) {
            Diag(s, ImportSeverity::Error, kCodeTexImageMissing, loc,
                 "embedded image (bufferView) only valid in GLB container");
            return false;
        }
        uint32_t v = 0;
        if (!GetU32(img, "bufferView", &v)) {
            Diag(s, ImportSeverity::Error, kCodeTexImageMissing, LocJoin(loc, "bufferView"),
                 "bufferView index invalid");
            return false;
        }
        entry->bufferViewIndex = v;
    } else {
        Diag(s, ImportSeverity::Error, kCodeTexImageMissing, loc,
             "image has neither uri nor bufferView");
        return false;
    }
    GetString(img, "mimeType", &entry->mimeType);
    entry->sourceImageIndex = 0;
    return true;
}

bool ParseMaterials(ParserState& s, bool glbMode) {
    MeshImportIR& out = *s.out;
    const Json& doc = *s.doc;
    if (!doc.contains("materials") || !doc["materials"].is_array()) return true;
    const Json& materials = doc["materials"];
    out.materials.resize(CountOf(materials));
    std::vector<int32_t> imageOfTexture;
    if (doc.contains("textures") && doc["textures"].is_array()) {
        imageOfTexture.assign(CountOf(doc["textures"]), -1);
        for (uint32_t i = 0; i < CountOf(doc["textures"]); ++i) {
            const Json& t = doc["textures"][i];
            if (!t.is_object()) continue;
            uint32_t src = 0;
            if (GetU32(t, "source", &src)) imageOfTexture[i] = static_cast<int32_t>(src);
        }
    }
    (void)glbMode;
    struct RefToFill { TextureReferenceIR* ref; };
    for (uint32_t m = 0; m < out.materials.size(); ++m) {
        const Json& jm = materials[m];
        const std::string loc = Loc("materials", m);
        if (!jm.is_object()) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, loc,
                 "material entry is not an object");
            return false;
        }
        MaterialIR& mat = out.materials[m];
        GetString(jm, "name", &mat.name);
        if (jm.contains("emissiveFactor")) {
            const Json& ef = jm["emissiveFactor"];
            bool ok = ef.is_array() && ef.size() == 3;
            for (int i = 0; ok && i < 3; ++i) ok = ef[i].is_number();
            if (!ok) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "emissiveFactor"),
                     "emissiveFactor must be an array of 3 numbers");
                return false;
            }
            for (int i = 0; i < 3; ++i)
                mat.emissiveFactor[i] = static_cast<float>(ef[i].get<double>());
        }
        if (jm.contains("doubleSided")) {
            if (!jm["doubleSided"].is_boolean()) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "doubleSided"),
                     "doubleSided must be a boolean");
                return false;
            }
            mat.doubleSided = jm["doubleSided"].get<bool>();
        }
        if (jm.contains("ior")) {
            if (!jm["ior"].is_number()) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "ior"), "ior must be a number");
                return false;
            }
            const double ior = jm["ior"].get<double>();
            if (!std::isfinite(ior) || ior <= 1.0) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "ior"), "ior must be finite and > 1");
                return false;
            }
            mat.ior = static_cast<float>(ior);
        }
        std::string alphaMode;
        if (GetString(jm, "alphaMode", &alphaMode)) {
            if (alphaMode == "OPAQUE") mat.alphaMode = AlphaModeIR::Opaque;
            else if (alphaMode == "MASK") mat.alphaMode = AlphaModeIR::Mask;
            else if (alphaMode == "BLEND") mat.alphaMode = AlphaModeIR::Blend;
            else {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid, LocJoin(loc, "alphaMode"),
                     "unknown alphaMode: " + alphaMode);
                return false;
            }
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_unlit") &&
            jm["extensions"]["KHR_materials_unlit"].is_object()) {
            mat.unlit = true;
        }
            const auto parseMaterialTexRef =
                [&](const Json& jref, TextureReferenceIR& ref,
                    const std::string& fieldLoc) -> bool {
                if (!jref.is_object()) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing,
                         fieldLoc, "texture info must be an object");
                    return false;
                }
                uint32_t texIdx = 0, coord = 0;
                if (!GetU32(jref, "index", &texIdx)) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing,
                         fieldLoc + ".index", "texture index invalid");
                    return false;
                }
                GetU32(jref, "texCoord", &coord);
                if (coord > 2) {
                    Diag(s, ImportSeverity::Warning,
                         kCodeTexCoordSetUnsupported, fieldLoc,
                         "texture UV set beyond _2 dropped in v1");
                    return true;
                }
                if (texIdx >= imageOfTexture.size()) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing,
                         fieldLoc, "texture index out of range");
                    return false;
                }
                const int32_t imgIdx = imageOfTexture[texIdx];
                if (imgIdx < 0) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing,
                         fieldLoc, "texture lacks image source");
                    return false;
                }
                ref.texCoord = coord;
                ref.imageIndex = static_cast<uint32_t>(imgIdx);
                ref.present = true;
                if (jref.contains("extensions") &&
                    jref["extensions"].is_object() &&
                    jref["extensions"].contains("KHR_texture_transform")) {
                    const Json& xt =
                        jref["extensions"]["KHR_texture_transform"];
                    bool xtOk = xt.is_object();
                    const auto readPair = [&](const char* field,
                                              float* dst) {
                        if (!xt.contains(field)) return true;
                        const Json& arr = xt[field];
                        if (!arr.is_array() || arr.size() != 2) return false;
                        for (int i = 0; i < 2; ++i) {
                            if (!arr[i].is_number()) return false;
                            dst[i] = static_cast<float>(arr[i].get<double>());
                            if (!std::isfinite(dst[i])) return false;
                        }
                        return true;
                    };
                    float rotation = 0.0f;
                    if (xtOk && xt.contains("rotation")) {
                        if (!xt["rotation"].is_number()) {
                            xtOk = false;
                        } else {
                            rotation = static_cast<float>(
                                xt["rotation"].get<double>());
                            xtOk = std::isfinite(rotation);
                        }
                    }
                    if (xtOk) {
                        xtOk = readPair("offset", ref.uvOffset) &&
                               readPair("scale", ref.uvScale) &&
                               readPair("center", ref.uvCenter);
                    }
                    if (xtOk) {
                        ref.uvRotation = rotation;
                        ref.hasUvTransform = true;
                    } else {
                        Diag(s, ImportSeverity::Warning, kCodeValueInvalid,
                             fieldLoc,
                             "malformed KHR_texture_transform ignored");
                    }
                }
                return true;
            };
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_specular") &&
            jm["extensions"]["KHR_materials_specular"].is_object()) {
            const Json& spec = jm["extensions"]["KHR_materials_specular"];
            if (spec.contains("specularFactor")) {
                if (!spec["specularFactor"].is_number()) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_specular.specularFactor"),
                         "specularFactor must be a number");
                    return false;
                }
                const float factor =
                    GetFloatOr(spec, "specularFactor", 1.0f);
                if (!std::isfinite(factor)) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_specular.specularFactor"),
                         "specularFactor must be finite");
                    return false;
                }
                mat.specularFactor = std::clamp(factor, 0.0f, 1.0f);
            }
            if (spec.contains("specularColorFactor")) {
                const Json& cf = spec["specularColorFactor"];
                bool cfOk = cf.is_array() && cf.size() == 3;
                for (int i = 0; cfOk && i < 3; ++i)
                    cfOk = cf[i].is_number() &&
                           std::isfinite(cf[i].get<double>());
                if (!cfOk) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_specular.specularColorFactor"),
                         "specularColorFactor must be 3 finite numbers");
                    return false;
                }
                for (int i = 0; i < 3; ++i)
                    mat.specularColorFactor[i] =
                        static_cast<float>(cf[i].get<double>());
            }
            if (spec.contains("specularTexture") &&
                !parseMaterialTexRef(
                    spec["specularTexture"], mat.specularTexture,
                    LocJoin(loc, "extensions.KHR_materials_specular.specularTexture")))
                return false;
            if (spec.contains("specularColorTexture") &&
                !parseMaterialTexRef(
                    spec["specularColorTexture"],
                    mat.specularColorTexture,
                    LocJoin(loc, "extensions.KHR_materials_specular.specularColorTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_clearcoat") &&
            jm["extensions"]["KHR_materials_clearcoat"].is_object()) {
            const Json& coat = jm["extensions"]["KHR_materials_clearcoat"];
            const auto coatFactor = [&](const char* field, float* dst) -> bool {
                if (!coat.contains(field))
                    return true;
                const Json& v = coat[field];
                if (!v.is_number() || !std::isfinite(v.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, (std::string("extensions.KHR_materials_clearcoat.") + field).c_str()),
                         "clearcoat factor must be a finite number");
                    return false;
                }
                *dst = std::clamp(static_cast<float>(v.get<double>()),
                                  0.0f, 1.0f);
                return true;
            };
            if (!coatFactor("clearcoatFactor", &mat.clearcoatFactor) ||
                !coatFactor("clearcoatRoughnessFactor",
                            &mat.clearcoatRoughnessFactor))
                return false;
            if (coat.contains("clearcoatNormalScale")) {
                const Json& v = coat["clearcoatNormalScale"];
                if (!v.is_number() || !std::isfinite(v.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_clearcoat.clearcoatNormalScale"),
                         "clearcoatNormalScale must be a finite number");
                    return false;
                }
                mat.clearcoatNormalScale =
                    static_cast<float>(v.get<double>());
            }
            if (coat.contains("clearcoatTexture") &&
                !parseMaterialTexRef(
                    coat["clearcoatTexture"], mat.clearcoatTexture,
                    LocJoin(loc, "extensions.KHR_materials_clearcoat.clearcoatTexture")))
                return false;
            if (coat.contains("clearcoatRoughnessTexture") &&
                !parseMaterialTexRef(
                    coat["clearcoatRoughnessTexture"],
                    mat.clearcoatRoughnessTexture,
                    LocJoin(loc, "extensions.KHR_materials_clearcoat.clearcoatRoughnessTexture")))
                return false;
            if (coat.contains("clearcoatNormalTexture") &&
                !parseMaterialTexRef(
                    coat["clearcoatNormalTexture"],
                    mat.clearcoatNormalTexture,
                    LocJoin(loc, "extensions.KHR_materials_clearcoat.clearcoatNormalTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_sheen") &&
            jm["extensions"]["KHR_materials_sheen"].is_object()) {
            const Json& sheen = jm["extensions"]["KHR_materials_sheen"];
            if (sheen.contains("sheenColorFactor")) {
                const Json& cf = sheen["sheenColorFactor"];
                bool cfOk = cf.is_array() && cf.size() == 3;
                for (int i = 0; cfOk && i < 3; ++i)
                    cfOk = cf[i].is_number() &&
                           std::isfinite(cf[i].get<double>());
                if (!cfOk) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_sheen.sheenColorFactor"),
                         "sheenColorFactor must be 3 finite numbers");
                    return false;
                }
                for (int i = 0; i < 3; ++i)
                    mat.sheenColorFactor[i] = std::clamp(
                        static_cast<float>(cf[i].get<double>()), 0.0f, 1.0f);
            }
            if (sheen.contains("sheenRoughnessFactor")) {
                const Json& rv = sheen["sheenRoughnessFactor"];
                if (!rv.is_number() || !std::isfinite(rv.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_sheen.sheenRoughnessFactor"),
                         "sheenRoughnessFactor must be a finite number");
                    return false;
                }
                mat.sheenRoughnessFactor = std::clamp(
                    static_cast<float>(rv.get<double>()), 0.0f, 1.0f);
            }
            if (sheen.contains("sheenColorTexture") &&
                !parseMaterialTexRef(
                    sheen["sheenColorTexture"], mat.sheenColorTexture,
                    LocJoin(loc, "extensions.KHR_materials_sheen.sheenColorTexture")))
                return false;
            if (sheen.contains("sheenRoughnessTexture") &&
                !parseMaterialTexRef(
                    sheen["sheenRoughnessTexture"],
                    mat.sheenRoughnessTexture,
                    LocJoin(loc, "extensions.KHR_materials_sheen.sheenRoughnessTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_anisotropy") &&
            jm["extensions"]["KHR_materials_anisotropy"].is_object()) {
            const Json& aniso = jm["extensions"]["KHR_materials_anisotropy"];
            const auto anisoNumber = [&](const char* field,
                                         float* dst) -> bool {
                if (!aniso.contains(field))
                    return true;
                const Json& v = aniso[field];
                if (!v.is_number() || !std::isfinite(v.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, (std::string("extensions.KHR_materials_anisotropy.") + field).c_str()),
                         "anisotropy value must be a finite number");
                    return false;
                }
                *dst = static_cast<float>(v.get<double>());
                return true;
            };
            if (!anisoNumber("anisotropyStrength", &mat.anisotropyStrength) ||
                !anisoNumber("anisotropyRotation", &mat.anisotropyRotation))
                return false;
            mat.anisotropyStrength =
                std::clamp(mat.anisotropyStrength, 0.0f, 1.0f);
            if (aniso.contains("anisotropyTexture") &&
                !parseMaterialTexRef(
                    aniso["anisotropyTexture"], mat.anisotropyTexture,
                    LocJoin(loc, "extensions.KHR_materials_anisotropy.anisotropyTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_iridescence") &&
            jm["extensions"]["KHR_materials_iridescence"].is_object()) {
            const Json& irid = jm["extensions"]["KHR_materials_iridescence"];
            const auto iridNumber = [&](const char* field,
                                        float* dst) -> bool {
                if (!irid.contains(field))
                    return true;
                const Json& v = irid[field];
                if (!v.is_number() || !std::isfinite(v.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, (std::string("extensions.KHR_materials_iridescence.") + field).c_str()),
                         "iridescence value must be a finite number");
                    return false;
                }
                *dst = static_cast<float>(v.get<double>());
                return true;
            };
            if (!iridNumber("iridescenceFactor", &mat.iridescenceFactor) ||
                !iridNumber("iridescenceIor", &mat.iridescenceIor) ||
                !iridNumber("iridescenceThicknessMinimum",
                            &mat.iridescenceThicknessMinimum) ||
                !iridNumber("iridescenceThicknessMaximum",
                            &mat.iridescenceThicknessMaximum))
                return false;
            mat.iridescenceFactor =
                std::clamp(mat.iridescenceFactor, 0.0f, 1.0f);
            if (mat.iridescenceIor <= 1.0f || mat.iridescenceThicknessMinimum < 0.0f ||
                mat.iridescenceThicknessMaximum < 0.0f) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "extensions.KHR_materials_iridescence"),
                     "iridescenceIor must be > 1 and thicknesses >= 0");
                return false;
            }
            if (irid.contains("iridescenceTexture") &&
                !parseMaterialTexRef(
                    irid["iridescenceTexture"], mat.iridescenceTexture,
                    LocJoin(loc, "extensions.KHR_materials_iridescence.iridescenceTexture")))
                return false;
            if (irid.contains("iridescenceThicknessTexture") &&
                !parseMaterialTexRef(
                    irid["iridescenceThicknessTexture"],
                    mat.iridescenceThicknessTexture,
                    LocJoin(loc, "extensions.KHR_materials_iridescence.iridescenceThicknessTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_transmission") &&
            jm["extensions"]["KHR_materials_transmission"].is_object()) {
            const Json& trans = jm["extensions"]["KHR_materials_transmission"];
            if (trans.contains("transmissionFactor")) {
                const Json& v = trans["transmissionFactor"];
                if (!v.is_number() || !std::isfinite(v.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_transmission.transmissionFactor"),
                         "transmissionFactor must be a finite number");
                    return false;
                }
                mat.transmissionFactor = std::clamp(
                    static_cast<float>(v.get<double>()), 0.0f, 1.0f);
            }
            if (trans.contains("transmissionTexture") &&
                !parseMaterialTexRef(
                    trans["transmissionTexture"], mat.transmissionTexture,
                    LocJoin(loc, "extensions.KHR_materials_transmission.transmissionTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_volume") &&
            jm["extensions"]["KHR_materials_volume"].is_object()) {
            const Json& vol = jm["extensions"]["KHR_materials_volume"];
            if (vol.contains("thicknessFactor")) {
                const Json& v = vol["thicknessFactor"];
                if (!v.is_number() || !std::isfinite(v.get<double>()) ||
                    v.get<double>() < 0.0) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_volume.thicknessFactor"),
                         "thicknessFactor must be finite and >= 0");
                    return false;
                }
                mat.thicknessFactor = static_cast<float>(v.get<double>());
            }
            if (vol.contains("attenuationColor")) {
                const Json& ac = vol["attenuationColor"];
                bool acOk = ac.is_array() && ac.size() == 3;
                for (int i = 0; acOk && i < 3; ++i)
                    acOk = ac[i].is_number() &&
                           std::isfinite(ac[i].get<double>());
                if (!acOk) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_volume.attenuationColor"),
                         "attenuationColor must be 3 finite numbers");
                    return false;
                }
                for (int i = 0; i < 3; ++i)
                    mat.attenuationColor[i] = std::clamp(
                        static_cast<float>(ac[i].get<double>()), 0.0f, 1.0f);
            }
            if (vol.contains("attenuationDistance")) {
                const Json& v = vol["attenuationDistance"];
                if (!v.is_number() || !std::isfinite(v.get<double>()) ||
                    v.get<double>() <= 0.0) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_volume.attenuationDistance"),
                         "attenuationDistance must be finite and > 0");
                    return false;
                }
                mat.attenuationDistance =
                    static_cast<float>(v.get<double>());
            }
            if (vol.contains("thicknessTexture") &&
                !parseMaterialTexRef(
                    vol["thicknessTexture"], mat.thicknessTexture,
                    LocJoin(loc, "extensions.KHR_materials_volume.thicknessTexture")))
                return false;
        }
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_emissive_strength") &&
            jm["extensions"]["KHR_materials_emissive_strength"].is_object()) {
            const Json& estr =
                jm["extensions"]["KHR_materials_emissive_strength"];
            if (estr.contains("emissiveStrength")) {
                if (!estr["emissiveStrength"].is_number()) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_emissive_strength.emissiveStrength"),
                         "emissiveStrength must be a number");
                    return false;
                }
                const double value = estr["emissiveStrength"].get<double>();
                if (!std::isfinite(value) || value < 0.0) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_emissive_strength.emissiveStrength"),
                         "emissiveStrength must be finite and >= 0");
                    return false;
                }
                mat.emissiveStrength = static_cast<float>(value);
            }
        }
        // KHR_materials_pbrSpecGloss: legacy specular-glossiness
        // workflow converted onto the metallic-roughness fields
        // (scalars only; its textures warn-and-drop). Conversion runs
        // first so a co-present pbrMetallicRoughness block wins.
        if (jm.contains("extensions") && jm["extensions"].is_object() &&
            jm["extensions"].contains("KHR_materials_pbrSpecGloss") &&
            jm["extensions"]["KHR_materials_pbrSpecGloss"].is_object()) {
            const Json& sg = jm["extensions"]["KHR_materials_pbrSpecGloss"];
            const auto readArray = [&](const char* field, float* dst,
                                       size_t count) -> bool {
                if (!sg.contains(field))
                    return true;
                const Json& arr = sg[field];
                bool ok = arr.is_array() && arr.size() == count;
                for (size_t i = 0; ok && i < count; ++i)
                    ok = arr[i].is_number() &&
                         std::isfinite(arr[i].get<double>());
                if (!ok) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, (std::string("extensions.KHR_materials_pbrSpecGloss.") + field).c_str()),
                         "specular-glossiness factor must be finite numbers");
                    return false;
                }
                for (size_t i = 0; i < count; ++i)
                    dst[i] = static_cast<float>(arr[i].get<double>());
                return true;
            };
            if (!readArray("diffuseFactor", mat.baseColorFactor, 4) ||
                !readArray("specularFactor", mat.specularColorFactor, 3))
                return false;
            if (sg.contains("glossinessFactor")) {
                const Json& gv = sg["glossinessFactor"];
                if (!gv.is_number() || !std::isfinite(gv.get<double>())) {
                    Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                         LocJoin(loc, "extensions.KHR_materials_pbrSpecGloss.glossinessFactor"),
                         "glossinessFactor must be a finite number");
                    return false;
                }
                mat.roughnessFactor =
                    1.0f - std::clamp(static_cast<float>(gv.get<double>()),
                                      0.0f, 1.0f);
            }
            mat.metallicFactor = 0.0f;
            if (sg.contains("diffuseTexture") ||
                sg.contains("specularGlossinessTexture")) {
                Diag(s, ImportSeverity::Warning, kCodeExtensionIgnored,
                     LocJoin(loc, "extensions.KHR_materials_pbrSpecGloss"),
                     "specular-glossiness textures ignored (scalar conversion only)");
            }
        }
        if (jm.contains("pbrMetallicRoughness") && jm["pbrMetallicRoughness"].is_object()) {
            const Json& pbr = jm["pbrMetallicRoughness"];
            if (pbr.contains("baseColorFactor") && pbr["baseColorFactor"].is_array() &&
                pbr["baseColorFactor"].size() >= 4) {
                for (int i = 0; i < 4; ++i) {
                    if (!pbr["baseColorFactor"][i].is_number()) {
                        Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                             LocJoin(loc, "pbrMetallicRoughness.baseColorFactor"),
                             "baseColorFactor has non-number component");
                        return false;
                    }
                    mat.baseColorFactor[i] =
                        static_cast<float>(pbr["baseColorFactor"][i].get<double>());
                }
            }
            mat.metallicFactor = GetFloatOr(pbr, "metallicFactor", 1.0f);
            mat.roughnessFactor = GetFloatOr(pbr, "roughnessFactor", 1.0f);
            mat.alphaCutoff = GetFloatOr(jm, "alphaCutoff", 0.5f);

            struct FieldSpec { const char* subject; bool onObjMetallic; };
            for (FieldSpec spec : { FieldSpec{"baseColorTexture", true},
                                    FieldSpec{"metallicRoughnessTexture", true},
                                    FieldSpec{"normalTexture", false},
                                    FieldSpec{"occlusionTexture", false},
                                    FieldSpec{"emissiveTexture", false} }) {
                const Json& host = spec.onObjMetallic ? pbr : jm;
                if (!host.contains(spec.subject) || !host[spec.subject].is_object())
                    continue;
                const Json& jref = host[spec.subject];
                TextureReferenceIR ref;
                uint32_t texIdx = 0, coord = 0;
                if (!GetU32(jref, "index", &texIdx)) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing,
                         loc + "." + spec.subject + ".index", "texture index invalid");
                    return false;
                }
                GetU32(jref, "texCoord", &coord);
                if (coord > 2) {
                    Diag(s, ImportSeverity::Warning,
                         kCodeTexCoordSetUnsupported,
                         loc + "." + spec.subject,
                         "texture UV set beyond _2 dropped in v1");
                    continue;
                }
                ref.texCoord = coord;
                if (texIdx >= imageOfTexture.size()) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing, loc,
                         "texture index out of range");
                    return false;
                }
                const int32_t imgIdx = imageOfTexture[texIdx];
                if (imgIdx < 0) {
                    Diag(s, ImportSeverity::Error, kCodeTexImageMissing, loc,
                         "texture lacks image source");
                    return false;
                }
                ref.imageIndex = static_cast<uint32_t>(imgIdx);
                ref.present = true;
                if (jref.contains("extensions") &&
                    jref["extensions"].is_object() &&
                    jref["extensions"].contains("KHR_texture_transform")) {
                    const Json& xt =
                        jref["extensions"]["KHR_texture_transform"];
                    bool xtOk = xt.is_object();
                    const auto readPair = [&](const char* field,
                                              float* dst) {
                        if (!xt.contains(field)) return true;
                        const Json& arr = xt[field];
                        if (!arr.is_array() || arr.size() != 2) return false;
                        for (int i = 0; i < 2; ++i) {
                            if (!arr[i].is_number()) return false;
                            dst[i] = static_cast<float>(arr[i].get<double>());
                            if (!std::isfinite(dst[i])) return false;
                        }
                        return true;
                    };
                    float rotation = 0.0f;
                    if (xtOk && xt.contains("rotation")) {
                        if (!xt["rotation"].is_number()) {
                            xtOk = false;
                        } else {
                            rotation = static_cast<float>(
                                xt["rotation"].get<double>());
                            xtOk = std::isfinite(rotation);
                        }
                    }
                    if (xtOk) {
                        xtOk = readPair("offset", ref.uvOffset) &&
                               readPair("scale", ref.uvScale) &&
                               readPair("center", ref.uvCenter);
                    }
                    if (xtOk) {
                        ref.uvRotation = rotation;
                        ref.hasUvTransform = true;
                    } else {
                        Diag(s, ImportSeverity::Warning, kCodeValueInvalid,
                             loc + "." + spec.subject,
                             "malformed KHR_texture_transform ignored");
                    }
                }
                switch (spec.subject[0]) {
                    case 'b': mat.baseColor = ref; break;
                    case 'm': mat.metallicRoughness = ref; break;
                    case 'n': mat.normal = ref; break;
                    case 'o': mat.occlusion = ref; break;
                    default: mat.emissive = ref; break;
                }
            }
        }
    }

    // Collect referenced images in document order, then remap indices.
    if (doc.contains("images") && doc["images"].is_array()) {
        for (uint32_t i = 0; i < CountOf(doc["images"]); ++i) {
            bool referenced = false;
            for (const MaterialIR& mat : out.materials) {
                referenced = referenced ||
                             (mat.baseColor.present && mat.baseColor.imageIndex == i) ||
                             (mat.normal.present && mat.normal.imageIndex == i) ||
                             (mat.occlusion.present && mat.occlusion.imageIndex == i) ||
                             (mat.emissive.present && mat.emissive.imageIndex == i) ||
                             (mat.metallicRoughness.present && mat.metallicRoughness.imageIndex == i);
            }
            if (!referenced) continue;
            TextureImageIR img;
            img.sourceImageIndex = i;
            if (!ParseImageEntry(s, doc["images"][i], Loc("images", i), glbMode, &img))
                return false;
            out.images.push_back(std::move(img));
        }
        // B4: parallel imageBytes for GLB-embedded images (exact bufferView
        // bytes, bounds-checked); empty entry marks an external URI image.
        out.imageBytes.resize(out.images.size());
        for (uint32_t k = 0; k < out.images.size(); ++k) {
            const TextureImageIR& entry = out.images[k];
            if (entry.uri.empty() &&
                entry.bufferViewIndex != 0xFFFFFFFFu) {
                if (!doc.contains("bufferViews") ||
                    entry.bufferViewIndex >= CountOf(doc["bufferViews"])) {
                    Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                         Loc("images", entry.sourceImageIndex),
                         "embedded image bufferView out of range");
                    return false;
                }
                const Json& v = doc["bufferViews"][entry.bufferViewIndex];
                uint32_t bufferIdx = 0, byteOffset = 0, byteLength = 0;
                if (!GetU32(v, "buffer", &bufferIdx) ||
                    bufferIdx >= s.buffers.size()) {
                    Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                         Loc("images", entry.sourceImageIndex),
                         "image bufferView buffer reference invalid");
                    return false;
                }
                GetU32(v, "byteOffset", &byteOffset);
                if (!GetU32(v, "byteLength", &byteLength) || byteLength == 0) {
                    Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                         Loc("images", entry.sourceImageIndex),
                         "embedded image requires non-empty byteLength");
                    return false;
                }
                const size_t bufSize = s.BufferSize(bufferIdx);
                if (static_cast<uint64_t>(byteOffset) + byteLength >
                    static_cast<uint64_t>(bufSize)) {
                    Diag(s, ImportSeverity::Error, kCodeBufferViewBounds,
                         Loc("images", entry.sourceImageIndex),
                         "embedded image range exceeds buffer bytes");
                    return false;
                }
                const uint8_t* base = s.BufferData(bufferIdx);
                out.imageBytes[k].assign(
                    base + byteOffset, base + byteOffset + byteLength);
            } else if (entry.uri.rfind("data:", 0) == 0) {
                // Embedded payload: decode into imageBytes so the
                // texture build consumes it exactly like a GLB
                // bufferView image (no runtime path resolution).
                if (!DecodeDataUri(entry.uri, &out.imageBytes[k])) {
                    Diag(s, ImportSeverity::Error, kCodeDataUriUnsupported,
                         Loc("images", entry.sourceImageIndex),
                         "malformed data URI image: " + entry.uri);
                    return false;
                }
            }
        }
        for (MaterialIR& mat : out.materials) {
            auto remap = [&](TextureReferenceIR& ref) {
                if (!ref.present) return;
                for (uint32_t k = 0; k < out.images.size(); ++k) {
                    if (out.images[k].sourceImageIndex == ref.imageIndex) {
                        ref.imageIndex = k;
                        break;
                    }
                }
            };
            remap(mat.baseColor);
            remap(mat.normal);
            remap(mat.occlusion);
            remap(mat.emissive);
            remap(mat.metallicRoughness);
        }
    }
    return true;
}

// ── column-major 4x4 math (contract section 5) ──────────────────────────


void MatFromMatrixField(const Json& node, MatCM* out, ParserState& s,
                        const std::string& loc) {
    const Json& j = node["matrix"];
    if (!j.is_array() || j.size() < 16) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, LocJoin(loc, "matrix"),
             "matrix must be a 16-length array");
        return;
    }
    for (int i = 0; i < 16; ++i) {
        if (!j[i].is_number()) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                 LocJoin(loc, "matrix"), "matrix entries must be numbers");
            return;
        }
        out->m[i] = static_cast<float>(j[i].get<double>());
    }
}

void MakeTRS(const Json& node, MatCM* out, ParserState& s, const std::string& loc) {
    float t[3] = {0, 0, 0};
    float q[4] = {0, 0, 0, 1};
    float sc[3] = {1, 1, 1};
    if (node.contains("translation") && node["translation"].is_array() &&
        node["translation"].size() == 3) {
        for (int i = 0; i < 3; ++i) {
            if (!node["translation"][i].is_number()) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "translation"), "translation must be numbers");
                return;
            }
            t[i] = static_cast<float>(node["translation"][i].get<double>());
        }
    }
    if (node.contains("rotation") && node["rotation"].is_array() &&
        node["rotation"].size() == 4) {
        for (int i = 0; i < 4; ++i) {
            if (!node["rotation"][i].is_number()) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "rotation"), "rotation must be numbers");
                return;
            }
            q[i] = static_cast<float>(node["rotation"][i].get<double>());
        }
    }
    if (node.contains("scale") && node["scale"].is_array() && node["scale"].size() == 3) {
        for (int i = 0; i < 3; ++i) {
            if (!node["scale"][i].is_number()) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "scale"), "scale must be numbers");
                return;
            }
            sc[i] = static_cast<float>(node["scale"][i].get<double>());
        }
    }
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const float r00 = static_cast<float>(1 - 2 * (y * y + z * z));
    const float r01 = static_cast<float>(2 * (x * y - w * z));
    const float r02 = static_cast<float>(2 * (x * z + w * y));
    const float r10 = static_cast<float>(2 * (x * y + w * z));
    const float r11 = static_cast<float>(1 - 2 * (x * x + z * z));
    const float r12 = static_cast<float>(2 * (y * z - w * x));
    const float r20 = static_cast<float>(2 * (x * z - w * y));
    const float r21 = static_cast<float>(2 * (y * z + w * x));
    const float r22 = static_cast<float>(1 - 2 * (x * x + y * y));
    float rs[16] = {
        r00 * sc[0], r10 * sc[0], r20 * sc[0], 0,
        r01 * sc[1], r11 * sc[1], r21 * sc[1], 0,
        r02 * sc[2], r12 * sc[2], r22 * sc[2], 0,
        0, 0, 0, 1};
    for (int r = 0; r < 3; ++r) rs[12 + r] = t[r];
    std::memcpy(out->m, rs, sizeof(rs));
}

void MatMultiply(MatCM& out, const MatCM& a, const MatCM& b) {
    float r[16] = {};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float acc = 0.f;
            for (int k = 0; k < 4; ++k) acc += a.m[k * 4 + row] * b.m[c * 4 + k];
            r[c * 4 + row] = acc;
        }
    }
    std::memcpy(out.m, r, sizeof(r));
}

void TransformPoint(const MatCM& world, const float p[3], float* out3) {
    out3[0] = world.m[0] * p[0] + world.m[4] * p[1] + world.m[8] * p[2] + world.m[12];
    out3[1] = world.m[1] * p[0] + world.m[5] * p[1] + world.m[9] * p[2] + world.m[13];
    out3[2] = world.m[2] * p[0] + world.m[6] * p[1] + world.m[10] * p[2] + world.m[14];
}

void TransformDirection(const MatCM& world, const float d[3], float* out3) {
    out3[0] = world.m[0] * d[0] + world.m[4] * d[1] + world.m[8] * d[2];
    out3[1] = world.m[1] * d[0] + world.m[5] * d[1] + world.m[9] * d[2];
    out3[2] = world.m[2] * d[0] + world.m[6] * d[1] + world.m[10] * d[2];
}

// ── instancing / baking ──────────────────────────────────────────────────

bool InstantiatePrimitive(ParserState& s, const Json& mesh, uint32_t primIdx,
                          const MatCM& world, const std::string& nodeName) {
    MeshImportIR& out = *s.out;
    const std::string loc = "primitives[" + std::to_string(primIdx) + "]";
    if (!mesh.contains("primitives") || !mesh["primitives"].is_array() ||
        CountOf(mesh["primitives"]) == 0) return true;
    const Json& prim = mesh["primitives"][primIdx];
    if (!prim.is_object()) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, loc, "primitive is not an object");
        return false;
    }
    uint32_t mode = kPrimitiveModeTriangles;
    if (prim.contains("mode")) {
        uint32_t m = 0;
        if (!GetU32(prim, "mode", &m)) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, LocJoin(loc, "mode"),
                 "primitive mode invalid");
            return false;
        }
        mode = m;
    }
    if (mode != kPrimitiveModeTriangles &&
        mode != kPrimitiveModeTriangleStrip &&
        mode != kPrimitiveModeTriangleFan) {
        Diag(s, ImportSeverity::Error, kCodePrimitiveModeUnsupported, loc,
             "unsupported primitive mode (TRIANGLES=4, TRIANGLE_STRIP=5, "
             "TRIANGLE_FAN=6 in v1)");
        return false;
    }
    if (prim.contains("extensions")) {
        for (const auto& ext : prim["extensions"].items()) {
            Diag(s, ImportSeverity::Error, kCodeRequiredExtensionUnsupported, loc,
                 "primitive extensions unsupported in v1: " + ext.key());
            return false;
        }
    }
    if (!prim.contains("attributes") || !prim["attributes"].is_object()) {
        Diag(s, ImportSeverity::Error, kCodeAttributeMissing, LocJoin(loc, "attributes"),
             "attributes object missing");
        return false;
    }
    const Json& attrs = prim["attributes"];
    for (const auto& a : attrs.items()) {
        if (a.key().rfind("COLOR_", 0) == 0 && a.key() != "COLOR_0" &&
            a.key() != "COLOR_1") {
            Diag(s, ImportSeverity::Warning, kCodeVertexColorDropped, loc,
                 "additional vertex color sets dropped in v1");
        } else if (a.key().rfind("TEXCOORD_", 0) == 0 &&
                   a.key() != "TEXCOORD_0" && a.key() != "TEXCOORD_1" &&
                   a.key() != "TEXCOORD_2") {
            Diag(s, ImportSeverity::Warning, kCodeTexCoordSetUnsupported, loc,
                 "UV sets beyond _2 dropped in v1: " + a.key());
        }
    }
    uint32_t posIdx = 0, nrmIdx = 0xFFFFFFFFu, tanIdx = 0xFFFFFFFFu,
             uvIdx = 0xFFFFFFFFu;
    if (!GetU32(attrs, "POSITION", &posIdx)) {
        Diag(s, ImportSeverity::Error, kCodeAttributeMissing, LocJoin(loc, "POSITION"),
             "POSITION accessor required");
        return false;
    }
    GetU32(attrs, "NORMAL", &nrmIdx);
    GetU32(attrs, "TANGENT", &tanIdx);
    GetU32(attrs, "TEXCOORD_0", &uvIdx);
    uint32_t uv1Idx = 0xFFFFFFFFu;
    GetU32(attrs, "TEXCOORD_1", &uv1Idx);
    uint32_t uv2Idx = 0xFFFFFFFFu;
    GetU32(attrs, "TEXCOORD_2", &uv2Idx);
    uint32_t jointsIdx = 0xFFFFFFFFu, weightsIdx = 0xFFFFFFFFu;
    GetU32(attrs, "JOINTS_0", &jointsIdx);
    GetU32(attrs, "WEIGHTS_0", &weightsIdx);
    uint32_t joints1Idx = 0xFFFFFFFFu, weights1Idx = 0xFFFFFFFFu;
    GetU32(attrs, "JOINTS_1", &joints1Idx);
    GetU32(attrs, "WEIGHTS_1", &weights1Idx);

    std::vector<float> positions, normals, uvs, tangents, uv1s, uv2s;
    uint32_t posCount = 0, nrmCount = 0, uvCount = 0, tanCount = 0, uv1Count = 0,
             uv2Count = 0;
    if (!ResolveFloatAttribute<3>(s, posIdx, &positions, &posCount,
                                  LocJoin(loc, "POSITION"))) return false;
    if (!ResolveFloatAttribute<3>(s, nrmIdx, &normals, &nrmCount,
                                  LocJoin(loc, "NORMAL"))) return false;
    if (!ResolveFloatAttribute<2>(s, uvIdx, &uvs, &uvCount,
                                  LocJoin(loc, "TEXCOORD_0"))) return false;
    if (!ResolveFloatAttribute<2>(s, uv1Idx, &uv1s, &uv1Count,
                                  LocJoin(loc, "TEXCOORD_1"))) return false;
    if (!ResolveFloatAttribute<2>(s, uv2Idx, &uv2s, &uv2Count,
                                  LocJoin(loc, "TEXCOORD_2"))) return false;
    if (!ResolveFloatAttribute<4>(s, tanIdx, &tangents, &tanCount,
                                  LocJoin(loc, "TANGENT"))) return false;
    uint32_t colorIdx = 0xFFFFFFFFu;
    GetU32(attrs, "COLOR_0", &colorIdx);
    uint32_t color1Idx = 0xFFFFFFFFu;
    GetU32(attrs, "COLOR_1", &color1Idx);
    std::vector<std::array<float, 4>> colors, colors1;
    uint32_t colorCount = 0, color1Count = 0;
    if (!ResolveColorAttribute(s, colorIdx, &colors, &colorCount,
                               LocJoin(loc, "COLOR_0")))
        return false;
    if (colorCount != 0 && colorCount != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "COLOR_0 count differs from POSITION");
        return false;
    }
    if (!ResolveColorAttribute(s, color1Idx, &colors1, &color1Count,
                               LocJoin(loc, "COLOR_1"), "COLOR_1"))
        return false;
    if (color1Count != 0 && color1Count != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "COLOR_1 count differs from POSITION");
        return false;
    }
    if (nrmCount != 0 && nrmCount != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "NORMAL count differs from POSITION");
        return false;
    }
    if (uvCount != 0 && uvCount != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "TEXCOORD_0 count differs from POSITION");
        return false;
    }
    if (tanCount != 0 && tanCount != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "TANGENT count differs from POSITION");
        return false;
    }
    if (uv1Count != 0 && uv1Count != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "TEXCOORD_1 count differs from POSITION");
        return false;
    }
    if (uv2Count != 0 && uv2Count != posCount) {
        Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
             "TEXCOORD_2 count differs from POSITION");
        return false;
    }
    std::vector<std::array<uint32_t, 4>> joints;
    std::vector<std::array<float, 4>> weights;
    uint32_t skinCount = 0;
    const bool hasJoints = jointsIdx != 0xFFFFFFFFu;
    const bool hasWeights = weightsIdx != 0xFFFFFFFFu;
    const bool hasJoints1 = joints1Idx != 0xFFFFFFFFu;
    const bool hasWeights1 = weights1Idx != 0xFFFFFFFFu;
    if (hasJoints != hasWeights) {
        Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped, loc,
             "JOINTS_0/WEIGHTS_0 must appear together; skin data dropped");
    } else if (hasJoints) {
        if (!ResolveSkinAttributes(s, jointsIdx, weightsIdx, &joints,
                                   &weights, &skinCount, loc))
            return false;
        if (skinCount != posCount) {
            Diag(s, ImportSeverity::Error, kCodeAttributeCountMismatch, loc,
                 "JOINTS_0/WEIGHTS_0 count differs from POSITION");
            return false;
        }
        s.sawSkinAttributes = true;
        if (hasJoints1 != hasWeights1) {
            Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped, loc,
                 "JOINTS_1/WEIGHTS_1 must appear together; second set "
                 "dropped");
        } else if (hasJoints1) {
            // Second influence set: merge per joint (summing weights
            // for joints present in both sets), keep the top 4 by
            // weight; the vertex loop renormalizes the survivors.
            std::vector<std::array<uint32_t, 4>> joints1;
            std::vector<std::array<float, 4>> weights1;
            uint32_t skin1Count = 0;
            if (!ResolveSkinAttributes(s, joints1Idx, weights1Idx,
                                       &joints1, &weights1, &skin1Count,
                                       loc, "_1"))
                return false;
            if (skin1Count != posCount) {
                Diag(s, ImportSeverity::Error,
                     kCodeAttributeCountMismatch, loc,
                     "JOINTS_1/WEIGHTS_1 count differs from POSITION");
                return false;
            }
            for (uint32_t vi = 0; vi < posCount; ++vi) {
                struct Influence {
                    uint32_t joint;
                    float weight;
                };
                Influence merged[8];
                int mergedCount = 0;
                const auto addInfluence = [&](uint32_t joint, float w) {
                    const float clamped = std::max(0.0f, w);
                    for (int k = 0; k < mergedCount; ++k) {
                        if (merged[k].joint == joint) {
                            merged[k].weight += clamped;
                            return;
                        }
                    }
                    merged[mergedCount++] = {joint, clamped};
                };
                for (int c = 0; c < 4; ++c)
                    addInfluence(joints[vi][c], weights[vi][c]);
                for (int c = 0; c < 4; ++c)
                    addInfluence(joints1[vi][c], weights1[vi][c]);
                std::stable_sort(
                    merged, merged + mergedCount,
                    [](const Influence& a, const Influence& b) {
                        return a.weight > b.weight;
                    });
                for (int c = 0; c < 4; ++c) {
                    joints[vi][c] =
                        c < mergedCount ? merged[c].joint : 0u;
                    weights[vi][c] =
                        c < mergedCount ? merged[c].weight : 0.0f;
                }
            }
        }
    } else if (hasJoints1 || hasWeights1) {
        Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped, loc,
             "JOINTS_1/WEIGHTS_1 without JOINTS_0/WEIGHTS_0 set dropped");
    }

    // Morph targets: POSITION deltas are stored for dynamic (GPU)
    // morphing on both skinned and unskinned primitives (up to the
    // dynamic cap); targets beyond the cap bake statically at
    // mesh.weights, as do all NORMAL deltas. Deltas are read in local
    // space here; the world bake below applies to baked positions
    // only — stored deltas are transformed by the vertex loop there.
    constexpr size_t kMaxDynamicMorphTargets = 8;
    std::vector<std::vector<float>> storedMorphDeltas;
    std::vector<std::vector<float>> storedMorphNormalDeltas;
    std::vector<std::vector<float>> storedMorphTangentDeltas;
    if (prim.contains("targets") && prim["targets"].is_array() &&
        !prim["targets"].empty()) {
        std::vector<double> morphWeights;
        if (mesh.contains("weights") && mesh["weights"].is_array()) {
            for (const auto& w : mesh["weights"])
                if (w.is_number()) morphWeights.push_back(w.get<double>());
        }
        const Json& targets = prim["targets"];
        storedMorphDeltas.resize(
            std::min(targets.size(), kMaxDynamicMorphTargets));
        storedMorphNormalDeltas.resize(
            std::min(targets.size(), kMaxDynamicMorphTargets));
        storedMorphTangentDeltas.resize(
            std::min(targets.size(), kMaxDynamicMorphTargets));
        for (size_t ti = 0; ti < targets.size(); ++ti) {
            const double weight =
                ti < morphWeights.size() ? morphWeights[ti] : 0.0;
            const Json& target = targets[ti];
            if (!target.is_object())
                continue;
            const auto readDeltas = [&](const char* field,
                                        std::vector<float>* deltas) {
                uint32_t deltaIdx = 0xFFFFFFFFu;
                if (!GetU32(target, field, &deltaIdx))
                    return false;
                uint32_t deltaCount = 0;
                if (!ResolveFloatAttribute<3>(
                        s, deltaIdx, deltas, &deltaCount,
                        LocJoin(loc, "targets")) ||
                    deltaCount != posCount) {
                    Diag(s, ImportSeverity::Warning, kCodeMorphDropped, loc,
                         "morph delta unusable; target dropped");
                    return false;
                }
                return true;
            };
            uint32_t posDeltaIdx = 0xFFFFFFFFu;
            if (GetU32(target, "POSITION", &posDeltaIdx)) {
                std::vector<float> deltas;
                if (readDeltas("POSITION", &deltas)) {
                    if (ti < kMaxDynamicMorphTargets) {
                        storedMorphDeltas[ti] = std::move(deltas);
                        if (s.out->morphDefaultWeights.empty()) {
                            for (double w : morphWeights)
                                s.out->morphDefaultWeights.push_back(
                                    static_cast<float>(w));
                        }
                    } else {
                        Diag(s, ImportSeverity::Warning,
                             kCodeMorphDropped, loc,
                             "morph target beyond dynamic cap baked "
                             "statically");
                        const float w = static_cast<float>(weight);
                        if (w != 0.0f) {
                            for (size_t vi = 0; vi < positions.size(); ++vi)
                                positions[vi] += w * deltas[vi];
                        }
                    }
                }
            }
            if (nrmCount == posCount) {
                std::vector<float> normalDeltas;
                if (readDeltas("NORMAL", &normalDeltas)) {
                    if (ti < kMaxDynamicMorphTargets) {
                        storedMorphNormalDeltas[ti] =
                            std::move(normalDeltas);
                    } else if (weight != 0.0) {
                        const float w = static_cast<float>(weight);
                        for (size_t vi = 0; vi < normals.size(); ++vi)
                            normals[vi] += w * normalDeltas[vi];
                    }
                }
            }
            if (target.contains("TANGENT")) {
                if (ti < kMaxDynamicMorphTargets &&
                    tanCount == posCount) {
                    std::vector<float> tangentDeltas;
                    if (readDeltas("TANGENT", &tangentDeltas))
                        storedMorphTangentDeltas[ti] =
                            std::move(tangentDeltas);
                } else if (ti >= kMaxDynamicMorphTargets &&
                           tanCount == posCount) {
                    // Beyond-cap targets bake statically at mesh.weights
                    // like positions/normals; handedness (w) is kept
                    // from the base tangents.
                    std::vector<float> tangentDeltas;
                    if (readDeltas("TANGENT", &tangentDeltas) &&
                        weight != 0.0) {
                        const float w = static_cast<float>(weight);
                        for (uint32_t vi = 0; vi < posCount; ++vi)
                            for (int c = 0; c < 3; ++c)
                                tangents[vi * 4 + c] +=
                                    w * tangentDeltas[vi * 3 + c];
                    }
                } else {
                    Diag(s, ImportSeverity::Warning, kCodeMorphDropped, loc,
                         "morph tangent deltas ignored (no base tangents, "
                         "or beyond-cap without base tangents)");
                }
            }
        }
        if (storedMorphDeltas.empty())
            storedMorphDeltas.clear();
    }

    uint32_t indicesCount = 0;
    std::vector<uint32_t> localIndices;
    if (prim.contains("indices")) {
        uint32_t ia = 0;
        if (!GetU32(prim, "indices", &ia)) {
            Diag(s, ImportSeverity::Error, kCodeAccessorBounds, LocJoin(loc, "indices"),
                 "indices reference invalid");
            return false;
        }
        if (!ResolveIndices(s, ia, &localIndices, &indicesCount,
                            LocJoin(loc, "indices"))) return false;
        for (const uint32_t value : localIndices) {
            if (value >= posCount) {
                Diag(s, ImportSeverity::Error, kCodeAccessorBounds,
                     LocJoin(loc, "indices"), "index value out of vertex range");
                return false;
            }
        }
    } else {
        indicesCount = posCount;
        localIndices.resize(posCount);
        for (uint32_t i = 0; i < posCount; ++i) localIndices[i] = i;
    }

    // Strip/fan sequences expand to a plain triangle list (OpenGL
    // winding conventions: odd strip triangles swap the first two
    // indices). Degenerate strip triangles are kept, matching GPU
    // strip semantics (zero-area, invisible).
    if (mode == kPrimitiveModeTriangleStrip ||
        mode == kPrimitiveModeTriangleFan) {
        if (localIndices.size() < 3) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, loc,
                 "triangle strip/fan primitive has fewer than 3 vertices");
            return false;
        }
        std::vector<uint32_t> tris;
        tris.reserve((localIndices.size() - 2) * 3);
        if (mode == kPrimitiveModeTriangleStrip) {
            for (size_t i = 0; i + 2 < localIndices.size(); ++i) {
                if (i % 2 == 0) {
                    tris.push_back(localIndices[i]);
                    tris.push_back(localIndices[i + 1]);
                    tris.push_back(localIndices[i + 2]);
                } else {
                    tris.push_back(localIndices[i + 1]);
                    tris.push_back(localIndices[i]);
                    tris.push_back(localIndices[i + 2]);
                }
            }
        } else {
            for (size_t i = 1; i + 1 < localIndices.size(); ++i) {
                tris.push_back(localIndices[0]);
                tris.push_back(localIndices[i]);
                tris.push_back(localIndices[i + 1]);
            }
        }
        localIndices = std::move(tris);
        indicesCount = static_cast<uint32_t>(localIndices.size());
    }

    // No NORMAL attribute (valid glTF): generate smooth vertex
    // normals from the (morph-baked) local positions and the final
    // triangle list, so downstream code sees the same contract as
    // the provided-normals path. Vertices touched only by degenerate
    // triangles fall back to +Z in local space.
    if (nrmCount == 0 && posCount > 0) {
        normals.assign(static_cast<size_t>(posCount) * 3, 0.0f);
        const auto accum = [&](uint32_t vi, double cx, double cy,
                               double cz) {
            normals[vi * 3] += static_cast<float>(cx);
            normals[vi * 3 + 1] += static_cast<float>(cy);
            normals[vi * 3 + 2] += static_cast<float>(cz);
        };
        for (size_t t = 0; t + 2 < localIndices.size(); t += 3) {
            const uint32_t a = localIndices[t];
            const uint32_t b = localIndices[t + 1];
            const uint32_t c = localIndices[t + 2];
            const double ux = positions[b * 3] - positions[a * 3];
            const double uy = positions[b * 3 + 1] - positions[a * 3 + 1];
            const double uz = positions[b * 3 + 2] - positions[a * 3 + 2];
            const double vx = positions[c * 3] - positions[a * 3];
            const double vy = positions[c * 3 + 1] - positions[a * 3 + 1];
            const double vz = positions[c * 3 + 2] - positions[a * 3 + 2];
            const double cx = uy * vz - uz * vy;
            const double cy = uz * vx - ux * vz;
            const double cz = ux * vy - uy * vx;
            accum(a, cx, cy, cz);
            accum(b, cx, cy, cz);
            accum(c, cx, cy, cz);
        }
        for (uint32_t vi = 0; vi < posCount; ++vi) {
            const double nx = normals[vi * 3];
            const double ny = normals[vi * 3 + 1];
            const double nz = normals[vi * 3 + 2];
            const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len > 1e-12) {
                normals[vi * 3] = static_cast<float>(nx / len);
                normals[vi * 3 + 1] = static_cast<float>(ny / len);
                normals[vi * 3 + 2] = static_cast<float>(nz / len);
            } else {
                normals[vi * 3] = 0.0f;
                normals[vi * 3 + 1] = 0.0f;
                normals[vi * 3 + 2] = 1.0f;
            }
        }
        nrmCount = posCount;
    }

    if (s.totalInstancedPrimitives >= kMaxPrimitives) {
        Diag(s, ImportSeverity::Error, kCodeLimitPrimitives, loc,
             "instanced primitive count exceeds kMaxPrimitives");
        return false;
    }
    if (s.totalInstancedVertices + posCount > kMaxTotalVertices) {
        Diag(s, ImportSeverity::Error, kCodeLimitVertices, loc,
             "total instanced vertex count exceeds kMaxTotalVertices");
        return false;
    }
    s.totalInstancedPrimitives++;

    MeshPrimitiveIR span;
    span.firstIndex = static_cast<uint32_t>(out.indices.size());
    span.indexCount = indicesCount;
    if (prim.contains("material")) {
        uint32_t mi = 0;
        if (!GetU32(prim, "material", &mi) || mi >= out.materials.size()) {
            Diag(s, ImportSeverity::Error, kCodeMaterialRefMissing,
                 LocJoin(loc, "material"), "material reference missing/out of range");
            return false;
        }
        span.materialIndex = mi;
    } else {
        Diag(s, ImportSeverity::Warning, kCodeMaterialUnspecified, loc,
             "primitive has no material");
        span.materialIndex = kMaterialNone;
    }
    std::memcpy(span.sourceTransform, world.m, sizeof(world.m));
    span.nodeName = nodeName;

    // World determinant sign: a mirrored node transform flips tangent
    // handedness relative to cross(normal, tangent).
    const float worldDet3 =
        world.m[0] * (world.m[5] * world.m[10] - world.m[9] * world.m[6]) -
        world.m[4] * (world.m[1] * world.m[10] - world.m[9] * world.m[2]) +
        world.m[8] * (world.m[1] * world.m[6] - world.m[5] * world.m[2]);
    const uint32_t vertexBase = static_cast<uint32_t>(out.vertices.size());
    for (uint32_t vi = 0; vi < posCount; ++vi) {
        ImportVertex v;
        float p[3] = {positions[vi * 3], positions[vi * 3 + 1], positions[vi * 3 + 2]};
        float baked[3];
        TransformPoint(world, p, baked);
        v.position[0] = baked[0];
        v.position[1] = baked[1];
        v.position[2] = baked[2];
        if (nrmCount == posCount) {
            float n[3] = {normals[vi * 3], normals[vi * 3 + 1], normals[vi * 3 + 2]};
            float bn[3];
            TransformDirection(world, n, bn);
            const float len = std::sqrt(bn[0] * bn[0] + bn[1] * bn[1] +
                                       bn[2] * bn[2]);
            if (len > 1e-8f) {
                v.normal[0] = bn[0] / len;
                v.normal[1] = bn[1] / len;
                v.normal[2] = bn[2] / len;
                v.flags |= kVertexFlagNormalValid;
            } else {
                Diag(s, ImportSeverity::Warning, kCodeNormalDegenerate, loc,
                     "degenerate normal after transform");
            }
        }
        if (uvCount == posCount) {
            v.uv0[0] = uvs[vi * 2];
            v.uv0[1] = 1.0f - uvs[vi * 2 + 1]; // single conversion point (C-3)
            v.flags |= kVertexFlagUvValid;
        }
        if (uv1Count == posCount && posCount > 0) {
            v.uv1[0] = uv1s[vi * 2];
            v.uv1[1] = 1.0f - uv1s[vi * 2 + 1];
            v.flags |= kVertexFlagUv2Valid;
        }
        if (uv2Count == posCount && posCount > 0) {
            v.uv2[0] = uv2s[vi * 2];
            v.uv2[1] = 1.0f - uv2s[vi * 2 + 1];
            v.flags |= kVertexFlagUv3Valid;
        }
        {
            // Second color set: promoted when COLOR_0 is absent,
            // multiplied into COLOR_0 when both are present.
            const bool hasColor0 = colorCount == posCount && posCount > 0;
            const bool hasColor1 =
                color1Count == posCount && posCount > 0;
            if (hasColor0 || hasColor1) {
                for (int c = 0; c < 4; ++c) {
                    float value = hasColor0 ? colors[vi][c] : 1.0f;
                    if (hasColor1) value *= colors1[vi][c];
                    v.color[c] = value;
                }
                v.flags |= kVertexFlagColorValid;
            }
        }
        if (tanCount == posCount) {
            float t[3] = {tangents[vi * 4], tangents[vi * 4 + 1],
                          tangents[vi * 4 + 2]};
            float bt[3];
            TransformDirection(world, t, bt);
            const float tlen = std::sqrt(bt[0] * bt[0] + bt[1] * bt[1] +
                                         bt[2] * bt[2]);
            if (tlen > 1e-8f) {
                v.tangent[0] = bt[0] / tlen;
                v.tangent[1] = bt[1] / tlen;
                v.tangent[2] = bt[2] / tlen;
            } else {
                v.tangent[0] = t[0];
                v.tangent[1] = t[1];
                v.tangent[2] = t[2];
            }
            v.flags |= kVertexFlagTangentValid;
            const float w = tangents[vi * 4 + 3];
            if ((w < 0.0f) != (worldDet3 < 0.0f))
                v.flags |= kVertexFlagTangentNegHanded;
            if (w != 1.0f && w != -1.0f) {
                Diag(s, ImportSeverity::Warning, kCodeTangentW, loc,
                     "tangent w not ±1 (sign used as handedness)");
            }
        }
        if (skinCount == posCount && posCount > 0) {
            float clamped[4] = {};
            float sum = 0.0f;
            for (int c = 0; c < 4; ++c) {
                clamped[c] = std::max(0.0f, weights[vi][c]);
                sum += clamped[c];
            }
            if (sum > 0.0f && std::isfinite(sum)) {
                for (int c = 0; c < 4; ++c) {
                    v.boneIndices[c] = joints[vi][c];
                    v.boneWeights[c] = clamped[c] / sum;
                }
                v.flags |= kVertexFlagSkinValid;
            }
        }
        out.vertices.push_back(v);
        if (!storedMorphDeltas.empty() || !out.morphTargets.empty()) {
            while (out.morphTargets.size() < storedMorphDeltas.size()) {
                MorphTargetIR nt;
                nt.positionDeltas.assign(vertexBase, {0.0f, 0.0f, 0.0f});
                nt.normalDeltas.assign(vertexBase, {0.0f, 0.0f, 0.0f});
                nt.tangentDeltas.assign(vertexBase, {0.0f, 0.0f, 0.0f});
                out.morphTargets.push_back(std::move(nt));
            }
            for (size_t t = 0; t < out.morphTargets.size(); ++t) {
                const auto transformDelta =
                    [&](const std::vector<std::vector<float>>& stored) {
                        std::array<float, 3> delta = {0.0f, 0.0f, 0.0f};
                        if (t < stored.size() &&
                            stored[t].size() >= (vi + 1) * 3) {
                            const float localDelta[3] = {
                                stored[t][vi * 3],
                                stored[t][vi * 3 + 1],
                                stored[t][vi * 3 + 2]};
                            float worldDelta[3];
                            TransformDirection(world, localDelta, worldDelta);
                            delta = {worldDelta[0], worldDelta[1],
                                     worldDelta[2]};
                        }
                        return delta;
                    };
                out.morphTargets[t].positionDeltas.push_back(
                    transformDelta(storedMorphDeltas));
                out.morphTargets[t].normalDeltas.push_back(
                    transformDelta(storedMorphNormalDeltas));
                out.morphTargets[t].tangentDeltas.push_back(
                    transformDelta(storedMorphTangentDeltas));
            }
        }
    }
    for (const uint32_t value : localIndices) {
        out.indices.push_back(vertexBase + value);
    }
    out.primitives.push_back(std::move(span));
    return true;
}

bool TraverseNode(ParserState& s, uint32_t nodeIdx, const MatCM& parentWorld,
                  uint32_t depth) {
    if (depth > kMaxNodeDepth) {
        Diag(s, ImportSeverity::Error, kCodeLimitNodeDepth, Loc("nodes", nodeIdx),
             "node hierarchy depth exceeds kMaxNodeDepth");
        return false;
    }
    const Json& doc = *s.doc;
    if (!doc.contains("nodes") || !doc["nodes"].is_array() ||
        nodeIdx >= CountOf(doc["nodes"])) {
        Diag(s, ImportSeverity::Error, kCodeNodeMeshMissing, Loc("nodes", nodeIdx),
             "node index out of range");
        return false;
    }
    const Json& node = doc["nodes"][nodeIdx];
    if (!node.is_object()) {
        Diag(s, ImportSeverity::Error, kCodeValueInvalid, Loc("nodes", nodeIdx),
             "node entry is not an object");
        return false;
    }
    const std::string loc = Loc("nodes", nodeIdx);
    MatCM local;
    if (node.contains("matrix")) MatFromMatrixField(node, &local, s, loc);
    else MakeTRS(node, &local, s, loc);
    MatCM world;
    MatMultiply(world, parentWorld, local);
    s.nodeWorlds[nodeIdx] = world;

    if (node.contains("mesh")) {
        uint32_t meshIdx = 0;
        if (!GetU32(node, "mesh", &meshIdx) || !doc.contains("meshes") ||
            !doc["meshes"].is_array() || meshIdx >= CountOf(doc["meshes"])) {
            Diag(s, ImportSeverity::Error, kCodeNodeMeshMissing,
                 LocJoin(loc, "mesh"), "mesh reference missing/out of range");
            return false;
        }
        const Json& mesh = doc["meshes"][meshIdx];
        if (!mesh.is_object()) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid, Loc("meshes", meshIdx),
                 "mesh is not an object");
            return false;
        }
        const uint32_t primCount =
            CountOf(mesh.contains("primitives") ? mesh["primitives"] : Json());
        for (uint32_t p = 0; p < primCount; ++p) {
            if (!InstantiatePrimitive(s, mesh, p, world, loc)) return false;
        }
    } else {
        Diag(s, ImportSeverity::Warning, kCodeNodeSkipped, loc,
             "non-geometry node skipped (camera/light/empty)");
    }
    if (node.contains("children") && node["children"].is_array()) {
        for (const auto& child : node["children"]) {
            Json tmp;
            tmp["c"] = child;
            uint32_t childIdx = 0;
            if (!GetU32(tmp, "c", &childIdx)) {
                Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                     LocJoin(loc, "children"), "child index invalid");
                return false;
            }
            if (!TraverseNode(s, childIdx, world, depth + 1)) return false;
        }
    }
    return true;
}

// S2: builds the single file skeleton from skins[0] when skin attributes
// were seen. Problems degrade loudly (warning + no bones) instead of
// failing the whole import; vertex weights stay as authored.
void BuildGltfSkeleton(ParserState& s) {
    if (!s.sawSkinAttributes || !s.out->bones.empty())
        return;
    const Json& doc = *s.doc;
    if (!doc.contains("skins") || !doc["skins"].is_array() ||
        doc["skins"].empty())
        return;
    const Json& skin = doc["skins"][0];
    if (!skin.is_object() || !skin.contains("joints") ||
        !skin["joints"].is_array() || skin["joints"].empty())
        return;
    const Json& jointsArr = skin["joints"];
    if (jointsArr.size() > kMaxTotalVertices)
        return;
    if (!doc.contains("nodes") || !doc["nodes"].is_array())
        return;
    const Json& nodes = doc["nodes"];

    std::vector<float> ibm;
    uint32_t ibmCount = 0;
    bool haveIbm = false;
    if (skin.contains("inverseBindMatrices")) {
        uint32_t ibmIdx = 0;
        if (!GetU32(skin, "inverseBindMatrices", &ibmIdx) ||
            !ResolveFloatAttribute<16>(s, ibmIdx, &ibm, &ibmCount,
                                       "skins[0].inverseBindMatrices") ||
            ibmCount != jointsArr.size()) {
            Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped,
                 "skins[0].inverseBindMatrices",
                 "inverse bind matrices unusable; skeleton dropped");
            return;
        }
        haveIbm = true;
    }

    std::unordered_map<uint32_t, uint32_t> parentOf;
    for (uint32_t ni = 0; ni < CountOf(nodes); ++ni) {
        const Json& node = nodes[ni];
        if (node.is_object() && node.contains("children") &&
            node["children"].is_array()) {
            for (const auto& child : node["children"])
                if (child.is_number_unsigned())
                    parentOf[child.get<uint32_t>()] = ni;
        }
    }

    std::unordered_map<uint32_t, int32_t> jointIndexOf;
    std::vector<uint32_t> jointNodes;
    jointNodes.reserve(jointsArr.size());
    for (const auto& joint : jointsArr) {
        if (!joint.is_number_unsigned()) {
            Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped,
                 "skins[0].joints", "non-integer joint index; skeleton dropped");
            return;
        }
        const uint32_t nodeIdx = joint.get<uint32_t>();
        if (nodeIdx >= CountOf(nodes)) {
            Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped,
                 "skins[0].joints", "joint node out of range; skeleton dropped");
            return;
        }
        jointIndexOf[nodeIdx] = static_cast<int32_t>(jointNodes.size());
        jointNodes.push_back(nodeIdx);
    }

    std::vector<BoneIR> bones;
    bones.reserve(jointNodes.size());
    std::unordered_set<std::string> usedNames;
    for (size_t ji = 0; ji < jointNodes.size(); ++ji) {
        const uint32_t nodeIdx = jointNodes[ji];
        const Json& node = nodes[nodeIdx];
        BoneIR bone;
        bone.name = node.contains("name") && node["name"].is_string()
                        ? node["name"].get<std::string>()
                        : "joint" + std::to_string(ji);
        if (bone.name.empty() || !usedNames.insert(bone.name).second)
            bone.name = "joint" + std::to_string(ji);
        // Parent = nearest joint ancestor in the node hierarchy.
        bone.parent = -1;
        {
            std::unordered_set<uint32_t> seen;
            uint32_t cursor = nodeIdx;
            while (true) {
                const auto pit = parentOf.find(cursor);
                if (pit == parentOf.end() || !seen.insert(pit->second).second)
                    break;
                const auto jit = jointIndexOf.find(pit->second);
                if (jit != jointIndexOf.end()) {
                    bone.parent = jit->second;
                    break;
                }
                cursor = pit->second;
            }
        }
        if (haveIbm) {
            std::memcpy(bone.inverseBind, &ibm[ji * 16], sizeof(float) * 16);
            const glm::mat4 inv = glm::make_mat4(bone.inverseBind);
            const glm::mat4 bind = glm::inverse(inv);
            std::memcpy(bone.bindWorld, glm::value_ptr(bind),
                        sizeof(float) * 16);
        } else {
            const auto wit = s.nodeWorlds.find(nodeIdx);
            if (wit == s.nodeWorlds.end()) {
                Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped,
                     "skins[0].joints",
                     "joint node was never traversed; skeleton dropped");
                return;
            }
            std::memcpy(bone.bindWorld, wit->second.m, sizeof(float) * 16);
            const glm::mat4 bind = glm::make_mat4(bone.bindWorld);
            const glm::mat4 inv = glm::inverse(bind);
            std::memcpy(bone.inverseBind, glm::value_ptr(inv),
                        sizeof(float) * 16);
        }
        bool finite = true;
        for (float v : bone.bindWorld) finite = finite && std::isfinite(v);
        for (float v : bone.inverseBind) finite = finite && std::isfinite(v);
        if (!finite) {
            Diag(s, ImportSeverity::Warning, kCodeSkinWeightsDropped,
                 "skins[0].joints", "non-finite bind matrix; skeleton dropped");
            return;
        }
        bones.push_back(std::move(bone));
    }
    // Evaluator-space adjustment: the pose evaluator's root local is the
    // root joint's own local TRS, excluding ancestors above it (mesh /
    // armature nodes). Fold that ancestor world out of bindWorld so
    // bind pose stays exact under a transformed armature. Identity
    // ancestors are a no-op.
    {
        std::unordered_map<int32_t, glm::mat4> adjustByRoot;
        for (size_t bi = 0; bi < bones.size(); ++bi) {
            int32_t root = static_cast<int32_t>(bi);
            std::unordered_set<int32_t> seen;
            while (bones[static_cast<size_t>(root)].parent >= 0 &&
                   seen.insert(root).second)
                root = bones[static_cast<size_t>(root)].parent;
            auto adjIt = adjustByRoot.find(root);
            if (adjIt == adjustByRoot.end()) {
                glm::mat4 adjustment(1.0f);
                const uint32_t rootNode =
                    jointNodes[static_cast<size_t>(root)];
                const auto pit = parentOf.find(rootNode);
                if (pit != parentOf.end()) {
                    const auto wit = s.nodeWorlds.find(pit->second);
                    if (wit != s.nodeWorlds.end()) {
                        const glm::mat4 aWorld =
                            glm::make_mat4(wit->second.m);
                        if (std::abs(glm::determinant(aWorld)) > 1e-12f)
                            adjustment = glm::inverse(aWorld);
                    }
                }
                adjIt = adjustByRoot.emplace(root, adjustment).first;
            }
            BoneIR& bone = bones[bi];
            const glm::mat4 adjusted =
                adjIt->second * glm::make_mat4(bone.bindWorld);
            const glm::mat4 invAdjusted = glm::inverse(adjusted);
            bool finite = true;
            const float* adjElems = glm::value_ptr(adjusted);
            for (int k = 0; k < 16; ++k)
                finite = finite && std::isfinite(adjElems[k]);
            if (finite) {
                std::memcpy(bone.bindWorld, glm::value_ptr(adjusted),
                            sizeof(float) * 16);
                std::memcpy(bone.inverseBind, glm::value_ptr(invAdjusted),
                            sizeof(float) * 16);
            }
        }
    }
    s.out->bones = std::move(bones);
}

// Quaternion (xyzw) -> XYZ-order euler degrees matching the runtime
// pose composition R = Rz * Ry * Rx (AnimationPose::ComposeMatrix).
std::array<float, 3> QuatToEulerXyzDegrees(float x, float y, float z,
                                           float w) {
    // glm::quat scalar constructor order is (w, x, y, z).
    const glm::mat3 m = glm::mat3_cast(glm::quat(w, x, y, z));
    const float sy = std::clamp(-m[0][2], -1.0f, 1.0f);
    const float ry = std::asin(sy);
    float rx = 0.0f;
    float rz = 0.0f;
    if (std::abs(sy) < 0.9999f) {
        rx = std::atan2(m[1][2], m[2][2]);
        rz = std::atan2(m[0][1], m[0][0]);
    } else {
        rz = std::atan2(-m[1][0], m[1][1]);
    }
    constexpr float kRadToDeg = 57.29577951308232f;
    return {rx * kRadToDeg, ry * kRadToDeg, rz * kRadToDeg};
}

// S4: glTF animations -> IR clips. Only skins[0] joints are bindable;
// channels targeting non-joint nodes are skipped with a warning.
void BuildGltfAnimations(ParserState& s) {
    if (!s.out->animations.empty())
        return;
    const Json& doc = *s.doc;
    if (!doc.contains("animations") || !doc["animations"].is_array())
        return;
    // Bone tracks need a built skeleton; weights (morph) tracks do not.
    const bool haveSkeleton = s.sawSkinAttributes && !s.out->bones.empty();
    std::unordered_map<uint32_t, int32_t> boneOfNode;
    if (haveSkeleton && doc.contains("skins") && doc["skins"].is_array() &&
        !doc["skins"].empty()) {
        const Json& skin = doc["skins"][0];
        if (skin.is_object() && skin.contains("joints") &&
            skin["joints"].is_array()) {
            int32_t boneIndex = 0;
            for (const auto& joint : skin["joints"]) {
                if (!joint.is_number_unsigned()) return;
                boneOfNode[joint.get<uint32_t>()] = boneIndex++;
            }
        }
    }

    const Json& anims = doc["animations"];
    const size_t clipCount = std::min<size_t>(anims.size(), 256);
    for (size_t ci = 0; ci < clipCount; ++ci) {
        const Json& anim = anims[ci];
        if (!anim.is_object() || !anim.contains("channels") ||
            !anim["channels"].is_array() || !anim.contains("samplers") ||
            !anim["samplers"].is_array())
            continue;
        AnimationClipIR clip;
        clip.name = anim.contains("name") && anim["name"].is_string()
                        ? anim["name"].get<std::string>()
                        : "animation" + std::to_string(ci);
        std::unordered_map<std::string, AnimationTrackIR*> trackByKey;
        for (const auto& channel : anim["channels"]) {
            if (!channel.is_object() || !channel.contains("sampler") ||
                !channel.contains("target"))
                continue;
            uint32_t samplerIdx = 0;
            if (!GetU32(channel, "sampler", &samplerIdx) ||
                samplerIdx >= CountOf(anim["samplers"]))
                continue;
            const Json& sampler = anim["samplers"][samplerIdx];
            const Json& target = channel["target"];
            if (!target.is_object() || !target.contains("node") ||
                !target.contains("path") || !target["path"].is_string())
                continue;
            const std::string path = target["path"].get<std::string>();
            if (path != "translation" && path != "rotation" &&
                path != "scale" && path != "weights")
                continue;
            uint32_t nodeIdx = 0;
            if (!GetU32(target, "node", &nodeIdx))
                continue;
            const auto boneIt = boneOfNode.find(nodeIdx);
            if (path == "weights") {
                // Dynamic morph weights -> per-target scalar tracks.
                std::string wInterp = "LINEAR";
                if (sampler.contains("interpolation") &&
                    sampler["interpolation"].is_string())
                    wInterp = sampler["interpolation"].get<std::string>();
                const bool wCubic = wInterp == "CUBICSPLINE";
                uint32_t morphCount = 0;
                if (doc.contains("nodes") && doc["nodes"].is_array() &&
                    nodeIdx < CountOf(doc["nodes"])) {
                    const Json& wnode = doc["nodes"][nodeIdx];
                    uint32_t meshIdx = 0xFFFFFFFFu;
                    if (wnode.is_object() && GetU32(wnode, "mesh", &meshIdx) &&
                        doc.contains("meshes") && doc["meshes"].is_array() &&
                        meshIdx < CountOf(doc["meshes"])) {
                        const Json& wmesh = doc["meshes"][meshIdx];
                        if (wmesh.is_object() && wmesh.contains("primitives") &&
                            wmesh["primitives"].is_array()) {
                            for (const auto& wp : wmesh["primitives"]) {
                                if (wp.is_object() && wp.contains("targets") &&
                                    wp["targets"].is_array())
                                    morphCount = std::max(
                                        morphCount,
                                        static_cast<uint32_t>(
                                            wp["targets"].size()));
                            }
                        }
                    }
                }
                if (morphCount == 0) {
                    Diag(s, ImportSeverity::Warning, kCodeMorphDropped,
                         "animations",
                         "weights channel on node without morph targets");
                    continue;
                }
                uint32_t wInput = 0, wOutput = 0;
                if (!GetU32(sampler, "input", &wInput) ||
                    !GetU32(sampler, "output", &wOutput))
                    continue;
                std::vector<float> wTimes, wValues;
                uint32_t wTimeCount = 0, wValueCount = 0;
                if (!ResolveFloatAttribute<1>(
                        s, wInput, &wTimes, &wTimeCount,
                        "animations.sampler.input") ||
                    !ResolveFloatAttribute<1>(
                        s, wOutput, &wValues, &wValueCount,
                        "animations.sampler.output") ||
                    wTimeCount == 0)
                    continue;
                if (wCubic) {
                    if (wValueCount != 3u * wTimeCount * morphCount)
                        continue;
                    // Resample the cubic Hermite segments (glTF tangents
                    // scaled by segment duration) into LINEAR keys, as
                    // for TRS channels. Per key the output accessor holds
                    // [inTangents, values, outTangents] x morphCount.
                    const auto wtrip = [&](uint32_t key, uint32_t slot,
                                           uint32_t target) {
                        return wValues[(static_cast<size_t>(key) * 3 +
                                        slot) *
                                           morphCount +
                                       target];
                    };
                    std::vector<float> sampledTimes;
                    std::vector<float> sampledValues;
                    sampledTimes.reserve(
                        static_cast<size_t>(wTimeCount) * 8);
                    sampledValues.reserve(
                        static_cast<size_t>(wTimeCount) * 8 * morphCount);
                    for (uint32_t ki = 0; ki + 1 < wTimeCount; ++ki) {
                        const float t0 = wTimes[ki];
                        const float dt = wTimes[ki + 1] - t0;
                        for (uint32_t step = 0; step < 8; ++step) {
                            const float u =
                                static_cast<float>(step) / 8.0f;
                            const float u2 = u * u;
                            const float u3 = u2 * u;
                            const float h00 = 2 * u3 - 3 * u2 + 1;
                            const float h10 = u3 - 2 * u2 + u;
                            const float h01 = -2 * u3 + 3 * u2;
                            const float h11 = u3 - u2;
                            sampledTimes.push_back(t0 + u * dt);
                            for (uint32_t t = 0; t < morphCount; ++t) {
                                sampledValues.push_back(
                                    h00 * wtrip(ki, 1, t) +
                                    h10 * dt * wtrip(ki, 2, t) +
                                    h01 * wtrip(ki + 1, 1, t) +
                                    h11 * dt * wtrip(ki + 1, 0, t));
                            }
                        }
                    }
                    sampledTimes.push_back(wTimes.back());
                    for (uint32_t t = 0; t < morphCount; ++t)
                        sampledValues.push_back(
                            wtrip(wTimeCount - 1, 1, t));
                    wTimes = std::move(sampledTimes);
                    wValues = std::move(sampledValues);
                    wTimeCount = static_cast<uint32_t>(wTimes.size());
                } else if (wValueCount != wTimeCount * morphCount) {
                    continue;
                }
                for (uint32_t t = 0; t < morphCount; ++t) {
                    MorphTrackIR mtrack;
                    mtrack.target = static_cast<int32_t>(t);
                    mtrack.interpolation = wInterp == "STEP" ? 1 : 0;
                    for (uint32_t ki = 0; ki < wTimeCount; ++ki) {
                        MorphTrackIR::Key key;
                        key.time = wTimes[ki];
                        key.value = wValues[static_cast<size_t>(ki) *
                                                morphCount +
                                            t];
                        mtrack.keys.push_back(key);
                    }
                    clip.morphTracks.push_back(std::move(mtrack));
                }
                continue;
            }
            if (boneIt == boneOfNode.end())
                continue;
            std::string interpolation = "LINEAR";
            if (sampler.contains("interpolation") &&
                sampler["interpolation"].is_string())
                interpolation = sampler["interpolation"].get<std::string>();
            const bool cubic = interpolation == "CUBICSPLINE";
            uint32_t inputIdx = 0, outputIdx = 0;
            if (!GetU32(sampler, "input", &inputIdx) ||
                !GetU32(sampler, "output", &outputIdx))
                continue;
            std::vector<float> times;
            uint32_t timeCount = 0;
            if (!ResolveFloatAttribute<1>(s, inputIdx, &times, &timeCount,
                                          "animations.sampler.input"))
                continue;
            std::vector<float> values;
            uint32_t valueCount = 0;
            const uint32_t components = path == "rotation" ? 4u : 3u;
            const bool resolved = components == 4
                ? ResolveFloatAttribute<4>(s, outputIdx, &values, &valueCount,
                                           "animations.sampler.output")
                : ResolveFloatAttribute<3>(s, outputIdx, &values, &valueCount,
                                           "animations.sampler.output");
            if (!resolved || timeCount == 0)
                continue;
            if (cubic) {
                if (valueCount != 3 * timeCount)
                    continue;
                // Resample the cubic Hermite segments (glTF tangents are
                // scaled by segment duration) into linear keys. For
                // rotation the spec blends quaternion components
                // Hermite-wise and normalizes the result (Appendix C).
                const uint32_t comps = components;
                std::vector<float> sampledTimes;
                std::vector<float> sampledValues;
                sampledTimes.reserve(static_cast<size_t>(timeCount) * 8);
                sampledValues.reserve(static_cast<size_t>(timeCount) * 8 *
                                      comps);
                const auto triplet = [&](uint32_t key, uint32_t slot,
                                         uint32_t comp) {
                    return values[(static_cast<size_t>(key) * 3 + slot) *
                                      comps +
                                  comp];
                };
                for (uint32_t ki = 0; ki + 1 < timeCount; ++ki) {
                    const float t0 = times[ki];
                    const float dt = times[ki + 1] - t0;
                    for (uint32_t step = 0; step < 8; ++step) {
                        const float u =
                            static_cast<float>(step) / 8.0f;
                        const float u2 = u * u;
                        const float u3 = u2 * u;
                        const float h00 = 2 * u3 - 3 * u2 + 1;
                        const float h10 = u3 - 2 * u2 + u;
                        const float h01 = -2 * u3 + 3 * u2;
                        const float h11 = u3 - u2;
                        sampledTimes.push_back(t0 + u * dt);
                        float blended[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                        for (uint32_t c = 0; c < comps; ++c) {
                            blended[c] =
                                h00 * triplet(ki, 1, c) +
                                h10 * dt * triplet(ki, 2, c) +
                                h01 * triplet(ki + 1, 1, c) +
                                h11 * dt * triplet(ki + 1, 0, c);
                        }
                        if (comps == 4) {
                            const float len = std::sqrt(
                                blended[0] * blended[0] +
                                blended[1] * blended[1] +
                                blended[2] * blended[2] +
                                blended[3] * blended[3]);
                            if (len > 1e-12f) {
                                for (float& v : blended) v /= len;
                            } else {
                                for (uint32_t c = 0; c < 4; ++c)
                                    blended[c] = triplet(ki, 1, c);
                            }
                        }
                        for (uint32_t c = 0; c < comps; ++c)
                            sampledValues.push_back(blended[c]);
                    }
                }
                sampledTimes.push_back(times.back());
                for (uint32_t c = 0; c < comps; ++c)
                    sampledValues.push_back(
                        triplet(timeCount - 1, 1, c));
                times = std::move(sampledTimes);
                values = std::move(sampledValues);
                timeCount = static_cast<uint32_t>(times.size());
            } else if (valueCount != timeCount) {
                continue;
            }
            // IR/evaluator property names: translation -> position.
            const std::string property =
                path == "translation" ? "position" : path;
            const std::string trackKey =
                std::to_string(boneIt->second) + "|" + property;
            auto trackIt = trackByKey.find(trackKey);
            if (trackIt == trackByKey.end()) {
                AnimationTrackIR track;
                track.bone = boneIt->second;
                track.property = property;
                track.interpolation = interpolation == "STEP" ? 1 : 0;
                clip.tracks.push_back(std::move(track));
                trackIt = trackByKey.emplace(
                    trackKey, &clip.tracks.back()).first;
            }
            AnimationTrackIR& track = *trackIt->second;
            for (uint32_t ki = 0; ki < timeCount; ++ki) {
                AnimationTrackIR::Key key;
                key.time = times[ki];
                if (path == "rotation") {
                    const auto euler = QuatToEulerXyzDegrees(
                        values[ki * 4], values[ki * 4 + 1],
                        values[ki * 4 + 2], values[ki * 4 + 3]);
                    key.value[0] = euler[0];
                    key.value[1] = euler[1];
                    key.value[2] = euler[2];
                } else {
                    key.value[0] = values[ki * 3];
                    key.value[1] = values[ki * 3 + 1];
                    key.value[2] = values[ki * 3 + 2];
                }
                track.keys.push_back(key);
            }
        }
        float duration = 0.0f;
        for (auto& track : clip.tracks) {
            std::stable_sort(track.keys.begin(), track.keys.end(),
                             [](const auto& a, const auto& b) {
                                 return a.time < b.time;
                             });
            for (const auto& key : track.keys)
                duration = std::max(duration, key.time);
        }
        for (auto& mtrack : clip.morphTracks) {
            std::stable_sort(mtrack.keys.begin(), mtrack.keys.end(),
                             [](const auto& a, const auto& b) {
                                 return a.time < b.time;
                             });
            for (const auto& key : mtrack.keys)
                duration = std::max(duration, key.time);
        }
        if (clip.tracks.empty() && clip.morphTracks.empty())
            continue;
        clip.duration = duration;
        s.out->animations.push_back(std::move(clip));
    }
}

bool TraverseScenes(ParserState& s) {
    const Json& doc = *s.doc;
    if (!doc.contains("scenes") || !doc["scenes"].is_array() ||
        CountOf(doc["scenes"]) == 0) {
        Diag(s, ImportSeverity::Error, kCodeMissingField, "scenes",
             "scenes array missing/empty");
        return false;
    }
    uint32_t sceneIdx = 0;
    if (doc.contains("scene")) {
        uint32_t chosen = 0;
        if (!GetU32(doc, "scene", &chosen) || chosen >= CountOf(doc["scenes"])) {
            Diag(s, ImportSeverity::Warning, kCodeSceneIgnored, "scene",
                 "default scene index invalid; falling back to scenes[0]");
            sceneIdx = 0;
        } else {
            sceneIdx = chosen;
        }
    }
    if (CountOf(doc["scenes"]) > 1) {
        Diag(s, ImportSeverity::Warning, kCodeSceneIgnored, "scenes",
             "multiple scenes; only the selected scene is imported");
    }
    const Json& scene = doc["scenes"][sceneIdx];
    if (!scene.is_object() || !scene.contains("nodes") || !scene["nodes"].is_array()) {
        Diag(s, ImportSeverity::Error, kCodeMissingField,
             LocJoin(Loc("scenes", sceneIdx), "nodes"), "scene nodes missing");
        return false;
    }
    MatCM identity;
    for (const auto& n : scene["nodes"]) {
        Json tmp;
        tmp["c"] = n;
        uint32_t rootIdx = 0;
        if (!GetU32(tmp, "c", &rootIdx)) {
            Diag(s, ImportSeverity::Error, kCodeValueInvalid,
                 LocJoin(Loc("scenes", sceneIdx), "nodes"),
                 "scene node index invalid");
            return false;
        }
        if (!TraverseNode(s, rootIdx, identity, 0)) return false;
    }
    return true;
}

} // namespace

ImportResult GltfParser::ParseGlb(std::vector<uint8_t> fileBytes,
                                  const std::string& sourceDir) {
    ImportResult result;
    if (fileBytes.size() > kMaxSourceFileBytes) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeLimitSourceSize;
        d.location = "file";
        d.message = "source exceeds kMaxSourceFileBytes";
        result.diagnostics.push_back(std::move(d));
        return result;
    }
    const GlbReadResult glb = ReadGlb(fileBytes.data(), fileBytes.size());
    result.diagnostics = glb.diagnostics;
    if (!glb.ok) return result;

    Json doc;
    try {
        doc = Json::parse(reinterpret_cast<const char*>(glb.jsonData),
                          reinterpret_cast<const char*>(glb.jsonData) + glb.jsonLength);
    } catch (const std::exception& e) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeJsonParse;
        d.location = "glb.json";
        d.message = std::string("JSON parse failed: ") + e.what();
        result.diagnostics.push_back(std::move(d));
        return result;
    }

    ParserState s;
    s.doc = &doc;
    s.glbBin = glb.hasBin ? glb.bin.data : nullptr;
    s.glbBinSize = glb.hasBin ? glb.bin.length : 0;
    s.glbMode = true;
    s.sourceDir = sourceDir;
    s.out = &result.mesh;
    s.diag = &result.diagnostics;

    ValidateAssetHeader(s);
    ValidateExtensions(s);
    ValidateGlobalCaps(s);
    if (HasError(result.diagnostics)) return result;
    if (!ParseBuffers(s)) return result;
    if (!ParseMaterials(s, true)) return result;
    if (!TraverseScenes(s)) return result;
    BuildGltfSkeleton(s);
    BuildGltfAnimations(s);
    result.ok = !HasError(result.diagnostics);
    return result;
}

ImportResult GltfParser::ParseGltfJson(std::vector<uint8_t> fileBytes,
                                       const std::string& sourceDir) {
    ImportResult result;
    if (fileBytes.size() > kMaxSourceFileBytes) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeLimitSourceSize;
        d.location = "file";
        d.message = "source exceeds kMaxSourceFileBytes";
        result.diagnostics.push_back(std::move(d));
        return result;
    }
    Json doc;
    try {
        doc = Json::parse(reinterpret_cast<const char*>(fileBytes.data()),
                          reinterpret_cast<const char*>(fileBytes.data()) + fileBytes.size());
    } catch (const std::exception& e) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeJsonParse;
        d.location = "gltf.json";
        d.message = std::string("JSON parse failed: ") + e.what();
        result.diagnostics.push_back(std::move(d));
        return result;
    }

    ParserState s;
    s.doc = &doc;
    s.glbMode = false;
    s.sourceDir = sourceDir;
    s.out = &result.mesh;
    s.diag = &result.diagnostics;

    ValidateAssetHeader(s);
    ValidateExtensions(s);
    ValidateGlobalCaps(s);
    if (HasError(result.diagnostics)) return result;
    if (!ParseBuffers(s)) return result;
    if (!ParseMaterials(s, false)) return result;
    if (!TraverseScenes(s)) return result;
    BuildGltfSkeleton(s);
    BuildGltfAnimations(s);
    result.ok = !HasError(result.diagnostics);
    return result;
}

} // namespace Engine::AssetImport
