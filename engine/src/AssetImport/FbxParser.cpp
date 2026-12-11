#include "FbxParser.h"

#include "ImportLimits.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace Engine::AssetImport {
namespace {

// ── Compact zlib inflate (RFC 1950 wrapper + RFC 1951 blocks) ───────────
// The engine has no zlib dependency, so FBX compressed arrays decode with
// this self-contained puff-style implementation. Output is capped at the
// caller-declared expected size; any structural violation fails closed.

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bytePos = 0;
    int bitPos = 0;

    int Bits(int need) {
        int value = 0;
        for (int i = 0; i < need; ++i) {
            if (bytePos >= size) return -1;
            value |= ((data[bytePos] >> bitPos) & 1) << i;
            if (++bitPos == 8) {
                bitPos = 0;
                ++bytePos;
            }
        }
        return value;
    }

    bool AlignByte() {
        if (bitPos != 0) {
            bitPos = 0;
            ++bytePos;
        }
        return bytePos <= size;
    }

    int Byte() {
        if (bytePos >= size) return -1;
        return data[bytePos++];
    }
};

struct Huffman {
    uint16_t counts[16] = {};
    uint16_t symbols[288] = {};

    bool Build(const uint8_t* lengths, int n) {
        for (int i = 0; i < n; ++i) {
            if (lengths[i] > 15) return false;
            ++counts[lengths[i]];
        }
        if (counts[0] == n) return false;
        int left = 1;
        for (int len = 1; len <= 15; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        uint16_t offs[16] = {};
        for (int len = 1; len < 15; ++len)
            offs[len + 1] = static_cast<uint16_t>(offs[len] + counts[len]);
        for (int sym = 0; sym < n; ++sym) {
            if (lengths[sym] != 0)
                symbols[offs[lengths[sym]]++] =
                    static_cast<uint16_t>(sym);
        }
        return true;
    }

    int Decode(BitReader& reader) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= 15; ++len) {
            const int bit = reader.Bits(1);
            if (bit < 0) return -1;
            code |= bit;
            const int count = counts[len];
            if (code - first < count)
                return symbols[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

constexpr int kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11, 13, 15,
                                 17, 19, 23, 27, 31, 35, 43, 51, 59, 67,
                                 83, 99, 115, 131, 163, 195, 227, 258};
constexpr int kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2,
                                  2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5,
                                  5, 5, 0};
constexpr int kDistBase[30] = {1,  2,  3,  4,  5,   7,   9,   13,  17,  25,
                               33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                               1025, 1537, 2049, 3073, 4097, 6145, 8193,
                               12289, 16385, 24577};
constexpr int kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5,
                                6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
                                12, 13, 13};

