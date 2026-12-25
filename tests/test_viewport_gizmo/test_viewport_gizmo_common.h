#pragma once

// Shared include surface for the split test_viewport_gizmo translation units.
// The original 14k-line monolith was split by subsystem so incremental builds
// and parallel compilation only pay for the tests being compiled.

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

extern "C" {
#include "editor_bridge/capi.h"
}

#include "Engine/Editor/EngineEditor.h"
#include "Engine/Editor/EditorCanvas2D.h"
#include "Engine/Editor/EditorIncrementalTransaction.h"
#include "Engine/Editor/EditorSurfaceBrush.h"
#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorUvDiagnostics.h"
#include "Engine/Editor/EditorUvSelection.h"
#include "Engine/Editor/EditorUvUnwrap.h"
#include "Engine/Editor/EditorUvEditorState.h"
#include "Engine/Editor/EditorUvLayoutTools.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphCompiler.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphSerialization.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphEditorState.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphPreview.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphLayout.h"
#include "Engine/Editor/MaterialGraphPanel.h"
#include "Engine/Editor/EditorMeshProportional.h"
#include "Engine/Editor/EditorMeshSelectionTools.h"
#include "Engine/Editor/EditorMeshModifierSerialization.h"
#include "Engine/Editor/EditorMeshBoxSelect.h"
#include "Engine/Editor/EditorMeshCircleSelect.h"
#include "Engine/Editor/EditorMeshLassoSelect.h"
#include "Engine/Editor/EditorMeshOrigin.h"
#include "Engine/Editor/EditorMeshSort.h"
#include "Engine/Editor/EditorMeshSnap.h"
#include "Engine/Editor/EditorMeshCleanup.h"
#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Editor/Animation/EditorAnimationTimelineState.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"
#include "Engine/Editor/Animation/EditorAnimationMarkers.h"
#include "Engine/Editor/Animation/EditorAnimationRetiming.h"
#include "Engine/Editor/Animation/EditorAnimationPoseSampler.h"
#include "Engine/Editor/Animation/EditorAnimationTangents.h"
#include "Engine/Editor/Animation/EditorAnimationFrames.h"
#include "Engine/Editor/Animation/EditorAnimationTimelineSerialization.h"
#include "Engine/Editor/Animation/AnimationTimelinePanel.h"
#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"
#include "Engine/Editor/Rig/EditorSkinWeightBrush.h"
#include "Engine/Editor/Rig/EditorSkinWeightOperations.h"
#include "Engine/Editor/Rig/EditorSkinWeightDiagnostics.h"
#include "Engine/Editor/Rig/EditorRigSkinSerialization.h"
#include "Engine/Editor/Rig/RigSkinPanel.h"
#include "Engine/Editor/Rig/EditorRigPose.h"
#include "Engine/Editor/Rig/EditorRigSkeletonBridge.h"
#include "Engine/Editor/Sculpt/EditorSculptMesh.h"
#include "Engine/Editor/Sculpt/EditorSculptBrush.h"
#include "Engine/Editor/Sculpt/EditorSculptStroke.h"
#include "Engine/Editor/Sculpt/EditorSculptCompositing.h"
#include "Engine/Editor/Sculpt/EditorSculptSerialization.h"
#include "Engine/Editor/Sculpt/SculptPanel.h"
#include "Engine/Editor/PropertyAttributes.h"
#include "Engine/Editor/ShaderGraph/ShaderGraphCore.h"
#include "Engine/Editor/VFXGraph/VFXNodeFactory.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/Editor/ViewportSerializer.h"
#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/ViewportMeasurement.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/Scene/Scene.h"
