#pragma once

/**
 * @file ViewportMeasurement.h
 * @brief Session-only ruler state for the native viewport (9.335).
 *
 * Mirrors the managed editor's measurement gestures without UI dependencies:
 * Distance uses two surface picks, Angle uses three picks (ray A end, shared
 * vertex, ray B end). Completed annotations stay until cleared; disabled mode
 * drops the half-picked points but keeps completed segments.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace Engine {

    enum class MeasurementMode : uint8 {
        Distance = 0,
        Angle = 1,
    };

    struct MeasurementSegment {
        Vec3 start{};
        Vec3 vertex{};
        Vec3 end{};
        bool angle = false;

        float Length() const {
            return Vec3::Length(Vec3(end.x - start.x, end.y - start.y,
                                     end.z - start.z));
        }

        bool TryGetAngleDegrees(float& outDegrees) const {
            if (!angle) return false;
            const Vec3 toStart(start.x - vertex.x, start.y - vertex.y,
                               start.z - vertex.z);
            const Vec3 toEnd(end.x - vertex.x, end.y - vertex.y,
                             end.z - vertex.z);
            const float lenA = Vec3::Length(toStart);
            const float lenB = Vec3::Length(toEnd);
            const float product = lenA * lenB;
            if (!std::isfinite(product) || product <= 1e-8f) return false;
            float cosine = Vec3::Dot(toStart, toEnd) / product;
            if (!std::isfinite(cosine)) return false;
            cosine = std::clamp(cosine, -1.0f, 1.0f);
            outDegrees = std::acos(cosine) * 57.29577951308232f;
            return std::isfinite(outDegrees);
        }
    };

    class MeasurementState {
    public:
        static constexpr size_t kMaxCompleted = 64;

        void SetEnabled(bool enabled) {
            if (m_Enabled == enabled) return;
            m_Enabled = enabled;
            ResetPending();
        }
        bool IsEnabled() const noexcept { return m_Enabled; }
        void ToggleEnabled() { SetEnabled(!m_Enabled); }

        void SetMode(MeasurementMode mode) {
            if (m_Mode == mode) return;
            m_Mode = mode;
            ResetPending();
        }
        MeasurementMode GetMode() const noexcept { return m_Mode; }

        /// Adds one surface point when enabled. Non-finite points rejected.
        bool AddPoint(const Vec3& world) {
            if (!m_Enabled) return false;
            if (!IsFinite(world)) return false;
            if (m_Mode == MeasurementMode::Angle) {
                if (!m_Start) {
                    m_Start = world;
                } else if (!m_Vertex) {
                    m_Vertex = world;
                } else if (!m_End) {
                    m_End = world;
                    MeasurementSegment segment;
                    segment.start = *m_Start;
                    segment.vertex = *m_Vertex;
                    segment.end = world;
                    segment.angle = true;
                    PushCompleted(segment);
                } else {
                    m_Start = world;
                    m_Vertex.reset();
                    m_End.reset();
                }
            } else {
                if (!m_Start) {
                    m_Start = world;
                } else if (!m_End) {
                    m_End = world;
                    MeasurementSegment segment;
                    segment.start = *m_Start;
                    segment.end = world;
                    segment.angle = false;
                    PushCompleted(segment);
                } else {
                    m_Start = world;
                    m_Vertex.reset();
                    m_End.reset();
                }
            }
            return true;
        }

        /// Drops the pending last pick, or the newest completed annotation
        /// when no pick is pending. Remaining completed annotations re-anchor
        /// the pending endpoints (managed RemoveLastMeasure semantics).
        bool RemoveLast() {
            if (!m_Start && !m_Vertex && !m_End && m_Completed.empty())
                return false;
            if (m_Start && !m_End) {
                if (m_Vertex)
                    m_Vertex.reset();
                else
                    m_Start.reset();
            } else {
                if (!m_Completed.empty()) m_Completed.pop_back();
                ApplyPendingFrom(m_Completed.empty() ? nullptr
                                                     : &m_Completed.back());
            }
            return true;
        }

        void Clear() {
            ResetPending();
            m_Completed.clear();
        }

        bool HasPendingStart() const noexcept { return m_Start.has_value(); }
        bool HasPendingVertex() const noexcept { return m_Vertex.has_value(); }
        bool HasPendingEnd() const noexcept { return m_End.has_value(); }
        const Vec3* GetPendingStart() const noexcept {
            return m_Start ? &*m_Start : nullptr;
        }
        const Vec3* GetPendingVertex() const noexcept {
            return m_Vertex ? &*m_Vertex : nullptr;
        }
        const Vec3* GetPendingEnd() const noexcept {
            return m_End ? &*m_End : nullptr;
        }

        bool TryGetPendingDistance(float& outDistance) const {
            if (!m_Start || !m_End || m_Vertex) return false;
            outDistance = Vec3::Length(Vec3(m_End->x - m_Start->x,
                                           m_End->y - m_Start->y,
                                           m_End->z - m_Start->z));
            return std::isfinite(outDistance);
        }

        bool TryGetPendingAngle(float& outDegrees) const {
            if (!m_Start || !m_Vertex || !m_End) return false;
            MeasurementSegment segment;
            segment.start = *m_Start;
            segment.vertex = *m_Vertex;
            segment.end = *m_End;
            segment.angle = true;
            return segment.TryGetAngleDegrees(outDegrees);
        }

        const std::vector<MeasurementSegment>& GetCompleted() const noexcept {
            return m_Completed;
        }
        size_t GetCompletedCount() const noexcept { return m_Completed.size(); }

        /// Replaces completed annotations from persisted state (finite points
        /// only; invalid entries are dropped, capacity capped like AddPoint).
        /// Any half-picked pending points reset so restored segments are not
        /// drawn twice.
        void SetCompleted(const std::vector<MeasurementSegment>& segments) {
            m_Completed.clear();
            for (const auto& segment : segments) {
                if (!IsFinite(segment.start) || !IsFinite(segment.vertex) ||
                    !IsFinite(segment.end))
                    continue;
                m_Completed.push_back(segment);
                if (m_Completed.size() > kMaxCompleted)
                    m_Completed.erase(m_Completed.begin());
            }
            ResetPending();
        }

        bool HasAnnotations() const noexcept {
            return m_Start.has_value() || m_Vertex.has_value() ||
                   m_End.has_value() || !m_Completed.empty();
        }

    private:
        static bool IsFinite(const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) &&
                   std::isfinite(v.z);
        }

        void ResetPending() {
            m_Start.reset();
            m_Vertex.reset();
            m_End.reset();
        }

        void ApplyPendingFrom(const MeasurementSegment* segment) {
            if (!segment) {
                ResetPending();
                return;
            }
            m_Start = segment->start;
            if (segment->angle)
                m_Vertex = segment->vertex;
            else
                m_Vertex.reset();
            m_End = segment->end;
        }

        void PushCompleted(const MeasurementSegment& segment) {
            m_Completed.push_back(segment);
            if (m_Completed.size() > kMaxCompleted)
                m_Completed.erase(m_Completed.begin());
        }

        bool m_Enabled = false;
        MeasurementMode m_Mode = MeasurementMode::Distance;
        std::optional<Vec3> m_Start;
        std::optional<Vec3> m_Vertex;
        std::optional<Vec3> m_End;
        std::vector<MeasurementSegment> m_Completed;
    };

} // namespace Engine