bool InflateBlocks(BitReader& reader, std::vector<uint8_t>* out,
                   size_t expected) {
    for (;;) {
        const int bfinal = reader.Bits(1);
        const int btype = reader.Bits(2);
        if (bfinal < 0 || btype < 0) return false;
        if (btype == 0) {
            if (!reader.AlignByte()) return false;
            const int lenLo = reader.Byte();
            const int lenHi = reader.Byte();
            const int nlenLo = reader.Byte();
            const int nlenHi = reader.Byte();
            if (lenLo < 0 || lenHi < 0 || nlenLo < 0 || nlenHi < 0)
                return false;
            const int length = lenLo | (lenHi << 8);
            const int nlength = nlenLo | (nlenHi << 8);
            if (length != (~nlength & 0xFFFF)) return false;
            for (int i = 0; i < length; ++i) {
                const int byte = reader.Byte();
                if (byte < 0) return false;
                out->push_back(static_cast<uint8_t>(byte));
                if (out->size() > expected) return false;
            }
        } else if (btype == 1 || btype == 2) {
            Huffman lit;
            Huffman dist;
            if (btype == 1) {
                uint8_t litLengths[288];
                for (int i = 0; i < 144; ++i) litLengths[i] = 8;
                for (int i = 144; i < 256; ++i) litLengths[i] = 9;
                for (int i = 256; i < 280; ++i) litLengths[i] = 7;
                for (int i = 280; i < 288; ++i) litLengths[i] = 8;
                uint8_t distLengths[30];
                for (int i = 0; i < 30; ++i) distLengths[i] = 5;
                if (!lit.Build(litLengths, 288) ||
                    !dist.Build(distLengths, 30))
                    return false;
            } else {
                const int hlit = reader.Bits(5);
                const int hdist = reader.Bits(5);
                const int hclen = reader.Bits(4);
                if (hlit < 0 || hdist < 0 || hclen < 0) return false;
                const int litCount = hlit + 257;
                const int distCount = hdist + 1;
                if (litCount > 286 || distCount > 30) return false;
                static constexpr uint8_t kOrder[19] = {
                    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2,
                    14, 1, 15};
                uint8_t clenLengths[19] = {};
                for (int i = 0; i < hclen + 4; ++i) {
                    const int len = reader.Bits(3);
                    if (len < 0) return false;
                    clenLengths[kOrder[i]] = static_cast<uint8_t>(len);
                }
                Huffman clen;
                if (!clen.Build(clenLengths, 19)) return false;
                uint8_t lengths[320] = {};
                const int total = litCount + distCount;
                int index = 0;
                while (index < total) {
                    const int sym = clen.Decode(reader);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[index++] = static_cast<uint8_t>(sym);
                    } else if (sym == 16) {
                        if (index == 0) return false;
                        const int rep = reader.Bits(2);
                        if (rep < 0) return false;
                        const uint8_t prev = lengths[index - 1];
                        for (int r = 0; r < rep + 3; ++r) {
                            if (index >= total) return false;
                            lengths[index++] = prev;
                        }
                    } else if (sym == 17) {
                        const int rep = reader.Bits(3);
                        if (rep < 0) return false;
                        for (int r = 0; r < rep + 3; ++r) {
                            if (index >= total) return false;
                            lengths[index++] = 0;
                        }
                    } else {
                        const int rep = reader.Bits(7);
                        if (rep < 0) return false;
                        for (int r = 0; r < rep + 11; ++r) {
                            if (index >= total) return false;
                            lengths[index++] = 0;
                        }
                    }
                }
                if (!lit.Build(lengths, litCount) ||
                    !dist.Build(lengths + litCount, distCount))
                    return false;
            }

            for (;;) {
                const int sym = lit.Decode(reader);
                if (sym < 0) return false;
                if (sym < 256) {
                    out->push_back(static_cast<uint8_t>(sym));
                    if (out->size() > expected) return false;
                } else if (sym == 256) {
                    break;
                } else {
                    const int code = sym - 257;
                    if (code > 28) return false;
                    int length = kLengthBase[code];
                    if (kLengthExtra[code] > 0) {
                        const int extra = reader.Bits(kLengthExtra[code]);
                        if (extra < 0) return false;
                        length += extra;
                    }
                    const int dsym = dist.Decode(reader);
                    if (dsym < 0 || dsym > 29) return false;
                    int distance = kDistBase[dsym];
                    if (kDistExtra[dsym] > 0) {
                        const int extra = reader.Bits(kDistExtra[dsym]);
                        if (extra < 0) return false;
                        distance += extra;
                    }
                    if (distance < 1 ||
                        static_cast<size_t>(distance) > out->size())
                        return false;
                    for (int i = 0; i < length; ++i) {
                        const uint8_t byte =
                            (*out)[out->size() - static_cast<size_t>(distance)];
                        out->push_back(byte);
                        if (out->size() > expected) return false;
                    }
                }
            }
        } else {
            return false;
        }
        if (bfinal) break;
    }
    return out->size() == expected;
}

bool InflateZlib(const uint8_t* data, size_t size, size_t expected,
                 std::vector<uint8_t>* out) {
    if (size < 2 || expected > (64ull * 1024 * 1024)) return false;
    const uint32_t header = (static_cast<uint32_t>(data[0]) << 8) | data[1];
    if ((data[0] & 0x0F) != 8 || (header % 31) != 0 || (header & 0x20) != 0)
        return false;
    BitReader reader{data, size, 2, 0};
    out->clear();
    out->reserve(expected);
    return InflateBlocks(reader, out, expected);
}

// ── FBX node tree ────────────────────────────────────────────────────────

