#include "FbxParser.h"

#include "ImportLimits.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <unordered_map>
#include <unordered_set>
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
    const uint8_t* payload = nullptr; // bytes after the type char (binary)
    size_t payloadSize = 0;
    // ASCII-decoded storage (binary path leaves these empty).
    std::vector<double> ownedDoubles;
    std::vector<int64_t> ownedInts;
    std::string ownedText;
    bool hasOwned = false;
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
    if (prop.hasOwned) {
        if (wantDoubles) {
            if (prop.type != 'd' && prop.type != 'f') return false;
            if (doubles) *doubles = prop.ownedDoubles;
        } else {
            if (prop.type != 'i' && prop.type != 'l') return false;
            if (ints) *ints = prop.ownedInts;
        }
        return true;
    }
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

// Scalar property readers shared by the binary and ASCII trees (material
// Properties70 values and connection ids). Binary scalars live in the
// payload; ASCII scalars live in the owned storage.
bool PropStringValue(const FbxProp& prop, std::string* out) {
    if (prop.hasOwned) {
        if (prop.type != 'S') return false;
        *out = prop.ownedText;
        return true;
    }
    if (prop.type != 'S' || prop.payloadSize < 4) return false;
    uint32_t len = 0;
    std::memcpy(&len, prop.payload, 4);
    if (prop.payloadSize < 4ull + len) return false;
    *out = std::string(reinterpret_cast<const char*>(prop.payload + 4), len);
    return true;
}

bool PropNumericValues(const FbxProp& prop, std::vector<double>* out) {
    out->clear();
    if (prop.hasOwned) {
        *out = prop.ownedDoubles;
        for (int64_t v : prop.ownedInts) out->push_back(static_cast<double>(v));
        return !out->empty();
    }
    switch (prop.type) {
        case 'D': {
            if (prop.payloadSize < 8) return false;
            double v = 0;
            std::memcpy(&v, prop.payload, 8);
            out->push_back(v);
            return true;
        }
        case 'F': {
            if (prop.payloadSize < 4) return false;
            float v = 0;
            std::memcpy(&v, prop.payload, 4);
            out->push_back(static_cast<double>(v));
            return true;
        }
        case 'L': {
            if (prop.payloadSize < 8) return false;
            int64_t v = 0;
            std::memcpy(&v, prop.payload, 8);
            out->push_back(static_cast<double>(v));
            return true;
        }
        case 'I': {
            if (prop.payloadSize < 4) return false;
            int32_t v = 0;
            std::memcpy(&v, prop.payload, 4);
            out->push_back(static_cast<double>(v));
            return true;
        }
        case 'Y': {
            if (prop.payloadSize < 2) return false;
            int16_t v = 0;
            std::memcpy(&v, prop.payload, 2);
            out->push_back(static_cast<double>(v));
            return true;
        }
        case 'C': {
            if (prop.payloadSize < 1) return false;
            out->push_back(static_cast<double>(prop.payload[0]));
            return true;
        }
        default:
            return false;
    }
}

bool PropInt64Value(const FbxProp& prop, int64_t* out) {
    std::vector<double> values;
    if (!PropNumericValues(prop, &values) || values.empty()) return false;
    const double v = values.front();
    if (!std::isfinite(v)) return false;
    *out = static_cast<int64_t>(v);
    return true;
}

// ── ASCII FBX ────────────────────────────────────────────────────────────
// Tokenizer + recursive descent into the same FbxNode tree the binary path
// produces. Array payloads ("a: ...") attach to the enclosing node as owned
// decoded props; integer-array parents are recognized by node name.

struct AsciiToken {
    enum class Kind { Ident, Str, Num, LBrace, RBrace, Colon, Comma, Star, End };
    Kind kind = Kind::End;
    std::string text;
};

bool LexAsciiFbx(const uint8_t* data, size_t size,
                 std::vector<AsciiToken>* out) {
    size_t i = 0;
    auto isDigit = [](uint8_t c) { return c >= '0' && c <= '9'; };
    while (i < size) {
        const uint8_t c = data[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }
        if (c == ';') {
            while (i < size && data[i] != '\n') ++i;
            continue;
        }
        if (c == '{' || c == '}' || c == ':' || c == ',' || c == '*') {
            AsciiToken tok;
            tok.kind = c == '{' ? AsciiToken::Kind::LBrace
                       : c == '}' ? AsciiToken::Kind::RBrace
                       : c == ':' ? AsciiToken::Kind::Colon
                       : c == ',' ? AsciiToken::Kind::Comma
                                  : AsciiToken::Kind::Star;
            out->push_back(std::move(tok));
            ++i;
            continue;
        }
        if (c == '"') {
            ++i;
            std::string text;
            bool closed = false;
            while (i < size) {
                const uint8_t ch = data[i++];
                if (ch == '\\' && i < size) {
                    text.push_back(static_cast<char>(data[i++]));
                    continue;
                }
                if (ch == '"') {
                    closed = true;
                    break;
                }
                text.push_back(static_cast<char>(ch));
            }
            if (!closed) return false;
            AsciiToken tok;
            tok.kind = AsciiToken::Kind::Str;
            tok.text = std::move(text);
            out->push_back(std::move(tok));
            continue;
        }
        const bool numberStart =
            isDigit(c) ||
            (c == '-' && i + 1 < size &&
             (isDigit(data[i + 1]) || data[i + 1] == '.')) ||
            (c == '.' && i + 1 < size && isDigit(data[i + 1]));
        if (numberStart) {
            const size_t start = i;
            if (data[i] == '-' || data[i] == '+') ++i;
            while (i < size &&
                   (isDigit(data[i]) || data[i] == '.' || data[i] == 'e' ||
                    data[i] == 'E' || data[i] == '+' || data[i] == '-'))
                ++i;
            AsciiToken tok;
            tok.kind = AsciiToken::Kind::Num;
            tok.text.assign(reinterpret_cast<const char*>(data + start),
                            i - start);
            out->push_back(std::move(tok));
            continue;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
            const size_t start = i;
            while (i < size) {
                const uint8_t ch = data[i];
                if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                    isDigit(ch) || ch == '_' || ch == '.')
                    ++i;
                else
                    break;
            }
            AsciiToken tok;
            tok.kind = AsciiToken::Kind::Ident;
            tok.text.assign(reinterpret_cast<const char*>(data + start),
                            i - start);
            out->push_back(std::move(tok));
            continue;
        }
        return false;
    }
    AsciiToken end;
    end.kind = AsciiToken::Kind::End;
    out->push_back(std::move(end));
    return true;
}

struct AsciiParser {
    const std::vector<AsciiToken>* tokens = nullptr;
    size_t pos = 0;

    const AsciiToken& Peek(size_t ahead = 0) const {
        static const AsciiToken kEnd{AsciiToken::Kind::End, ""};
        const size_t index = pos + ahead;
        return index < tokens->size() ? (*tokens)[index] : kEnd;
    }
    bool Consume(AsciiToken::Kind kind) {
        if (Peek().kind != kind) return false;
        ++pos;
        return true;
    }
    bool ParseNodes(std::vector<FbxNode>* out, int depth, bool nested) {
        if (depth > static_cast<int>(kMaxNodeDepth)) return false;
        while (true) {
            const auto kind = Peek().kind;
            if (kind == AsciiToken::Kind::End) return !nested;
            if (kind == AsciiToken::Kind::RBrace) return nested;
            FbxNode node;
            if (!ParseNode(&node, depth)) return false;
            out->push_back(std::move(node));
        }
    }
    bool ParseNode(FbxNode* node, int depth) {
        if (Peek().kind != AsciiToken::Kind::Ident) return false;
        node->name = tokens->at(pos++).text;
        if (!Consume(AsciiToken::Kind::Colon)) return false;
        const bool intArray = node->name == "PolygonVertexIndex" ||
                              node->name == "NormalIndex" ||
                              node->name == "UVIndex";
        for (;;) {
            const auto kind = Peek().kind;
            if (kind == AsciiToken::Kind::LBrace) {
                ++pos;
                if (!ParseChildren(node, depth)) return false;
                if (!Consume(AsciiToken::Kind::RBrace)) return false;
                return true;
            }
            if (kind == AsciiToken::Kind::Star) {
                ++pos;
                if (Peek().kind != AsciiToken::Kind::Num) return false;
                ++pos; // array element-count hint; values follow in the block
                continue;
            }
            if (kind == AsciiToken::Kind::Str) {
                FbxProp prop;
                prop.type = 'S';
                prop.hasOwned = true;
                prop.ownedText = tokens->at(pos++).text;
                node->props.push_back(std::move(prop));
                Consume(AsciiToken::Kind::Comma);
                continue;
            }
            if (kind == AsciiToken::Kind::Num) {
                FbxProp prop;
                prop.type = 'D';
                prop.hasOwned = true;
                const double v = std::strtod(tokens->at(pos++).text.c_str(),
                                             nullptr);
                prop.ownedDoubles = {v};
                node->props.push_back(std::move(prop));
                Consume(AsciiToken::Kind::Comma);
                continue;
            }
            return true; // next node / closing brace / EOF
        }
    }
    bool ParseChildren(FbxNode* node, int depth) {
        const bool intArray = node->name == "PolygonVertexIndex" ||
                              node->name == "NormalIndex" ||
                              node->name == "UVIndex";
        while (true) {
            const auto& tok = Peek();
            if (tok.kind == AsciiToken::Kind::RBrace ||
                tok.kind == AsciiToken::Kind::End)
                return true;
            if (tok.kind == AsciiToken::Kind::Ident && tok.text == "a" &&
                Peek(1).kind == AsciiToken::Kind::Colon) {
                pos += 2;
                FbxProp prop;
                prop.type = intArray ? 'i' : 'd';
                prop.hasOwned = true;
                while (Peek().kind == AsciiToken::Kind::Num ||
                       Peek().kind == AsciiToken::Kind::Comma) {
                    if (Peek().kind == AsciiToken::Kind::Comma) {
                        ++pos;
                        continue;
                    }
                    const std::string text = tokens->at(pos++).text;
                    if (intArray) {
                        prop.ownedInts.push_back(
                            static_cast<int64_t>(std::strtod(
                                text.c_str(), nullptr)));
                    } else {
                        prop.ownedDoubles.push_back(
                            std::strtod(text.c_str(), nullptr));
                    }
                }
                node->props.push_back(std::move(prop));
                continue;
            }
            FbxNode child;
            if (!ParseNode(&child, depth + 1)) return false;
            node->children.push_back(std::move(child));
        }
    }
};

bool ParseAsciiFbx(const uint8_t* bytes, size_t size,
                   std::vector<FbxNode>* roots) {
    std::vector<AsciiToken> tokens;
    if (!LexAsciiFbx(bytes, size, &tokens)) return false;
    AsciiParser parser{&tokens, 0};
    return parser.ParseNodes(roots, 0, false);
}

