#pragma once

/**
 * @file EditorAnimationTimelineSerialization.h
 * @brief Deterministic JSON serialization for animation timelines (9.426).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Types.h"

#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {
namespace Animation {

const char* AnimationPropertyTypeName(AnimationPropertyType type);
bool ParseAnimationPropertyType(const std::string& name, AnimationPropertyType& out);
const char* AnimationInterpolationName(AnimationInterpolation mode);
bool ParseAnimationInterpolation(const std::string& name, AnimationInterpolation& out);
const char* AnimationLoopModeName(AnimationLoopMode mode);
bool ParseAnimationLoopMode(const std::string& name, AnimationLoopMode& out);
const char* TangentModeName(EditorAnimationTangentMode mode);
bool ParseTangentMode(const std::string& name, EditorAnimationTangentMode& out);

bool SerializeEditorAnimationTimelineToJson( const EditorAnimationTimeline& timeline, nlohmann::json& outJson);


bool DeserializeEditorAnimationTimelineFromJson( const nlohmann::json& json, EditorAnimationTimeline& outTimeline);

bool SaveEditorAnimationTimelineToFile( const EditorAnimationTimeline& timeline, const std::string& path);

bool LoadEditorAnimationTimelineFromFile( const std::string& path, EditorAnimationTimeline& outTimeline);

} // namespace Animation
} // namespace Engine