struct FbxProp {
    char type = 0;
    const uint8_t* payload = nullptr; // bytes after the type char
    size_t payloadSize = 0;
};

struct FbxNode {
    std::string name;
    std::vector<FbxProp> props;
    std::vector<FbxNode> children;
};

bool ReadFbxNodeHeader(const uint8_t* bytes, size_t size, size_t offset,
                       bool wide, std::string* name, size_t* propsStart,
                       size_t* propsEnd, size_t* nodeEnd, bool* sentinel) {
    const size_t headerSize = wide ? 25 : 13;
    if (offset > size || size - offset < headerSize) return false;
    uint64_t endOffset = 0;
    uint64_t numProps = 0;
    uint64_t propLen = 0;
    auto readU64 = [](const uint8_t* p) {
        uint64_t v = 0;
        std::memcpy(&v, p, 8);
        return v;
    };
    auto readU32 = [](const uint8_t* p) {
        uint32_t v = 0;
        std::memcpy(&v, p, 4);
        return v;
    };
    if (wide) {
        endOffset = readU64(bytes + offset);
        numProps = readU64(bytes + offset + 8);
        propLen = readU64(bytes + offset + 16);
    } else {
        endOffset = readU32(bytes + offset);
        numProps = readU32(bytes + offset + 4);
        propLen = readU32(bytes + offset + 8);
    }
    const uint8_t nameLen = bytes[offset + headerSize - 1];
    if (endOffset == 0 && numProps == 0 && propLen == 0) {
        *sentinel = true;
        return true;
    }
    *sentinel = false;
    const size_t nameStart = offset + headerSize;
    if (nameLen == 0 || endOffset <= offset || endOffset > size ||
        nameStart + nameLen + propLen > endOffset)
        return false;
    *name = std::string(reinterpret_cast<const char*>(bytes + nameStart),
                        nameLen);
    *propsStart = nameStart + nameLen;
    *propsEnd = *propsStart + static_cast<size_t>(propLen);
    *nodeEnd = static_cast<size_t>(endOffset);
    return true;
}

bool ParseFbxNodes(const uint8_t* bytes, size_t size, size_t start,
                   size_t limit, bool wide, int depth,
                   std::vector<FbxNode>* out) {
    if (depth > static_cast<int>(kMaxNodeDepth)) return false;
    size_t offset = start;
    while (offset < limit) {
        std::string name;
        size_t propsStart = 0;
        size_t propsEnd = 0;
        size_t nodeEnd = 0;
        bool sentinel = false;
        if (!ReadFbxNodeHeader(bytes, size, offset, wide, &name, &propsStart,
                               &propsEnd, &nodeEnd, &sentinel))
            return false;
        if (sentinel) return true;
        FbxNode node;
        node.name = std::move(name);
        size_t p = propsStart;
        // Property count is not stored in the header read here; walk the
        // property list by type until propsEnd.
        while (p < propsEnd) {
            FbxProp prop;
            prop.type = static_cast<char>(bytes[p]);
            const size_t payloadStart = p + 1;
            size_t consumed = 0;
            switch (prop.type) {
                case 'Y': consumed = 2; break;
                case 'C': consumed = 1; break;
                case 'I': case 'F': consumed = 4; break;
                case 'D': case 'L': consumed = 8; break;
                case 'f': case 'd': case 'i': case 'l': case 'b': case 'c': {
                    if (propsEnd - payloadStart < 12) return false;
                    uint32_t count = 0;
                    uint32_t encoding = 0;
                    uint32_t compLen = 0;
                    std::memcpy(&count, bytes + payloadStart, 4);
                    std::memcpy(&encoding, bytes + payloadStart + 4, 4);
                    std::memcpy(&compLen, bytes + payloadStart + 8, 4);
                    const size_t elemSize =
                        (prop.type == 'd' || prop.type == 'l')
                            ? 8
                            : (prop.type == 'b' || prop.type == 'c') ? 1 : 4;
                    const size_t dataBytes =
                        encoding == 0
                            ? static_cast<size_t>(count) * elemSize
                            : static_cast<size_t>(compLen);
                    consumed = 12 + dataBytes;
                    break;
                }
                case 'S': case 'R': {
                    if (propsEnd - payloadStart < 4) return false;
                    uint32_t len = 0;
                    std::memcpy(&len, bytes + payloadStart, 4);
                    consumed = 4 + static_cast<size_t>(len);
                    break;
                }
                default:
                    return false;
            }
            if (payloadStart + consumed > propsEnd) return false;
            prop.payload = bytes + payloadStart;
            prop.payloadSize = consumed;
            node.props.push_back(prop);
            p = payloadStart + consumed;
        }
        if (propsEnd < nodeEnd &&
            !ParseFbxNodes(bytes, size, propsEnd, nodeEnd, wide, depth + 1,
                           &node.children))
            return false;
        out->push_back(std::move(node));
        offset = nodeEnd;
    }
    return true;
}

