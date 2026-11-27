#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace editor_bridge {

struct RetiredViewportResource {
    uint64_t viewport_id = 0;
    uint64_t surface_generation = 0;
    uint32_t cpu_references = 0;
    uint32_t gpu_references = 0;
    uint32_t readback_references = 0;
    bool released = false;
};

class ViewportResourceRetirementQueue {
public:
    uint64_t Retire(uint64_t viewportId, uint64_t surfaceGeneration,
                    uint32_t cpuReferences, uint32_t gpuReferences,
                    uint32_t readbackReferences) {
        RetiredViewportResource record{viewportId, surfaceGeneration,
            cpuReferences, gpuReferences, readbackReferences, false};
        m_Records.push_back(record);
        return m_Records.size();
    }

    void ReleaseCpu(uint64_t recordId) { dec(recordId, 0); }
    void ReleaseGpu(uint64_t recordId) { dec(recordId, 1); }
    void ReleaseReadback(uint64_t recordId) { dec(recordId, 2); }

    bool IsEligible(uint64_t recordId) const {
        const auto& record = m_Records.at(recordId - 1);
        return !record.released && record.cpu_references == 0 &&
               record.gpu_references == 0 && record.readback_references == 0;
    }

    std::vector<uint64_t> TakeEligible() {
        std::vector<uint64_t> ids;
        for (size_t i = 0; i < m_Records.size(); ++i) {
            auto& record = m_Records[i];
            if (!record.released && record.cpu_references == 0 &&
                record.gpu_references == 0 && record.readback_references == 0) {
                record.released = true;
                ids.push_back(i + 1);
            }
        }
        return ids;
    }

    size_t Count() const { return m_Records.size(); }
    const RetiredViewportResource& At(uint64_t id) const {
        return m_Records.at(id - 1);
    }

private:
    void dec(uint64_t recordId, int kind) {
        auto& record = m_Records.at(recordId - 1);
        uint32_t* refs = kind == 0 ? &record.cpu_references
            : kind == 1 ? &record.gpu_references
            : &record.readback_references;
        if (*refs > 0) --*refs;
    }
    std::vector<RetiredViewportResource> m_Records;
};

} // namespace editor_bridge