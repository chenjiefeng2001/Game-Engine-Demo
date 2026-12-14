#include "PlyParser.h"

#include "ImportDiagnostic.h"
#include "ImportLimits.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace Engine::AssetImport {
namespace {

void FailWith(ImportResult* result, const char* code, std::string location,
              std::string message) {
    result->diagnostics.push_back(
        {ImportSeverity::Error, code, std::move(location), std::move(message)});
    result->ok = false;
}

struct PlyProperty {
    bool isList = false;
    std::string type;      // scalar type, or item type for lists
    std::string countType; // lists only
    std::string name;
};

struct PlyElement {
    std::string name;
    uint64_t count = 0;
    std::vector<PlyProperty> properties;
};

int ScalarSize(const std::string& type) {
    if (type == "char" || type == "int8" || type == "uchar" ||
        type == "uint8")
        return 1;
    if (type == "short" || type == "int16" || type == "ushort" ||
        type == "uint16")
        return 2;
    if (type == "int" || type == "int32" || type == "uint" ||
        type == "uint32" || type == "float" || type == "float32")
        return 4;
    if (type == "double" || type == "float64")
        return 8;
    return 0;
}

// Reads one scalar as double from an endian-tagged byte window.
double ReadScalar(const uint8_t* bytes, const std::string& type,
                  bool bigEndian) {
    const int size = ScalarSize(type);
    uint64_t bits = 0;
    if (bigEndian) {
        for (int i = 0; i < size; ++i) bits = (bits << 8) | bytes[i];
    } else {
        for (int i = size - 1; i >= 0; --i) bits = (bits << 8) | bytes[i];
    }
    if (type == "float" || type == "float32") {
        const uint32_t b = static_cast<uint32_t>(bits);
        float v = 0;
        std::memcpy(&v, &b, 4);
        return v;
    }
    if (type == "double" || type == "float64") {
        double v = 0;
        std::memcpy(&v, &bits, 8);
        return v;
    }
    if (type == "char" || type == "int8")
        return static_cast<double>(static_cast<int8_t>(bits));
    if (type == "uchar" || type == "uint8")
        return static_cast<double>(bits);
    if (type == "short" || type == "int16")
        return static_cast<double>(static_cast<int16_t>(bits));
    if (type == "ushort" || type == "uint16")
        return static_cast<double>(bits);
    if (type == "int" || type == "int32")
        return static_cast<double>(static_cast<int32_t>(bits));
    return static_cast<double>(bits); // uint/uint32
}

std::vector<std::string> SplitTokens(const std::string& line) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' ||
                                   line[i] == '\r'))
            ++i;
        if (i >= line.size()) break;
        const size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' &&
               line[i] != '\r')
            ++i;
        out.push_back(line.substr(start, i - start));
    }
    return out;
}

bool ParseCountToken(const std::string& token, uint64_t* out) {
    if (token.empty()) return false;
    uint64_t value = 0;
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    *out = value;
    return true;
}

struct PlyColumns {
    int x = -1, y = -1, z = -1;
    int nx = -1, ny = -1, nz = -1;
    int u = -1, v = -1;
    int r = -1, g = -1, b = -1, a = -1;
    bool hasNormals = false;
    bool hasUv = false;
    bool hasColor = false;
};

struct PlyData {
    std::vector<std::array<double, 3>> positions;
    std::vector<std::array<double, 3>> normals; // empty when absent
    std::vector<std::array<double, 2>> uvs;     // empty when absent
    std::vector<std::array<double, 4>> colors;  // empty when absent
    std::vector<std::vector<int64_t>> faces;
};

