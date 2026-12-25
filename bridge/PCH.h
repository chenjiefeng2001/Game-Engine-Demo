#pragma once

// Private precompiled header for EditorBridge. Every bridge TU is compiled in
// the engine's public include surface; these are the heavy shared headers
// (notably nlohmann/json via the scene/content model) parsed once per build
// instead of once per TU.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "Engine/Types.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Resources/ResourceGUID.h"
#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/Scene/Scene.h"
