# EditorBridge —— Avalonia ↔ C++ 唯一边界（AV-002 / AV-005）
# 防腐层：链接静态 EngineCore，导出纯 C ABI；禁止 include imgui/面板头。
cmake_minimum_required(VERSION 3.20)
project(EditorBridge LANGUAGES CXX)

add_library(EditorBridge SHARED
    src/capi.cpp
    src/EditorSession.cpp
    src/EditorScriptHost.cpp
    src/EditorScriptHost.h
    src/EditorSession.h
    src/EngineHost.cpp
    src/EngineHost.h
    src/PresentationSurfaceD3D12.cpp
    src/PresentationSurfaceD3D12.h
    src/SharedTextureProducerD3D11.cpp
    src/SharedTextureProducerD3D11.h
)

target_include_directories(EditorBridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# P6-1B B3: AssetImport headers live under engine/src (bridge-only private surface)
target_include_directories(EditorBridge PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
# Shared private PCH: json/glm/STL/core surface parsed once for all six TUs.
target_precompile_headers(EditorBridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/PCH.h")
target_compile_definitions(EditorBridge PRIVATE EDITOR_BRIDGE_EXPORTS)
if(WIN32 AND TARGET EngineCore)
  target_compile_definitions(EditorBridge PRIVATE ENGINE_HAS_D3D12)
  # v1.41: D3D11 keyed-mutex producer + WGL_NV_DX_interop2 entry points.
  target_link_libraries(EditorBridge PRIVATE d3d11.lib dxgi.lib opengl32.lib)
endif()
find_package(Threads REQUIRED)
target_link_libraries(EditorBridge PRIVATE EngineCore Threads::Threads)

# EngineCore statically imports OpenAL Soft, so the bridge's PE import table
# needs OpenAL32.dll next to EditorBridge.dll. The managed editor locates the
# bridge DLL by path and never adds that directory to the loader search path,
# so without this staging the real app silently falls back to the offline
# viewport ("EditorBridge.dll not found" / ERROR_MOD_NOT_FOUND 126).
if(TARGET OpenAL::OpenAL)
  add_custom_command(TARGET EditorBridge POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL::OpenAL> $<TARGET_FILE_DIR:EditorBridge>
    COMMENT "  -> staging OpenAL32.dll next to EditorBridge.dll")
endif()
