# EngineAgent — native in-process AI Agent SDK core (AI-0 / 9.440+).
# Independent module: pure C ABI surface (engine_agent/capi.h) + C++ core.
add_library(EngineAgent STATIC
    src/AgentCore.cpp
    src/AgentCore.h
    src/EngineAgentCapi.cpp
)
target_include_directories(EngineAgent PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(EngineAgent PUBLIC EngineCore)

# Native shared library exposing the stable C ABI for managed/.NET P/Invoke
# (the C# SDK resolves EngineAgentNative). Compiled with ENGINE_AGENT_EXPORTS
# so ENGINE_AGENT_API expands to dllexport on Windows.
add_library(EngineAgentNative SHARED
    src/AgentCore.cpp
    src/AgentCore.h
    src/EngineAgentCapi.cpp
)
target_include_directories(EngineAgentNative PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(EngineAgentNative PRIVATE EngineCore)
target_compile_definitions(EngineAgentNative PRIVATE ENGINE_AGENT_EXPORTS)
if(WIN32 AND TARGET OpenAL::OpenAL)
  add_custom_command(TARGET EngineAgentNative POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL::OpenAL> $<TARGET_FILE_DIR:EngineAgentNative>
    COMMENT "  -> staging OpenAL32.dll next to EngineAgentNative.dll")
endif()