bool StoreVertexRow(const std::vector<double>& row, const PlyColumns& cols,
                    PlyData* out) {
    const auto at = [&row](int index) {
        return index >= 0 && static_cast<size_t>(index) < row.size()
                   ? row[static_cast<size_t>(index)]
                   : 0.0;
    };
    if (!std::isfinite(at(cols.x)) || !std::isfinite(at(cols.y)) ||
        !std::isfinite(at(cols.z)))
        return false;
    out->positions.push_back({at(cols.x), at(cols.y), at(cols.z)});
    if (cols.hasNormals)
        out->normals.push_back({at(cols.nx), at(cols.ny), at(cols.nz)});
    if (cols.hasUv)
        out->uvs.push_back({at(cols.u), at(cols.v)});
    if (cols.hasColor) {
        // PLY colors are usually uchar 0..255 read as doubles; float
        // colors already in [0,1] pass through (heuristic per value).
        const auto scaled = [](double value) {
            return value > 1.0 ? value / 255.0 : value;
        };
        out->colors.push_back({scaled(at(cols.r)), scaled(at(cols.g)),
                               scaled(at(cols.b)),
                               cols.a >= 0 ? scaled(at(cols.a)) : 1.0});
    }
    return true;
}

bool ReadAsciiRows(const uint8_t* bytes, size_t size, size_t offset,
                   const std::vector<PlyElement>& elements,
                   const PlyElement* vertexElement,
                   const PlyElement* faceElement, int faceListProperty,
                   const PlyColumns& cols, PlyData* out,
                   ImportResult* result) {
    const std::string text(reinterpret_cast<const char*>(bytes + offset),
                           size - offset);
    size_t cursor = 0;

    for (const auto& element : elements) {
        const bool isVertex = &element == vertexElement;
        const bool isFace = &element == faceElement;
        for (uint64_t rowIndex = 0; rowIndex < element.count; ++rowIndex) {
            std::string line;
            bool found = false;
            while (cursor < text.size()) {
                const size_t nl = text.find('\n', cursor);
                if (nl == std::string::npos) {
                    line = text.substr(cursor);
                    cursor = text.size();
                } else {
                    line = text.substr(cursor, nl - cursor);
                    cursor = nl + 1;
                }
                if (!SplitTokens(line).empty()) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                FailWith(result, kCodePlyStructure, element.name,
                         "unexpected end of ASCII data");
                return false;
            }
            const auto tokens = SplitTokens(line);
            size_t at = 0;
            std::vector<double> scalars;
            std::vector<int64_t> listValues;
            for (size_t pi = 0; pi < element.properties.size(); ++pi) {
                const auto& prop = element.properties[pi];
                if (prop.isList) {
                    if (at >= tokens.size()) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "list row is truncated");
                        return false;
                    }
                    uint64_t count = 0;
                    if (!ParseCountToken(tokens[at++], &count) ||
                        count > kMaxTotalVertices) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "list count is invalid");
                        return false;
                    }
                    if (at + count > tokens.size()) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "list row is truncated");
                        return false;
                    }
                    if (isFace && static_cast<int>(pi) == faceListProperty) {
                        listValues.clear();
                        for (uint64_t i = 0; i < count; ++i) {
                            char* end = nullptr;
                            const long v = std::strtol(
                                tokens[at++].c_str(), &end, 10);
                            if (end != tokens[at - 1].c_str() +
                                             tokens[at - 1].size()) {
                                FailWith(result, kCodePlyStructure,
                                         element.name,
                                         "list value is not an integer");
                                return false;
                            }
                            listValues.push_back(v);
                        }
                    } else {
                        at += static_cast<size_t>(count);
                    }
                } else {
                    if (at >= tokens.size()) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "scalar row is truncated");
                        return false;
                    }
                    char* end = nullptr;
                    const double v = std::strtod(tokens[at++].c_str(), &end);
                    if (end != tokens[at - 1].c_str() + tokens[at - 1].size() ||
                        !std::isfinite(v)) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "scalar value is not a finite number");
                        return false;
                    }
                    if (isVertex) scalars.push_back(v);
                }
            }
            if (isVertex && !StoreVertexRow(scalars, cols, out)) {
                FailWith(result, kCodePlyStructure, element.name,
                         "vertex position is not finite");
                return false;
            }
            if (isFace) out->faces.push_back(std::move(listValues));
        }
    }
    return true;
}

