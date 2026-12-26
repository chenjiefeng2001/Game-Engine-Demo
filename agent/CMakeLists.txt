# EngineAgent — native in-process AI Agent SDK core (AI-0 / 9.440+).
# Independent module: pure C ABI surface (engine_agent/capi.h) + C++ core.
add_library(EngineAgent STATIC
    src/AgentCore.cpp
    src/AgentCore.h
    src/EngineAgentCapi.cpp
    src/EngineAgentDomainCapi.cpp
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
    src/EngineAgentDomainCapi.cpp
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

# Python native extension SDK (AI-5 / 9.460): pybind11 + Buffer Protocol/DLPack.
find_package(Python3 COMPONENTS Interpreter Development.Module QUIET)
if(Python3_Interpreter_FOUND AND Python3_Development.Module_FOUND)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c "import pybind11; print(pybind11.get_include())"
    OUTPUT_VARIABLE ENGINE_AGENT_PYBIND11_INCLUDE
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE ENGINE_AGENT_PYBIND11_RESULT
    ERROR_QUIET)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c "import sysconfig; print(sysconfig.get_config_var('EXT_SUFFIX'))"
    OUTPUT_VARIABLE ENGINE_AGENT_PY_EXT_SUFFIX
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE ENGINE_AGENT_PY_EXT_RESULT
    ERROR_QUIET)
  if(ENGINE_AGENT_PYBIND11_RESULT EQUAL 0
     AND ENGINE_AGENT_PY_EXT_RESULT EQUAL 0
     AND EXISTS "${ENGINE_AGENT_PYBIND11_INCLUDE}/pybind11/pybind11.h")
    set(ENGINE_AGENT_PY_OUTPUT_DIR "${CMAKE_BINARY_DIR}/python/engine_agent")
    add_library(engine_agent_py MODULE
      python/engine_agent_py.cpp
      python/engine_agent_domains.cpp)
    target_include_directories(engine_agent_py PRIVATE
      "${ENGINE_AGENT_PYBIND11_INCLUDE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/python/third_party")
    target_link_libraries(engine_agent_py PRIVATE EngineAgent Python3::Module)
    set_target_properties(engine_agent_py PROPERTIES
      PREFIX ""
      OUTPUT_NAME "_engine_agent_py"
      SUFFIX "${ENGINE_AGENT_PY_EXT_SUFFIX}"
      LIBRARY_OUTPUT_DIRECTORY "${ENGINE_AGENT_PY_OUTPUT_DIR}"
      RUNTIME_OUTPUT_DIRECTORY "${ENGINE_AGENT_PY_OUTPUT_DIR}"
      ARCHIVE_OUTPUT_DIRECTORY "${ENGINE_AGENT_PY_OUTPUT_DIR}")
    foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
      set_target_properties(engine_agent_py PROPERTIES
        "LIBRARY_OUTPUT_DIRECTORY_${_cfg}" "${ENGINE_AGENT_PY_OUTPUT_DIR}"
        "RUNTIME_OUTPUT_DIRECTORY_${_cfg}" "${ENGINE_AGENT_PY_OUTPUT_DIR}"
        "ARCHIVE_OUTPUT_DIRECTORY_${_cfg}" "${CMAKE_CURRENT_BINARY_DIR}/python/obj")
    endforeach()
    set_target_properties(engine_agent_py PROPERTIES
      ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/python/obj")
    file(MAKE_DIRECTORY "${ENGINE_AGENT_PY_OUTPUT_DIR}")
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/python/engine_agent/__init__.py"
      "${ENGINE_AGENT_PY_OUTPUT_DIR}/__init__.py"
      COPYONLY)
    add_custom_command(TARGET engine_agent_py POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${CMAKE_CURRENT_SOURCE_DIR}/python/engine_agent/__init__.py"
              "${ENGINE_AGENT_PY_OUTPUT_DIR}/__init__.py")
    if(WIN32 AND TARGET OpenAL::OpenAL)
      add_custom_command(TARGET engine_agent_py POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:OpenAL::OpenAL>
                "${ENGINE_AGENT_PY_OUTPUT_DIR}/OpenAL32.dll"
        COMMENT "  -> staging OpenAL32.dll next to Python extension")
    endif()
    add_dependencies(engine_agent_py EngineCore)
  else()
    message(STATUS "EngineAgent Python SDK skipped: pybind11 headers not found (pip install pybind11)")
  endif()
endif()
