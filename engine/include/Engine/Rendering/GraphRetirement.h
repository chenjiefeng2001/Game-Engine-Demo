#pragma once

#include <cstdint>

namespace Engine::Rendering {

struct GraphRetirementTicket {
    uint64_t execution_id = 0;
    uint64_t surface_generation = 0;
    uintptr_t render_target_fbo = 0;
    bool completed = false;
};

} // namespace Engine::Rendering