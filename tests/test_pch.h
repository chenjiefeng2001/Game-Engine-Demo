#pragma once

// Shared precompiled header for multi-source test targets.
// Intentionally engine-free: it warms the expensive third-party surfaces
// (GoogleTest, glm, nlohmann/json) without importing Engine namespace names
// into every test TU (a test with `using namespace Engine;` and a local helper
// such as `Component()` would otherwise become ambiguous).
// Targets with fewer than three sources do not opt in: a PCH cannot be
// amortized there.

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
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