bool DecodeFbxArray(const FbxProp& prop, bool wantDoubles,
                    std::vector<double>* doubles,
                    std::vector<int64_t>* ints) {
    const bool isDouble = prop.type == 'd' || prop.type == 'F' || prop.type == 'f';
    const bool isInt = prop.type == 'i' || prop.type == 'l' || prop.type == 'I' ||
                       prop.type == 'L' || prop.type == 'Y';
    if (wantDoubles && !isDouble) return false;
    if (!wantDoubles && !isInt) return false;
    if (prop.payloadSize < 12) return false;
    uint32_t count = 0;
    uint32_t encoding = 0;
    uint32_t compLen = 0;
    std::memcpy(&count, prop.payload, 4);
    std::memcpy(&encoding, prop.payload + 4, 4);
    std::memcpy(&compLen, prop.payload + 8, 4);
    const size_t elemSize =
        (prop.type == 'd' || prop.type == 'l' || prop.type == 'L') ? 8 : 4;
    if (count > kMaxTotalVertices * 3) return false;
    const size_t expected = static_cast<size_t>(count) * elemSize;
    const uint8_t* data = prop.payload + 12;
    std::vector<uint8_t> owned;
    if (encoding == 0) {
        if (prop.payloadSize - 12 < expected) return false;
    } else if (encoding == 1) {
        if (prop.payloadSize - 12 < compLen) return false;
        if (!InflateZlib(data, compLen, expected, &owned)) return false;
        data = owned.data();
    } else {
        return false;
    }
    if (wantDoubles) {
        doubles->reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            if (prop.type == 'd') {
                double v = 0;
                std::memcpy(&v, data + static_cast<size_t>(i) * 8, 8);
                doubles->push_back(v);
            } else {
                float v = 0;
                std::memcpy(&v, data + static_cast<size_t>(i) * 4, 4);
                doubles->push_back(static_cast<double>(v));
            }
        }
    } else {
        ints->reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            int64_t v = 0;
            if (elemSize == 8) {
                std::memcpy(&v, data + static_cast<size_t>(i) * 8, 8);
            } else {
                int32_t v32 = 0;
                std::memcpy(&v32, data + static_cast<size_t>(i) * 4, 4);
                v = v32;
            }
            ints->push_back(v);
        }
    }
    return true;
}

const FbxNode* FindChild(const FbxNode& node, const char* name) {
    for (const auto& child : node.children)
        if (child.name == name) return &child;
    return nullptr;
}

struct CornerKey {
    int64_t control = -1;
    int64_t normal = -1;
    int64_t uv = -1;
    int64_t flat = -1;
    bool operator==(const CornerKey& o) const {
        return control == o.control && normal == o.normal && uv == o.uv &&
               flat == o.flat;
    }
};