bool ReadBinaryRows(const uint8_t* bytes, size_t size, size_t offset,
                    const std::vector<PlyElement>& elements,
                    const PlyElement* vertexElement,
                    const PlyElement* faceElement, int faceListProperty,
                    const PlyColumns& cols, bool bigEndian, PlyData* out,
                    ImportResult* result) {
    size_t cursor = offset;
    auto require = [&](size_t count) {
        return count <= size && cursor <= size - count;
    };

    for (const auto& element : elements) {
        const bool isVertex = &element == vertexElement;
        const bool isFace = &element == faceElement;
        for (uint64_t rowIndex = 0; rowIndex < element.count; ++rowIndex) {
            std::vector<double> scalars;
            std::vector<int64_t> listValues;
            for (size_t pi = 0; pi < element.properties.size(); ++pi) {
                const auto& prop = element.properties[pi];
                const bool captureList =
                    isFace && static_cast<int>(pi) == faceListProperty;
                if (prop.isList) {
                    const int countSize = ScalarSize(prop.countType);
                    const int itemSize = ScalarSize(prop.type);
                    if (countSize <= 0 || itemSize <= 0 ||
                        !require(static_cast<size_t>(countSize))) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "binary list header is truncated");
                        return false;
                    }
                    const double countD =
                        ReadScalar(bytes + cursor, prop.countType, bigEndian);
                    cursor += static_cast<size_t>(countSize);
                    if (!std::isfinite(countD) || countD < 0.0 ||
                        countD > static_cast<double>(kMaxTotalVertices)) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "binary list count is invalid");
                        return false;
                    }
                    const uint64_t count = static_cast<uint64_t>(countD);
                    const size_t payload =
                        static_cast<size_t>(count) *
                        static_cast<size_t>(itemSize);
                    if (!require(payload)) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "binary list payload is truncated");
                        return false;
                    }
                    if (captureList) {
                        listValues.reserve(static_cast<size_t>(count));
                        for (uint64_t i = 0; i < count; ++i) {
                            listValues.push_back(static_cast<int64_t>(
                                ReadScalar(bytes + cursor, prop.type,
                                           bigEndian)));
                            cursor += static_cast<size_t>(itemSize);
                        }
                    } else {
                        cursor += payload;
                    }
                } else {
                    const int propSize = ScalarSize(prop.type);
                    if (propSize <= 0 ||
                        !require(static_cast<size_t>(propSize))) {
                        FailWith(result, kCodePlyStructure, element.name,
                                 "binary scalar is truncated");
                        return false;
                    }
                    if (isVertex)
                        scalars.push_back(ReadScalar(bytes + cursor, prop.type,
                                                     bigEndian));
                    cursor += static_cast<size_t>(propSize);
                }
            }
            if (isVertex && !StoreVertexRow(scalars, cols, out)) {
                FailWith(result, kCodePlyStructure, element.name,
                         "vertex position is not finite");
                return false;
            }
            if (isFace) out->faces.push_back(std::move(listValues));
        }
    }
    return true;
}

} // namespace

