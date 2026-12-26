#include "engine_agent/capi.h"

#include <stddef.h>

/* C translation unit proves capi.h is consumable without C++ extensions. */
int engine_agent_c_abi_error_info_size(void) {
    return (int)sizeof(EngineAgentErrorInfo);
}

int engine_agent_c_abi_create_desc_size(void) {
    return (int)sizeof(EngineAgentCreateDesc);
}

int engine_agent_c_abi_entity_handle_size(void) {
    return (int)sizeof(EngineAgentEntityHandle);
}

int engine_agent_c_abi_call_version(void) {
    return EngineAgent_GetAbiVersion();
}
