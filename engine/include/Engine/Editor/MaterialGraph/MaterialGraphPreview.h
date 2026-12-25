#pragma once

/**
 * @file MaterialGraphPreview.h
 * @brief Deterministic CPU RGBA8 sphere preview for PBR material graphs
 *        (9.417).
 *
 * Renders an orthographic sphere with equirectangular UVs, tangent-space normal
 * mapping, Blinn-Phong lighting driven by the evaluated MaterialSurface, and a
 * procedural checkerboard background. No GPU/ImGui dependency: the RGBA8 image
 * can be uploaded directly to a texture. Invalid settings, invalid graphs,
 * non-finite evaluations and texture sampling failures fail closed without
 * modifying the output image.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphCompiler.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Engine {
namespace MaterialGraph {

    struct MaterialPreviewSettings {
        uint32 width = 256;
        uint32 height = 256;
        float32 time = 0.0f;
        /// View-space light direction; normalized internally.
        Vec3 lightDirection{0.4f, 0.6f, 0.7f};
        float32 sphereRadius = 0.82f;
        float32 ambient = 0.16f;
        float32 diffuse = 0.85f;
        float32 specular = 0.45f;
        bool showBackground = true;
        uint32 backgroundCellSize = 16;
        uint8 backgroundDark = 110;
        uint8 backgroundLight = 138;
    };

    struct MaterialPreviewImage {
        uint32 width = 0;
        uint32 height = 0;
        /// width * height * 4 bytes, row 0 is the top of the image.
        std::vector<uint8> rgba;

        bool Valid() const {
            return width > 0 && height > 0 &&
                   rgba.size() == static_cast<size_t>(width) * height * 4;
        }

        const uint8* Pixel(uint32 x, uint32 y) const {
            if (!Valid() || x >= width || y >= height) return nullptr;
            return &rgba[(static_cast<size_t>(y) * width + x) * 4];
        }

        uint8* Pixel(uint32 x, uint32 y) {
            if (!Valid() || x >= width || y >= height) return nullptr;
            return &rgba[(static_cast<size_t>(y) * width + x) * 4];
        }
    };

    namespace PreviewDetail {

        inline uint8 ToByte(float32 linear) {
            if (!std::isfinite(linear)) return 0;
            const float32 clamped = (std::max)(0.0f, (std::min)(1.0f, linear));
            const float32 encoded = std::pow(clamped, 1.0f / 2.2f);
            const int32 value = static_cast<int32>(encoded * 255.0f + 0.5f);
            return static_cast<uint8>((std::max)(0, (std::min)(255, value)));
        }

        inline bool ValidateSettings(const MaterialPreviewSettings& settings) {
            if (settings.width == 0 || settings.height == 0) return false;
            if (settings.width > 2048 || settings.height > 2048) return false;
            const uint64 pixels = static_cast<uint64>(settings.width) *
                                  static_cast<uint64>(settings.height);
            if (pixels > 4ull * 1024ull * 1024ull) return false;
            if (!std::isfinite(settings.time)) return false;
            if (!std::isfinite(settings.lightDirection.x) ||
                !std::isfinite(settings.lightDirection.y) ||
                !std::isfinite(settings.lightDirection.z))
                return false;
            if (Vec3::Length(settings.lightDirection) <= 1e-6f) return false;
            if (!std::isfinite(settings.sphereRadius) ||
                settings.sphereRadius <= 0.0f ||
                settings.sphereRadius > 1.0f)
                return false;
            if (!std::isfinite(settings.ambient) ||
                !std::isfinite(settings.diffuse) ||
                !std::isfinite(settings.specular))
                return false;
            if (settings.ambient < 0.0f || settings.diffuse < 0.0f ||
                settings.specular < 0.0f)
                return false;
            if (settings.backgroundCellSize == 0) return false;
            return true;
        }

        inline void WritePixel(MaterialPreviewImage& image, uint32 x, uint32 y,
                               uint8 r, uint8 g, uint8 b, uint8 a) {
            uint8* pixel = image.Pixel(x, y);
            if (!pixel) return;
            pixel[0] = r;
            pixel[1] = g;
            pixel[2] = b;
            pixel[3] = a;
        }

    } // namespace PreviewDetail

    /// Renders the graph into @p outImage. On any failure the previous contents
    /// of @p outImage are preserved and false is returned.
    inline bool RenderMaterialGraphPreview(
        const MaterialGraph& graph, const MaterialPreviewSettings& settings,
        const std::function<bool(const std::string&, const Vec2&, Vec4&)>&
            sampleTexture,
        MaterialPreviewImage& outImage,
        std::vector<MaterialGraphIssue>* outIssues = nullptr) {
        using namespace PreviewDetail;
        if (outIssues) outIssues->clear();
        if (!ValidateSettings(settings)) return false;
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(graph, issues)) {
            if (outIssues) *outIssues = std::move(issues);
            return false;
        }
        PreparedMaterialEvaluation prepared;
        if (!PrepareMaterialGraphEvaluation(graph, prepared)) {
            if (outIssues) {
                outIssues->push_back(
                    {MaterialIssueSeverity::Error, "preview.prepare.failed", 0,
                     0, "Material graph could not be prepared for preview."});
            }
            return false;
        }

        MaterialPreviewImage rendered;
        rendered.width = settings.width;
        rendered.height = settings.height;
        rendered.rgba.resize(static_cast<size_t>(settings.width) *
                             settings.height * 4u);

        const float32 halfPixels =
            static_cast<float32>((std::max)(settings.width, settings.height)) *
            0.5f;
        const float32 centerX = static_cast<float32>(settings.width) * 0.5f;
        const float32 centerY = static_cast<float32>(settings.height) * 0.5f;
        const float32 radius = settings.sphereRadius;
        const float32 radiusSquared = radius * radius;
        const Vec3 light = Vec3::Normalize(settings.lightDirection);
        const Vec3 view(0.0f, 0.0f, 1.0f);
        const Vec3 halfVector = Vec3::Normalize(light + view);

        for (uint32 y = 0; y < settings.height; ++y) {
            for (uint32 x = 0; x < settings.width; ++x) {
                const uint32 dark = settings.backgroundDark;
                const uint32 lightBg = settings.backgroundLight;
                uint8 br = static_cast<uint8>(
                    (((x / settings.backgroundCellSize) +
                      (y / settings.backgroundCellSize)) &
                     1u)
                        ? lightBg
                        : dark);
                uint8 bg = br;
                uint8 bb = br;
                uint8 ba = settings.showBackground ? 255u : 0u;
                if (!settings.showBackground) {
                    br = 0;
                    bg = 0;
                    bb = 0;
                }

                const float32 px =
                    (static_cast<float32>(x) + 0.5f - centerX) / halfPixels;
                const float32 py =
                    (centerY - static_cast<float32>(y) - 0.5f) / halfPixels;
                const float32 distSquared = px * px + py * py;
                if (distSquared > radiusSquared) {
                    WritePixel(rendered, x, y, br, bg, bb, ba);
                    continue;
                }

                // Sphere geometry and equirectangular UVs.
                const float32 pz =
                    std::sqrt((std::max)(0.0f, radiusSquared - distSquared));
                const Vec3 geometric =
                    Vec3::Normalize(Vec3(px, py, pz));
                const float32 u = 0.5f +
                                  std::atan2(geometric.x, geometric.z) /
                                      (2.0f * 3.14159265358979323846f);
                const float32 v =
                    0.5f + std::asin((std::max)(
                               -1.0f, (std::min)(1.0f, geometric.y))) /
                               3.14159265358979323846f;

                // Tangent basis with a pole-safe fallback for the up vector.
                const Vec3 referenceUp =
                    std::fabs(geometric.y) > 0.95f ? Vec3(0.0f, 0.0f, 1.0f)
                                                   : Vec3(0.0f, 1.0f, 0.0f);
                const Vec3 tangent =
                    Vec3::Normalize(Vec3::Cross(referenceUp, geometric));
                const Vec3 bitangent = Vec3::Cross(geometric, tangent);

                MaterialEvaluationContext context;
                context.uv = Vec2(u, v);
                context.time = settings.time;
                context.normal = geometric;
                context.viewDirection = view;
                context.sampleTexture = sampleTexture;
                MaterialSurface surface;
                if (!EvaluatePreparedMaterialGraph(graph, prepared, context,
                                                   surface)) {
                    // A graph-level failure is deterministic for every pixel;
                    // abort immediately and preserve the previous image.
                    return false;
                }
                if (!surface.IsFinite()) return false;

                const Vec3 tangentNormal(surface.normal.x, surface.normal.y,
                                         surface.normal.z);
                const Vec3 normal =
                    Vec3::Normalize(tangent * tangentNormal.x +
                                    bitangent * tangentNormal.y +
                                    geometric * tangentNormal.z);

                const float32 nDotL = (std::max)(0.0f, Vec3::Dot(normal, light));
                const float32 nDotH =
                    (std::max)(0.0f, Vec3::Dot(normal, halfVector));
                const float32 metallic =
                    (std::max)(0.0f, (std::min)(1.0f, surface.metallic));
                const float32 roughness =
                    (std::max)(0.0f, (std::min)(1.0f, surface.roughness));
                const float32 oneMinusRough = 1.0f - roughness;
                const float32 shininess =
                    8.0f + 120.0f * (oneMinusRough * oneMinusRough);
                const float32 specStrength =
                    settings.specular * (0.25f + 0.75f * oneMinusRough);

                const float32 baseR =
                    (std::max)(0.0f, surface.baseColor.x);
                const float32 baseG =
                    (std::max)(0.0f, surface.baseColor.y);
                const float32 baseB =
                    (std::max)(0.0f, surface.baseColor.z);
                const float32 diffuseScale = 1.0f - metallic;
                const float32 ao =
                    (std::max)(0.0f, (std::min)(1.0f, surface.ao));

                const float32 specR =
                    ((std::max)(0.0f, surface.baseColor.x) * metallic +
                     0.04f * diffuseScale) *
                    std::pow(nDotH, shininess) * specStrength;
                const float32 specG =
                    ((std::max)(0.0f, surface.baseColor.y) * metallic +
                     0.04f * diffuseScale) *
                    std::pow(nDotH, shininess) * specStrength;
                const float32 specB =
                    ((std::max)(0.0f, surface.baseColor.z) * metallic +
                     0.04f * diffuseScale) *
                    std::pow(nDotH, shininess) * specStrength;

                const float32 ambientScale =
                    settings.ambient * ao * (0.55f + 0.45f * diffuseScale);
                const float32 diffuseScaleLight =
                    settings.diffuse * nDotL * ao * diffuseScale;

                const float32 litR =
                    (std::max)(0.0f, surface.emissive.x) +
                    baseR * (ambientScale + diffuseScaleLight) + specR;
                const float32 litG =
                    (std::max)(0.0f, surface.emissive.y) +
                    baseG * (ambientScale + diffuseScaleLight) + specG;
                const float32 litB =
                    (std::max)(0.0f, surface.emissive.z) +
                    baseB * (ambientScale + diffuseScaleLight) + specB;

                const float32 alpha =
                    (std::max)(0.0f, (std::min)(1.0f, surface.alpha));
                const float32 bgR = static_cast<float32>(br) / 255.0f;
                const float32 bgG = static_cast<float32>(bg) / 255.0f;
                const float32 bgB = static_cast<float32>(bb) / 255.0f;
                // Blend in display space against the checker background.
                const float32 finalR =
                    ToByte(litR) / 255.0f * alpha + bgR * (1.0f - alpha);
                const float32 finalG =
                    ToByte(litG) / 255.0f * alpha + bgG * (1.0f - alpha);
                const float32 finalB =
                    ToByte(litB) / 255.0f * alpha + bgB * (1.0f - alpha);
                const uint8 outR = static_cast<uint8>(
                    (std::max)(0.0f, (std::min)(1.0f, finalR)) * 255.0f +
                    0.5f);
                const uint8 outG = static_cast<uint8>(
                    (std::max)(0.0f, (std::min)(1.0f, finalG)) * 255.0f +
                    0.5f);
                const uint8 outB = static_cast<uint8>(
                    (std::max)(0.0f, (std::min)(1.0f, finalB)) * 255.0f +
                    0.5f);
                WritePixel(rendered, x, y, outR, outG, outB, 255u);
            }
        }

        outImage = std::move(rendered);
        if (outIssues) outIssues->clear();
        return true;
    }

} // namespace MaterialGraph
} // namespace Engine
