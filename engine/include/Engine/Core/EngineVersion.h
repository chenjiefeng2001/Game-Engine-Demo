#pragma once

#include <string>

#ifndef ENGINE_PROJECT_VERSION
#define ENGINE_PROJECT_VERSION "0.1.0"
#endif
#ifndef ENGINE_VERSION_STRING
#define ENGINE_VERSION_STRING ENGINE_PROJECT_VERSION "-dev"
#endif

namespace Engine {

/// Version metadata injected from the root CMake project version
/// (project(GameEngineDemo VERSION ...)); fallback matches the current value.
inline constexpr const char* kEngineProjectVersion = ENGINE_PROJECT_VERSION;
inline constexpr const char* kEngineVersion = ENGINE_VERSION_STRING;

/// "<prefix> <version>" label shared by menu/status/version surfaces.
inline std::string FormatEngineVersionLabel(const char* prefix) {
    return std::string(prefix) + " " + kEngineVersion;
}

/// Compile-time target platform label for editor status surfaces.
inline const char* EnginePlatformName() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "Unknown";
#endif
}

} // namespace Engine