struct CornerKey {
    int64_t control = -1;
    int64_t normal = -1;
    int64_t uv = -1;
    int64_t uv2 = -1;
    int64_t uv3 = -1;
    int64_t tan = -1;
    int64_t bi = -1;
    int64_t flat = -1;
    bool operator==(const CornerKey& o) const {
        return control == o.control && normal == o.normal && uv == o.uv &&
               uv2 == o.uv2 && uv3 == o.uv3 && tan == o.tan && bi == o.bi &&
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
        h ^= static_cast<size_t>(k.uv2 + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        h ^= static_cast<size_t>(k.uv3 + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        h ^= static_cast<size_t>(k.tan + 0x9e3779b97f4a7c15ull + (h << 6) +
                                  (h >> 2));
        h ^= static_cast<size_t>(k.bi + 0x9e3779b97f4a7c15ull + (h << 6) +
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

struct FbxMaterialInfo {
    int64_t id = 0;
    MaterialIR ir;
};

void CollectFbxMaterials(const FbxNode& objects,
                         std::vector<FbxMaterialInfo>* out) {
    for (const auto& child : objects.children) {
        if (child.name != "Material") continue;
        FbxMaterialInfo info;
        info.ir.metallicFactor = 0.0f;
        info.ir.roughnessFactor = 1.0f;
        bool haveId = false;
        for (const auto& prop : child.props) {
            if (!haveId && PropInt64Value(prop, &info.id)) {
                haveId = true;
                continue;
            }
            std::string text;
            if (info.ir.name.empty() && PropStringValue(prop, &text)) {
                const size_t nul = text.find('\0');
                info.ir.name = text.substr(0, nul);
            }
        }
        if (const FbxNode* props70 = FindChild(child, "Properties70")) {
            for (const auto& p : props70->children) {
                if (p.name != "P" || p.props.size() < 4) continue;
                std::string pname;
                if (!PropStringValue(p.props[0], &pname)) continue;
                std::vector<double> values;
                for (size_t i = 3; i < p.props.size(); ++i) {
                    std::vector<double> one;
                    if (PropNumericValues(p.props[i], &one))
                        values.insert(values.end(), one.begin(), one.end());
                }
                auto clamp01 = [](double v) {
                    return static_cast<float>(std::clamp(v, 0.0, 1.0));
                };
                if (pname == "DiffuseColor" && values.size() >= 3) {
                    info.ir.baseColorFactor[0] = static_cast<float>(values[0]);
                    info.ir.baseColorFactor[1] = static_cast<float>(values[1]);
                    info.ir.baseColorFactor[2] = static_cast<float>(values[2]);
                } else if (pname == "EmissiveColor" && values.size() >= 3) {
                    info.ir.emissiveFactor[0] = static_cast<float>(values[0]);
                    info.ir.emissiveFactor[1] = static_cast<float>(values[1]);
                    info.ir.emissiveFactor[2] = static_cast<float>(values[2]);
                } else if (pname == "Opacity" && !values.empty()) {
                    info.ir.baseColorFactor[3] = clamp01(values[0]);
                    if (values[0] < 1.0) {
                        info.ir.alphaMode = AlphaModeIR::Blend;
                        info.ir.alphaCutoff = 0.5f;
                    }
                } else if (pname == "Metallic" && !values.empty()) {
                    info.ir.metallicFactor = clamp01(values[0]);
                } else if (pname == "Roughness" && !values.empty()) {
                    info.ir.roughnessFactor = clamp01(values[0]);
                }
            }
        }
        out->push_back(std::move(info));
    }
}

std::string FbxStripAtNul(const std::string& value) {
    const size_t nul = value.find('\0');
    return nul == std::string::npos ? value : value.substr(0, nul);
}

// FBX object strings are "Name\0\x01Type"; the Type half selects the
// element subtype (Shape, BlendShapeChannel, Mesh, ...).
std::string FbxObjectTypeText(const std::string& text) {
    const size_t sep = text.rfind('\x01');
    return sep != std::string::npos ? text.substr(sep + 1)
                                     : FbxStripAtNul(text);
}

std::string FbxNormalizeSlashes(std::string path) {
    for (char& c : path)
        if (c == '\\') c = '/';
    return path;
}

// Resolves FBX Texture/Video nodes to external file paths (RelativeFilename
// preferred over FileName). A texture's own filename child wins; otherwise
// the Video node connected OO into it supplies the path. Embedded media (a
// Content child with raw 'c' bytes) is collected into `embeddedBytes` for
// the generic embedded-image commit flow; undecodable Content is reported
// through `embeddedUnsupported` and stays unresolved.
struct FbxUvTransform {
    float offset[2] = {0.0f, 0.0f};
    float scale[2] = {1.0f, 1.0f};
};

std::string FbxSniffImageMime(const std::vector<uint8_t>& bytes) {
    if (bytes.size() >= 4 && bytes[0] == 0x89 && bytes[1] == 0x50 &&
        bytes[2] == 0x4E && bytes[3] == 0x47)
        return "image/png";
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 &&
        bytes[2] == 0xFF)
        return "image/jpeg";
    return {};
}

void CollectFbxTexturePaths(const FbxNode& objects,
                            const std::vector<FbxNode>& roots,
                            std::unordered_map<int64_t, std::string>* byTextureId,
                            bool* embeddedUnsupported,
                            std::unordered_map<int64_t, FbxUvTransform>*
                                uvTransforms = nullptr,
                            std::unordered_map<int64_t, std::vector<uint8_t>>*
                                embeddedBytes = nullptr) {
    // Video id -> texture id via OO connections (video contained by texture).
    std::unordered_map<int64_t, int64_t> textureByVideo;
    for (const auto& root : roots) {
        if (root.name != "Connections") continue;
        for (const auto& c : root.children) {
            if (c.name != "C" || c.props.size() < 3) continue;
            std::string kind;
            int64_t childId = 0;
            int64_t parentId = 0;
            if (PropStringValue(c.props[0], &kind) && kind == "OO" &&
                PropInt64Value(c.props[1], &childId) &&
                PropInt64Value(c.props[2], &parentId))
                textureByVideo[childId] = parentId;
        }
    }
    auto fileNameOf = [](const FbxNode& node) {
        // RelativeFilename (project-relative) first: FileName is often an
        // absolute path on the exporter machine that cannot resolve here.
        for (const char* childName : {"RelativeFilename", "FileName"}) {
            const FbxNode* fileNode = FindChild(node, childName);
            if (!fileNode || fileNode->props.empty()) continue;
            std::string value;
            if (PropStringValue(fileNode->props.front(), &value)) {
                value = FbxStripAtNul(value);
                if (!value.empty()) return value;
            }
        }
        return std::string();
    };
    for (const auto& child : objects.children) {
        if (child.name != "Texture" && child.name != "Video") continue;
        int64_t id = 0;
        bool haveId = false;
        for (const auto& prop : child.props) {
            if (PropInt64Value(prop, &id)) {
                haveId = true;
                break;
            }
        }
        if (!haveId) continue;
        if (uvTransforms && child.name == "Texture") {
            if (const FbxNode* props70 = FindChild(child, "Properties70")) {
                FbxUvTransform transform;
                bool any = false;
                double fbxOffset[2] = {0.0, 0.0};
                double fbxScale[2] = {1.0, 1.0};
                for (const auto& p : props70->children) {
                    if (p.name != "P" || p.props.size() < 4) continue;
                    std::string pname;
                    if (!PropStringValue(p.props[0], &pname)) continue;
                    double* target = nullptr;
                    if (pname == "UVTranslation") target = fbxOffset;
                    else if (pname == "UVScaling") target = fbxScale;
                    else continue;
                    int axis = 0;
                    for (size_t i = 3; i < p.props.size() && axis < 2; ++i) {
                        std::vector<double> values;
                        if (PropNumericValues(p.props[i], &values) &&
                            !values.empty())
                            target[axis++] = values[0];
                    }
                    any = true;
                }
                if (any) {
                    // FBX placement -> engine UV space (vertices already
                    // V-flipped at import): x' = sx*x + tx,
                    // y' = 1 - (sy*v + ty) = sy*v' + (1 - sy - ty).
                    transform.offset[0] = static_cast<float>(fbxOffset[0]);
                    transform.offset[1] =
                        static_cast<float>(1.0 - fbxScale[1] - fbxOffset[1]);
                    transform.scale[0] = static_cast<float>(fbxScale[0]);
                    transform.scale[1] = static_cast<float>(fbxScale[1]);
                    (*uvTransforms)[id] = transform;
                }
            }
        }
        if (const FbxNode* content = FindChild(child, "Content")) {
            std::vector<uint8_t> bytes;
            if (!content->props.empty()) {
                const FbxProp& prop = content->props.front();
                // 'c' array prop: [count][encoding][byteLength][data];
                // encoding 0 (raw) and 1 (zlib) media are decoded.
                if (prop.type == 'c' && !prop.hasOwned && prop.payload &&
                    prop.payloadSize >= 12) {
                    uint32_t count = 0, encoding = 0, compLen = 0;
                    std::memcpy(&count, prop.payload, 4);
                    std::memcpy(&encoding, prop.payload + 4, 4);
                    std::memcpy(&compLen, prop.payload + 8, 4);
                    if (encoding == 0 && count > 0 &&
                        count <= (64u << 20) &&
                        12 + static_cast<size_t>(count) <= prop.payloadSize)
                        bytes.assign(prop.payload + 12,
                                     prop.payload + 12 + count);
                    else if (encoding == 1 && compLen > 0 &&
                             12 + static_cast<size_t>(compLen) <=
                                 prop.payloadSize &&
                             count <= (64u << 20)) {
                        std::vector<uint8_t> inflated;
                        if (InflateZlib(prop.payload + 12, compLen, count,
                                        &inflated) &&
                            inflated.size() == count)
                            bytes = std::move(inflated);
                    }
                }
            }
            if (!bytes.empty() && embeddedBytes) {
                const int64_t textureId =
                    child.name == "Video"
                        ? (textureByVideo.count(id) ? textureByVideo[id] : id)
                        : id;
                (*embeddedBytes)[textureId] = std::move(bytes);
                continue;
            }
            *embeddedUnsupported = true;
            continue;
        }
        std::string path = fileNameOf(child);
        if (path.empty()) continue;
        const int64_t textureId =
            child.name == "Video"
                ? textureByVideo.count(id) ? textureByVideo[id] : id
                : id;
        const std::string normalized = FbxNormalizeSlashes(path);
        if (!byTextureId->count(textureId))
            (*byTextureId)[textureId] = normalized;
    }
}

void AssignFbxMaterials(const std::vector<FbxNode>& roots,
                        const std::vector<int64_t>& geomIds, MeshImportIR* ir,
                        const std::vector<FbxMaterialInfo>& infos,
                        ImportResult* result) {
    if (infos.empty()) return;
    std::unordered_map<int64_t, uint32_t> indexById;
    for (uint32_t i = 0; i < infos.size(); ++i)
        indexById[infos[i].id] = i;
    const FbxNode* connections = nullptr;
    for (const auto& root : roots)
        if (root.name == "Connections") connections = &root;
    if (!connections) return;
    std::unordered_map<int64_t, int64_t> directByGeom;
    std::unordered_map<int64_t, int64_t> matByModel;
    std::unordered_map<int64_t, int64_t> modelByGeom;
    for (const auto& c : connections->children) {
        if (c.name != "C" || c.props.size() < 3) continue;
        std::string kind;
        int64_t childId = 0;
        int64_t parentId = 0;
        if (!PropStringValue(c.props[0], &kind) ||
            !PropInt64Value(c.props[1], &childId) ||
            !PropInt64Value(c.props[2], &parentId))
            continue;
        if (kind == "OO") {
            modelByGeom[childId] = parentId;
        } else if (kind == "OP") {
            std::string opt;
            if (c.props.size() > 3 && PropStringValue(c.props[3], &opt) &&
                opt.find("Material") != std::string::npos) {
                matByModel[parentId] = childId;
                directByGeom[parentId] = childId;
            }
        }
    }
    for (size_t i = 0; i < ir->primitives.size() && i < geomIds.size(); ++i) {
        const int64_t gid = geomIds[i];
        int64_t matId = -1;
        const auto direct = directByGeom.find(gid);
        if (direct != directByGeom.end()) {
            matId = direct->second;
        } else {
            const auto model = modelByGeom.find(gid);
            if (model != modelByGeom.end()) {
                const auto viaModel = matByModel.find(model->second);
                if (viaModel != matByModel.end()) matId = viaModel->second;
            }
        }
        const auto found = indexById.find(matId);
        if (found != indexById.end())
            ir->primitives[i].materialIndex = found->second;
    }

    // Texture slots via OP connections (texture id -> material id, the
    // connecting property name selects the slot). External file references
    // only; embedded media warns and stays untextured.
    const FbxNode* objectsNode = nullptr;
    const FbxNode* connectionsNode = nullptr;
    for (const auto& root : roots) {
        if (root.name == "Objects") objectsNode = &root;
        if (root.name == "Connections") connectionsNode = &root;
    }
    if (!objectsNode || !connectionsNode) return;
    std::unordered_map<int64_t, std::string> texturePaths;
    std::unordered_map<int64_t, FbxUvTransform> uvTransforms;
    std::unordered_map<int64_t, std::vector<uint8_t>> embeddedBytes;
    std::unordered_map<int64_t, uint32_t> embeddedImageOf;
    bool embeddedUnsupported = false;
    CollectFbxTexturePaths(*objectsNode, roots, &texturePaths,
                           &embeddedUnsupported, &uvTransforms,
                           &embeddedBytes);
    if (embeddedUnsupported) {
        result->diagnostics.push_back(
            {ImportSeverity::Warning, kCodeFbxUnsupported, "Objects",
             "some embedded FBX media could not be decoded; those textures stay untextured"});
    }
    for (const auto& c : connectionsNode->children) {
        if (c.name != "C" || c.props.size() < 4) continue;
        std::string kind;
        std::string slotName;
        int64_t textureId = 0;
        int64_t materialId = 0;
        if (!PropStringValue(c.props[0], &kind) || kind != "OP" ||
            !PropInt64Value(c.props[1], &textureId) ||
            !PropInt64Value(c.props[2], &materialId) ||
            !PropStringValue(c.props[3], &slotName))
            continue;
        const auto pathIt = texturePaths.find(textureId);
        const auto embIt = embeddedBytes.find(textureId);
        if (pathIt == texturePaths.end() && embIt == embeddedBytes.end())
            continue;
        const auto matIt = indexById.find(materialId);
        if (matIt == indexById.end()) continue;
        MaterialIR& material = ir->materials[matIt->second];
        TextureReferenceIR* slot = nullptr;
        if (slotName == "DiffuseColor") {
            slot = &material.baseColor;
        } else if (slotName == "NormalMap" ||
                   (slotName == "Bump" && !material.normal.present)) {
            slot = &material.normal;
        } else if (slotName == "EmissiveColor") {
            slot = &material.emissive;
        }
        if (!slot || slot->present) continue;
        uint32_t imageIndex = 0xFFFFFFFFu;
        if (pathIt != texturePaths.end()) {
            const std::string& path = pathIt->second;
            for (uint32_t i = 0; i < ir->images.size(); ++i) {
                if (ir->images[i].uri == path) {
                    imageIndex = i;
                    break;
                }
            }
            if (imageIndex == 0xFFFFFFFFu) {
                imageIndex = static_cast<uint32_t>(ir->images.size());
                TextureImageIR image;
                image.uri = path;
                image.sourceImageIndex = imageIndex;
                ir->images.push_back(std::move(image));
                ir->imageBytes.push_back({});
            }
        } else {
            // Embedded media: dedupe by texture id so the parallel
            // imageBytes array stays aligned with ir->images.
            const auto seenIt = embeddedImageOf.find(textureId);
            if (seenIt != embeddedImageOf.end()) {
                imageIndex = seenIt->second;
            } else {
                imageIndex = static_cast<uint32_t>(ir->images.size());
                TextureImageIR image;
                image.mimeType = FbxSniffImageMime(embIt->second);
                image.sourceImageIndex = imageIndex;
                ir->images.push_back(std::move(image));
                ir->imageBytes.push_back(embIt->second);
                embeddedImageOf[textureId] = imageIndex;
            }
        }
        slot->present = true;
        slot->imageIndex = imageIndex;
        if (const auto uvIt = uvTransforms.find(textureId);
            uvIt != uvTransforms.end()) {
            slot->hasUvTransform = true;
            slot->uvOffset[0] = uvIt->second.offset[0];
            slot->uvOffset[1] = uvIt->second.offset[1];
            slot->uvScale[0] = uvIt->second.scale[0];
            slot->uvScale[1] = uvIt->second.scale[1];
        }
        // resolvedAssetPath stays empty in raw parser output; the model
        // import commit flow fills it with the committed texture path.
    }
}

// ── Model transform evaluation ───────────────────────────────────────────
// Column-major 4x4 helpers. Local = T * Rz * Ry * Rx * S (FBX default XYZ
// order); world matrices compose parent * local along OO connection chains.

void MatIdentity(float m[16]) {
    for (int i = 0; i < 16; ++i) m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

void MatMultiply(const float a[16], const float b[16], float out[16]) {
    float r[16] = {};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + row] * b[col * 4 + k];
            r[col * 4 + row] = sum;
        }
    std::memcpy(out, r, sizeof(r));
}

void MatTranslation(float x, float y, float z, float m[16]) {
    MatIdentity(m);
    m[12] = x;
    m[13] = y;
    m[14] = z;
}

void MatScale(float x, float y, float z, float m[16]) {
    MatIdentity(m);
    m[0] = x;
    m[5] = y;
    m[10] = z;
}

void MatRotationAxis(float cx, float cy, float cz, float degrees,
                     float m[16]) {
    const float rad = degrees * 3.14159265f / 180.0f;
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    MatIdentity(m);
    m[0] = c + cx * cx * (1 - c);
    m[1] = cx * cy * (1 - c) + cz * s;
    m[2] = cx * cz * (1 - c) - cy * s;
    m[4] = cy * cx * (1 - c) - cz * s;
    m[5] = c + cy * cy * (1 - c);
    m[6] = cy * cz * (1 - c) + cx * s;
    m[8] = cz * cx * (1 - c) + cy * s;
    m[9] = cz * cy * (1 - c) - cx * s;
    m[10] = c + cz * cz * (1 - c);
}

std::array<float, 16> ComposeModelLocal(const FbxNode& model) {
    float t[3] = {0, 0, 0};
    float r[3] = {0, 0, 0};
    float s[3] = {1, 1, 1};
    if (const FbxNode* props70 = FindChild(model, "Properties70")) {
        for (const auto& p : props70->children) {
            if (p.name != "P" || p.props.size() < 4) continue;
            std::string pname;
            if (!PropStringValue(p.props[0], &pname)) continue;
            float* target = nullptr;
            if (pname == "Lcl Translation") target = t;
            else if (pname == "Lcl Rotation") target = r;
            else if (pname == "Lcl Scaling") target = s;
            else continue;
            int axis = 0;
            for (size_t i = 3; i < p.props.size() && axis < 3; ++i) {
                std::vector<double> values;
                if (PropNumericValues(p.props[i], &values) &&
                    !values.empty())
                    target[axis++] = static_cast<float>(values[0]);
            }
        }
    }
    float mt[16], ms[16], mx[16], my[16], mz[16], tmp[16], result[16];
    MatTranslation(t[0], t[1], t[2], mt);
    MatScale(s[0], s[1], s[2], ms);
    MatRotationAxis(1, 0, 0, r[0], mx);
    MatRotationAxis(0, 1, 0, r[1], my);
    MatRotationAxis(0, 0, 1, r[2], mz);
    MatMultiply(mz, my, tmp);
    MatMultiply(tmp, mx, tmp);
    MatMultiply(tmp, ms, result);
    MatMultiply(mt, result, result);
    std::array<float, 16> out{};
    std::memcpy(out.data(), result, sizeof(result));
    return out;
}

// One FBX Cluster's skin influences for a geometry (S1 data plumbing):
// bone indices are local to the geometry's Skin deformer cluster order.
struct FbxClusterSkin {
    int boneIndex = -1;
    int64_t boneModelId = 0;
    std::vector<int64_t> indexes;
    std::vector<double> weights;
};

// One FBX blend shape target: absolute control-space points (dense
// when indexes is empty, sparse otherwise), belonging to a blend
// channel. Standalone shapes (legacy in-geometry Shape, Deformer
// Shape) form a single-target channel keyed by a negative channelKey.
struct FbxShapeMorph {
    std::vector<int64_t> indexes;
    std::vector<double> points;
    std::vector<double> normals; // absolute per-point normals (optional)
    std::vector<double> tangents; // absolute per-point tangents (optional)
    float weight = 1.0f;               // standalone current weight (0..1)
    float channelDefaultWeight = 0.0f; // channel DeformPercent (0..1)
    float targetWeight = 1.0f;         // FullWeights entry (0..1)
    int64_t channelKey = 0;            // channel id, or negative standalone
    int64_t channelId = 0;             // real BlendShapeChannel id (0=none)
    bool hasChannel = false;
    int64_t shapeId = 0;
    std::string shapeName;
};

// Shape deltas baked into geometry space, aligned later to the global
// vertex list once every geometry has been processed.
struct FbxBakedMorph {
    uint32_t firstVertex = 0;
    std::vector<int64_t> vertexControl;
    std::vector<std::array<float, 3>> controlDeltas;
    // Per-deduped-vertex normal deltas (parallel to vertexControl);
    // empty when the shape carries no Normals.
    std::vector<std::array<float, 3>> vertexNormalDeltas;
    // Per-deduped-vertex tangent deltas; empty without shape Tangents.
    std::vector<std::array<float, 3>> vertexTangentDeltas;
    float weight = 1.0f; // channel default weight (DeformPercent, 0..1)
    float targetWeight = 1.0f;
    int64_t channelKey = 0;
    int64_t channelId = 0;
    bool hasChannel = false;
    int64_t shapeId = 0;
    int64_t geomId = 0;
    std::string shapeName;
};

// Channel weight (DeformPercent/100) -> per-target effective weights,
// following ufbx's blend-channel update (ufbxi_update_blend_channel):
// keyframes sorted by target weight, a virtual zero keyframe, and
// linear interpolation/extrapolation between the bracketing pair.
std::vector<float> FbxBlendEffectiveWeights(
    const std::vector<float>& targetWeights, double weight) {
    const size_t count = targetWeights.size();
    std::vector<float> effective(count, 0.0f);
    if (count == 0)
        return effective;
    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return targetWeights[a] < targetWeights[b];
    });
    const auto targetAt = [&](int32_t sortedPos) -> double {
        return sortedPos < 0
                   ? 0.0
                   : static_cast<double>(
                         targetWeights[order[static_cast<size_t>(sortedPos)]]);
    };
    int32_t lastNegative = -1;
    for (size_t i = 0; i < count; ++i) {
        if (targetWeights[order[i]] < 0.0f)
            lastNegative = static_cast<int32_t>(i);
    }
    int32_t prev = -1; // virtual zero keyframe
    int32_t next = -1;
    if (weight > 0.0) {
        if (lastNegative >= 0)
            prev = lastNegative;
        for (int32_t i = lastNegative + 1;
             i < static_cast<int32_t>(count); ++i) {
            prev = next;
            next = i;
            if (targetAt(i) > weight)
                break;
        }
    } else {
        if (lastNegative + 1 < static_cast<int32_t>(count))
            prev = lastNegative + 1;
        for (int32_t i = lastNegative; i >= 0; --i) {
            prev = next;
            next = i;
            if (targetAt(i) < weight)
                break;
        }
    }
    const double delta = targetAt(next) - targetAt(prev);
    if (delta != 0.0) {
        const double t = (weight - targetAt(prev)) / delta;
        if (prev >= 0)
            effective[order[static_cast<size_t>(prev)]] =
                static_cast<float>(1.0 - t);
        if (next >= 0)
            effective[order[static_cast<size_t>(next)]] =
                static_cast<float>(t);
    }
    return effective;
}

bool ProcessGeometry(const FbxNode& geom, MeshImportIR* ir,
                     ImportResult* result, size_t* totalVertices,
                     int64_t* outId, const float* modelMatrix,
                     const std::vector<FbxClusterSkin>* clusters = nullptr,
                     const std::vector<FbxShapeMorph>* shapes = nullptr,
                     std::vector<FbxBakedMorph>* bakedMorphs = nullptr) {
    int64_t geomId = 0;
    for (const auto& prop : geom.props) {
        if (PropInt64Value(prop, &geomId)) break;
    }
    if (outId) *outId = geomId;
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

    // Skin influences per control point (top-4 renormalized), built once
    // from the geometry's clusters when present.
    struct SkinTop4 {
        int32_t bone[4] = {-1, -1, -1, -1};
        float weight[4] = {0, 0, 0, 0};
        bool any = false;
    };
    std::vector<SkinTop4> skinByControl;
    if (clusters && !clusters->empty()) {
        std::vector<std::vector<std::pair<int32_t, double>>> perControl(
            controlCount);
        for (const auto& cluster : *clusters) {
            if (cluster.indexes.size() != cluster.weights.size()) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "cluster Indexes/Weights length mismatch");
                return false;
            }
            for (size_t i = 0; i < cluster.indexes.size(); ++i) {
                const int64_t control = cluster.indexes[i];
                if (control < 0 ||
                    static_cast<size_t>(control) >= controlCount) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "cluster index out of range");
                    return false;
                }
                if (std::isfinite(cluster.weights[i]) &&
                    cluster.weights[i] > 0.0)
                    perControl[static_cast<size_t>(control)].push_back(
                        {cluster.boneIndex, cluster.weights[i]});
            }
        }
        skinByControl.resize(controlCount);
        for (size_t control = 0; control < controlCount; ++control) {
            auto& influences = perControl[control];
            if (influences.empty()) continue;
            std::stable_sort(influences.begin(), influences.end(),
                             [](const auto& a, const auto& b) {
                                 return a.second > b.second;
                             });
            double sum = 0.0;
            const size_t take = std::min<size_t>(influences.size(), 4);
            for (size_t i = 0; i < take; ++i) sum += influences[i].second;
            if (sum <= 0.0) continue;
            auto& top = skinByControl[control];
            for (size_t i = 0; i < take; ++i) {
                top.bone[i] = influences[i].first;
                top.weight[i] =
                    static_cast<float>(influences[i].second / sum);
            }
            top.any = true;
        }
    }

    auto bakePoint = [&](double& x, double& y, double& z) {
        if (!modelMatrix)
            return;
        const double ox = x, oy = y, oz = z;
        x = modelMatrix[0] * ox + modelMatrix[4] * oy +
            modelMatrix[8] * oz + modelMatrix[12];
        y = modelMatrix[1] * ox + modelMatrix[5] * oy +
            modelMatrix[9] * oz + modelMatrix[13];
        z = modelMatrix[2] * ox + modelMatrix[6] * oy +
            modelMatrix[10] * oz + modelMatrix[14];
    };
    if (modelMatrix) {
        for (size_t i = 0; i + 2 < controlPoints.size(); i += 3)
            bakePoint(controlPoints[i], controlPoints[i + 1],
                      controlPoints[i + 2]);
    }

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

    // Tangent/binormal layers (same ByVertex/ByPolygonVertex index
    // convention as normals): tangents feed the IR tangent attribute,
    // binormal sign against cross(normal, tangent) sets handedness.
    std::vector<double> tangents;
    std::vector<int64_t> tangentIndex;
    bool hasTangents = false;
    if (const FbxNode* layer = FindChild(geom, "LayerElementTangent")) {
        if (const FbxNode* arr = FindChild(*layer, "Tangents");
            arr && !arr->props.empty() &&
            DecodeFbxArray(arr->props.front(), true, &tangents, nullptr))
            hasTangents = tangents.size() >= 3 && tangents.size() % 3 == 0;
        if (const FbxNode* idx = FindChild(*layer, "TangentIndex");
            idx && !idx->props.empty())
            DecodeFbxArray(idx->props.front(), false, nullptr, &tangentIndex);
    }
    std::vector<double> binormals;
    std::vector<int64_t> binormalIndex;
    bool hasBinormals = false;
    if (const FbxNode* layer = FindChild(geom, "LayerElementBinormal")) {
        if (const FbxNode* arr = FindChild(*layer, "Binormals");
            arr && !arr->props.empty() &&
            DecodeFbxArray(arr->props.front(), true, &binormals, nullptr))
            hasBinormals = binormals.size() >= 3 && binormals.size() % 3 == 0;
        if (const FbxNode* idx = FindChild(*layer, "BinormalIndex");
            idx && !idx->props.empty())
            DecodeFbxArray(idx->props.front(), false, nullptr, &binormalIndex);
    }

    std::vector<double> uvs;
    std::vector<int64_t> uvIndex;
    bool hasUv = false;
    std::vector<double> uv1s;
    std::vector<int64_t> uv1Index;
    bool hasUv1 = false;
    std::vector<double> uv2s;
    std::vector<int64_t> uv2Index;
    bool hasUv2 = false;
    {
        int uvLayerOrdinal = 0;
        for (const auto& layerChild : geom.children) {
            if (layerChild.name != "LayerElementUV")
                continue;
            std::vector<double>* targetUvs =
                uvLayerOrdinal == 0   ? &uvs
                : uvLayerOrdinal == 1 ? &uv1s
                                      : &uv2s;
            std::vector<int64_t>* targetIndex =
                uvLayerOrdinal == 0   ? &uvIndex
                : uvLayerOrdinal == 1 ? &uv1Index
                                      : &uv2Index;
            bool ok = false;
            if (const FbxNode* arr = FindChild(layerChild, "UV");
                arr && !arr->props.empty() &&
                DecodeFbxArray(arr->props.front(), true, targetUvs, nullptr))
                ok = targetUvs->size() >= 2 && targetUvs->size() % 2 == 0;
            if (const FbxNode* idx = FindChild(layerChild, "UVIndex");
                idx && !idx->props.empty())
                DecodeFbxArray(idx->props.front(), false, nullptr,
                               targetIndex);
            if (uvLayerOrdinal == 0)
                hasUv = ok;
            else if (uvLayerOrdinal == 1)
                hasUv1 = ok;
            else if (uvLayerOrdinal == 2)
                hasUv2 = ok;
            ++uvLayerOrdinal;
            if (uvLayerOrdinal > 2)
                break;
        }
    }

    // Normal bake: inverse-transpose of the upper 3x3 (its cofactor
    // matrix / det), renormalized. Shared by the base normal layer
    // and blend-shape normals so deltas stay in baked space.
    const auto bakeNormalArray = [&](std::vector<double>* arr) {
        if (!modelMatrix || arr->size() % 3 != 0)
            return;
        const float* m = modelMatrix;
        const float a = m[0], b = m[4], c = m[8];
        const float d = m[1], e = m[5], f = m[9];
        const float g = m[2], h = m[6], i2 = m[10];
        const float cof[9] = {
            (e * i2 - f * h), (f * g - d * i2), (d * h - e * g),
            (c * h - b * i2), (a * i2 - c * g), (b * g - a * h),
            (b * f - c * e),  (c * d - a * f),  (a * e - b * d)};
        const float det = a * cof[0] + b * cof[1] + c * cof[2];
        if (std::abs(det) <= 1e-12f)
            return;
        const float inv = 1.0f / det;
        (void)inv; // cofactor/det scale is removed by renormalization
        for (size_t i = 0; i + 2 < arr->size(); i += 3) {
            const double x = (*arr)[i];
            const double y = (*arr)[i + 1];
            const double z = (*arr)[i + 2];
            double nx = cof[0] * x + cof[1] * y + cof[2] * z;
            double ny = cof[3] * x + cof[4] * y + cof[5] * z;
            double nz = cof[6] * x + cof[7] * y + cof[8] * z;
            const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len > 1e-12) {
                nx /= len;
                ny /= len;
                nz /= len;
            }
            (*arr)[i] = nx;
            (*arr)[i + 1] = ny;
            (*arr)[i + 2] = nz;
        }
    };
    if (modelMatrix && hasNormals)
        bakeNormalArray(&normals);
    if (modelMatrix && hasTangents)
        bakeNormalArray(&tangents);
    if (modelMatrix && hasBinormals)
        bakeNormalArray(&binormals);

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
    const uint32_t geomFirstVertex =
        static_cast<uint32_t>(ir->vertices.size());
    std::vector<int64_t> vertexControl;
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
        if (hasUv1) {
            int64_t ui1 = control;
            if (!uv1Index.empty()) {
                if (cornerOrdinal >= uv1Index.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "UVIndex (second layer) shorter than polygon vertices");
                    return false;
                }
                ui1 = uv1Index[cornerOrdinal];
            }
            if (ui1 < 0 || static_cast<size_t>(ui1) >= uv1s.size() / 2) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "second uv index out of range");
                return false;
            }
            key.uv2 = ui1;
        }
        if (hasUv2) {
            int64_t ui2 = control;
            if (!uv2Index.empty()) {
                if (cornerOrdinal >= uv2Index.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "UVIndex (third layer) shorter than polygon vertices");
                    return false;
                }
                ui2 = uv2Index[cornerOrdinal];
            }
            if (ui2 < 0 || static_cast<size_t>(ui2) >= uv2s.size() / 2) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "third uv index out of range");
                return false;
            }
            key.uv3 = ui2;
        }
        if (hasTangents) {
            int64_t ti = control;
            if (!tangentIndex.empty()) {
                if (cornerOrdinal >= tangentIndex.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "TangentIndex shorter than polygon vertices");
                    return false;
                }
                ti = tangentIndex[cornerOrdinal];
            }
            if (ti < 0 || static_cast<size_t>(ti) >= tangents.size() / 3) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "tangent index out of range");
                return false;
            }
            key.tan = ti;
        }
        if (hasBinormals) {
            int64_t bi = control;
            if (!binormalIndex.empty()) {
                if (cornerOrdinal >= binormalIndex.size()) {
                    FailWith(result, kCodeFbxStructure, geom.name,
                             "BinormalIndex shorter than polygon vertices");
                    return false;
                }
                bi = binormalIndex[cornerOrdinal];
            }
            if (bi < 0 || static_cast<size_t>(bi) >= binormals.size() / 3) {
                FailWith(result, kCodeFbxStructure, geom.name,
                         "binormal index out of range");
                return false;
            }
            key.bi = bi;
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
        if (hasUv1) {
            const double u = uv1s[static_cast<size_t>(key.uv2) * 2];
            const double v = uv1s[static_cast<size_t>(key.uv2) * 2 + 1];
            vertex.uv1[0] = static_cast<float>(u);
            vertex.uv1[1] = static_cast<float>(1.0 - v);
            vertex.flags = static_cast<uint8_t>(vertex.flags | kVertexFlagUv2Valid);
        }
        if (hasUv2) {
            const double u = uv2s[static_cast<size_t>(key.uv3) * 2];
            const double v = uv2s[static_cast<size_t>(key.uv3) * 2 + 1];
            vertex.uv2[0] = static_cast<float>(u);
            vertex.uv2[1] = static_cast<float>(1.0 - v);
            vertex.flags = static_cast<uint8_t>(vertex.flags | kVertexFlagUv3Valid);
        }
        if (hasTangents) {
            double tx = tangents[static_cast<size_t>(key.tan) * 3];
            double ty = tangents[static_cast<size_t>(key.tan) * 3 + 1];
            double tz = tangents[static_cast<size_t>(key.tan) * 3 + 2];
            const double tlen = std::sqrt(tx * tx + ty * ty + tz * tz);
            if (tlen > 1e-12 && std::isfinite(tlen)) {
                tx /= tlen;
                ty /= tlen;
                tz /= tlen;
            }
            vertex.tangent[0] = static_cast<float>(tx);
            vertex.tangent[1] = static_cast<float>(ty);
            vertex.tangent[2] = static_cast<float>(tz);
            vertex.flags = static_cast<uint8_t>(
                vertex.flags | kVertexFlagTangentValid);
            if (hasBinormals) {
                double bx = binormals[static_cast<size_t>(key.bi) * 3];
                double by = binormals[static_cast<size_t>(key.bi) * 3 + 1];
                double bz = binormals[static_cast<size_t>(key.bi) * 3 + 2];
                const double blen = std::sqrt(bx * bx + by * by + bz * bz);
                if (blen > 1e-12 && std::isfinite(blen)) {
                    bx /= blen;
                    by /= blen;
                    bz /= blen;
                }
                const double nx = vertex.normal[0];
                const double ny = vertex.normal[1];
                const double nz = vertex.normal[2];
                const double cx = ny * tz - nz * ty;
                const double cy = nz * tx - nx * tz;
                const double cz = nx * ty - ny * tx;
                if (cx * bx + cy * by + cz * bz < 0.0)
                    vertex.flags = static_cast<uint8_t>(
                        vertex.flags | kVertexFlagTangentNegHanded);
            }
        }
        if (!skinByControl.empty()) {
            const auto& skin = skinByControl[static_cast<size_t>(control)];
            if (skin.any) {
                for (int c = 0; c < 4; ++c) {
                    vertex.boneIndices[c] =
                        skin.bone[c] >= 0 ? static_cast<uint32_t>(skin.bone[c]) : 0u;
                    vertex.boneWeights[c] = skin.weight[c];
                }
                vertex.flags =
                    static_cast<uint8_t>(vertex.flags | kVertexFlagSkinValid);
            }
        }
        const uint32_t index = static_cast<uint32_t>(ir->vertices.size());
        dedupe[key] = index;
        vertexControl.push_back(control);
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

    // Blend shapes: bake each shape's absolute points with the same
    // model transform and record per-control-point deltas; alignment
    // to the global vertex list happens after all geometries.
    if (shapes && bakedMorphs) {
        for (const FbxShapeMorph& shape : *shapes) {
            const bool dense = shape.indexes.empty();
            const size_t pointCount = shape.points.size() / 3;
            if (shape.points.size() % 3 != 0 ||
                (!dense && shape.indexes.size() != pointCount) ||
                (dense && pointCount != controlCount)) {
                result->diagnostics.push_back(
                    {ImportSeverity::Warning, kCodeFbxStructure, geom.name,
                     "blend shape points malformed; shape skipped"});
                continue;
            }
            FbxBakedMorph baked;
            baked.firstVertex = geomFirstVertex;
            baked.vertexControl = vertexControl;
            baked.weight = shape.channelDefaultWeight;
            baked.targetWeight = shape.targetWeight;
            baked.channelKey = shape.channelKey;
            baked.channelId = shape.channelId;
            baked.hasChannel = shape.hasChannel;
            baked.shapeId = shape.shapeId;
            baked.geomId = geomId;
            baked.shapeName = shape.shapeName;
            baked.controlDeltas.assign(controlCount, {0.0f, 0.0f, 0.0f});
            // Shape normals (absolute, per point) bake like the base
            // normal layer; malformed arrays drop only the normals.
            const bool shapeNormalsValid =
                !shape.normals.empty() &&
                shape.normals.size() == shape.points.size() &&
                shape.normals.size() % 3 == 0;
            if (!shape.normals.empty() && !shapeNormalsValid) {
                result->diagnostics.push_back(
                    {ImportSeverity::Warning, kCodeFbxStructure, geom.name,
                     "blend shape normals malformed; normals ignored"});
            }
            std::vector<double> bakedNormals;
            if (shapeNormalsValid) {
                bakedNormals = shape.normals;
                bakeNormalArray(&bakedNormals);
            }
            const bool shapeTangentsValid =
                !shape.tangents.empty() &&
                shape.tangents.size() == shape.points.size() &&
                shape.tangents.size() % 3 == 0;
            if (!shape.tangents.empty() && !shapeTangentsValid) {
                result->diagnostics.push_back(
                    {ImportSeverity::Warning, kCodeFbxStructure, geom.name,
                     "blend shape tangents malformed; tangents ignored"});
            }
            std::vector<double> bakedTangents;
            if (shapeTangentsValid) {
                bakedTangents = shape.tangents;
                bakeNormalArray(&bakedTangents);
            }
            std::vector<std::array<float, 3>> controlNormals(
                controlCount, {0.0f, 0.0f, 0.0f});
            std::vector<char> controlHasNormal(controlCount, 0);
            std::vector<std::array<float, 3>> controlTangents(
                controlCount, {0.0f, 0.0f, 0.0f});
            std::vector<char> controlHasTangent(controlCount, 0);
            for (size_t i = 0; i < pointCount; ++i) {
                const int64_t cp =
                    dense ? static_cast<int64_t>(i) : shape.indexes[i];
                if (cp < 0 || static_cast<size_t>(cp) >= controlCount)
                    continue;
                double sx = shape.points[i * 3];
                double sy = shape.points[i * 3 + 1];
                double sz = shape.points[i * 3 + 2];
                bakePoint(sx, sy, sz);
                const size_t base = static_cast<size_t>(cp) * 3;
                baked.controlDeltas[static_cast<size_t>(cp)] = {
                    static_cast<float>(sx - controlPoints[base]),
                    static_cast<float>(sy - controlPoints[base + 1]),
                    static_cast<float>(sz - controlPoints[base + 2])};
                if (shapeNormalsValid) {
                    controlNormals[static_cast<size_t>(cp)] = {
                        static_cast<float>(bakedNormals[i * 3]),
                        static_cast<float>(bakedNormals[i * 3 + 1]),
                        static_cast<float>(bakedNormals[i * 3 + 2])};
                    controlHasNormal[static_cast<size_t>(cp)] = 1;
                }
                if (shapeTangentsValid) {
                    controlTangents[static_cast<size_t>(cp)] = {
                        static_cast<float>(bakedTangents[i * 3]),
                        static_cast<float>(bakedTangents[i * 3 + 1]),
                        static_cast<float>(bakedTangents[i * 3 + 2])};
                    controlHasTangent[static_cast<size_t>(cp)] = 1;
                }
            }
            if (shapeNormalsValid) {
                // Per-deduped-vertex deltas against each vertex's own
                // baked base normal (split vertices may differ).
                baked.vertexNormalDeltas.assign(vertexControl.size(),
                                                {0.0f, 0.0f, 0.0f});
                for (size_t vi = 0; vi < vertexControl.size(); ++vi) {
                    const int64_t cp = vertexControl[vi];
                    if (cp < 0 ||
                        static_cast<size_t>(cp) >= controlCount ||
                        !controlHasNormal[static_cast<size_t>(cp)])
                        continue;
                    const ImportVertex& baseVertex =
                        ir->vertices[geomFirstVertex +
                                     static_cast<uint32_t>(vi)];
                    const auto& shaped =
                        controlNormals[static_cast<size_t>(cp)];
                    baked.vertexNormalDeltas[vi] = {
                        shaped[0] - baseVertex.normal[0],
                        shaped[1] - baseVertex.normal[1],
                        shaped[2] - baseVertex.normal[2]};
                }
            }
            if (shapeTangentsValid) {
                // Per-deduped-vertex deltas against each vertex's own
                // baked base tangent (zero when the base mesh carries
                // no tangent layer, so the delta is the absolute).
                baked.vertexTangentDeltas.assign(vertexControl.size(),
                                                 {0.0f, 0.0f, 0.0f});
                for (size_t vi = 0; vi < vertexControl.size(); ++vi) {
                    const int64_t cp = vertexControl[vi];
                    if (cp < 0 ||
                        static_cast<size_t>(cp) >= controlCount ||
                        !controlHasTangent[static_cast<size_t>(cp)])
                        continue;
                    const ImportVertex& baseVertex =
                        ir->vertices[geomFirstVertex +
                                     static_cast<uint32_t>(vi)];
                    const auto& shaped =
                        controlTangents[static_cast<size_t>(cp)];
                    baked.vertexTangentDeltas[vi] = {
                        shaped[0] - baseVertex.tangent[0],
                        shaped[1] - baseVertex.tangent[1],
                        shaped[2] - baseVertex.tangent[2]};
                }
            }
            bakedMorphs->push_back(std::move(baked));
        }
    }

    MeshPrimitiveIR prim;
    prim.firstIndex = firstIndex;
    prim.indexCount = static_cast<uint32_t>(ir->indices.size()) - firstIndex;
    prim.materialIndex = 0xFFFFFFFFu;
    prim.nodeName = nodeName;
    if (modelMatrix) {
        std::memcpy(prim.sourceTransform, modelMatrix,
                    sizeof(prim.sourceTransform));
    } else {
        for (int i = 0; i < 16; ++i)
            prim.sourceTransform[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    }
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
    std::vector<FbxNode> roots;
    if (binaryMagic) {
        if (bytes.size() < 27) {
            FailWith(&result, kCodeFbxBadMagic, "fbx", "truncated header");
            return result;
        }
        uint32_t version = 0;
        std::memcpy(&version, bytes.data() + 23, 4);
        const bool wide = version >= 7500;
        if (!ParseFbxNodes(bytes.data(), bytes.size(), 27, bytes.size(), wide,
                           0, &roots)) {
            FailWith(&result, kCodeFbxStructure, "fbx",
                     "node tree is malformed or truncated");
            return result;
        }
    } else if (!ParseAsciiFbx(bytes.data(), bytes.size(), &roots)) {
        bool looksLikeFbx = false;
        const size_t probe = std::min<size_t>(bytes.size(), 256);
        for (size_t i = 0; i + 2 < probe; ++i) {
            if (bytes[i] == 'F' && bytes[i + 1] == 'B' && bytes[i + 2] == 'X') {
                looksLikeFbx = true;
                break;
            }
        }
        FailWith(&result,
                 looksLikeFbx ? kCodeFbxStructure : kCodeFbxBadMagic, "fbx",
                 looksLikeFbx ? "ASCII node tree is malformed or truncated"
                              : "missing Kaydara FBX binary magic");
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

    std::vector<FbxMaterialInfo> materialInfos;
    CollectFbxMaterials(*objects, &materialInfos);
    for (const auto& info : materialInfos)
        result.mesh.materials.push_back(info.ir);

    // Model world matrices: local compose per Model node, then walk OO
    // connection chains (geometry -> model -> parent models) with cycle
    // detection. Geometries without a Model connection keep identity.
    std::unordered_map<int64_t, int64_t> parentByChild;
    for (const auto& root : roots) {
        if (root.name != "Connections") continue;
        for (const auto& c : root.children) {
            if (c.name != "C" || c.props.size() < 3) continue;
            std::string kind;
            int64_t childId = 0;
            int64_t parentId = 0;
            if (PropStringValue(c.props[0], &kind) && kind == "OO" &&
                PropInt64Value(c.props[1], &childId) &&
                PropInt64Value(c.props[2], &parentId))
                parentByChild[childId] = parentId;
        }
    }
    std::unordered_map<int64_t, std::array<float, 16>> localByModel;
    std::unordered_map<int64_t, std::string> modelNames;
    for (const auto& child : objects->children) {
        if (child.name != "Model") continue;
        int64_t modelId = 0;
        bool haveId = false;
        for (const auto& prop : child.props) {
            if (PropInt64Value(prop, &modelId)) {
                haveId = true;
                break;
            }
        }
        if (!haveId) continue;
        localByModel[modelId] = ComposeModelLocal(child);
        for (const auto& prop : child.props) {
            std::string text;
            if (PropStringValue(prop, &text)) {
                modelNames[modelId] = FbxStripAtNul(text);
                break;
            }
        }
    }
    std::unordered_map<int64_t, std::array<float, 16>> worldByModel;
    std::function<bool(int64_t, std::unordered_set<int64_t>&,
                       std::array<float, 16>*)>
        solveWorld = [&](int64_t modelId,
                         std::unordered_set<int64_t>& visiting,
                         std::array<float, 16>* out) -> bool {
        const auto cached = worldByModel.find(modelId);
        if (cached != worldByModel.end()) {
            *out = cached->second;
            return true;
        }
        const auto localIt = localByModel.find(modelId);
        if (localIt == localByModel.end()) {
            MatIdentity(out->data());
            return true;
        }
        if (!visiting.insert(modelId).second) return false;
        std::array<float, 16> parentWorld{};
        MatIdentity(parentWorld.data());
        const auto parentIt = parentByChild.find(modelId);
        if (parentIt != parentByChild.end() &&
            parentIt->second != modelId &&
            localByModel.count(parentIt->second) &&
            !solveWorld(parentIt->second, visiting, &parentWorld)) {
            return false;
        }
        visiting.erase(modelId);
        float composed[16] = {};
        MatMultiply(parentWorld.data(), localIt->second.data(), composed);
        std::memcpy(out->data(), composed, sizeof(composed));
        worldByModel[modelId] = *out;
        return true;
    };

    // Skin clusters per geometry (S1 data plumbing): Skin deformer OO-linked
    // to its Geometry, Cluster OO-linked to its Skin, and each Cluster
    // OP-linked ("TransformLink") to its LimbNode model. OO edges are
    // treated as undirected here because exporters vary the written
    // direction; bone indices follow Objects document order per skin.
    std::unordered_map<int64_t, std::vector<FbxClusterSkin>> clustersByGeom;
    std::unordered_map<int64_t, std::vector<FbxShapeMorph>> shapesByGeom;
    {
        std::unordered_set<int64_t> geometryIds;
        std::unordered_set<int64_t> skinIds;
        struct RawCluster {
            int64_t id = 0;
            std::vector<int64_t> indexes;
            std::vector<double> weights;
        };
        std::vector<RawCluster> rawClusters;
        std::unordered_set<int64_t> clusterIdSet;
        std::unordered_set<int64_t> blendShapeIds;
        std::unordered_set<int64_t> meshGeometryIds;
        struct RawChannel {
            int64_t id = 0;
            float defaultWeight = 0.0f; // DeformPercent (0..1)
            std::vector<double> fullWeights; // percent per keyframe
        };
        std::unordered_map<int64_t, RawChannel> channelsById;
        std::unordered_set<int64_t> blendChannelIds;
        struct RawShape {
            int64_t id = 0;
            FbxShapeMorph morph;
            bool direct = false; // legacy Shape child of its geometry
            int64_t directGeomId = 0;
        };
        std::vector<RawShape> rawShapes;
        std::unordered_set<int64_t> shapeIdSet;
        const auto shapePointsOf = [](const FbxNode& node,
                                      FbxShapeMorph* morph) {
            if (const FbxNode* idxNode = FindChild(node, "Indexes");
                idxNode && !idxNode->props.empty())
                DecodeFbxArray(idxNode->props.front(), false, nullptr,
                               &morph->indexes);
            if (const FbxNode* vertsNode = FindChild(node, "Vertices");
                vertsNode && !vertsNode->props.empty())
                DecodeFbxArray(vertsNode->props.front(), true,
                               &morph->points, nullptr);
            if (const FbxNode* normalsNode = FindChild(node, "Normals");
                normalsNode && !normalsNode->props.empty())
                DecodeFbxArray(normalsNode->props.front(), true,
                               &morph->normals, nullptr);
            if (const FbxNode* tangentsNode = FindChild(node, "Tangents");
                tangentsNode && !tangentsNode->props.empty())
                DecodeFbxArray(tangentsNode->props.front(), true,
                               &morph->tangents, nullptr);
            else if (const FbxNode* layer =
                         FindChild(node, "LayerElementTangent");
                     layer) {
                if (const FbxNode* arr = FindChild(*layer, "Tangents");
                    arr && !arr->props.empty())
                    DecodeFbxArray(arr->props.front(), true,
                                   &morph->tangents, nullptr);
            }
            for (const auto& prop : node.props) {
                std::string text;
                if (PropStringValue(prop, &text)) {
                    morph->shapeName = FbxStripAtNul(text);
                    break;
                }
            }
        };
        const auto properties70Value = [](const FbxNode& node,
                                          const std::string& propName,
                                          double* out) -> bool {
            const FbxNode* props70 = FindChild(node, "Properties70");
            if (!props70)
                return false;
            for (const auto& p : props70->children) {
                if (p.name != "P" || p.props.size() < 5)
                    continue;
                std::string pname;
                if (!PropStringValue(p.props[0], &pname) ||
                    pname != propName)
                    continue;
                std::vector<double> values;
                if (PropNumericValues(p.props[4], &values) &&
                    !values.empty() && std::isfinite(values[0])) {
                    *out = values[0];
                    return true;
                }
                return false;
            }
            return false;
        };
        for (const auto& child : objects->children) {
            int64_t nodeId = 0;
            bool haveId = false;
            for (const auto& prop : child.props) {
                if (PropInt64Value(prop, &nodeId)) { haveId = true; break; }
            }
            if (!haveId) continue;
            if (child.name == "Geometry") {
                geometryIds.insert(nodeId);
                bool isShapeGeometry = false;
                for (const auto& prop : child.props) {
                    std::string text;
                    if (PropStringValue(prop, &text) &&
                        FbxObjectTypeText(text) == "Shape") {
                        isShapeGeometry = true;
                        break;
                    }
                }
                if (isShapeGeometry) {
                    // Modern blend target: Geometry::Shape, OO-linked
                    // through its BlendShapeChannel to the mesh.
                    RawShape raw;
                    raw.id = nodeId;
                    shapePointsOf(child, &raw.morph);
                    raw.morph.shapeId = nodeId;
                    rawShapes.push_back(std::move(raw));
                    shapeIdSet.insert(nodeId);
                } else {
                    meshGeometryIds.insert(nodeId);
                    // Legacy (<=7100) blend shapes are Shape children
                    // of the mesh Geometry; each is its own channel
                    // whose current weight is the mesh property named
                    // after the shape.
                    for (const auto& sub : child.children) {
                        if (sub.name != "Shape")
                            continue;
                        RawShape raw;
                        raw.direct = true;
                        raw.directGeomId = nodeId;
                        shapePointsOf(sub, &raw.morph);
                        double meshWeight = 0.0;
                        raw.morph.weight =
                            properties70Value(child, raw.morph.shapeName,
                                              &meshWeight)
                                ? static_cast<float>(meshWeight / 100.0)
                                : 0.0f;
                        rawShapes.push_back(std::move(raw));
                    }
                }
            } else if (child.name == "Deformer") {
                bool isSkin = false;
                bool isCluster = false;
                bool isBlendShape = false;
                bool isBlendChannel = false;
                bool isShape = false;
                for (const auto& prop : child.props) {
                    std::string text;
                    if (PropStringValue(prop, &text)) {
                        const std::string stripped = FbxStripAtNul(text);
                        if (stripped == "Skin") isSkin = true;
                        if (stripped == "Cluster") isCluster = true;
                        // Blend subtypes live after the \x01 separator
                        // ("Name\0\x01BlendShapeChannel").
                        const std::string typeText =
                            FbxObjectTypeText(text);
                        if (typeText == "BlendShape") isBlendShape = true;
                        if (typeText == "BlendShapeChannel")
                            isBlendChannel = true;
                        if (typeText == "Shape") isShape = true;
                    }
                }
                if (isBlendShape) {
                    blendShapeIds.insert(nodeId);
                } else if (isBlendChannel) {
                    RawChannel channel;
                    channel.id = nodeId;
                    if (const FbxNode* fwNode =
                            FindChild(child, "FullWeights");
                        fwNode && !fwNode->props.empty())
                        DecodeFbxArray(fwNode->props.front(), true,
                                       &channel.fullWeights, nullptr);
                    double deformPercent = 0.0;
                    if (properties70Value(child, "DeformPercent",
                                          &deformPercent)) {
                        channel.defaultWeight =
                            static_cast<float>(deformPercent / 100.0);
                    } else if (const FbxNode* dpNode =
                                   FindChild(child, "DeformPercent");
                               dpNode) {
                        // Blender writes DeformPercent as a child
                        // field rather than a Properties70 entry.
                        for (const auto& prop : dpNode->props) {
                            std::vector<double> values;
                            if (PropNumericValues(prop, &values) &&
                                !values.empty() &&
                                std::isfinite(values[0])) {
                                channel.defaultWeight = static_cast<float>(
                                    values[0] / 100.0);
                                break;
                            }
                        }
                    }
                    channelsById[nodeId] = std::move(channel);
                    blendChannelIds.insert(nodeId);
                } else if (isShape) {
                    RawShape raw;
                    raw.id = nodeId;
                    shapePointsOf(child, &raw.morph);
                    raw.morph.shapeId = nodeId;
                    // Default weight from Properties70 "Weight" (percent).
                    double weight = 0.0;
                    if (properties70Value(child, "Weight", &weight))
                        raw.morph.weight =
                            static_cast<float>(weight / 100.0);
                    rawShapes.push_back(std::move(raw));
                    shapeIdSet.insert(nodeId);
                }
                if (isSkin) {
                    skinIds.insert(nodeId);
                } else if (isCluster) {
                    RawCluster raw;
                    raw.id = nodeId;
                    if (const FbxNode* idxNode = FindChild(child, "Indexes");
                        idxNode && !idxNode->props.empty())
                        DecodeFbxArray(idxNode->props.front(), false, nullptr,
                                       &raw.indexes);
                    if (const FbxNode* wNode = FindChild(child, "Weights");
                        wNode && !wNode->props.empty())
                        DecodeFbxArray(wNode->props.front(), true, &raw.weights,
                                       nullptr);
                    rawClusters.push_back(std::move(raw));
                    clusterIdSet.insert(nodeId);
                }
            }
        }
        std::unordered_map<int64_t, int64_t> geomBySkin;
        std::unordered_map<int64_t, int64_t> skinByCluster;
        for (const auto& [childId, parentId] : parentByChild) {
            if (geometryIds.count(childId) && skinIds.count(parentId))
                geomBySkin[parentId] = childId;
            if (geometryIds.count(parentId) && skinIds.count(childId))
                geomBySkin[childId] = parentId;
            if (clusterIdSet.count(childId) && skinIds.count(parentId))
                skinByCluster[childId] = parentId;
            if (clusterIdSet.count(parentId) && skinIds.count(childId))
                skinByCluster[parentId] = childId;
        }
        // Blend shapes resolve like clusters (undirected OO edges,
        // exporter direction varies): modern Shape OO Channel OO
        // BlendShape OO Mesh; Deformer Shape OO BlendShape OO Mesh.
        {
            std::unordered_map<int64_t, int64_t> geomByBlend;
            std::unordered_map<int64_t, int64_t> blendByChannel;
            std::unordered_map<int64_t, int64_t> channelByShape;
            std::unordered_map<int64_t, int64_t> blendByShape;
            for (const auto& [childId, parentId] : parentByChild) {
                if (meshGeometryIds.count(childId) &&
                    blendShapeIds.count(parentId))
                    geomByBlend[parentId] = childId;
                if (meshGeometryIds.count(parentId) &&
                    blendShapeIds.count(childId))
                    geomByBlend[childId] = parentId;
                if (blendChannelIds.count(childId) &&
                    blendShapeIds.count(parentId))
                    blendByChannel[childId] = parentId;
                if (blendChannelIds.count(parentId) &&
                    blendShapeIds.count(childId))
                    blendByChannel[parentId] = childId;
                if (shapeIdSet.count(childId) &&
                    blendChannelIds.count(parentId))
                    channelByShape[childId] = parentId;
                if (shapeIdSet.count(parentId) &&
                    blendChannelIds.count(childId))
                    channelByShape[parentId] = childId;
                if (shapeIdSet.count(childId) && blendShapeIds.count(parentId))
                    blendByShape[childId] = parentId;
                if (shapeIdSet.count(parentId) && blendShapeIds.count(childId))
                    blendByShape[parentId] = childId;
            }
            std::unordered_map<int64_t, size_t> channelShapeIndex;
            int64_t standaloneKey = 0;
            for (auto& raw : rawShapes) {
                if (raw.direct) {
                    raw.morph.hasChannel = false;
                    raw.morph.channelKey = --standaloneKey;
                    raw.morph.channelDefaultWeight = raw.morph.weight;
                    raw.morph.targetWeight = 1.0f;
                    shapesByGeom[raw.directGeomId].push_back(
                        std::move(raw.morph));
                    continue;
                }
                const auto channelIt = channelByShape.find(raw.id);
                if (channelIt != channelByShape.end()) {
                    const auto blendIt =
                        blendByChannel.find(channelIt->second);
                    if (blendIt == blendByChannel.end())
                        continue;
                    const auto geomIt = geomByBlend.find(blendIt->second);
                    if (geomIt == geomByBlend.end())
                        continue;
                    const RawChannel& channel =
                        channelsById[channelIt->second];
                    const size_t keyIndex =
                        channelShapeIndex[channelIt->second]++;
                    FbxShapeMorph& morph = raw.morph;
                    morph.hasChannel = true;
                    morph.channelId = channelIt->second;
                    morph.channelKey = channelIt->second;
                    morph.channelDefaultWeight = channel.defaultWeight;
                    morph.targetWeight =
                        keyIndex < channel.fullWeights.size()
                            ? static_cast<float>(
                                  channel.fullWeights[keyIndex] / 100.0)
                            : 1.0f;
                    shapesByGeom[geomIt->second].push_back(
                        std::move(morph));
                    continue;
                }
                const auto blendIt = blendByShape.find(raw.id);
                if (blendIt == blendByShape.end())
                    continue;
                const auto geomIt = geomByBlend.find(blendIt->second);
                if (geomIt == geomByBlend.end())
                    continue;
                raw.morph.hasChannel = false;
                raw.morph.channelKey = --standaloneKey;
                raw.morph.channelDefaultWeight = raw.morph.weight;
                raw.morph.targetWeight = 1.0f;
                shapesByGeom[geomIt->second].push_back(
                    std::move(raw.morph));
            }
        }
        std::unordered_map<int64_t, int64_t> boneModelByCluster;
        for (const auto& root : roots) {
            if (root.name != "Connections") continue;
            for (const auto& c : root.children) {
                if (c.name != "C" || c.props.size() < 4) continue;
                std::string kind;
                std::string propName;
                int64_t childId = 0;
                int64_t parentId = 0;
                if (PropStringValue(c.props[0], &kind) && kind == "OP" &&
                    PropInt64Value(c.props[1], &childId) &&
                    PropInt64Value(c.props[2], &parentId) &&
                    PropStringValue(c.props[3], &propName) &&
                    propName.find("TransformLink") != std::string::npos) {
                    if (clusterIdSet.count(childId))
                        boneModelByCluster[childId] = parentId;
                    else if (clusterIdSet.count(parentId))
                        boneModelByCluster[parentId] = childId;
                }
            }
        }
        std::unordered_map<int64_t, int> nextBoneBySkin;
        for (const auto& raw : rawClusters) {
            const auto skinIt = skinByCluster.find(raw.id);
            if (skinIt == skinByCluster.end()) continue;
            if (!boneModelByCluster.count(raw.id)) continue;
            const auto geomIt = geomBySkin.find(skinIt->second);
            if (geomIt == geomBySkin.end()) continue;
            FbxClusterSkin skin;
            skin.boneIndex = nextBoneBySkin[geomIt->second]++;
            skin.boneModelId = boneModelByCluster[raw.id];
            skin.indexes = raw.indexes;
            skin.weights = raw.weights;
            clustersByGeom[geomIt->second].push_back(std::move(skin));
        }
    }

    std::unordered_map<int64_t, int32_t> fileBoneIndexByModel;
    std::vector<FbxBakedMorph> bakedMorphs;
    size_t totalVertices = 0;
    std::vector<int64_t> geomIds;
    for (const auto& child : objects->children) {
        if (child.name != "Geometry") continue;
        int64_t geomId = 0;
        for (const auto& prop : child.props) {
            if (PropInt64Value(prop, &geomId)) break;
        }
        // Blend targets are not meshes; they ride along via their
        // channel (see shapesByGeom) instead of becoming primitives.
        bool isShapeGeometry = false;
        for (const auto& prop : child.props) {
            std::string text;
            if (PropStringValue(prop, &text) &&
                FbxObjectTypeText(text) == "Shape") {
                isShapeGeometry = true;
                break;
            }
        }
        if (isShapeGeometry) continue;
        const float* modelMatrix = nullptr;
        std::array<float, 16> world{};
        const auto modelIt = parentByChild.find(geomId);
        if (modelIt != parentByChild.end() &&
            localByModel.count(modelIt->second)) {
            std::unordered_set<int64_t> visiting;
            if (!solveWorld(modelIt->second, visiting, &world)) {
                FailWith(&result, kCodeFbxStructure, child.name,
                         "model connection cycle");
                return result;
            }
            modelMatrix = world.data();
        }
        // S2: the first skinned geometry defines the file's skeleton in
        // baked (geometry-world) space: bindWorld = G^-1 * BoneWorld,
        // inverseBind = inverse(bindWorld). Later skins keep their S1
        // weights with geometry-local indices (documented limitation).
        if (result.mesh.bones.empty()) {
            const auto boneClustersIt = clustersByGeom.find(geomId);
            if (boneClustersIt != clustersByGeom.end() &&
                !boneClustersIt->second.empty()) {
                std::array<float, 16> geomWorld{};
                MatIdentity(geomWorld.data());
                if (modelMatrix)
                    std::memcpy(geomWorld.data(), modelMatrix,
                                sizeof(float) * 16);
                const glm::mat4 geomWorldGlm =
                    glm::make_mat4(geomWorld.data());
                glm::mat4 geomInverse{};
                bool geomInverseOk = true;
                try {
                    geomInverse = glm::inverse(geomWorldGlm);
                } catch (...) {
                    geomInverseOk = false;
                }
                if (geomInverseOk) {
                    std::unordered_map<int64_t, int32_t> boneIndexByModel;
                    for (const auto& cluster : boneClustersIt->second) {
                        boneIndexByModel[cluster.boneModelId] =
                            cluster.boneIndex;
                        fileBoneIndexByModel[cluster.boneModelId] =
                            cluster.boneIndex;
                    }
                    for (const auto& cluster : boneClustersIt->second) {
                        std::array<float, 16> boneWorldArr{};
                        std::unordered_set<int64_t> visiting;
                        if (!solveWorld(cluster.boneModelId, visiting,
                                        &boneWorldArr)) {
                            FailWith(&result, kCodeFbxStructure, child.name,
                                     "bone model connection cycle");
                            return result;
                        }
                        const glm::mat4 boneWorldGlm =
                            glm::make_mat4(boneWorldArr.data());
                        const glm::mat4 bindWorld =
                            geomInverse * boneWorldGlm;
                        const glm::mat4 inverseBind = glm::inverse(bindWorld);
                        BoneIR bone;
                        const auto nameIt =
                            modelNames.find(cluster.boneModelId);
                        bone.name = nameIt != modelNames.end() &&
                                            !nameIt->second.empty()
                                        ? nameIt->second
                                        : "bone" + std::to_string(
                                                       cluster.boneIndex);
                        int32_t parent = -1;
                        {
                            std::unordered_set<int64_t> seen;
                            int64_t cursor = cluster.boneModelId;
                            while (true) {
                                const auto parentIt =
                                    parentByChild.find(cursor);
                                if (parentIt == parentByChild.end() ||
                                    !seen.insert(parentIt->second).second)
                                    break;
                                const auto found =
                                    boneIndexByModel.find(parentIt->second);
                                if (found != boneIndexByModel.end()) {
                                    parent = found->second;
                                    break;
                                }
                                cursor = parentIt->second;
                            }
                        }
                        bone.parent = parent;
                        std::memcpy(bone.bindWorld, glm::value_ptr(bindWorld),
                                    sizeof(float) * 16);
                        std::memcpy(bone.inverseBind,
                                    glm::value_ptr(inverseBind),
                                    sizeof(float) * 16);
                        result.mesh.bones.push_back(std::move(bone));
                    }
                    // Evaluator-space adjustment: the pose evaluator's
                    // root local is the root bone model's own Lcl
                    // transform, excluding ancestors above it. Fold that
                    // ancestor world (expressed in baked space) out of
                    // every bone's bindWorld so bind pose stays exact
                    // under a transformed armature parent. Identity
                    // ancestors are a no-op.
                    {
                        const size_t bonesBase =
                            result.mesh.bones.size() -
                            boneClustersIt->second.size();
                        std::unordered_map<int32_t, glm::mat4> adjustByRoot;
                        for (size_t bi = 0;
                             bi < boneClustersIt->second.size(); ++bi) {
                            int32_t root = static_cast<int32_t>(bi);
                            std::unordered_set<int32_t> seen;
                            while (result.mesh.bones[bonesBase +
                                                    static_cast<size_t>(root)]
                                      .parent >= 0 &&
                                   seen.insert(root).second) {
                                root = result.mesh.bones[bonesBase +
                                                         static_cast<size_t>(root)]
                                           .parent;
                            }
                            auto adjIt = adjustByRoot.find(root);
                            if (adjIt == adjustByRoot.end()) {
                                glm::mat4 adjustment(1.0f);
                                const int64_t rootModel =
                                    boneClustersIt->second
                                        [static_cast<size_t>(root)]
                                            .boneModelId;
                                const auto pit =
                                    parentByChild.find(rootModel);
                                if (pit != parentByChild.end() &&
                                    pit->second != rootModel) {
                                    std::array<float, 16> parentWorld{};
                                    MatIdentity(parentWorld.data());
                                    std::unordered_set<int64_t> visiting;
                                    if (solveWorld(pit->second, visiting,
                                                   &parentWorld)) {
                                        const glm::mat4 aBaked =
                                            geomInverse *
                                            glm::make_mat4(parentWorld.data());
                                        if (std::abs(glm::determinant(aBaked)) >
                                            1e-12f)
                                            adjustment = glm::inverse(aBaked);
                                    }
                                }
                                adjIt = adjustByRoot.emplace(root, adjustment)
                                            .first;
                            }
                            BoneIR& bone =
                                result.mesh.bones[bonesBase + bi];
                            const glm::mat4 adjusted =
                                adjIt->second *
                                glm::make_mat4(bone.bindWorld);
                            const glm::mat4 invAdjusted =
                                glm::inverse(adjusted);
                            bool finite = true;
                            const float* adjElems = glm::value_ptr(adjusted);
                            for (int k = 0; k < 16; ++k)
                                finite = finite && std::isfinite(adjElems[k]);
                            if (finite) {
                                std::memcpy(bone.bindWorld,
                                            glm::value_ptr(adjusted),
                                            sizeof(float) * 16);
                                std::memcpy(bone.inverseBind,
                                            glm::value_ptr(invAdjusted),
                                            sizeof(float) * 16);
                            }
                        }
                    }
                }
            }
        }
        const auto clustersIt = clustersByGeom.find(geomId);
        const std::vector<FbxClusterSkin>* geomClusters =
            clustersIt != clustersByGeom.end() && !clustersIt->second.empty()
                ? &clustersIt->second
                : nullptr;
        const auto shapesIt = shapesByGeom.find(geomId);
        const std::vector<FbxShapeMorph>* geomShapes =
            shapesIt != shapesByGeom.end() && !shapesIt->second.empty()
                ? &shapesIt->second
                : nullptr;
        if (!ProcessGeometry(child, &result.mesh, &result, &totalVertices,
                             &geomId, modelMatrix, geomClusters, geomShapes,
                             &bakedMorphs))
            return result;
        geomIds.push_back(geomId);
    }
    // Align baked shape deltas to the global deduped vertex list;
    // default weights are the channel-effective weights at each
    // channel's DeformPercent (standalone shapes: their own weight).
    {
        std::vector<float> defaultWeights(bakedMorphs.size(), 0.0f);
        std::map<int64_t, std::vector<size_t>> byChannelKey;
        for (size_t i = 0; i < bakedMorphs.size(); ++i)
            byChannelKey[bakedMorphs[i].channelKey].push_back(i);
        for (const auto& [key, indices] : byChannelKey) {
            (void)key;
            std::vector<float> targetWeights;
            targetWeights.reserve(indices.size());
            for (size_t i : indices)
                targetWeights.push_back(bakedMorphs[i].targetWeight);
            const std::vector<float> effective = FbxBlendEffectiveWeights(
                targetWeights,
                static_cast<double>(bakedMorphs[indices[0]].weight));
            for (size_t k = 0; k < indices.size(); ++k)
                defaultWeights[indices[k]] = effective[k];
        }
        for (size_t bi = 0; bi < bakedMorphs.size(); ++bi) {
            auto& baked = bakedMorphs[bi];
            MorphTargetIR target;
            target.positionDeltas.assign(result.mesh.vertices.size(),
                                         {0.0f, 0.0f, 0.0f});
            for (size_t i = 0; i < baked.vertexControl.size(); ++i) {
                const int64_t cp = baked.vertexControl[i];
                const uint32_t vi =
                    baked.firstVertex + static_cast<uint32_t>(i);
                if (cp >= 0 &&
                    static_cast<size_t>(cp) <
                        baked.controlDeltas.size() &&
                    vi < target.positionDeltas.size())
                    target.positionDeltas[vi] =
                        baked.controlDeltas[static_cast<size_t>(cp)];
            }
            if (!baked.vertexNormalDeltas.empty()) {
                target.normalDeltas.assign(result.mesh.vertices.size(),
                                           {0.0f, 0.0f, 0.0f});
                for (size_t i = 0; i < baked.vertexNormalDeltas.size();
                     ++i) {
                    const uint32_t vi =
                        baked.firstVertex + static_cast<uint32_t>(i);
                    if (vi < target.normalDeltas.size())
                        target.normalDeltas[vi] =
                            baked.vertexNormalDeltas[i];
                }
            }
            if (!baked.vertexTangentDeltas.empty()) {
                target.tangentDeltas.assign(result.mesh.vertices.size(),
                                            {0.0f, 0.0f, 0.0f});
                for (size_t i = 0; i < baked.vertexTangentDeltas.size();
                     ++i) {
                    const uint32_t vi =
                        baked.firstVertex + static_cast<uint32_t>(i);
                    if (vi < target.tangentDeltas.size())
                        target.tangentDeltas[vi] =
                            baked.vertexTangentDeltas[i];
                }
            }
            result.mesh.morphTargets.push_back(std::move(target));
            result.mesh.morphDefaultWeights.push_back(defaultWeights[bi]);
        }
    }
    AssignFbxMaterials(roots, geomIds, &result.mesh, materialInfos, &result);

    // S4: FBX animation stacks -> clips for the skeleton's bone models.
    // Curve times are FBX ticks (46186158000 per second); per-axis curves
    // are resampled onto the union of their key times (linear).
    if (!result.mesh.bones.empty() || !bakedMorphs.empty()) {
        std::unordered_map<int64_t, const FbxNode*> nodeById;
        for (const auto& child : objects->children) {
            for (const auto& prop : child.props) {
                int64_t id = 0;
                if (PropInt64Value(prop, &id)) {
                    nodeById[id] = &child;
                    break;
                }
            }
        }
        std::unordered_map<int64_t, std::vector<int64_t>> ooAdjacent;
        for (const auto& [childId, parentId] : parentByChild) {
            ooAdjacent[childId].push_back(parentId);
            ooAdjacent[parentId].push_back(childId);
        }
        struct OpLink {
            int64_t child = 0;
            int64_t parent = 0;
            std::string prop;
        };
        std::vector<OpLink> opLinks;
        for (const auto& root : roots) {
            if (root.name != "Connections") continue;
            for (const auto& c : root.children) {
                if (c.name != "C" || c.props.size() < 4) continue;
                std::string kind;
                std::string propName;
                int64_t childId = 0;
                int64_t parentId = 0;
                if (PropStringValue(c.props[0], &kind) && kind == "OP" &&
                    PropInt64Value(c.props[1], &childId) &&
                    PropInt64Value(c.props[2], &parentId) &&
                    PropStringValue(c.props[3], &propName))
                    opLinks.push_back({childId, parentId, propName});
            }
        }
        const std::unordered_map<int64_t, int32_t>& fileBoneByModel =
            fileBoneIndexByModel;
        constexpr double kTicksPerSecond = 46186158000.0;
        struct AxisCurve {
            std::vector<double> times;
            std::vector<double> values;
            // Optional FBX tangents (slopes, value/second), sized like
            // times when present; empty = linear between keys.
            std::vector<double> tangentIn;
            std::vector<double> tangentOut;
            // Optional per-key outgoing interpolation modes from
            // KeyInterpValues (0=constant, 1=linear, 2=cubic), sized
            // like times when present; empty = legacy default.
            std::vector<int64_t> interpModes;
            // Optional per-key tangent mode bitflags from
            // KeyTangentMode (FBX ETangentMode), sized like times when
            // present; empty = stored tangents used as-is.
            std::vector<int64_t> tangentModes;
            // Optional Bezier tangent weights (fractions of the segment,
            // default 1/3) from packed KeyAttrDataFloat entries, sized
            // like times when any key is weighted; empty = unweighted.
            std::vector<double> weightIn;
            std::vector<double> weightOut;
            // Optional FBX extrapolation (ufbx ufbx_extrapolation_mode):
            // 0=constant, 1=repeat, 2=mirror, 3=slope, 4=repeat-relative.
            // Negative repeat count means infinite repetition.
            int32_t preExtrapolation = 0;
            int32_t postExtrapolation = 0;
            int32_t preRepeatCount = -1;
            int32_t postRepeatCount = -1;
        };
        // Bind-local TRS per bone: fallback for axes a stack never
        // animates (resampled keys must not zero a bind offset).
        struct BindLocalTrs {
            float pos[3] = {0, 0, 0};
            float rotDeg[3] = {0, 0, 0};
            float scale[3] = {1, 1, 1};
        };
        std::vector<BindLocalTrs> bindLocals(result.mesh.bones.size());
        for (size_t bi = 0; bi < result.mesh.bones.size(); ++bi) {
            const BoneIR& bone = result.mesh.bones[bi];
            glm::mat4 local = glm::make_mat4(bone.bindWorld);
            if (bone.parent >= 0 &&
                bone.parent < static_cast<int32_t>(result.mesh.bones.size()) &&
                bone.parent != static_cast<int32_t>(bi)) {
                const glm::mat4 parentBind = glm::make_mat4(
                    result.mesh.bones[static_cast<size_t>(bone.parent)]
                        .bindWorld);
                if (std::abs(glm::determinant(parentBind)) > 1e-12f)
                    local = glm::inverse(parentBind) * local;
            }
            BindLocalTrs& out = bindLocals[bi];
            out.pos[0] = local[3][0];
            out.pos[1] = local[3][1];
            out.pos[2] = local[3][2];
            out.scale[0] = glm::length(glm::vec3(local[0]));
            out.scale[1] = glm::length(glm::vec3(local[1]));
            out.scale[2] = glm::length(glm::vec3(local[2]));
            glm::vec3 c0 = local[0];
            if (glm::determinant(glm::mat3(local[0], local[1], local[2])) <
                0.0f) {
                out.scale[0] = -out.scale[0];
                c0 = -c0;
            }
            const auto unit = [](const glm::vec3& v, float len) {
                return len > 1e-12f ? v / len : glm::vec3(0.0f);
            };
            const glm::mat3 m(unit(c0, std::abs(out.scale[0])),
                              unit(glm::vec3(local[1]),
                                   std::abs(out.scale[1])),
                              unit(glm::vec3(local[2]),
                                   std::abs(out.scale[2])));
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
            out.rotDeg[0] = rx * kRadToDeg;
            out.rotDeg[1] = ry * kRadToDeg;
            out.rotDeg[2] = rz * kRadToDeg;
        }
        // Blend-shape animation sources: modern channels animate via
        // OP "DeformPercent" on the BlendShapeChannel; standalone
        // (legacy) shapes via OP named after the shape on the mesh
        // geometry. Target indexes are the baked morph order.
        std::unordered_set<int64_t> morphChannelIds;
        std::unordered_map<std::string, int32_t> legacyMorphTargets;
        for (size_t i = 0; i < bakedMorphs.size(); ++i) {
            const FbxBakedMorph& baked = bakedMorphs[i];
            if (baked.hasChannel) {
                morphChannelIds.insert(baked.channelId);
            } else if (!baked.shapeName.empty()) {
                std::string key = std::to_string(baked.geomId);
                key.push_back('\0');
                key += baked.shapeName;
                legacyMorphTargets[key] = static_cast<int32_t>(i);
            }
        }
        int stackOrdinal = 0;
        for (const auto& stackNode : objects->children) {
            if (stackNode.name != "AnimationStack") continue;
            int64_t stackId = 0;
            bool haveStack = false;
            for (const auto& prop : stackNode.props) {
                if (PropInt64Value(prop, &stackId)) { haveStack = true; break; }
            }
            if (!haveStack) continue;
            AnimationClipIR clip;
            {
                std::string name;
                for (const auto& prop : stackNode.props) {
                    if (PropStringValue(prop, &name)) {
                        name = FbxStripAtNul(name);
                        break;
                    }
                }
                clip.name = name.empty()
                                ? "Take" + std::to_string(stackOrdinal)
                                : name;
            }
            ++stackOrdinal;
            // (bone, channel) -> axis -> curve
            std::map<std::pair<int32_t, std::string>,
                     std::array<AxisCurve, 3>>
                channels;
            // Morph weight curves: channel id -> DeformPercent curve,
            // and standalone target index -> its weight curve.
            std::map<int64_t, AxisCurve> morphChannelCurves;
            std::map<int32_t, AxisCurve> morphTargetCurves;
            const auto stackLayers = ooAdjacent[stackId];
            for (int64_t layerId : stackLayers) {
                const auto layerIt = nodeById.find(layerId);
                if (layerIt == nodeById.end() ||
                    layerIt->second->name != "AnimationLayer")
                    continue;
                for (int64_t curveNodeId : ooAdjacent[layerId]) {
                    const auto cnIt = nodeById.find(curveNodeId);
                    if (cnIt == nodeById.end() ||
                        cnIt->second->name != "AnimationCurveNode")
                        continue;
                    // Model links for this curve node.
                    struct ModelLink { int32_t bone; std::string channel; };
                    std::vector<ModelLink> modelLinks;
                    for (const auto& link : opLinks) {
                        int64_t modelId = 0;
                        if (link.child == curveNodeId)
                            modelId = link.parent;
                        else if (link.parent == curveNodeId)
                            modelId = link.child;
                        else
                            continue;
                        std::string channel;
                        if (link.prop == "Lcl Translation")
                            channel = "position";
                        else if (link.prop == "Lcl Rotation")
                            channel = "rotation";
                        else if (link.prop == "Lcl Scaling")
                            channel = "scale";
                        else
                            continue;
                        const auto boneIt = fileBoneByModel.find(modelId);
                        if (boneIt != fileBoneByModel.end())
                            modelLinks.push_back({boneIt->second, channel});
                    }
                    // Morph links for this curve node: a channel
                    // DeformPercent curve, or a legacy standalone
                    // shape weight curve targeted at the geometry.
                    struct MorphLink {
                        bool legacy = false;
                        int64_t channelId = 0;
                        int32_t target = -1;
                    };
                    std::vector<MorphLink> morphLinks;
                    for (const auto& link : opLinks) {
                        int64_t otherId = 0;
                        if (link.child == curveNodeId)
                            otherId = link.parent;
                        else if (link.parent == curveNodeId)
                            otherId = link.child;
                        else
                            continue;
                        if (link.prop == "DeformPercent" &&
                            morphChannelIds.count(otherId)) {
                            morphLinks.push_back({false, otherId, -1});
                            continue;
                        }
                        std::string key = std::to_string(otherId);
                        key.push_back('\0');
                        key += link.prop;
                        const auto legacyIt =
                            legacyMorphTargets.find(key);
                        if (legacyIt != legacyMorphTargets.end())
                            morphLinks.push_back(
                                {true, 0, legacyIt->second});
                    }
                    if (modelLinks.empty() && morphLinks.empty())
                        continue;
                    for (const auto& curveChild : cnIt->second->children) {
                        if (curveChild.name != "AnimationCurve") continue;
                        int64_t curveId = 0;
                        for (const auto& prop : curveChild.props) {
                            if (PropInt64Value(prop, &curveId)) break;
                        }
                        int axis = -1;
                        for (const auto& link : opLinks) {
                            const bool touches =
                                (link.child == curveId &&
                                 link.parent == curveNodeId) ||
                                (link.parent == curveId &&
                                 link.child == curveNodeId);
                            if (!touches || link.prop.empty()) continue;
                            const char last = link.prop.back();
                            if (last == 'X') axis = 0;
                            else if (last == 'Y') axis = 1;
                            else if (last == 'Z') axis = 2;
                            if (axis >= 0) break;
                        }
                        if (axis < 0) {
                            std::string curveName;
                            for (const auto& prop : curveChild.props) {
                                if (PropStringValue(prop, &curveName)) {
                                    curveName = FbxStripAtNul(curveName);
                                    break;
                                }
                            }
                            if (curveName == "X") axis = 0;
                            else if (curveName == "Y") axis = 1;
                            else if (curveName == "Z") axis = 2;
                        }
                        // Morph weight curves are scalar ("d" link);
                        // they carry no X/Y/Z axis.
                        const bool morphScalar =
                            axis < 0 && !morphLinks.empty();
                        if (axis < 0 && !morphScalar) continue;
                        std::vector<int64_t> ticks;
                        std::vector<double> values;
                        if (const FbxNode* timesNode =
                                FindChild(curveChild, "KeyTimeValues");
                            timesNode && !timesNode->props.empty())
                            DecodeFbxArray(timesNode->props.front(), false,
                                           nullptr, &ticks);
                        if (const FbxNode* valuesNode =
                                FindChild(curveChild, "KeyValueFloat");
                            valuesNode && !valuesNode->props.empty())
                            DecodeFbxArray(valuesNode->props.front(), true,
                                           &values, nullptr);
                        // A keyless curve evaluates to its Default
                        // property: synthesize a single key at t=0 so
                        // the constant survives baking (bone and morph
                        // curves share this path).
                        if (ticks.empty() && values.empty()) {
                            if (const FbxNode* defNode =
                                    FindChild(curveChild, "Default");
                                defNode && !defNode->props.empty()) {
                                std::vector<double> nums;
                                if (PropNumericValues(
                                        defNode->props.front(), &nums) &&
                                    !nums.empty()) {
                                    ticks.push_back(0);
                                    values.push_back(nums[0]);
                                }
                            }
                        }
                        if (ticks.empty() || ticks.size() != values.size())
                            continue;
                        AxisCurve axisCurve;
                        axisCurve.times.reserve(ticks.size());
                        for (int64_t tick : ticks)
                            axisCurve.times.push_back(
                                static_cast<double>(tick) / kTicksPerSecond);
                        axisCurve.values = values;
                        {
                            // Pre/Post-Extrapolation children (ufbx
                            // ufbxi_read_extrapolation): Type char code
                            // ('C' constant, 'R' repeat, 'M' mirror,
                            // 'K' slope, 'A' repeat-relative) plus an
                            // optional Repetition count (negative =
                            // infinite). Accept int code or 1-char
                            // string (binary vs ASCII storage).
                            const auto readExtrapolation =
                                [&](const char* nodeName, int32_t* mode,
                                    int32_t* repetitions) {
                                    const FbxNode* extNode =
                                        FindChild(curveChild, nodeName);
                                    if (!extNode) return;
                                    if (const FbxNode* typeNode =
                                            FindChild(*extNode, "Type");
                                        typeNode &&
                                        !typeNode->props.empty()) {
                                        int64_t code = 0;
                                        std::string text;
                                        char ch = 0;
                                        if (PropInt64Value(
                                                typeNode->props.front(),
                                                &code))
                                            ch = static_cast<char>(code);
                                        else if (PropStringValue(
                                                     typeNode->props
                                                         .front(),
                                                     &text) &&
                                                 !text.empty())
                                            ch = text[0];
                                        switch (ch) {
                                            case 'R': *mode = 1; break;
                                            case 'M': *mode = 2; break;
                                            case 'K': *mode = 3; break;
                                            case 'A': *mode = 4; break;
                                            default: *mode = 0; break;
                                        }
                                    }
                                    if (const FbxNode* repNode =
                                            FindChild(*extNode,
                                                      "Repetition");
                                        repNode &&
                                        !repNode->props.empty()) {
                                        int64_t count = -1;
                                        if (PropInt64Value(
                                                repNode->props.front(),
                                                &count))
                                            *repetitions =
                                                count < 0
                                                    ? -1
                                                    : static_cast<int32_t>(
                                                          count);
                                    }
                                };
                            readExtrapolation("Pre-Extrapolation",
                                              &axisCurve.preExtrapolation,
                                              &axisCurve.preRepeatCount);
                            readExtrapolation("Post-Extrapolation",
                                              &axisCurve.postExtrapolation,
                                              &axisCurve.postRepeatCount);
                        }
                        {
                            // Real binary/ascii FBX curves store key
                            // attributes run-length encoded:
                            // KeyAttrFlags + KeyAttrDataFloat (4 floats
                            // per entry: right slope, next-left slope,
                            // packed weights/velocities, spare) +
                            // KeyAttrRefCount. Prefer them when valid;
                            // fall back to KeyTangentIn/Out arrays.
                            std::vector<int64_t> attrFlags;
                            std::vector<double> attrData;
                            std::vector<int64_t> attrRefs;
                            if (const FbxNode* flagsNode =
                                    FindChild(curveChild, "KeyAttrFlags");
                                flagsNode && !flagsNode->props.empty())
                                DecodeFbxArray(flagsNode->props.front(),
                                               false, nullptr, &attrFlags);
                            if (const FbxNode* dataNode =
                                    FindChild(curveChild,
                                              "KeyAttrDataFloat");
                                dataNode && !dataNode->props.empty()) {
                                DecodeFbxArray(dataNode->props.front(),
                                               true, &attrData, nullptr);
                                if (attrData.empty()) {
                                    // ASCII FBX >= 7200 stores these
                                    // floats as int bit patterns.
                                    std::vector<int64_t> rawData;
                                    if (DecodeFbxArray(
                                            dataNode->props.front(), false,
                                            nullptr, &rawData)) {
                                        for (int64_t raw : rawData) {
                                            const uint32_t bits =
                                                static_cast<uint32_t>(raw);
                                            float value = 0.0f;
                                            std::memcpy(&value, &bits,
                                                        sizeof(value));
                                            attrData.push_back(
                                                static_cast<double>(value));
                                        }
                                    }
                                }
                            }
                            if (const FbxNode* refsNode =
                                    FindChild(curveChild,
                                              "KeyAttrRefCount");
                                refsNode && !refsNode->props.empty())
                                DecodeFbxArray(refsNode->props.front(),
                                               false, nullptr, &attrRefs);
                            int64_t totalRefs = 0;
                            bool refsSane = !attrRefs.empty();
                            for (int64_t r : attrRefs) {
                                refsSane = refsSane && r > 0;
                                totalRefs += r;
                            }
                            const bool keyAttrOk =
                                refsSane &&
                                attrFlags.size() == attrRefs.size() &&
                                attrData.size() == attrRefs.size() * 4 &&
                                totalRefs ==
                                    static_cast<int64_t>(ticks.size());
                            if (keyAttrOk) {
                                const size_t count = ticks.size();
                                axisCurve.tangentIn.assign(count, 0.0);
                                axisCurve.tangentOut.assign(count, 0.0);
                                axisCurve.weightIn.assign(count, 1.0 / 3.0);
                                axisCurve.weightOut.assign(count,
                                                           1.0 / 3.0);
                                axisCurve.interpModes.assign(
                                    count, 1);
                                axisCurve.tangentModes.assign(count, 0);
                                bool anyWeighted = false;
                                size_t entry = 0;
                                int64_t refsLeft = attrRefs[0];
                                double prevNextLeftSlope = 0.0;
                                double prevNextLeftWeight = 1.0 / 3.0;
                                for (size_t i = 0; i < count; ++i) {
                                    const uint32_t flags =
                                        static_cast<uint32_t>(
                                            attrFlags[entry]);
                                    const float a0 = static_cast<float>(
                                        attrData[entry * 4]);
                                    const float a1 = static_cast<float>(
                                        attrData[entry * 4 + 1]);
                                    const float a2 = static_cast<float>(
                                        attrData[entry * 4 + 2]);
                                    int64_t mode = 1;
                                    if ((flags & 0x2u) != 0)
                                        mode = (flags & 0x100u) != 0 ? 3 : 0;
                                    else if ((flags & 0x8u) != 0)
                                        mode = 2;
                                    axisCurve.interpModes[i] = mode;
                                    axisCurve.tangentModes[i] =
                                        static_cast<int64_t>(flags);
                                    uint32_t packedWeights = 0;
                                    std::memcpy(&packedWeights, &a2,
                                                sizeof(packedWeights));
                                    const double weightRight =
                                        (flags & 0x1000000u) != 0
                                            ? (packedWeights & 0xffffu) *
                                                  0.0001
                                            : 1.0 / 3.0;
                                    const double weightNextLeft =
                                        (flags & 0x2000000u) != 0
                                            ? ((packedWeights >> 16) &
                                               0xffffu) *
                                                  0.0001
                                            : 1.0 / 3.0;
                                    anyWeighted = anyWeighted ||
                                                  (flags & 0x3000000u) != 0;
                                    axisCurve.weightOut[i] = weightRight;
                                    if (i > 0)
                                        axisCurve.weightIn[i] =
                                            prevNextLeftWeight;
                                    double slopeIn =
                                        i > 0 ? prevNextLeftSlope : 0.0;
                                    double slopeOut = a0;
                                    bool solvedTcb = false;
                                    if (mode == 2 &&
                                        (flags & 0x200u) != 0) {
                                        solvedTcb = true;
                                        // TCB: attr[0..2] are tension,
                                        // continuity, bias; solve slopes
                                        // from neighbor value slopes
                                        // (ufbx ufbxi_solve_tcb).
                                        double slopeLeft = 0.0;
                                        double slopeRight = 0.0;
                                        bool edge = false;
                                        if (i > 0 &&
                                            axisCurve.times[i] >
                                                axisCurve.times[i - 1])
                                            slopeLeft =
                                                (values[i] - values[i - 1]) /
                                                (axisCurve.times[i] -
                                                 axisCurve.times[i - 1]);
                                        else
                                            edge = true;
                                        if (i + 1 < count &&
                                            axisCurve.times[i + 1] >
                                                axisCurve.times[i])
                                            slopeRight =
                                                (values[i + 1] - values[i]) /
                                                (axisCurve.times[i + 1] -
                                                 axisCurve.times[i]);
                                        else
                                            edge = true;
                                        const double factor =
                                            edge ? 1.0 : 0.5;
                                        const double tension = a0;
                                        const double continuity =
                                            static_cast<float>(
                                                attrData[entry * 4 + 1]);
                                        const double bias = a2;
                                        slopeIn =
                                            factor *
                                            ((1.0 - tension) *
                                                 (1.0 + bias) *
                                                 (1.0 - continuity) *
                                                 slopeLeft +
                                             (1.0 - tension) *
                                                 (1.0 - bias) *
                                                 (1.0 + continuity) *
                                                 slopeRight);
                                        slopeOut =
                                            factor *
                                            ((1.0 - tension) *
                                                 (1.0 + bias) *
                                                 (1.0 + continuity) *
                                                 slopeLeft +
                                             (1.0 - tension) *
                                                 (1.0 - bias) *
                                                 (1.0 - continuity) *
                                                 slopeRight);
                                    }
                                    axisCurve.tangentIn[i] = slopeIn;
                                    axisCurve.tangentOut[i] = slopeOut;
                                    // TCB entries store tension/
                                    // continuity/bias in attr[0..2] and
                                    // constant entries carry no slopes:
                                    // neither defines the next key's left
                                    // slope/weight (ufbx zeroes both).
                                    const bool discardNext =
                                        solvedTcb || mode == 0 || mode == 3;
                                    prevNextLeftSlope =
                                        discardNext ? 0.0 : a1;
                                    prevNextLeftWeight =
                                        discardNext ? 1.0 / 3.0
                                                    : weightNextLeft;
                                    if (--refsLeft == 0 &&
                                        entry + 1 < attrRefs.size()) {
                                        ++entry;
                                        refsLeft = attrRefs[entry];
                                    }
                                }
                                if (!anyWeighted) {
                                    axisCurve.weightIn.clear();
                                    axisCurve.weightOut.clear();
                                }
                            } else {
                                std::vector<double> tanIn, tanOut;
                                if (const FbxNode* tanInNode =
                                        FindChild(curveChild,
                                                  "KeyTangentIn");
                                    tanInNode && !tanInNode->props.empty())
                                    DecodeFbxArray(
                                        tanInNode->props.front(), true,
                                        &tanIn, nullptr);
                                if (const FbxNode* tanOutNode =
                                        FindChild(curveChild,
                                                  "KeyTangentOut");
                                    tanOutNode && !tanOutNode->props.empty())
                                    DecodeFbxArray(
                                        tanOutNode->props.front(), true,
                                        &tanOut, nullptr);
                                if (tanIn.size() == ticks.size() &&
                                    tanOut.size() == ticks.size()) {
                                    axisCurve.tangentIn =
                                        std::move(tanIn);
                                    axisCurve.tangentOut =
                                        std::move(tanOut);
                                }
                                std::vector<int64_t> modes;
                                if (const FbxNode* modesNode =
                                        FindChild(curveChild,
                                                  "KeyInterpValues");
                                    modesNode && !modesNode->props.empty())
                                    DecodeFbxArray(
                                        modesNode->props.front(), false,
                                        nullptr, &modes);
                                if (modes.size() == ticks.size())
                                    axisCurve.interpModes =
                                        std::move(modes);
                                std::vector<int64_t> tangentModes;
                                if (const FbxNode* tmNode =
                                        FindChild(curveChild,
                                                  "KeyTangentMode");
                                    tmNode && !tmNode->props.empty())
                                    DecodeFbxArray(tmNode->props.front(),
                                                   false, nullptr,
                                                   &tangentModes);
                                if (tangentModes.size() == ticks.size())
                                    axisCurve.tangentModes =
                                        std::move(tangentModes);
                            }
                        }
                        if (axis >= 0) {
                            for (const auto& modelLink : modelLinks) {
                                channels[{modelLink.bone, modelLink.channel}]
                                        [static_cast<size_t>(axis)] =
                                    axisCurve;
                            }
                        }
                        if (morphScalar) {
                            for (const auto& morphLink : morphLinks) {
                                if (morphLink.legacy)
                                    morphTargetCurves[morphLink.target] =
                                        axisCurve;
                                else
                                    morphChannelCurves[morphLink.channelId] =
                                        axisCurve;
                            }
                        }
                    }
                }
            }
            // In-range evaluation only; the exact end times clamp to
            // the end values.
            const auto sampleInRange = [](const AxisCurve& curve,
                                          double t) {
                if (t <= curve.times.front()) return curve.values.front();
                if (t >= curve.times.back()) return curve.values.back();
                const size_t hi = static_cast<size_t>(
                    std::upper_bound(curve.times.begin(), curve.times.end(), t) -
                    curve.times.begin());
                const double t0 = curve.times[hi - 1];
                const double t1 = curve.times[hi];
                const double alpha = (t1 > t0) ? (t - t0) / (t1 - t0) : 0.0;
                const size_t seg = hi - 1;
                const int64_t mode =
                    seg < curve.interpModes.size() ? curve.interpModes[seg]
                                                   : -1;
                // Exactly on a key the value is that key's own, even for
                // constant-next whose open segment holds the next value.
                if (alpha == 0.0)
                    return curve.values[seg];
                if (mode == 0)
                    return curve.values[hi - 1];
                if (mode == 3) // constant-next (KeyAttrFlags 0x2|0x100)
                    return curve.values[hi];
                const bool hasTangents =
                    curve.tangentIn.size() == curve.times.size() &&
                    curve.tangentOut.size() == curve.times.size();
                if (hasTangents && mode != 1) {
                    // Cubic Hermite with FBX tangents as slopes (value/s):
                    // segment tangents scale by dt like glTF tangents,
                    // unless the key's tangent mode is time-independent
                    // (0x2000). GenericClamp (0x1000) flattens a slope
                    // whose neighbor key carries the same value.
                    const double dt = t1 - t0;
                    if (dt <= 0.0) return curve.values[hi - 1];
                    const auto modeAt = [&](size_t ki) -> int64_t {
                        return ki < curve.tangentModes.size()
                                   ? curve.tangentModes[ki]
                                   : 0;
                    };
                    double mOut = curve.tangentOut[seg];
                    if ((modeAt(seg) & 0x1000) != 0 &&
                        ((seg > 0 && curve.values[seg] == curve.values[seg - 1]) ||
                         curve.values[seg] == curve.values[hi]))
                        mOut = 0.0;
                    double mIn = curve.tangentIn[hi];
                    if ((modeAt(hi) & 0x1000) != 0 &&
                        (curve.values[hi] == curve.values[seg] ||
                         (hi + 1 < curve.values.size() &&
                          curve.values[hi] == curve.values[hi + 1])))
                        mIn = 0.0;
                    const double scaleOut =
                        (modeAt(seg) & 0x2000) != 0 ? 1.0 : dt;
                    const double scaleIn =
                        (modeAt(hi) & 0x2000) != 0 ? 1.0 : dt;
                    // GenericClampProgressive (0x4000): keep each
                    // Bezier control point within the neighbor value
                    // range so the segment cannot overshoot.
                    const auto clampProgressive =
                        [&](double slope, double scale, double value,
                            double lo, double hi) {
                            if (scale <= 0.0)
                                return slope;
                            const double cp = value + slope * scale / 3.0;
                            if (cp > hi)
                                return (hi - value) * 3.0 / scale;
                            if (cp < lo)
                                return (lo - value) * 3.0 / scale;
                            return slope;
                        };
                    if ((modeAt(seg) & 0x4000) != 0) {
                        const auto& vals = curve.values;
                        double loBound = std::min(vals[seg], vals[hi]);
                        double hiBound = std::max(vals[seg], vals[hi]);
                        if (seg > 0) {
                            loBound = std::min(loBound, vals[seg - 1]);
                            hiBound = std::max(hiBound, vals[seg - 1]);
                        }
                        mOut = clampProgressive(mOut, scaleOut,
                                                vals[seg], loBound, hiBound);
                    }
                    if ((modeAt(hi) & 0x4000) != 0) {
                        const auto& vals = curve.values;
                        double loBound = std::min(vals[seg], vals[hi]);
                        double hiBound = std::max(vals[seg], vals[hi]);
                        if (hi + 1 < vals.size()) {
                            loBound = std::min(loBound, vals[hi + 1]);
                            hiBound = std::max(hiBound, vals[hi + 1]);
                        }
                        // In-tangent control point sits at v - mIn*scale/3.
                        if (scaleIn > 0.0) {
                            const double cp =
                                vals[hi] - mIn * scaleIn / 3.0;
                            if (cp > hiBound)
                                mIn = (vals[hi] - hiBound) * 3.0 / scaleIn;
                            else if (cp < loBound)
                                mIn = (vals[hi] - loBound) * 3.0 / scaleIn;
                        }
                    }
                    // Weighted tangents: cubic Bezier with control
                    // points at the packed weight fractions of the
                    // segment (unweighted FBX curves sit at 1/3 and
                    // take the Hermite path below).
                    if (curve.weightOut.size() == curve.times.size() &&
                        curve.weightIn.size() == curve.times.size()) {
                        const double wOut = std::clamp(
                            curve.weightOut[seg], 0.0, 1.0);
                        const double wIn = std::clamp(
                            curve.weightIn[hi], 0.0, 1.0);
                        const double x1 = t0 + wOut * dt;
                        const double x2 = t1 - wIn * dt;
                        // Crossing control points make x(u) non-monotonic
                        // and the bisection inversion meaningless; those
                        // segments fall through to Hermite below.
                        if (x1 <= x2) {
                            const double y1 = curve.values[seg] +
                                              scaleOut * mOut * wOut;
                            const double y2 = curve.values[hi] -
                                              scaleIn * mIn * wIn;
                            const auto bezier = [](double p0, double p1,
                                                   double p2, double p3,
                                                   double u) {
                                const double iu = 1.0 - u;
                                return iu * iu * iu * p0 +
                                       3.0 * iu * iu * u * p1 +
                                       3.0 * iu * u * u * p2 + u * u * u * p3;
                            };
                            double loU = 0.0;
                            double hiU = 1.0;
                            for (int iter = 0; iter < 48; ++iter) {
                                const double midU = (loU + hiU) * 0.5;
                                if (bezier(t0, x1, x2, t1, midU) < t)
                                    loU = midU;
                                else
                                    hiU = midU;
                            }
                            const double u = (loU + hiU) * 0.5;
                            return bezier(curve.values[seg], y1, y2,
                                          curve.values[hi], u);
                        }
                    }
                    const double u = alpha;
                    const double u2 = u * u;
                    const double u3 = u2 * u;
                    const double h00 = 2 * u3 - 3 * u2 + 1;
                    const double h10 = u3 - 2 * u2 + u;
                    const double h01 = -2 * u3 + 3 * u2;
                    const double h11 = u3 - u2;
                    return h00 * curve.values[hi - 1] +
                           h10 * scaleOut * mOut +
                           h01 * curve.values[hi] +
                           h11 * scaleIn * mIn;
                }
                return curve.values[hi - 1] +
                       (curve.values[hi] - curve.values[hi - 1]) * alpha;
            };
            // FBX curve extrapolation (ufbx ufbxi_extrapolate_curve):
            // outside [front, back] the Pre/Post-Extrapolation mode
            // of the curve applies; at the exact ends the end values
            // hold in every mode.
            const auto sampleAxis = [&](const AxisCurve& curve, double t,
                                        double fallback) {
                if (curve.times.empty()) return fallback;
                const double front = curve.times.front();
                const double back = curve.times.back();
                if (t >= front && t <= back)
                    return sampleInRange(curve, t);
                const bool pre = t < front;
                const int32_t mode = pre ? curve.preExtrapolation
                                         : curve.postExtrapolation;
                const int32_t repeatCount =
                    pre ? curve.preRepeatCount : curve.postRepeatCount;
                const double endValue =
                    pre ? curve.values.front() : curve.values.back();
                if (mode == 0) return endValue; // constant
                if (mode == 3) { // slope: end key tangent, per second
                    const size_t n = curve.times.size();
                    if (n < 2) return endValue;
                    const bool hasTangents =
                        curve.tangentIn.size() == n &&
                        curve.tangentOut.size() == n;
                    double slope = 0.0;
                    if (pre) {
                        const double dt =
                            curve.times[1] - curve.times[0];
                        if (dt <= 0.0) return endValue;
                        if (hasTangents) {
                            slope = curve.tangentOut[0];
                            const int64_t tm =
                                curve.tangentModes.size() > 0
                                    ? curve.tangentModes[0]
                                    : 0;
                            if ((tm & 0x2000) != 0) slope /= dt;
                            if ((tm & 0x1000) != 0 &&
                                curve.values[0] == curve.values[1])
                                slope = 0.0;
                        } else {
                            slope = (curve.values[1] - curve.values[0]) /
                                    dt;
                        }
                        return curve.values.front() + slope * (t - front);
                    }
                    const double dt =
                        curve.times[n - 1] - curve.times[n - 2];
                    if (dt <= 0.0) return endValue;
                    if (hasTangents) {
                        slope = curve.tangentIn[n - 1];
                        const int64_t tm =
                            curve.tangentModes.size() > n - 1
                                ? curve.tangentModes[n - 1]
                                : 0;
                        if ((tm & 0x2000) != 0) slope /= dt;
                        if ((tm & 0x1000) != 0 &&
                            curve.values[n - 1] == curve.values[n - 2])
                            slope = 0.0;
                    } else {
                        slope = (curve.values[n - 1] -
                                 curve.values[n - 2]) /
                                dt;
                    }
                    return curve.values.back() + slope * (t - back);
                }
                if (repeatCount == 0) return endValue;
                const double duration = back - front;
                if (!(duration > 0.0)) return endValue;
                const double delta = pre ? (front - t) : (t - back);
                double repN = std::floor(delta / duration);
                double repD = delta - repN * duration;
                if (repeatCount > 0 &&
                    repN >= static_cast<double>(repeatCount)) {
                    // Clamp to the repeat count (also feeds mirroring).
                    repN = static_cast<double>(repeatCount - 1);
                    repD = duration;
                }
                if (mode == 2) { // mirror
                    const double parity =
                        repN * 0.5 - std::floor(repN * 0.5);
                    if (parity <= 0.25) repD = duration - repD;
                }
                if (pre) repD = duration - repD;
                double value = sampleInRange(curve, front + repD);
                if (mode == 4) { // repeat-relative
                    double valDelta =
                        curve.values.back() - curve.values.front();
                    if (pre) valDelta = -valDelta;
                    value += valDelta * (repN + 1.0);
                }
                return value;
            };
            for (auto& [boneChannel, axes] : channels) {
                AnimationTrackIR track;
                track.bone = boneChannel.first;
                track.property = boneChannel.second;
                std::vector<double> unionTimes;
                for (const auto& axis : axes) {
                    unionTimes.insert(unionTimes.end(), axis.times.begin(),
                                      axis.times.end());
                    const bool axisTangents =
                        axis.tangentIn.size() == axis.times.size() &&
                        axis.tangentOut.size() == axis.times.size();
                    for (size_t si = 0; si + 1 < axis.times.size(); ++si) {
                        const double t0 = axis.times[si];
                        const double dt = axis.times[si + 1] - t0;
                        if (dt <= 0.0)
                            continue;
                        const int64_t mode =
                            si < axis.interpModes.size()
                                ? axis.interpModes[si]
                                : -1;
                        if (mode == 3) {
                            // Constant-next: bake a near-start sample so
                            // the linear runtime track steps to the next
                            // value immediately, then holds.
                            unionTimes.push_back(t0 + dt * 0.001);
                        } else if (mode == 0) {
                            // Constant segment: bake a near-end sample so
                            // the linear runtime track holds, then steps.
                            unionTimes.push_back(t0 + dt * 0.999);
                        } else if (axisTangents && mode != 1) {
                            // Subdivide cubic segments so the linear
                            // runtime track follows the Hermite shape.
                            for (int step = 1; step < 8; ++step)
                                unionTimes.push_back(
                                    t0 + dt * static_cast<double>(step) / 8.0);
                        }
                    }
                }
                std::sort(unionTimes.begin(), unionTimes.end());
                unionTimes.erase(
                    std::unique(unionTimes.begin(), unionTimes.end()),
                    unionTimes.end());
                const BindLocalTrs& bindLocal =
                    bindLocals[static_cast<size_t>(track.bone)];
                const float* fallbackAxes =
                    track.property == "scale"
                        ? bindLocal.scale
                        : (track.property == "rotation" ? bindLocal.rotDeg
                                                        : bindLocal.pos);
                for (double t : unionTimes) {
                    AnimationTrackIR::Key key;
                    key.time = static_cast<float>(t);
                    for (int axis = 0; axis < 3; ++axis) {
                        key.value[axis] = static_cast<float>(sampleAxis(
                            axes[static_cast<size_t>(axis)], t,
                            static_cast<double>(fallbackAxes[axis])));
                    }
                    track.keys.push_back(key);
                    clip.duration =
                        std::max(clip.duration, static_cast<float>(t));
                }
                if (!track.keys.empty())
                    clip.tracks.push_back(std::move(track));
            }
            // Morph weight tracks: sample each channel curve (percent)
            // and bake per-target effective weights. Sample times are
            // the curve keys (with the bone loop's segment
            // subdivisions) plus the times where the curve crosses a
            // target weight, where effective weights change slope.
            const auto emitMorphGroup =
                [&](const std::vector<int32_t>& targetIndexes,
                    const AxisCurve& curve) {
                    if (targetIndexes.empty() || curve.times.empty())
                        return;
                    std::vector<float> targetWeights;
                    targetWeights.reserve(targetIndexes.size());
                    for (int32_t ti : targetIndexes)
                        targetWeights.push_back(
                            bakedMorphs[static_cast<size_t>(ti)]
                                .targetWeight);
                    const double fallback =
                        static_cast<double>(bakedMorphs[static_cast<size_t>(
                            targetIndexes[0])]
                                                .weight) *
                        100.0;
                    std::vector<double> times = curve.times;
                    const bool axisTangents =
                        curve.tangentIn.size() == curve.times.size() &&
                        curve.tangentOut.size() == curve.times.size();
                    for (size_t si = 0; si + 1 < curve.times.size(); ++si) {
                        const double t0 = curve.times[si];
                        const double t1 = curve.times[si + 1];
                        const double dt = t1 - t0;
                        if (dt <= 0.0)
                            continue;
                        const int64_t mode =
                            si < curve.interpModes.size()
                                ? curve.interpModes[si]
                                : -1;
                        if (mode == 3) {
                            times.push_back(t0 + dt * 0.001);
                        } else if (mode == 0) {
                            times.push_back(t0 + dt * 0.999);
                        } else if (axisTangents && mode != 1) {
                            for (int step = 1; step < 8; ++step)
                                times.push_back(
                                    t0 + dt * static_cast<double>(step) /
                                        8.0);
                        }
                        const double v0 = sampleAxis(curve, t0, fallback);
                        const double v1 = sampleAxis(curve, t1, fallback);
                        for (float tw : targetWeights) {
                            const double knot =
                                static_cast<double>(tw) * 100.0;
                            if (knot == 0.0)
                                continue;
                            const bool between =
                                (knot > v0 && knot < v1) ||
                                (knot < v0 && knot > v1);
                            if (!between)
                                continue;
                            double lo = t0;
                            double hi = t1;
                            double flo = v0 - knot;
                            for (int iter = 0; iter < 40; ++iter) {
                                const double mid = (lo + hi) * 0.5;
                                const double fm =
                                    sampleAxis(curve, mid, fallback) -
                                    knot;
                                if ((flo <= 0.0 && fm <= 0.0) ||
                                    (flo > 0.0 && fm > 0.0)) {
                                    lo = mid;
                                    flo = fm;
                                } else {
                                    hi = mid;
                                }
                            }
                            times.push_back((lo + hi) * 0.5);
                        }
                    }
                    std::sort(times.begin(), times.end());
                    times.erase(std::unique(times.begin(), times.end()),
                                times.end());
                    std::vector<MorphTrackIR> tracks(targetWeights.size());
                    for (size_t k = 0; k < tracks.size(); ++k)
                        tracks[k].target = targetIndexes[k];
                    for (double t : times) {
                        const double w =
                            sampleAxis(curve, t, fallback) / 100.0;
                        const std::vector<float> effective =
                            FbxBlendEffectiveWeights(targetWeights, w);
                        for (size_t k = 0; k < tracks.size(); ++k) {
                            MorphTrackIR::Key key;
                            key.time = static_cast<float>(t);
                            key.value = effective[k];
                            tracks[k].keys.push_back(key);
                        }
                        clip.duration = std::max(
                            clip.duration, static_cast<float>(t));
                    }
                    for (auto& mtrack : tracks) {
                        if (!mtrack.keys.empty())
                            clip.morphTracks.push_back(std::move(mtrack));
                    }
                };
            for (const auto& [channelId, curve] : morphChannelCurves) {
                std::vector<int32_t> targetIndexes;
                for (size_t i = 0; i < bakedMorphs.size(); ++i) {
                    if (bakedMorphs[i].hasChannel &&
                        bakedMorphs[i].channelId == channelId)
                        targetIndexes.push_back(static_cast<int32_t>(i));
                }
                emitMorphGroup(targetIndexes, curve);
            }
            for (const auto& [target, curve] : morphTargetCurves)
                emitMorphGroup({target}, curve);
            if (!clip.tracks.empty() || !clip.morphTracks.empty())
                result.mesh.animations.push_back(std::move(clip));
        }
    }
    if (result.mesh.vertices.empty() || result.mesh.indices.empty()) {
        FailWith(&result, kCodeFbxStructure, "fbx", "no triangles produced");
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace Engine::AssetImport
