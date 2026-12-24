#pragma once

/**
 * @file EditorUvDiagnostics.h
 * @brief UV distortion heat diagnostics and procedural checker texture (9.410).
 *
 * Pure CPU logic: per-face area/angle distortion and overlap fractions with a
 * selectable heat scalar and blue->green->red colour ramp, plus a deterministic
 * RGBA8 checker texture with grid lines and per-cell coordinate digits (row 0
 * corresponds to v = 0 so it uploads directly to OpenGL texture coordinates).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorSurfaceBrush.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace Engine {

    enum class UvDiagnosticMode { Area, Angle, Overlap };

    struct UvFaceDiagnostic {
        uint32 face = 0;
        float32 areaScale = 0.0f;
        /// |log2(areaScale)|; degenerate faces use 2.0 (fully hot).
        float32 areaDistortion = 0.0f;
        /// Max interior-angle difference between UV and 3D, degrees.
        /// Degenerate faces use 180 degrees.
        float32 angleDistortionDegrees = 0.0f;
        float32 uvArea = 0.0f;
        float32 overlapArea = 0.0f;
        float32 overlapFraction = 0.0f;
        bool degenerate = false;
        bool overlapping = false;
    };

    struct UvDiagnostics {
        std::vector<UvFaceDiagnostic> faces;
        uint32 degenerateFaces = 0;
        uint32 overlappingFaces = 0;
        float32 maxAreaDistortion = 0.0f;
        float32 maxAngleDistortionDegrees = 0.0f;
        float32 maxOverlapFraction = 0.0f;
    };

    namespace UvDiagDetail {
        inline void TriangleAngles(const Vec3& a, const Vec3& b, const Vec3& c,
                                   float32 out[3]) {
            const Vec3 edges[3][2] = {
                {b - a, c - a}, {a - b, c - b}, {a - c, b - c}};
            for (int i = 0; i < 3; ++i) {
                const float32 la = Vec3::Length(edges[i][0]);
                const float32 lb = Vec3::Length(edges[i][1]);
                if (la <= 1e-12f || lb <= 1e-12f) {
                    out[i] = 0.0f;
                    continue;
                }
                float32 cosv =
                    Vec3::Dot(edges[i][0], edges[i][1]) / (la * lb);
                cosv = (std::max)(-1.0f, (std::min)(1.0f, cosv));
                out[i] = std::acos(cosv);
            }
        }

        inline void TriangleAngles2D(const Vec2& a, const Vec2& b,
                                     const Vec2& c, float32 out[3]) {
            const Vec2 ab = b - a;
            const Vec2 ac = c - a;
            const Vec2 bc = c - b;
            const float32 la = Vec2::Length(ab);
            const float32 lb = Vec2::Length(ac);
            const float32 lc = Vec2::Length(bc);
            if (la <= 1e-12f || lb <= 1e-12f) {
                out[0] = 0.0f;
            } else {
                float32 cosv = Vec2::Dot(ab, ac) / (la * lb);
                cosv = (std::max)(-1.0f, (std::min)(1.0f, cosv));
                out[0] = std::acos(cosv);
            }
            if (la <= 1e-12f || lc <= 1e-12f) {
                out[1] = 0.0f;
            } else {
                float32 cosv = Vec2::Dot(-ab, bc) / (la * lc);
                cosv = (std::max)(-1.0f, (std::min)(1.0f, cosv));
                out[1] = std::acos(cosv);
            }
            if (lb <= 1e-12f || lc <= 1e-12f) {
                out[2] = 0.0f;
            } else {
                float32 cosv = Vec2::Dot(-ac, -bc) / (lb * lc);
                cosv = (std::max)(-1.0f, (std::min)(1.0f, cosv));
                out[2] = std::acos(cosv);
            }
        }
    } // namespace UvDiagDetail

    /// Computes per-face distortion and overlap diagnostics. Fail-closed on
    /// invalid mesh/document; @p outDiagnostics is written only on success.
    inline bool ComputeUvDiagnostics(const Mesh& mesh, const UvDocument& doc,
                                     UvDiagnostics& outDiagnostics) {
        if (!ValidateUvDocumentForMesh(mesh, doc)) return false;
        const auto& vertices = mesh.GetVertices();
        for (const Vertex3D& vertex : vertices) {
            if (!IsFinite(vertex.position)) return false;
        }
        const size_t triangleCount = doc.triangles.size() / 3;
        UvDiagnostics result;
        result.faces.resize(triangleCount);
        for (size_t t = 0; t < triangleCount; ++t) {
            UvTriangleMetrics tri;
            if (!ComputeUvTriangleMetrics(mesh, doc, static_cast<uint32>(t),
                                          tri))
                return false;
            UvFaceDiagnostic diag;
            diag.face = static_cast<uint32>(t);
            diag.areaScale = tri.areaScale;
            diag.uvArea = tri.uvArea;
            diag.degenerate = tri.degenerate;
            if (tri.degenerate) {
                diag.areaDistortion = 2.0f;
                diag.angleDistortionDegrees = 180.0f;
                ++result.degenerateFaces;
            } else {
                diag.areaDistortion = std::fabs(
                    std::log2((std::max)(tri.areaScale, 1e-6f)));
                const uint32 i0 = doc.triangles[t * 3 + 0];
                const uint32 i1 = doc.triangles[t * 3 + 1];
                const uint32 i2 = doc.triangles[t * 3 + 2];
                float32 angles3D[3];
                float32 anglesUV[3];
                UvDiagDetail::TriangleAngles(
                    vertices[i0].position, vertices[i1].position,
                    vertices[i2].position, angles3D);
                UvDiagDetail::TriangleAngles2D(
                    doc.uvs[i0], doc.uvs[i1], doc.uvs[i2], anglesUV);
                float32 maxDiff = 0.0f;
                for (int i = 0; i < 3; ++i)
                    maxDiff = (std::max)(
                        maxDiff, std::fabs(angles3D[i] - anglesUV[i]));
                diag.angleDistortionDegrees =
                    maxDiff * 180.0f / 3.14159265358979323846f;
            }
            result.faces[t] = diag;
            result.maxAreaDistortion =
                (std::max)(result.maxAreaDistortion, diag.areaDistortion);
            result.maxAngleDistortionDegrees = (std::max)(
                result.maxAngleDistortionDegrees, diag.angleDistortionDegrees);
        }

        const float32 overlapEps = 1e-7f;
        for (size_t a = 0; a < triangleCount; ++a) {
            if (result.faces[a].uvArea <= overlapEps) continue;
            for (size_t b = a + 1; b < triangleCount; ++b) {
                if (result.faces[b].uvArea <= overlapEps) continue;
                const uint32 ai0 = doc.triangles[a * 3 + 0];
                const uint32 ai1 = doc.triangles[a * 3 + 1];
                const uint32 ai2 = doc.triangles[a * 3 + 2];
                const uint32 bi0 = doc.triangles[b * 3 + 0];
                const uint32 bi1 = doc.triangles[b * 3 + 1];
                const uint32 bi2 = doc.triangles[b * 3 + 2];
                const float32 overlap = UvTriangleOverlapArea(
                    doc.uvs[ai0], doc.uvs[ai1], doc.uvs[ai2], doc.uvs[bi0],
                    doc.uvs[bi1], doc.uvs[bi2]);
                if (overlap <= overlapEps) continue;
                result.faces[a].overlapArea += overlap;
                result.faces[b].overlapArea += overlap;
            }
        }
        for (UvFaceDiagnostic& face : result.faces) {
            if (face.overlapArea > overlapEps) {
                face.overlapping = true;
                face.overlapFraction =
                    face.overlapArea / (std::max)(face.uvArea, 1e-9f);
                ++result.overlappingFaces;
                result.maxOverlapFraction = (std::max)(
                    result.maxOverlapFraction, face.overlapFraction);
            }
        }
        outDiagnostics = std::move(result);
        return true;
    }

    /// Normalized heat in [0,1]: area distortion reaches 1 at 4x/0.25x,
    /// angle distortion reaches 1 at 45 degrees, overlap is overlap fraction.
    inline float32 EvaluateUvDiagnosticHeat(const UvFaceDiagnostic& face,
                                            UvDiagnosticMode mode) {
        float32 value = 0.0f;
        switch (mode) {
            case UvDiagnosticMode::Area:
                value = face.degenerate ? 1.0f : face.areaDistortion / 2.0f;
                break;
            case UvDiagnosticMode::Angle:
                value = face.degenerate
                            ? 1.0f
                            : face.angleDistortionDegrees / 45.0f;
                break;
            case UvDiagnosticMode::Overlap:
                value = face.overlapFraction;
                break;
        }
        if (!std::isfinite(value)) return 0.0f;
        return (std::max)(0.0f, (std::min)(1.0f, value));
    }

    /// Blue (0) -> green (0.5) -> red (1) heat colour.
    inline Vec3 EvaluateUvHeatColor(float32 heat) {
        if (!std::isfinite(heat)) heat = 0.0f;
        heat = (std::max)(0.0f, (std::min)(1.0f, heat));
        const Vec3 low(0.10f, 0.25f, 0.90f);
        const Vec3 mid(0.10f, 0.85f, 0.20f);
        const Vec3 high(0.95f, 0.15f, 0.10f);
        if (heat <= 0.5f) {
            const float32 t = heat * 2.0f;
            return low + (mid - low) * t;
        }
        const float32 t = (heat - 0.5f) * 2.0f;
        return mid + (high - mid) * t;
    }

    // ── Procedural checker texture ────────────────────────────────────

    struct UvCheckerTexture {
        uint32 width = 0;
        uint32 height = 0;
        uint32 cellsX = 0;
        uint32 cellsY = 0;
        std::vector<uint8> rgba; // width * height * 4, row 0 = v 0
    };

    namespace UvCheckerDetail {
        // 3x5 digit glyphs, bit 2 = left column, bit 0 = right column.
        inline const uint8 (*DigitGlyphs())[5] {
            static const uint8 digits[10][5] = {
                {0b111, 0b101, 0b101, 0b101, 0b111},
                {0b010, 0b110, 0b010, 0b010, 0b111},
                {0b111, 0b001, 0b111, 0b100, 0b111},
                {0b111, 0b001, 0b111, 0b001, 0b111},
                {0b101, 0b101, 0b111, 0b001, 0b001},
                {0b111, 0b100, 0b111, 0b001, 0b111},
                {0b111, 0b100, 0b111, 0b101, 0b111},
                {0b111, 0b001, 0b010, 0b010, 0b010},
                {0b111, 0b101, 0b111, 0b101, 0b111},
                {0b111, 0b101, 0b111, 0b001, 0b111}};
            return digits;
        }

        inline uint8 ToByte(float32 value) {
            const float32 clamped =
                (std::max)(0.0f, (std::min)(1.0f, value));
            return static_cast<uint8>(std::lround(clamped * 255.0f));
        }

        inline void WritePixel(std::vector<uint8>& rgba, uint32 width,
                               uint32 x, uint32 y, const Vec4& color) {
            const size_t offset =
                (static_cast<size_t>(y) * width + x) * 4;
            rgba[offset + 0] = ToByte(color.x);
            rgba[offset + 1] = ToByte(color.y);
            rgba[offset + 2] = ToByte(color.z);
            rgba[offset + 3] = ToByte(color.w);
        }

        inline void WriteRgb(std::vector<uint8>& rgba, uint32 width, uint32 x,
                             uint32 y, float32 r, float32 g, float32 b) {
            const size_t offset =
                (static_cast<size_t>(y) * width + x) * 4;
            rgba[offset + 0] = ToByte(r);
            rgba[offset + 1] = ToByte(g);
            rgba[offset + 2] = ToByte(b);
            rgba[offset + 3] = 255;
        }
    } // namespace UvCheckerDetail

    /// Generates a deterministic RGBA8 checker with grid lines and the cell's
    /// linear coordinate index drawn as decimal digits in every cell that can
    /// fit them. Fails on zero/oversized dimensions, non-positive/too-dense
    /// cells or non-finite/out-of-range colours without modifying @p out.
    inline bool GenerateUvCheckerTexture(
        UvCheckerTexture& out, uint32 width, uint32 height, uint32 cellsX,
        uint32 cellsY, uint32 gridLinePixels = 1,
        const Vec4& colorA = Vec4(0.82f, 0.82f, 0.82f, 1.0f),
        const Vec4& colorB = Vec4(0.28f, 0.30f, 0.34f, 1.0f)) {
        if (width == 0 || height == 0 || width > 8192 || height > 8192)
            return false;
        if (cellsX == 0 || cellsY == 0 || cellsX > width || cellsY > height)
            return false;
        const uint32 minCellW = width / cellsX;
        const uint32 minCellH = height / cellsY;
        if (minCellW == 0 || minCellH == 0) return false;
        if (gridLinePixels >= minCellW || gridLinePixels >= minCellH)
            return false;
        for (float32 component : {colorA.x, colorA.y, colorA.z, colorA.w,
                                  colorB.x, colorB.y, colorB.z, colorB.w}) {
            if (!std::isfinite(component) || component < 0.0f ||
                component > 1.0f)
                return false;
        }

        UvCheckerTexture texture;
        texture.width = width;
        texture.height = height;
        texture.cellsX = cellsX;
        texture.cellsY = cellsY;
        texture.rgba.assign(static_cast<size_t>(width) * height * 4, 255);
        const Vec4 gridColor(0.06f, 0.06f, 0.07f, 1.0f);

        for (uint32 y = 0; y < height; ++y) {
            const uint32 cy =
                static_cast<uint32>((static_cast<uint64>(y) * cellsY) /
                                    height);
            const uint32 y0 = static_cast<uint32>(
                (static_cast<uint64>(cy) * height) / cellsY);
            const uint32 y1 = static_cast<uint32>(
                (static_cast<uint64>(cy + 1) * height) / cellsY);
            const bool lineY = gridLinePixels > 0 &&
                               ((y - y0) < gridLinePixels ||
                                (y1 - 1 - y) < gridLinePixels);
            for (uint32 x = 0; x < width; ++x) {
                const uint32 cx = static_cast<uint32>(
                    (static_cast<uint64>(x) * cellsX) / width);
                const uint32 x0 = static_cast<uint32>(
                    (static_cast<uint64>(cx) * width) / cellsX);
                const uint32 x1 = static_cast<uint32>(
                    (static_cast<uint64>(cx + 1) * width) / cellsX);
                const bool lineX = gridLinePixels > 0 &&
                                   ((x - x0) < gridLinePixels ||
                                    (x1 - 1 - x) < gridLinePixels);
                if (lineX || lineY) {
                    UvCheckerDetail::WritePixel(texture.rgba, width, x, y,
                                                gridColor);
                } else {
                    const Vec4& base =
                        ((cx + cy) & 1u) ? colorB : colorA;
                    UvCheckerDetail::WritePixel(texture.rgba, width, x, y,
                                                base);
                }
            }
        }

        // Coordinate digits per cell (linear cell index).
        const uint8 (*glyphs)[5] = UvCheckerDetail::DigitGlyphs();
        for (uint32 cy = 0; cy < cellsY; ++cy) {
            const uint32 y0 = static_cast<uint32>(
                (static_cast<uint64>(cy) * height) / cellsY);
            const uint32 y1 = static_cast<uint32>(
                (static_cast<uint64>(cy + 1) * height) / cellsY);
            const uint32 cellH = y1 - y0;
            for (uint32 cx = 0; cx < cellsX; ++cx) {
                const uint32 x0 = static_cast<uint32>(
                    (static_cast<uint64>(cx) * width) / cellsX);
                const uint32 x1 = static_cast<uint32>(
                    (static_cast<uint64>(cx + 1) * width) / cellsX);
                const uint32 cellW = x1 - x0;
                const std::string label =
                    std::to_string(cx + cy * cellsX);
                const uint32 columns =
                    static_cast<uint32>(label.size()) * 4 - 1;
                if (cellW <= 4 || cellH <= 4) continue;
                const uint32 scaleW = (cellW - 4) / columns;
                const uint32 scaleH = (cellH - 4) / 5;
                const uint32 scale = (std::min)(scaleW, scaleH);
                if (scale == 0) continue;
                const uint32 glyphW = columns * scale;
                const uint32 glyphH = 5 * scale;
                const uint32 startX = x0 + (cellW - glyphW) / 2;
                const uint32 startY = y0 + (cellH - glyphH) / 2;

                const Vec4& base =
                    ((cx + cy) & 1u) ? colorB : colorA;
                const float32 luminance =
                    0.2126f * base.x + 0.7152f * base.y + 0.0722f * base.z;
                const float32 ink = luminance > 0.45f ? 0.05f : 0.95f;

                for (size_t ci = 0; ci < label.size(); ++ci) {
                    const int digit = label[ci] - '0';
                    if (digit < 0 || digit > 9) continue;
                    const uint32 charBaseX =
                        startX + static_cast<uint32>(ci) * 4 * scale;
                    for (uint32 gy = 0; gy < 5; ++gy) {
                        const uint8 row = glyphs[digit][gy];
                        for (uint32 gx = 0; gx < 3; ++gx) {
                            if ((row & (1u << (2 - gx))) == 0) continue;
                            for (uint32 sy = 0; sy < scale; ++sy) {
                                for (uint32 sx = 0; sx < scale; ++sx) {
                                    const uint32 px =
                                        charBaseX + gx * scale + sx;
                                    const uint32 py =
                                        startY + (4 - gy) * scale + sy;
                                    if (px >= x1 || py >= y1) continue;
                                    UvCheckerDetail::WriteRgb(
                                        texture.rgba, width, px, py, ink, ink,
                                        ink);
                                }
                            }
                        }
                    }
                }
            }
        }
        out = std::move(texture);
        return true;
    }

    /// Helper for tests/UI: reads one RGBA texel (bounds-checked).
    inline bool SampleUvCheckerTexel(const UvCheckerTexture& texture,
                                     uint32 x, uint32 y, uint8 outRgba[4]) {
        if (x >= texture.width || y >= texture.height) return false;
        const size_t offset = (static_cast<size_t>(y) * texture.width + x) * 4;
        if (offset + 4 > texture.rgba.size()) return false;
        for (int i = 0; i < 4; ++i) outRgba[i] = texture.rgba[offset + i];
        return true;
    }

} // namespace Engine
