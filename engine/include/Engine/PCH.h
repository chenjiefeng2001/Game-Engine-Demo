#pragma once

/**
 * @file PCH.h
 * @brief ����Ԥ����ͷ�ļ� �� ����Ƶʹ�õı�׼���������������Ԥ����
 *
 * �� target_precompile_headers() ���ã��������Զ�ע�롣
 * Դ�ļ�������ʽ #include ����ͷ�ļ�������������������
 * ����������������Ԥ����Ĳ��֣���������ظ�����������
 */

#include <memory>         // shared_ptr, unique_ptr
#include <string>         // std::string
#include <vector>         // std::vector
#include <functional>     // std::function
#include <unordered_map>  // std::unordered_map
#include <utility>        // std::move, std::forward
#include <algorithm>      // std::sort, std::find
#include <iostream>       // std::cout, std::cerr
#include <fstream>        // std::ifstream, std::ofstream
#include <sstream>        // std::stringstream
#include <cstring>        // memcpy, memset
#include <cmath>          // std::sqrt, std::sin, etc.
#include <cstdint>        // int32_t, uint32_t, etc.
#include <cstddef>        // size_t, nullptr_t
#include <cassert>        // assert
#include <limits>         // std::numeric_limits
#include <array>          // std::array
#include <chrono>         // std::chrono
#include <thread>         // std::thread
#include <mutex>          // std::mutex
#include <atomic>         // std::atomic
#include <type_traits>    // std::is_same, etc.
#include <initializer_list>

// Profiler（零开销宏，所有源文件可用 PROFILE_ZONE()）
#include "Engine/Profiler.h"

// ── 引擎核心头文件：PCH 预热高频公共依赖 ──
// 315 个 EngineCore TU 反复解析同一套核心头（含 Scene.h → Prefab 头 →
// nlohmann/json.hpp ≈ 944 KB）。放进 PCH 后只解析一次；源码中仍保留各自
// 的显式 include，PCH 只承担加速，不改变依赖边界。
#include "Engine/Types.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Resources/ResourceGUID.h"
#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Scene/Scene.h"
#include <nlohmann/json.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