ImportResult PlyParser::ParsePly(std::vector<uint8_t> bytes) {
    ImportResult result;
    if (bytes.size() > kMaxSourceFileBytes) {
        FailWith(&result, kCodeLimitSourceSize, "ply",
                 "source exceeds kMaxSourceFileBytes");
        return result;
    }
    if (bytes.size() < 4 || std::memcmp(bytes.data(), "ply\n", 4) != 0) {
        if (bytes.size() < 5 || std::memcmp(bytes.data(), "ply\r\n", 5) != 0) {
            FailWith(&result, kCodePlyBadMagic, "ply",
                     "missing PLY magic line");
            return result;
        }
    }

    std::string format;
    std::vector<PlyElement> elements;
    size_t dataOffset = 0;
    {
        size_t offset = 0;
        bool sawEndHeader = false;
        while (offset < bytes.size()) {
            const size_t nl = [&]() {
                for (size_t i = offset; i < bytes.size(); ++i)
                    if (bytes[i] == '\n') return i;
                return bytes.size();
            }();
            if (nl >= bytes.size()) break;
            const std::string line(
                reinterpret_cast<const char*>(bytes.data() + offset),
                nl - offset);
            offset = nl + 1;
            const auto tokens = SplitTokens(line);
            if (tokens.empty()) continue;
            if (tokens[0] == "end_header") {
                dataOffset = offset;
                sawEndHeader = true;
                break;
            }
            if (tokens[0] == "format" && tokens.size() >= 2) {
                format = tokens[1];
            } else if (tokens[0] == "element" && tokens.size() >= 3) {
                uint64_t count = 0;
                if (!ParseCountToken(tokens[2], &count) ||
                    count > kMaxTotalVertices) {
                    FailWith(&result, kCodePlyStructure, "ply",
                             "element count is invalid");
                    return result;
                }
                elements.push_back(PlyElement{tokens[1], count, {}});
            } else if (tokens[0] == "property" && tokens.size() >= 3 &&
                       !elements.empty()) {
                PlyProperty prop;
                if (tokens[1] == "list") {
                    if (tokens.size() < 4) {
                        FailWith(&result, kCodePlyStructure, "ply",
                                 "list property needs count and item types");
                        return result;
                    }
                    prop.isList = true;
                    prop.countType = tokens[2];
                    prop.type = tokens[3];
                    prop.name = tokens.size() >= 5 ? tokens[4] : "list";
                    if (ScalarSize(prop.countType) <= 0 ||
                        ScalarSize(prop.type) <= 0) {
                        FailWith(&result, kCodePlyStructure, "ply",
                                 "unknown PLY scalar type");
                        return result;
                    }
                } else {
                    prop.type = tokens[1];
                    prop.name = tokens[2];
                    if (ScalarSize(prop.type) <= 0) {
                        FailWith(&result, kCodePlyStructure, "ply",
                                 "unknown PLY scalar type");
                        return result;
                    }
                }
                elements.back().properties.push_back(std::move(prop));
            }
            // comment/obj_info/other directives carry no data layout.
        }
        if (!sawEndHeader) {
            FailWith(&result, kCodePlyStructure, "ply",
                     "missing end_header");
            return result;
        }
    }
    if (format != "ascii" && format != "binary_little_endian" &&
        format != "binary_big_endian") {
        FailWith(&result, kCodePlyStructure, "ply",
                 "missing or unsupported format line");
        return result;
    }

    const PlyElement* vertexElement = nullptr;
    const PlyElement* faceElement = nullptr;
    int faceListProperty = -1;
    for (const auto& element : elements) {
        if (!vertexElement && element.name == "vertex")
            vertexElement = &element;
        if (!faceElement && element.name == "face") {
            faceElement = &element;
            const auto hasName = [&element](const char* name) {
                for (size_t i = 0; i < element.properties.size(); ++i)
                    if (element.properties[i].isList &&
                        element.properties[i].name == name)
                        return static_cast<int>(i);
                return -1;
            };
            faceListProperty = hasName("vertex_indices");
            if (faceListProperty < 0)
                faceListProperty = hasName("vertex_index");
            if (faceListProperty < 0) {
                for (size_t i = 0; i < element.properties.size(); ++i) {
                    if (element.properties[i].isList) {
                        faceListProperty = static_cast<int>(i);
                        break;
                    }
                }
            }
        }
    }
    if (!vertexElement || vertexElement->count == 0 ||
        vertexElement->count > kMaxTotalVertices) {
        FailWith(&result, kCodePlyStructure, "ply",
                 "missing or oversized vertex element");
        return result;
    }
    if (!faceElement || faceListProperty < 0) {
        FailWith(&result, kCodePlyStructure, "ply",
                 "missing face element or vertex-index list");
        return result;
    }

    PlyColumns cols;
    {
        const auto& props = vertexElement->properties;
        const auto findScalar = [&props](const char* name) {
            for (size_t i = 0; i < props.size(); ++i)
                if (!props[i].isList && props[i].name == name)
                    return static_cast<int>(i);
            return -1;
        };
        cols.x = findScalar("x");
        cols.y = findScalar("y");
        cols.z = findScalar("z");
        if (cols.x < 0 || cols.y < 0 || cols.z < 0) {
            FailWith(&result, kCodePlyStructure, "vertex",
                     "vertex element lacks x/y/z position properties");
            return result;
        }
        for (const auto& prop : props) {
            if (prop.isList) {
                FailWith(&result, kCodePlyStructure, "vertex",
                         "vertex element must not declare list properties");
                return result;
            }
            if (prop.name == "red" || prop.name == "green" ||
                prop.name == "blue" || prop.name == "diffuse_red" ||
                prop.name == "diffuse_green" || prop.name == "diffuse_blue")
                cols.hasColor = true;
        }
        cols.r = findScalar("red");
        if (cols.r < 0) cols.r = findScalar("diffuse_red");
        cols.g = findScalar("green");
        if (cols.g < 0) cols.g = findScalar("diffuse_green");
        cols.b = findScalar("blue");
        if (cols.b < 0) cols.b = findScalar("diffuse_blue");
        cols.a = findScalar("alpha");
        if (cols.a < 0) cols.a = findScalar("opacity");
        cols.hasColor = cols.r >= 0 && cols.g >= 0 && cols.b >= 0;
        const int nx = findScalar("nx");
        const int ny = findScalar("ny");
        const int nz = findScalar("nz");
        if (nx >= 0 && ny >= 0 && nz >= 0) {
            cols.nx = nx;
            cols.ny = ny;
            cols.nz = nz;
            cols.hasNormals = true;
        }
        const int s = findScalar("s");
        const int t = findScalar("t");
        const int u = findScalar("u");
        const int v = findScalar("v");
        if (s >= 0 && t >= 0) {
            cols.u = s;
            cols.v = t;
            cols.hasUv = true;
        } else if (u >= 0 && v >= 0) {
            cols.u = u;
            cols.v = v;
            cols.hasUv = true;
        }
    }
    // Vertex colors (when complete RGB present) flow into the IR.

    PlyData data;
    const bool ok = format == "ascii"
        ? ReadAsciiRows(bytes.data(), bytes.size(), dataOffset, elements,
                        vertexElement, faceElement, faceListProperty, cols,
                        &data, &result)
        : ReadBinaryRows(bytes.data(), bytes.size(), dataOffset, elements,
                         vertexElement, faceElement, faceListProperty, cols,
                         format == "binary_big_endian", &data, &result);
    if (!ok) return result;
    if (data.positions.size() != vertexElement->count || data.faces.empty()) {
        FailWith(&result, kCodePlyStructure, "ply",
                 "vertex or face data is incomplete");
        return result;
    }

    MeshImportIR& ir = result.mesh;
    const uint32_t firstIndex = 0;
    if (cols.hasNormals) {
        ir.vertices.reserve(data.positions.size());
        for (size_t i = 0; i < data.positions.size(); ++i) {
            ImportVertex v;
            v.position[0] = static_cast<float>(data.positions[i][0]);
            v.position[1] = static_cast<float>(data.positions[i][1]);
            v.position[2] = static_cast<float>(data.positions[i][2]);
            v.normal[0] = static_cast<float>(data.normals[i][0]);
            v.normal[1] = static_cast<float>(data.normals[i][1]);
            v.normal[2] = static_cast<float>(data.normals[i][2]);
            v.flags |= kVertexFlagNormalValid;
            if (cols.hasUv) {
                v.uv0[0] = static_cast<float>(data.uvs[i][0]);
                // Same single V conversion point as OBJ (B1 protocol).
                v.uv0[1] = 1.0f - static_cast<float>(data.uvs[i][1]);
                v.flags |= kVertexFlagUvValid;
            }
            if (cols.hasColor && i < data.colors.size()) {
                const auto& col = data.colors[i];
                for (int c = 0; c < 4; ++c)
                    v.color[c] = static_cast<float>(col[c]);
                v.flags |= kVertexFlagColorValid;
            }
            ir.vertices.push_back(v);
        }
        for (const auto& face : data.faces) {
            if (face.size() < 3) {
                FailWith(&result, kCodePlyFaceDegenerate, "face",
                         "face list has fewer than 3 indices");
                return result;
            }
            int64_t fan[3] = {face[0], face[1], face[2]};
            for (size_t i = 1; i + 1 < face.size(); ++i) {
                fan[1] = face[i];
                fan[2] = face[i + 1];
                for (int64_t index : fan) {
                    if (index < 0 ||
                        index >= static_cast<int64_t>(data.positions.size())) {
                        FailWith(&result, kCodePlyIndexOutOfRange, "face",
                                 "vertex index out of range");
                        return result;
                    }
                    ir.indices.push_back(static_cast<uint32_t>(index));
                }
            }
        }
    } else {
        // Flat shading: split per emitted corner with the face normal.
        for (const auto& face : data.faces) {
            if (face.size() < 3) {
                FailWith(&result, kCodePlyFaceDegenerate, "face",
                         "face list has fewer than 3 indices");
                return result;
            }
            for (size_t i = 1; i + 1 < face.size(); ++i) {
                const int64_t tri[3] = {face[0], face[i], face[i + 1]};
                std::array<double, 3> p[3];
                for (int c = 0; c < 3; ++c) {
                    const int64_t index = tri[c];
                    if (index < 0 ||
                        index >= static_cast<int64_t>(data.positions.size())) {
                        FailWith(&result, kCodePlyIndexOutOfRange, "face",
                                 "vertex index out of range");
                        return result;
                    }
                    p[c] = data.positions[static_cast<size_t>(index)];
                }
                const double ux = p[1][0] - p[0][0];
                const double uy = p[1][1] - p[0][1];
                const double uz = p[1][2] - p[0][2];
                const double vx = p[2][0] - p[0][0];
                const double vy = p[2][1] - p[0][1];
                const double vz = p[2][2] - p[0][2];
                double nx = uy * vz - uz * vy;
                double ny = uz * vx - ux * vz;
                double nz = ux * vy - uy * vx;
                const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-300) {
                    nx /= len;
                    ny /= len;
                    nz /= len;
                } else {
                    // Zero-area face: +Z fallback, matching the OBJ /
                    // glTF generated-normal degenerate policy.
                    nx = 0.0;
                    ny = 0.0;
                    nz = 1.0;
                }
                for (int c = 0; c < 3; ++c) {
                    if (ir.vertices.size() >= kMaxTotalVertices) {
                        FailWith(&result, kCodeLimitVertices, "ply",
                                 "total vertex count exceeds kMaxTotalVertices");
                        return result;
                    }
                    ImportVertex v;
                    v.position[0] = static_cast<float>(p[c][0]);
                    v.position[1] = static_cast<float>(p[c][1]);
                    v.position[2] = static_cast<float>(p[c][2]);
                    v.normal[0] = static_cast<float>(nx);
                    v.normal[1] = static_cast<float>(ny);
                    v.normal[2] = static_cast<float>(nz);
                    v.flags |= kVertexFlagNormalValid;
                    if (cols.hasUv) {
                        const auto& uv =
                            data.uvs[static_cast<size_t>(tri[c])];
                        v.uv0[0] = static_cast<float>(uv[0]);
                        v.uv0[1] = 1.0f - static_cast<float>(uv[1]);
                        v.flags |= kVertexFlagUvValid;
                    }
                    if (cols.hasColor &&
                        static_cast<size_t>(tri[c]) < data.colors.size()) {
                        const auto& col =
                            data.colors[static_cast<size_t>(tri[c])];
                        for (int cc = 0; cc < 4; ++cc)
                            v.color[cc] = static_cast<float>(col[cc]);
                        v.flags |= kVertexFlagColorValid;
                    }
                    ir.indices.push_back(
                        static_cast<uint32_t>(ir.vertices.size()));
                    ir.vertices.push_back(v);
                }
            }
        }
    }
    if (ir.vertices.empty() || ir.indices.empty()) {
        FailWith(&result, kCodePlyStructure, "ply", "no triangles produced");
        return result;
    }

    MeshPrimitiveIR prim;
    prim.firstIndex = firstIndex;
    prim.indexCount = static_cast<uint32_t>(ir.indices.size()) - firstIndex;
    prim.materialIndex = 0xFFFFFFFFu;
    prim.nodeName = "Root";
    for (int i = 0; i < 16; ++i)
        prim.sourceTransform[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    ir.primitives.push_back(std::move(prim));
    result.ok = true;
    return result;
}

} // namespace Engine::AssetImport