struct CornerKeyHash {
    size_t operator()(const CornerKey& k) const noexcept {
        size_t h = static_cast<size_t>(k.control + 0x9e3779b97f4a7c15ull);
        h ^= static_cast<size_t>(k.normal + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        h ^= static_cast<size_t>(k.uv + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        h ^= static_cast<size_t>(k.flat + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        return h;
    }
};

void FailWith(ImportResult* result, const char* code, std::string location,
              std::string message) {
    result->diagnostics.push_back(
        {ImportSeverity::Error, code, std::move(location), std::move(message)});
    result->ok = false;
}

bool ProcessGeometry(const FbxNode& geom, MeshImportIR* ir,
                     ImportResult* result, size_t* totalVertices) {
    const FbxNode* verticesNode = FindChild(geom, "Vertices");
    if (!verticesNode || verticesNode->props.empty()) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "Geometry without a Vertices array");
        return false;
    }
    std::vector<double> controlPoints;
    if (!DecodeFbxArray(verticesNode->props.front(), true, &controlPoints,
                        nullptr)) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "Vertices array could not be decoded");
        return false;
    }
    if (controlPoints.size() % 3 != 0) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "Vertices count is not a multiple of 3");
        return false;
    }
    const size_t controlCount = controlPoints.size() / 3;

    std::vector<double> normals;
    std::vector<int64_t> normalIndex;
    bool hasNormals = false;
    if (const FbxNode* layer = FindChild(geom, "LayerElementNormal")) {
        if (const FbxNode* arr = FindChild(*layer, "Normals");
            arr && !arr->props.empty() &&
            DecodeFbxArray(arr->props.front(), true, &normals, nullptr))
            hasNormals = normals.size() >= 3 && normals.size() % 3 == 0;
        if (const FbxNode* idx = FindChild(*layer, "NormalIndex");
            idx && !idx->props.empty())
            DecodeFbxArray(idx->props.front(), false, nullptr, &normalIndex);
    }

    std::vector<double> uvs;
    std::vector<int64_t> uvIndex;
    bool hasUv = false;
    if (const FbxNode* layer = FindChild(geom, "LayerElementUV")) {
        if (const FbxNode* arr = FindChild(*layer, "UV");
            arr && !arr->props.empty() &&
            DecodeFbxArray(arr->props.front(), true, &uvs, nullptr))
            hasUv = uvs.size() >= 2 && uvs.size() % 2 == 0;
        if (const FbxNode* idx = FindChild(*layer, "UVIndex");
            idx && !idx->props.empty())
            DecodeFbxArray(idx->props.front(), false, nullptr, &uvIndex);
    }

    const FbxNode* polyNode = FindChild(geom, "PolygonVertexIndex");
    if (!polyNode || polyNode->props.empty()) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "Geometry without a PolygonVertexIndex array");
        return false;
    }
    std::vector<int64_t> polyRaw;
    if (!DecodeFbxArray(polyNode->props.front(), false, nullptr, &polyRaw)) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "PolygonVertexIndex array could not be decoded");
        return false;
    }

    // Decode polygons (negative value = end-of-polygon marker).
    std::vector<std::vector<int64_t>> polygons;
    std::vector<int64_t> current;
    for (const int64_t raw : polyRaw) {
        if (raw < 0) {
            current.push_back(~raw);
            if (current.size() < 3) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "polygon with fewer than 3 vertices");
                return false;
            }
            polygons.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(raw);
        }
    }
    if (!current.empty()) {
        FailWith(result, kCodeFbxStructure, geom.name,
                 "unterminated polygon at end of PolygonVertexIndex");
        return false;
    }
    if (polygons.empty()) {
        FailWith(result, kCodeFbxStructure, geom.name, "no polygons");
        return false;
    }

    std::string nodeName = geom.props.empty() ? std::string() : std::string();
    if (!geom.props.empty() && geom.props[0].type == 'S' &&
        geom.props[0].payloadSize >= 4) {
        uint32_t len = 0;
        std::memcpy(&len, geom.props[0].payload, 4);
        if (geom.props[0].payloadSize >= 4ull + len) {
            std::string full(
                reinterpret_cast<const char*>(geom.props[0].payload + 4), len);
            nodeName = full.substr(0, full.find('\0'));
        }
    }

    const uint32_t firstIndex = static_cast<uint32_t>(ir->indices.size());
    std::unordered_map<CornerKey, uint32_t, CornerKeyHash> dedupe;
    size_t cornerOrdinal = 0;
    int64_t triangleOrdinal = 0;
    auto positionOf = [&](int64_t control) -> std::array<float, 3> {
        return {static_cast<float>(controlPoints[static_cast<size_t>(control) * 3]),
                static_cast<float>(controlPoints[static_cast<size_t>(control) * 3 + 1]),
                static_cast<float>(controlPoints[static_cast<size_t>(control) * 3 + 2])};
    };
    auto emitCorner = [&](int64_t control, bool flat, int64_t flatId,
                          const std::array<float, 3>& flatNormal) -> bool {
        if (control < 0 || static_cast<size_t>(control) >= controlCount) {
            FailWith(result, kCodeFbxStructure, geom.name,
                     "polygon vertex index out of range");
            return false;
        }
        CornerKey key;
        key.control = control;
        key.flat = flat ? flatId : -1;
        if (hasNormals) {
            int64_t ni = control;
            if (!normalIndex.empty()) {
                if (cornerOrdinal >= normalIndex.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "NormalIndex shorter than polygon vertices");
                    return false;
                }
                ni = normalIndex[cornerOrdinal];
            }
            if (ni < 0 || static_cast<size_t>(ni) >= normals.size() / 3) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "normal index out of range");
                return false;
            }
            key.normal = ni;
        }
        if (hasUv) {
            int64_t ui = control;
            if (!uvIndex.empty()) {
                if (cornerOrdinal >= uvIndex.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "UVIndex shorter than polygon vertices");
                    return false;
                }
                ui = uvIndex[cornerOrdinal];
            }
            if (ui < 0 || static_cast<size_t>(ui) >= uvs.size() / 2) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "uv index out of range");
                return false;
            }
            key.uv = ui;
        }
        const auto found = dedupe.find(key);
        if (found != dedupe.end()) {
            ir->indices.push_back(found->second);
            return true;
        }
        if (*totalVertices >= kMaxTotalVertices) {
            FailWith(result, kCodeLimitVertices, geom.name,
                     "total vertex limit exceeded");
            return false;
        }
        ImportVertex vertex;
        const auto pos = positionOf(control);
        vertex.position[0] = pos[0];
        vertex.position[1] = pos[1];
        vertex.position[2] = pos[2];
        if (hasNormals) {
            double nx = normals[static_cast<size_t>(key.normal) * 3];
            double ny = normals[static_cast<size_t>(key.normal) * 3 + 1];
            double nz = normals[static_cast<size_t>(key.normal) * 3 + 2];
            const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len > 1e-12 && std::isfinite(len)) {
                vertex.normal[0] = static_cast<float>(nx / len);
                vertex.normal[1] = static_cast<float>(ny / len);
                vertex.normal[2] = static_cast<float>(nz / len);
            } else {
                vertex.normal[0] = flatNormal[0];
                vertex.normal[1] = flatNormal[1];
                vertex.normal[2] = flatNormal[2];
            }
            vertex.flags = static_cast<uint8_t>(vertex.flags | kVertexFlagNormalValid);
        } else {
            vertex.normal[0] = flatNormal[0];
            vertex.normal[1] = flatNormal[1];
            vertex.normal[2] = flatNormal[2];
        }
        if (hasUv) {
            const double u = uvs[static_cast<size_t>(key.uv) * 2];
            const double v = uvs[static_cast<size_t>(key.uv) * 2 + 1];
            vertex.uv0[0] = static_cast<float>(u);
            vertex.uv0[1] = static_cast<float>(1.0 - v);
            vertex.flags = static_cast<uint8_t>(vertex.flags | kVertexFlagUvValid);
        }
        const uint32_t index = static_cast<uint32_t>(ir->vertices.size());
        dedupe[key] = index;
        ir->vertices.push_back(vertex);
        ir->indices.push_back(index);
        ++(*totalVertices);
        return true;
    };

    for (const auto& polygon : polygons) {
        bool ok = true;
        for (size_t i = 1; i + 1 < polygon.size() && ok; ++i) {
            const int64_t tri[3] = {polygon[0], polygon[i], polygon[i + 1]};
            // Corner ordinals advance per polygon vertex in stream order;
            // fan triangles reuse corner 0, so emit corners in order and
            // track ordinals per emitted corner position.
            std::array<float, 3> flatNormal{0, 0, 0};
            if (!hasNormals) {
                auto valid = [&](int64_t c) {
                    return c >= 0 && static_cast<size_t>(c) < controlCount;
                };
                if (valid(tri[0]) && valid(tri[1]) && valid(tri[2])) {
                    const auto a = positionOf(tri[0]);
                    const auto b = positionOf(tri[1]);
                    const auto c = positionOf(tri[2]);
                    const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
                    const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
                    float nx = uy * vz - uz * vy;
                    float ny = uz * vx - ux * vz;
                    float nz = ux * vy - uy * vx;
                    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (len > 1e-12f) {
                        flatNormal = {nx / len, ny / len, nz / len};
                    }
                }
            }
            const size_t baseOrdinal = cornerOrdinal;
            const int64_t cornerOrdinals[3] = {
                static_cast<int64_t>(baseOrdinal),
                static_cast<int64_t>(baseOrdinal + i),
                static_cast<int64_t>(baseOrdinal + i + 1)};
            // Emit through a wrapper that temporarily maps the global
            // cornerOrdinal to this triangle's corner ordinals.
            for (int corner = 0; corner < 3; ++corner) {
                const size_t saved = cornerOrdinal;
                cornerOrdinal = static_cast<size_t>(cornerOrdinals[corner]);
                ok = emitCorner(tri[corner], !hasNormals, triangleOrdinal,
                                flatNormal);
                cornerOrdinal = saved;
                if (!ok) break;
            }
            ++triangleOrdinal;
        }
        cornerOrdinal += polygon.size();
        if (!ok) return false;
    }

    MeshPrimitiveIR prim;
    prim.firstIndex = firstIndex;
    prim.indexCount = static_cast<uint32_t>(ir->indices.size()) - firstIndex;
    prim.materialIndex = 0xFFFFFFFFu;
    prim.nodeName = nodeName;
    for (int i = 0; i < 16; ++i)
        prim.sourceTransform[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    ir->primitives.push_back(std::move(prim));
    return true;
}

} // namespace

