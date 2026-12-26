# EngineAgent — native in-process AI Agent SDK core (AI-0 / 9.440+).
# Independent module: pure C ABI surface (engine_agent/capi.h) + C++ core.
add_library(EngineAgent STATIC
    src/AgentCore.cpp
    src/AgentCore.h
    src/EngineAgentCapi.cpp
)
target_include_directories(EngineAgent PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(EngineAgent PUBLIC EngineCore)
