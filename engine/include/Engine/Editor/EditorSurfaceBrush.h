#pragma once

/**
 * @file EditorSurfaceBrush.h
 * @brief Shared 3D surface brush kernel (9.406).
 *
 * Pure logic reused by weight painting (M4) and sculpting (M5): a pluggable
 * ray-hit provider interface, deterministic falloff curves, X/Y/Z mirror
 * symmetry around a pivot, and a lazy-mouse spacing sampler. All entry points
 * reject non-finite or otherwise invalid input without mutating state.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace Engine {

    // ── Pluggable surface hit provider ────────────────────────────────

    struct SurfaceBrushRay {
        Vec3 origin{0.0f, 0.0f, 0.0f};
        Vec3 direction{0.0f, 0.0f, -1.0f}; // normalized by the helper below
        float32 maxDistance = (std::numeric_limits<float32>::max)();
    };

    struct SurfaceBrushHit {
        Vec3 position{0.0f, 0.0f, 0.0f};
        Vec3 normal{0.0f, 1.0f, 0.0f};
        float32 distance = 0.0f;
        uint32 primitiveId = 0;
    };

    /// Implementations may be a triangle mesh, a BVH, a depth buffer or a
    /// signed-distance field; the brush kernel only depends on this interface.
    class ISurfaceBrushHitProvider {
    public:
        virtual ~ISurfaceBrushHitProvider() = default;

        /// Return true and fill @p outHit when the normalized ray hits within
        /// @p ray.maxDistance. Must not mutate @p outHit on a miss.
        virtual bool RaycastSurface(const SurfaceBrushRay& ray,
                                    SurfaceBrushHit& outHit) const = 0;
    };

    inline bool IsFinite(const Vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    /// Validates and normalizes a ray, then queries @p provider. Fail-closed:
    /// invalid input or an invalid provider result returns false and leaves
    /// @p outHit untouched.
    inline bool RaycastSurfaceBrush(const ISurfaceBrushHitProvider& provider,
                                    const Vec3& origin, const Vec3& direction,
                                    float32 maxDistance,
                                    SurfaceBrushHit& outHit) {
        if (!IsFinite(origin) || !IsFinite(direction) ||
            !std::isfinite(maxDistance) || maxDistance < 0.0f)
            return false;
        const float32 lengthSq = Vec3::LengthSq(direction);
        if (lengthSq < 1e-12f) return false;
        SurfaceBrushRay ray;
        ray.origin = origin;
        ray.direction = direction / std::sqrt(lengthSq);
        ray.maxDistance = maxDistance;
        SurfaceBrushHit hit;
        if (!provider.RaycastSurface(ray, hit)) return false;
        if (!IsFinite(hit.position) || !IsFinite(hit.normal) ||
            !std::isfinite(hit.distance) || hit.distance < 0.0f ||
            hit.distance > maxDistance)
            return false;
        outHit = hit;
        return true;
    }

    // ── Falloff curves ────────────────────────────────────────────────

    enum class BrushFalloff {
        Linear,    ///< 1 - t
        Smooth,    ///< (1 - t)^2 * (1 + 2t), smoothstep complement
        Sharp,     ///< (1 - t)^4
        Spherical  ///< sqrt(1 - t^2)
    };

    /// Evaluates a falloff curve at normalized distance @p t in [0, 1].
    /// t <= 0 returns 1, t >= 1 returns 0, non-finite input returns 0.
    inline float32 EvaluateBrushFalloff(BrushFalloff curve, float32 t) {
        if (!std::isfinite(t)) return 0.0f;
        if (t <= 0.0f) return 1.0f;
        if (t >= 1.0f) return 0.0f;
        const float32 inv = 1.0f - t;
        switch (curve) {
            case BrushFalloff::Linear:
                return inv;
            case BrushFalloff::Smooth:
                return inv * inv * (1.0f + 2.0f * t);
            case BrushFalloff::Sharp: {
                const float32 inv2 = inv * inv;
                return inv2 * inv2;
            }
            case BrushFalloff::Spherical:
                return std::sqrt(1.0f - t * t);
        }
        return 0.0f;
    }

    /// Brush influence at @p point for a spherical stamp centred at @p center
    /// with @p radius and @p strength. Non-positive/invalid radius or
    /// non-finite inputs return 0.
    inline float32 EvaluateBrushInfluence(const Vec3& point, const Vec3& center,
                                          float32 radius, float32 strength,
                                          BrushFalloff curve) {
        if (!IsFinite(point) || !IsFinite(center) || !std::isfinite(radius) ||
            radius <= 0.0f || !std::isfinite(strength))
            return 0.0f;
        const float32 distance = Vec3::Length(point - center);
        if (distance >= radius) return 0.0f;
        return strength *
               EvaluateBrushFalloff(curve, distance / radius);
    }

    // ── X/Y/Z mirror symmetry ─────────────────────────────────────────

    struct BrushSymmetrySettings {
        bool mirrorX = false;
        bool mirrorY = false;
        bool mirrorZ = false;
        Vec3 pivot{0.0f, 0.0f, 0.0f};
    };

    /// Expands @p position into up to 8 unique positions mirrored across the
    /// enabled axes around @p symmetry.pivot (original first, deterministic
    /// X/Y/Z bit order). Non-finite input returns an empty vector.
    inline std::vector<Vec3> ExpandBrushSymmetry(
        const Vec3& position, const BrushSymmetrySettings& symmetry) {
        std::vector<Vec3> result;
        if (!IsFinite(position) || !IsFinite(symmetry.pivot)) return result;
        const bool axes[3] = {symmetry.mirrorX, symmetry.mirrorY,
                              symmetry.mirrorZ};
        for (int mask = 0; mask < 8; ++mask) {
            if ((mask & 1) && !axes[0]) continue;
            if ((mask & 2) && !axes[1]) continue;
            if ((mask & 4) && !axes[2]) continue;
            Vec3 p = position;
            if (mask & 1) p.x = 2.0f * symmetry.pivot.x - p.x;
            if (mask & 2) p.y = 2.0f * symmetry.pivot.y - p.y;
            if (mask & 4) p.z = 2.0f * symmetry.pivot.z - p.z;
            bool duplicate = false;
            for (const Vec3& existing : result) {
                if (Vec3::LengthSq(existing - p) <= 1e-12f) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) result.push_back(p);
        }
        return result;
    }

    // ── Lazy mouse spacing sampler ────────────────────────────────────

    /// Emits stroke samples every @c spacing world units along the (optionally
    /// lagged) cursor path. Deterministic and fail-closed: invalid input leaves
    /// the sampler untouched.
    class LazyMouseSampler {
    public:
        static constexpr size_t kMaxSamplesPerAdvance = 65536;

        LazyMouseSampler() = default;
        LazyMouseSampler(float32 spacing, float32 lazyFactor = 0.0f) {
            Configure(spacing, lazyFactor);
        }

        /// @p spacing must be finite and > 0; @p lazyFactor must be finite and
        /// in [0, 1). On rejection the previous configuration is preserved.
        bool Configure(float32 spacing, float32 lazyFactor = 0.0f) {
            if (!std::isfinite(spacing) || spacing <= 0.0f ||
                !std::isfinite(lazyFactor) || lazyFactor < 0.0f ||
                lazyFactor >= 1.0f)
                return false;
            m_Spacing = spacing;
            m_LazyFactor = lazyFactor;
            return true;
        }

        /// Starts a stroke at @p start. Optionally appends @p start as the
        /// first sample. Rejects non-finite start or an active sampler.
        bool Begin(const Vec3& start, std::vector<Vec3>* outSamples = nullptr) {
            if (m_Active || !IsFinite(start)) return false;
            m_Cursor = start;
            m_Active = true;
            m_DistanceSinceSample = 0.0f;
            if (outSamples) outSamples->push_back(start);
            return true;
        }

        /// Advances the stroke to @p point, appending interpolated samples to
        /// @p outSamples. Returns false (with no output) on invalid input.
        bool Advance(const Vec3& point, std::vector<Vec3>& outSamples) {
            if (!m_Active || !IsFinite(point)) return false;

            Vec3 target = point;
            if (m_LazyFactor > 0.0f) {
                target = m_Cursor + (point - m_Cursor) * (1.0f - m_LazyFactor);
            }
            const Vec3 segment = target - m_Cursor;
            const float32 length = Vec3::Length(segment);
            if (length <= 0.0f) return true;

            // Bound the output before appending anything.
            const float32 total = m_DistanceSinceSample + length;
            const size_t count =
                static_cast<size_t>(std::floor(total / m_Spacing)) + 1;
            if (count > kMaxSamplesPerAdvance) return false;

            const Vec3 direction = segment / length;
            float32 remaining = length;
            Vec3 position = m_Cursor;
            while (m_DistanceSinceSample + remaining >= m_Spacing) {
                const float32 need = m_Spacing - m_DistanceSinceSample;
                position = position + direction * need;
                outSamples.push_back(position);
                remaining -= need;
                m_DistanceSinceSample = 0.0f;
            }
            m_DistanceSinceSample += remaining;
            m_Cursor = target;
            return true;
        }

        void End() {
            m_Active = false;
            m_DistanceSinceSample = 0.0f;
        }

        bool IsActive() const { return m_Active; }
        float32 Spacing() const { return m_Spacing; }
        float32 LazyFactor() const { return m_LazyFactor; }
        float32 DistanceSinceSample() const { return m_DistanceSinceSample; }
        const Vec3& Cursor() const { return m_Cursor; }

    private:
        bool m_Active = false;
        float32 m_Spacing = 0.1f;
        float32 m_LazyFactor = 0.0f;
        float32 m_DistanceSinceSample = 0.0f;
        Vec3 m_Cursor{0.0f, 0.0f, 0.0f};
    };

} // namespace Engine
