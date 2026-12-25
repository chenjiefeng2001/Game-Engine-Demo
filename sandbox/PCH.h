#pragma once

// Private precompiled header for multi-source sandbox executables.
// Keeps to third-party/STL surfaces (glm, nlohmann/json) so sandbox sources
// never gain surprising Engine namespace names, while still precompiling the
// expensive template headers. Single/dual-source demos stay on plain
// compilation because a PCH cannot be amortized there.

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