ImportResult FbxParser::ParseFbx(std::vector<uint8_t> bytes) {
    ImportResult result;
    if (bytes.size() > kMaxSourceFileBytes) {
        FailWith(&result, kCodeLimitSourceSize, "fbx",
                 "source exceeds kMaxSourceFileBytes");
        return result;
    }
    const std::string magic = "Kaydara FBX Binary";
    const bool binaryMagic =
        bytes.size() >= magic.size() &&
        std::memcmp(bytes.data(), magic.data(), magic.size()) == 0;
    if (!binaryMagic) {
        FailWith(&result, kCodeFbxUnsupported, "fbx",
                 "only binary FBX is supported in v1 (ASCII FBX rejected)");
        return result;
    }
    if (bytes.size() < 27) {
        FailWith(&result, kCodeFbxBadMagic, "fbx", "truncated header");
        return result;
    }
    uint32_t version = 0;
    std::memcpy(&version, bytes.data() + 23, 4);
    const bool wide = version >= 7500;

    std::vector<FbxNode> roots;
    if (!ParseFbxNodes(bytes.data(), bytes.size(), 27, bytes.size(), wide, 0,
                       &roots)) {
        FailWith(&result, kCodeFbxStructure, "fbx",
                 "node tree is malformed or truncated");
        return result;
    }

    const FbxNode* objects = nullptr;
    for (const auto& root : roots) {
        if (root.name == "Objects") {
            objects = &root;
            break;
        }
    }
    if (!objects) {
        FailWith(&result, kCodeFbxStructure, "fbx", "missing Objects node");
        return result;
    }

    size_t geometryCount = 0;
    for (const auto& child : objects->children)
        if (child.name == "Geometry") ++geometryCount;
    if (geometryCount == 0) {
        FailWith(&result, kCodeFbxStructure, "fbx", "no Geometry nodes");
        return result;
    }
    if (geometryCount > kMaxPrimitives) {
        FailWith(&result, kCodeLimitPrimitives, "fbx",
                 "geometry count exceeds limit");
        return result;
    }

    size_t totalVertices = 0;
    for (const auto& child : objects->children) {
        if (child.name != "Geometry") continue;
        if (!ProcessGeometry(child, &result.mesh, &result, &totalVertices))
            return result;
    }
    if (result.mesh.vertices.empty() || result.mesh.indices.empty()) {
        FailWith(&result, kCodeFbxStructure, "fbx", "no triangles produced");
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace Engine::AssetImport
