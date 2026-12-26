#include <gtest/gtest.h>

#include "engine_agent/AgentHandles.h"
#include "engine_agent/AgentPolicy.h"
#include "engine_agent/AgentSchema.h"
#include "engine_agent/AgentDeterministicStep.h"
#include "engine_agent/AgentBranchSandbox.h"
#include "engine_agent/AgentDiffSummary.h"
#include "engine_agent/AgentTrace.h"
#include "engine_agent/AgentSpatialOracle.h"
#include "engine_agent/AgentHealthOracle.h"
#include "engine_agent/AgentFrameObservation.h"
#include "engine_agent/AgentBatchTools.h"
#include "engine_agent/AgentPieControl.h"
#include "engine_agent/AgentUvAdapter.h"
#include "engine_agent/AgentMaterialGraphAdapter.h"
#include "engine_agent/AgentAnimationAdapter.h"
#include "engine_agent/AgentRigAdapter.h"
#include "engine_agent/AgentSculptAdapter.h"
#include "engine_agent/AgentProceduralMeshAdapter.h"
#include "engine_agent/sdk/EngineAgentSdk.hpp"
#include "engine_agent/capi.h"
#include "Engine/Editor/UndoSystem.h"
#include "Engine/Scripting/LuaEngine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

extern "C" {
int engine_agent_c_abi_error_info_size(void);
int engine_agent_c_abi_create_desc_size(void);
int engine_agent_c_abi_entity_handle_size(void);
int engine_agent_c_abi_call_version(void);
}

namespace {

using namespace engine_agent;

static_assert(std::is_standard_layout_v<EngineAgentCreateDesc>);
static_assert(std::is_standard_layout_v<EngineAgentErrorInfo>);
static_assert(std::is_standard_layout_v<EngineAgentAuditEntry>);
static_assert(std::is_standard_layout_v<EngineAgentBudgetInfo>);
static_assert(std::is_trivially_copyable_v<EngineAgentCreateDesc>);
static_assert(std::is_trivially_copyable_v<EngineAgentErrorInfo>);
static_assert(std::is_trivially_copyable_v<EngineAgentAuditEntry>);
static_assert(std::is_trivially_copyable_v<EngineAgentBudgetInfo>);
static_assert(sizeof(EngineAgentBudgetInfo) == 28, "frozen ABI layout");
static_assert(offsetof(EngineAgentBudgetInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentBudgetInfo, transaction_active) == 4);
static_assert(offsetof(EngineAgentBudgetInfo, modified_entities) == 8);
static_assert(offsetof(EngineAgentBudgetInfo, max_entities_per_transaction) == 12);
static_assert(offsetof(EngineAgentBudgetInfo, last_step_milliseconds) == 16);
static_assert(offsetof(EngineAgentBudgetInfo, max_step_milliseconds) == 20);
static_assert(offsetof(EngineAgentBudgetInfo, step_violations) == 24);

static_assert(sizeof(EngineAgentEntityHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentAssetHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentNodeHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentBoneHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentTrackHandle) == 8, "typed handle is 64-bit");

static_assert(sizeof(EngineAgentCreateDesc) == 80, "frozen ABI layout");
static_assert(offsetof(EngineAgentCreateDesc, struct_size) == 0);
static_assert(offsetof(EngineAgentCreateDesc, permission_mask) == 4);
static_assert(offsetof(EngineAgentCreateDesc, max_entities_per_transaction) == 8);
static_assert(offsetof(EngineAgentCreateDesc, max_step_milliseconds) == 12);
static_assert(offsetof(EngineAgentCreateDesc, actor_tag) == 16);

static_assert(sizeof(EngineAgentErrorInfo) == 336, "frozen ABI layout");
static_assert(offsetof(EngineAgentErrorInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentErrorInfo, status) == 4);
static_assert(offsetof(EngineAgentErrorInfo, audit_sequence) == 8);
static_assert(offsetof(EngineAgentErrorInfo, actor_tag) == 16);
static_assert(offsetof(EngineAgentErrorInfo, message) == 80);

static_assert(sizeof(EngineAgentAuditEntry) == 144, "frozen ABI layout");
static_assert(offsetof(EngineAgentAuditEntry, sequence) == 0);
static_assert(offsetof(EngineAgentAuditEntry, status) == 8);
static_assert(offsetof(EngineAgentAuditEntry, permission_mask) == 12);
static_assert(offsetof(EngineAgentAuditEntry, actor_tag) == 16);
static_assert(offsetof(EngineAgentAuditEntry, action) == 80);

static_assert(sizeof(EngineAgentSchemaInfo) == 72, "frozen ABI layout");
static_assert(offsetof(EngineAgentSchemaInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentSchemaInfo, field_count) == 4);
static_assert(offsetof(EngineAgentSchemaInfo, name) == 8);
static_assert(sizeof(EngineAgentFieldInfo) == 88, "frozen ABI layout");
static_assert(offsetof(EngineAgentFieldInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentFieldInfo, type) == 4);
static_assert(offsetof(EngineAgentFieldInfo, has_range) == 5);
static_assert(offsetof(EngineAgentFieldInfo, required) == 6);
static_assert(offsetof(EngineAgentFieldInfo, reserved) == 7);
static_assert(offsetof(EngineAgentFieldInfo, min_value) == 8);
static_assert(offsetof(EngineAgentFieldInfo, max_value) == 16);
static_assert(offsetof(EngineAgentFieldInfo, name) == 24);
static_assert(sizeof(EngineAgentActionInfo) == 464, "frozen ABI layout");
static_assert(offsetof(EngineAgentActionInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentActionInfo, permission_mask) == 4);
static_assert(offsetof(EngineAgentActionInfo, side_effects) == 8);
static_assert(offsetof(EngineAgentActionInfo, reserved) == 12);
static_assert(offsetof(EngineAgentActionInfo, name) == 16);
static_assert(offsetof(EngineAgentActionInfo, precondition) == 80);
static_assert(offsetof(EngineAgentActionInfo, description) == 208);
static_assert(sizeof(EngineAgentStepInfo) == 56, "frozen ABI layout");
static_assert(offsetof(EngineAgentStepInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentStepInfo, configured) == 4);
static_assert(offsetof(EngineAgentStepInfo, max_frames_per_call) == 8);
static_assert(offsetof(EngineAgentStepInfo, reserved) == 12);
static_assert(offsetof(EngineAgentStepInfo, seed) == 16);
static_assert(offsetof(EngineAgentStepInfo, frame_index) == 24);
static_assert(offsetof(EngineAgentStepInfo, state_hash) == 32);
static_assert(offsetof(EngineAgentStepInfo, elapsed_seconds) == 40);
static_assert(offsetof(EngineAgentStepInfo, fixed_dt) == 48);
static_assert(offsetof(EngineAgentStepInfo, reserved2) == 52);
static_assert(sizeof(EngineAgentBranchInfo) == 24, "frozen ABI layout");
static_assert(offsetof(EngineAgentBranchInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentBranchInfo, depth) == 4);
static_assert(offsetof(EngineAgentBranchInfo, max_depth) == 8);
static_assert(offsetof(EngineAgentBranchInfo, reserved) == 12);
static_assert(offsetof(EngineAgentBranchInfo, modifications) == 16);
static_assert(sizeof(EngineAgentDiffInfo) == 40, "frozen ABI layout");
static_assert(offsetof(EngineAgentDiffInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentDiffInfo, entity_count) == 4);
static_assert(offsetof(EngineAgentDiffInfo, property_count) == 8);
static_assert(offsetof(EngineAgentDiffInfo, log_count) == 12);
static_assert(offsetof(EngineAgentDiffInfo, pass_count) == 16);
static_assert(offsetof(EngineAgentDiffInfo, reserved) == 20);
static_assert(offsetof(EngineAgentDiffInfo, cpu_total_ms) == 24);
static_assert(offsetof(EngineAgentDiffInfo, gpu_total_ms) == 32);
static_assert(sizeof(EngineAgentEntityDiffInfo) == 80, "frozen ABI layout");
static_assert(offsetof(EngineAgentEntityDiffInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentEntityDiffInfo, kind) == 4);
static_assert(offsetof(EngineAgentEntityDiffInfo, handle) == 8);
static_assert(offsetof(EngineAgentEntityDiffInfo, name) == 16);
static_assert(sizeof(EngineAgentPropertyDiffInfo) == 400, "frozen ABI layout");
static_assert(offsetof(EngineAgentPropertyDiffInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentPropertyDiffInfo, handle) == 8);
static_assert(offsetof(EngineAgentPropertyDiffInfo, entity_name) == 16);
static_assert(offsetof(EngineAgentPropertyDiffInfo, property) == 80);
static_assert(offsetof(EngineAgentPropertyDiffInfo, before_value) == 144);
static_assert(offsetof(EngineAgentPropertyDiffInfo, after_value) == 272);
static_assert(sizeof(EngineAgentLogDiffInfo) == 336, "frozen ABI layout");
static_assert(offsetof(EngineAgentLogDiffInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentLogDiffInfo, level) == 4);
static_assert(offsetof(EngineAgentLogDiffInfo, sequence) == 8);
static_assert(offsetof(EngineAgentLogDiffInfo, category) == 16);
static_assert(offsetof(EngineAgentLogDiffInfo, message) == 80);
static_assert(sizeof(EngineAgentPassTimingInfo) == 80, "frozen ABI layout");
static_assert(offsetof(EngineAgentPassTimingInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentPassTimingInfo, is_gpu) == 4);
static_assert(offsetof(EngineAgentPassTimingInfo, milliseconds) == 8);
static_assert(offsetof(EngineAgentPassTimingInfo, pass_name) == 16);
static_assert(sizeof(EngineAgentTransform) == 36, "frozen ABI layout");
static_assert(offsetof(EngineAgentTransform, position) == 0);
static_assert(offsetof(EngineAgentTransform, rotation) == 12);
static_assert(offsetof(EngineAgentTransform, scale) == 24);
static_assert(sizeof(EngineAgentBatchCreateDesc) == 100, "frozen ABI layout");
static_assert(offsetof(EngineAgentBatchCreateDesc, name) == 0);
static_assert(offsetof(EngineAgentBatchCreateDesc, transform) == 64);
static_assert(sizeof(EngineAgentBatchTransformItem) == 48, "frozen ABI layout");
static_assert(offsetof(EngineAgentBatchTransformItem, handle) == 0);
static_assert(offsetof(EngineAgentBatchTransformItem, transform) == 8);
static_assert(sizeof(EngineAgentBatchPropertyItem) == 200, "frozen ABI layout");
static_assert(offsetof(EngineAgentBatchPropertyItem, handle) == 0);
static_assert(offsetof(EngineAgentBatchPropertyItem, key) == 8);
static_assert(offsetof(EngineAgentBatchPropertyItem, value) == 72);
static_assert(sizeof(EngineAgentInputEventDesc) == 12, "frozen ABI layout");
static_assert(offsetof(EngineAgentInputEventDesc, code) == 0);
static_assert(offsetof(EngineAgentInputEventDesc, value) == 4);
static_assert(offsetof(EngineAgentInputEventDesc, device) == 8);
static_assert(offsetof(EngineAgentInputEventDesc, action) == 9);
static_assert(offsetof(EngineAgentInputEventDesc, reserved) == 10);
static_assert(sizeof(EngineAgentPieInfo) == 56, "frozen ABI layout");
static_assert(offsetof(EngineAgentPieInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentPieInfo, state) == 4);
static_assert(offsetof(EngineAgentPieInfo, step_requested) == 8);
static_assert(offsetof(EngineAgentPieInfo, reserved) == 12);
static_assert(offsetof(EngineAgentPieInfo, frame_index) == 16);
static_assert(offsetof(EngineAgentPieInfo, play_count) == 24);
static_assert(offsetof(EngineAgentPieInfo, stop_count) == 32);
static_assert(offsetof(EngineAgentPieInfo, input_pending) == 40);
static_assert(offsetof(EngineAgentPieInfo, input_consumed) == 48);
static_assert(sizeof(EngineAgentVec3) == 12, "frozen ABI layout");
static_assert(offsetof(EngineAgentVec3, x) == 0);
static_assert(offsetof(EngineAgentVec3, y) == 4);
static_assert(offsetof(EngineAgentVec3, z) == 8);
static_assert(sizeof(EngineAgentAabb) == 24, "frozen ABI layout");
static_assert(offsetof(EngineAgentAabb, min) == 0);
static_assert(offsetof(EngineAgentAabb, max) == 12);
static_assert(sizeof(EngineAgentSpatialEntity) == 32, "frozen ABI layout");
static_assert(offsetof(EngineAgentSpatialEntity, id) == 0);
static_assert(offsetof(EngineAgentSpatialEntity, bounds) == 8);
static_assert(sizeof(EngineAgentRaycastHit) == 40, "frozen ABI layout");
static_assert(offsetof(EngineAgentRaycastHit, id) == 0);
static_assert(offsetof(EngineAgentRaycastHit, distance) == 8);
static_assert(offsetof(EngineAgentRaycastHit, point) == 12);
static_assert(offsetof(EngineAgentRaycastHit, normal) == 24);
static_assert(offsetof(EngineAgentRaycastHit, reserved) == 36);
static_assert(sizeof(EngineAgentAabbPair) == 16, "frozen ABI layout");
static_assert(offsetof(EngineAgentAabbPair, a) == 0);
static_assert(offsetof(EngineAgentAabbPair, b) == 8);
static_assert(sizeof(EngineAgentAabbPenetration) == 32, "frozen ABI layout");
static_assert(offsetof(EngineAgentAabbPenetration, a) == 0);
static_assert(offsetof(EngineAgentAabbPenetration, b) == 8);
static_assert(offsetof(EngineAgentAabbPenetration, normal) == 16);
static_assert(offsetof(EngineAgentAabbPenetration, depth) == 28);
static_assert(sizeof(EngineAgentSpatialOcclusion) == 32, "frozen ABI layout");
static_assert(offsetof(EngineAgentSpatialOcclusion, struct_size) == 0);
static_assert(offsetof(EngineAgentSpatialOcclusion, occluded) == 4);
static_assert(offsetof(EngineAgentSpatialOcclusion, occluder_id) == 8);
static_assert(offsetof(EngineAgentSpatialOcclusion, distance) == 16);
static_assert(offsetof(EngineAgentSpatialOcclusion, reserved) == 20);
static_assert(sizeof(EngineAgentHealthEntity) == 184, "frozen ABI layout");
static_assert(offsetof(EngineAgentHealthEntity, entity_id) == 0);
static_assert(offsetof(EngineAgentHealthEntity, name) == 8);
static_assert(offsetof(EngineAgentHealthEntity, scale) == 136);
static_assert(offsetof(EngineAgentHealthEntity, missing_asset_refs) == 148);
static_assert(offsetof(EngineAgentHealthEntity, broken_asset_refs) == 152);
static_assert(offsetof(EngineAgentHealthEntity, zero_weight_vertices) == 156);
static_assert(offsetof(EngineAgentHealthEntity,
                       non_normalized_weight_vertices) == 160);
static_assert(offsetof(EngineAgentHealthEntity, uv_overlap_count) == 164);
static_assert(offsetof(EngineAgentHealthEntity, uv_max_stretch) == 168);
static_assert(offsetof(EngineAgentHealthEntity, flipped_normals) == 172);
static_assert(offsetof(EngineAgentHealthEntity, non_manifold_edges) == 176);
static_assert(offsetof(EngineAgentHealthEntity, reserved) == 180);
static_assert(sizeof(EngineAgentHealthShaderError) == 264,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentHealthShaderError, node_id) == 0);
static_assert(offsetof(EngineAgentHealthShaderError, reserved) == 4);
static_assert(offsetof(EngineAgentHealthShaderError, message) == 8);
static_assert(sizeof(EngineAgentHealthIssueDesc) == 400,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentHealthIssueDesc, entity_id) == 0);
static_assert(offsetof(EngineAgentHealthIssueDesc, severity) == 8);
static_assert(offsetof(EngineAgentHealthIssueDesc, code) == 9);
static_assert(offsetof(EngineAgentHealthIssueDesc, reserved) == 10);
static_assert(offsetof(EngineAgentHealthIssueDesc, subject) == 12);
static_assert(offsetof(EngineAgentHealthIssueDesc, detail) == 76);
static_assert(offsetof(EngineAgentHealthIssueDesc, suggested_action_id) == 332);
static_assert(offsetof(EngineAgentHealthIssueDesc, reserved2) == 396);
static_assert(sizeof(EngineAgentFrameSurface) == 24, "frozen ABI layout");
static_assert(offsetof(EngineAgentFrameSurface, data) == 0);
static_assert(offsetof(EngineAgentFrameSurface, width) == 8);
static_assert(offsetof(EngineAgentFrameSurface, height) == 12);
static_assert(offsetof(EngineAgentFrameSurface, row_pitch_bytes) == 16);
static_assert(sizeof(EngineAgentFrameSource) == 136, "frozen ABI layout");
static_assert(offsetof(EngineAgentFrameSource, frame_id) == 0);
static_assert(offsetof(EngineAgentFrameSource, width) == 8);
static_assert(offsetof(EngineAgentFrameSource, height) == 12);
static_assert(offsetof(EngineAgentFrameSource, color) == 16);
static_assert(offsetof(EngineAgentFrameSource, depth) == 40);
static_assert(offsetof(EngineAgentFrameSource, object_id) == 64);
static_assert(offsetof(EngineAgentFrameSource, normal) == 88);
static_assert(offsetof(EngineAgentFrameSource, velocity) == 112);
static_assert(sizeof(EngineAgentFrameChannelView) == 48,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentFrameChannelView, channel) == 0);
static_assert(offsetof(EngineAgentFrameChannelView, element_bytes) == 4);
static_assert(offsetof(EngineAgentFrameChannelView, data) == 8);
static_assert(offsetof(EngineAgentFrameChannelView, width) == 16);
static_assert(offsetof(EngineAgentFrameChannelView, height) == 20);
static_assert(offsetof(EngineAgentFrameChannelView, row_stride_bytes) == 24);
static_assert(offsetof(EngineAgentFrameChannelView, pixel_stride_bytes) ==
              32);
static_assert(offsetof(EngineAgentFrameChannelView, valid) == 40);
static_assert(offsetof(EngineAgentFrameChannelView, reserved) == 44);
static_assert(sizeof(EngineAgentFrameObservation) == 288,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentFrameObservation, struct_size) == 0);
static_assert(offsetof(EngineAgentFrameObservation, requested_mask) == 4);
static_assert(offsetof(EngineAgentFrameObservation, full_width) == 8);
static_assert(offsetof(EngineAgentFrameObservation, full_height) == 12);
static_assert(offsetof(EngineAgentFrameObservation, roi_x) == 16);
static_assert(offsetof(EngineAgentFrameObservation, roi_y) == 20);
static_assert(offsetof(EngineAgentFrameObservation, roi_width) == 24);
static_assert(offsetof(EngineAgentFrameObservation, roi_height) == 28);
static_assert(offsetof(EngineAgentFrameObservation, downsample) == 32);
static_assert(offsetof(EngineAgentFrameObservation, complete) == 36);
static_assert(offsetof(EngineAgentFrameObservation, frame_id) == 40);
static_assert(offsetof(EngineAgentFrameObservation, channels) == 48);
static_assert(sizeof(EngineAgentUvMetrics) == 20, "frozen ABI layout");
static_assert(offsetof(EngineAgentUvMetrics, degenerate_faces) == 0);
static_assert(offsetof(EngineAgentUvMetrics, overlapping_faces) == 4);
static_assert(offsetof(EngineAgentUvMetrics, max_area_distortion) == 8);
static_assert(offsetof(EngineAgentUvMetrics, max_angle_distortion_degrees) ==
              12);
static_assert(offsetof(EngineAgentUvMetrics, max_overlap_fraction) == 16);
static_assert(sizeof(EngineAgentMaterialIssue) == 336,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentMaterialIssue, severity) == 0);
static_assert(offsetof(EngineAgentMaterialIssue, node_id) == 4);
static_assert(offsetof(EngineAgentMaterialIssue, link_id) == 8);
static_assert(offsetof(EngineAgentMaterialIssue, reserved) == 12);
static_assert(offsetof(EngineAgentMaterialIssue, code) == 16);
static_assert(offsetof(EngineAgentMaterialIssue, message) == 80);
static_assert(sizeof(EngineAgentAnimationPose) == 52,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentAnimationPose, position) == 0);
static_assert(offsetof(EngineAgentAnimationPose, rotation) == 12);
static_assert(offsetof(EngineAgentAnimationPose, scale) == 24);
static_assert(offsetof(EngineAgentAnimationPose, has_position) == 36);
static_assert(offsetof(EngineAgentAnimationPose, has_rotation) == 40);
static_assert(offsetof(EngineAgentAnimationPose, has_scale) == 44);
static_assert(offsetof(EngineAgentAnimationPose, reserved) == 48);
static_assert(sizeof(EngineAgentSculptBrush) == 56,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentSculptBrush, type) == 0);
static_assert(offsetof(EngineAgentSculptBrush, radius) == 4);
static_assert(offsetof(EngineAgentSculptBrush, strength) == 8);
static_assert(offsetof(EngineAgentSculptBrush, falloff) == 12);
static_assert(offsetof(EngineAgentSculptBrush, mirror_mask) == 16);
static_assert(offsetof(EngineAgentSculptBrush, center) == 20);
static_assert(offsetof(EngineAgentSculptBrush, grab_delta) == 32);
static_assert(offsetof(EngineAgentSculptBrush, flatten_normal) == 44);
static_assert(sizeof(EngineAgentSculptVertex) == 32,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentSculptVertex, position) == 0);
static_assert(offsetof(EngineAgentSculptVertex, normal) == 12);
static_assert(offsetof(EngineAgentSculptVertex, mask) == 24);
static_assert(offsetof(EngineAgentSculptVertex, locked) == 28);
static_assert(sizeof(EngineAgentDomainMeshStats) == 56,
              "frozen ABI layout");
static_assert(offsetof(EngineAgentDomainMeshStats, struct_size) == 0);
static_assert(offsetof(EngineAgentDomainMeshStats, vertex_count) == 4);
static_assert(offsetof(EngineAgentDomainMeshStats, triangle_count) == 8);
static_assert(offsetof(EngineAgentDomainMeshStats, reserved) == 12);
static_assert(offsetof(EngineAgentDomainMeshStats, surface_area) == 16);
static_assert(offsetof(EngineAgentDomainMeshStats, signed_volume) == 20);
static_assert(offsetof(EngineAgentDomainMeshStats, bounds_min) == 24);
static_assert(offsetof(EngineAgentDomainMeshStats, bounds_max) == 36);
static_assert(offsetof(EngineAgentDomainMeshStats, is_closed_manifold) ==
              48);
static_assert(offsetof(EngineAgentDomainMeshStats, reserved2) == 52);
static_assert(std::is_standard_layout_v<EngineAgentVec3>);
static_assert(std::is_trivially_copyable_v<EngineAgentRaycastHit>);
static_assert(std::is_trivially_copyable_v<EngineAgentHealthEntity>);
static_assert(std::is_trivially_copyable_v<EngineAgentHealthIssueDesc>);
static_assert(std::is_trivially_copyable_v<EngineAgentFrameSource>);
static_assert(std::is_trivially_copyable_v<EngineAgentFrameObservation>);
static_assert(std::is_trivially_copyable_v<EngineAgentUvMetrics>);
static_assert(std::is_trivially_copyable_v<EngineAgentMaterialIssue>);
static_assert(std::is_trivially_copyable_v<EngineAgentAnimationPose>);
static_assert(std::is_trivially_copyable_v<EngineAgentSculptBrush>);
static_assert(std::is_trivially_copyable_v<EngineAgentSculptVertex>);
static_assert(std::is_trivially_copyable_v<EngineAgentDomainMeshStats>);

TEST(EngineAgentAbi, VersionLayoutAndCreateDescFailClosed) {
    EXPECT_EQ(EngineAgent_GetAbiVersion(), ENGINE_AGENT_ABI_VERSION);
    EXPECT_EQ(EngineAgent_GetAbiVersion(), (1 << 16) | 11);
    EXPECT_EQ(engine_agent_c_abi_error_info_size(), 336);
    EXPECT_EQ(engine_agent_c_abi_create_desc_size(), 80);
    EXPECT_EQ(engine_agent_c_abi_entity_handle_size(), 8);
    EXPECT_EQ(engine_agent_c_abi_call_version(), ENGINE_AGENT_ABI_VERSION);

    EXPECT_EQ(EngineAgent_InitCreateDesc(nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EXPECT_EQ(desc.struct_size, sizeof(EngineAgentCreateDesc));
    EXPECT_EQ(desc.permission_mask,
              static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY |
                                    ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_EQ(desc.max_entities_per_transaction, 1024u);
    EXPECT_EQ(desc.max_step_milliseconds, 16u);
    EXPECT_STREQ(desc.actor_tag, "agent:default");

    // 创建描述失败关闭：空指针、错误 struct_size、未知权限位、零预算、
    // 无终止符/控制字符 ActorTag 均返回 NULL。
    EXPECT_EQ(EngineAgent_Create(nullptr), nullptr);
    EngineAgentCreateDesc bad = desc;
    bad.struct_size = sizeof(EngineAgentCreateDesc) - 1;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.permission_mask = 0x80000000u;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_entities_per_transaction = 0;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_entities_per_transaction = 1000001;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_step_milliseconds = 0;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_step_milliseconds = 60001;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    std::memset(bad.actor_tag, 'A', sizeof(bad.actor_tag));
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.actor_tag[0] = '\n';
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);

    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);
    char tag[ENGINE_AGENT_ACTOR_TAG_CAP]{};
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(tag, "agent:default");
    EXPECT_EQ(EngineAgent_GetActorTag(session, nullptr, 16),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgent_Destroy(session);
}

TEST(EngineAgentHandles, EncodingAndRegistryFailClosed) {
    const uint64_t raw = EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 7, 42);
    const DecodedAgentHandle decoded = DecodeAgentHandle(raw);
    EXPECT_TRUE(decoded.valid);
    EXPECT_EQ(decoded.kind, ENGINE_AGENT_HANDLE_KIND_ENTITY);
    EXPECT_EQ(decoded.generation, 7u);
    EXPECT_EQ(decoded.index, 42u);

    AgentEntityHandle entity(raw);
    EXPECT_TRUE(entity.HasValidEncoding());
    EXPECT_EQ(entity.Value(), raw);
    EXPECT_TRUE(entity == AgentEntityHandle(raw));
    EXPECT_TRUE(entity != AgentEntityHandle());

    // 类型错配、零值、零代号、非法 kind 都不被强类型句柄接受。
    EXPECT_FALSE(AgentAssetHandle(raw).HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle().HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle(0).HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle(EncodeAgentHandle(
                     ENGINE_AGENT_HANDLE_KIND_ENTITY, 0, 1))
                     .HasValidEncoding());
    EXPECT_FALSE(DecodeAgentHandle(EncodeAgentHandle(0, 1, 0)).valid);
    EXPECT_FALSE(DecodeAgentHandle(EncodeAgentHandle(6, 1, 0)).valid);
    EXPECT_TRUE(DecodeAgentHandle(EncodeAgentHandle(
                    ENGINE_AGENT_HANDLE_KIND_TRACK, 1, 0))
                    .valid);

    AgentHandleRegistry registry(ENGINE_AGENT_HANDLE_KIND_ENTITY, 2);
    uint64_t first = 0;
    ASSERT_TRUE(registry.Create(first));
    EXPECT_TRUE(registry.Validate(first));
    EXPECT_EQ(registry.LiveCount(), 1u);
    EXPECT_FALSE(registry.Validate(0));
    EXPECT_FALSE(registry.Validate(
        EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ASSET, 1, 0)));

    uint64_t second = 0;
    ASSERT_TRUE(registry.Create(second));
    EXPECT_NE(first, second);
    uint64_t overflow = 0;
    EXPECT_FALSE(registry.Create(overflow));
    EXPECT_EQ(overflow, 0u);
    EXPECT_EQ(registry.LiveCount(), 2u);

    // 回收后复用槽位，代号递增；旧句柄失效、重复释放失败关闭。
    ASSERT_TRUE(registry.Release(first));
    EXPECT_FALSE(registry.Validate(first));
    EXPECT_FALSE(registry.Release(first));
    EXPECT_EQ(registry.LiveCount(), 1u);
    uint64_t reused = 0;
    ASSERT_TRUE(registry.Create(reused));
    const DecodedAgentHandle d1 = DecodeAgentHandle(first);
    const DecodedAgentHandle d2 = DecodeAgentHandle(reused);
    EXPECT_EQ(d1.index, d2.index);
    EXPECT_NE(d1.generation, d2.generation);
    EXPECT_TRUE(registry.Validate(reused));
    EXPECT_FALSE(registry.Validate(first));
    EXPECT_FALSE(registry.Release(
        EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY,
                          d2.generation, 99)));
    ASSERT_TRUE(registry.Release(second));
    ASSERT_TRUE(registry.Release(reused));
    EXPECT_EQ(registry.LiveCount(), 0u);
}

TEST(EngineAgentCapi, SessionEntitiesAuditAndErrorInfo) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    std::memset(desc.actor_tag, 0, sizeof(desc.actor_tag));
    std::strcpy(desc.actor_tag, "agent:tester");
    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    char tag[ENGINE_AGENT_ACTOR_TAG_CAP]{};
    ASSERT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(tag, "agent:tester");

    EXPECT_EQ(EngineAgent_GetEntityCount(session), 0);
    const EngineAgentEntityHandle autoNamed =
        EngineAgent_CreateEntity(session, nullptr);
    EXPECT_NE(autoNamed.value, 0u);
    const EngineAgentEntityHandle emptyNamed =
        EngineAgent_CreateEntity(session, "");
    EXPECT_NE(emptyNamed.value, 0u);
    const EngineAgentEntityHandle named =
        EngineAgent_CreateEntity(session, "Hero");
    EXPECT_NE(named.value, 0u);
    EXPECT_NE(named.value, autoNamed.value);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, EngineAgentEntityHandle{0}), 0);

    // 名称超长拒绝但不影响已有实体。
    char longName[300];
    std::memset(longName, 'x', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    EXPECT_EQ(EngineAgent_CreateEntity(session, longName).value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);

    // 销毁、重复销毁与过期句柄。
    EXPECT_EQ(EngineAgent_DestroyEntity(session, named), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 0);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 2);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, named),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    const EngineAgentEntityHandle reused =
        EngineAgent_CreateEntity(session, "Hero2");
    ASSERT_NE(reused.value, 0u);
    EXPECT_EQ(EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 1, 0),
              EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 1, 0));
    // 复用槽位后旧句柄仍然失效（代号递增）。
    EXPECT_NE(DecodeAgentHandle(reused.value).generation,
              DecodeAgentHandle(named.value).generation);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 0);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, reused), 1);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);

    // 审计：每个变更入口记录 ActorTag / 权限 / 状态 / 递增序号。
    const int32_t auditCount = EngineAgent_GetAuditCount(session);
    ASSERT_GT(auditCount, 0);
    uint64_t lastSequence = 0;
    uint64_t lastFailureSequence = 0;
    bool sawFailedDestroy = false;
    for (int32_t i = 0; i < auditCount; ++i) {
        EngineAgentAuditEntry entry{};
        ASSERT_EQ(EngineAgent_GetAuditEntry(session, i, &entry),
                  ENGINE_AGENT_OK);
        EXPECT_STREQ(entry.actor_tag, "agent:tester");
        EXPECT_EQ(entry.permission_mask,
                  static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY |
                                        ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
        EXPECT_GT(entry.sequence, lastSequence);
        lastSequence = entry.sequence;
        if (entry.status != ENGINE_AGENT_OK)
            lastFailureSequence = entry.sequence;
        if (std::string(entry.action) == "destroy_entity" &&
            entry.status == ENGINE_AGENT_ERR_INVALID_HANDLE) {
            sawFailedDestroy = true;
        }
    }
    EXPECT_TRUE(sawFailedDestroy);
    EXPECT_GT(lastFailureSequence, 0u);
    EngineAgentAuditEntry outOfRange{};
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, -1, &outOfRange),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, auditCount, &outOfRange),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgentErrorInfo error{};
    EXPECT_EQ(EngineAgent_GetLastError(session, &error), ENGINE_AGENT_OK);
    EXPECT_EQ(error.struct_size, sizeof(EngineAgentErrorInfo));
    EXPECT_EQ(error.status, ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_STREQ(error.actor_tag, "agent:tester");
    EXPECT_EQ(error.audit_sequence, lastFailureSequence);

    // 销毁会话后所有句柄入口失败关闭，不崩溃。
    EngineAgent_Destroy(session);
    EngineAgent_Destroy(session);
    EngineAgent_Destroy(nullptr);
    EXPECT_EQ(EngineAgent_GetEntityCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, reused),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "x").value, 0u);
    EXPECT_EQ(EngineAgent_GetAuditCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(session, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(nullptr, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(nullptr, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
}

TEST(EngineAgentPolicy, PermissionBudgetAndPreemptionFailClosed) {
    EXPECT_TRUE(ValidateAgentPermissionMask(0));
    EXPECT_TRUE(ValidateAgentPermissionMask(ENGINE_AGENT_PERMISSION_ALL));
    EXPECT_FALSE(ValidateAgentPermissionMask(1u << 6));
    EXPECT_FALSE(ValidateAgentPermissionMask(0x80000000u));

    EXPECT_TRUE(HasAgentPermission(ENGINE_AGENT_PERMISSION_READ_ONLY,
                                   ENGINE_AGENT_PERMISSION_READ_ONLY));
    EXPECT_FALSE(HasAgentPermission(ENGINE_AGENT_PERMISSION_READ_ONLY,
                                    ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_TRUE(HasAgentPermission(
        ENGINE_AGENT_PERMISSION_READ_ONLY |
            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
        ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_FALSE(HasAgentPermission(0x80000000u, 0));

    AgentActionBudget budget;
    EXPECT_EQ(budget.MaxEntitiesPerTransaction(), 1024u);
    EXPECT_EQ(budget.MaxStepMilliseconds(), 16u);
    EXPECT_FALSE(budget.Configure(0, 16));
    EXPECT_FALSE(budget.Configure(10, 0));
    EXPECT_FALSE(budget.Configure(1000001, 16));
    EXPECT_FALSE(budget.Configure(10, 60001));
    ASSERT_TRUE(budget.Configure(10, 5));
    EXPECT_FALSE(budget.IsTransactionActive());
    uint32_t modified = 0;
    EXPECT_FALSE(budget.CommitTransaction(modified));
    EXPECT_FALSE(budget.CancelTransaction());
    EXPECT_FALSE(budget.RecordModifiedEntities(1));
    EXPECT_TRUE(budget.BeginTransaction());
    EXPECT_FALSE(budget.BeginTransaction());
    EXPECT_TRUE(budget.IsTransactionActive());
    EXPECT_TRUE(budget.CanModifyEntities(10));
    EXPECT_TRUE(budget.RecordModifiedEntities(4));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 4u);
    EXPECT_TRUE(budget.CanModifyEntities(6));
    EXPECT_FALSE(budget.CanModifyEntities(7));
    EXPECT_FALSE(budget.RecordModifiedEntities(7));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 4u);
    EXPECT_TRUE(budget.RecordModifiedEntities(0));
    EXPECT_TRUE(budget.RecordModifiedEntities(6));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 10u);
    EXPECT_FALSE(budget.RecordModifiedEntities(1));
    EXPECT_TRUE(budget.CommitTransaction(modified));
    EXPECT_EQ(modified, 10u);
    EXPECT_FALSE(budget.IsTransactionActive());
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 0u);
    EXPECT_FALSE(budget.CommitTransaction(modified));
    EXPECT_TRUE(budget.BeginTransaction());
    EXPECT_TRUE(budget.CancelTransaction());
    EXPECT_FALSE(budget.IsTransactionActive());

    EXPECT_TRUE(budget.RecordStepMilliseconds(5));
    EXPECT_EQ(budget.LastStepMilliseconds(), 5u);
    EXPECT_FALSE(budget.RecordStepMilliseconds(6));
    EXPECT_EQ(budget.LastStepMilliseconds(), 6u);
    EXPECT_EQ(budget.StepViolationCount(), 1u);
    EXPECT_TRUE(budget.RecordStepMilliseconds(0));
    EXPECT_EQ(budget.StepViolationCount(), 1u);

    AgentPreemptionGate gate;
    EXPECT_FALSE(gate.IsPreempted());
    EXPECT_TRUE(gate.RequestPreempt());
    EXPECT_TRUE(gate.IsPreempted());
    EXPECT_FALSE(gate.RequestPreempt());
    EXPECT_TRUE(gate.Clear());
    EXPECT_FALSE(gate.IsPreempted());
    EXPECT_FALSE(gate.Clear());
}

TEST(EngineAgentCapi, PermissionsPathBudgetAndPreemption) {
    namespace fs = std::filesystem;
    const fs::path root =
        fs::temp_directory_path() / "engine_agent_policy_root_tests";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "assets", ec);
    const std::string rootPath = root.string();

    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY;
    EngineAgentSessionHandle readOnly = EngineAgent_Create(&desc);
    ASSERT_NE(readOnly, nullptr);
    uint32_t mask = 0;
    ASSERT_EQ(EngineAgent_GetPermissionMask(readOnly, &mask), ENGINE_AGENT_OK);
    EXPECT_EQ(mask, static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY));
    EXPECT_EQ(EngineAgent_GetPermissionMask(readOnly, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  readOnly, ENGINE_AGENT_PERMISSION_READ_ONLY),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  readOnly, ENGINE_AGENT_PERMISSION_SCENE_AUTHORING),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_CheckPermission(readOnly, 0x80000000u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CreateEntity(readOnly, "Nope").value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(readOnly), 0);
    EXPECT_EQ(EngineAgent_SetProjectRoot(readOnly, rootPath.c_str()),
              ENGINE_AGENT_OK);
    char pathOut[1024]{};
    EXPECT_EQ(EngineAgent_ValidatePath(readOnly, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_BeginTransaction(readOnly),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_RecordStepTime(readOnly, 1),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EngineAgent_Destroy(readOnly);

    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING |
                           ENGINE_AGENT_PERMISSION_FILE_IO |
                           ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    desc.max_entities_per_transaction = 3;
    desc.max_step_milliseconds = 10;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    // 路径沙箱：显式项目根 + 根内相对/绝对路径，越界失败关闭。
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, ""),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const std::string missingRoot =
        (fs::temp_directory_path() / "engine_agent_missing_root_xyz").string();
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, missingRoot.c_str()),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    ASSERT_EQ(EngineAgent_SetProjectRoot(session, rootPath.c_str()),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_OK);
    EXPECT_TRUE(fs::path(pathOut).is_absolute());
    EXPECT_EQ(EngineAgent_ValidatePath(session, "../escape.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    const std::string outside =
        (fs::temp_directory_path() / "engine_agent_outside.txt").string();
    EXPECT_EQ(EngineAgent_ValidatePath(session, outside.c_str(), pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "", pathOut, sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, nullptr, pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut, 4),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", nullptr,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // 事务预算：实体修改上限 3、步进耗时上限 10ms。
    EngineAgentBudgetInfo info{};
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.struct_size, sizeof(EngineAgentBudgetInfo));
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(info.max_entities_per_transaction, 3u);
    EXPECT_EQ(info.max_step_milliseconds, 10u);
    EXPECT_EQ(EngineAgent_GetBudgetInfo(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CommitTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_CancelTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 1),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 10), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 11),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.last_step_milliseconds, 11u);
    EXPECT_EQ(info.step_violations, 1u);

    ASSERT_EQ(EngineAgent_BeginTransaction(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 1);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 2),
              ENGINE_AGENT_OK);
    const EngineAgentEntityHandle txEntity =
        EngineAgent_CreateEntity(session, "TxEntity");
    ASSERT_NE(txEntity.value, 0u);  // 第三次修改占满预算
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.modified_entities, 3u);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "OverBudget").value, 0u);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 1),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, txEntity), 1);
    EXPECT_EQ(EngineAgent_CommitTransaction(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(EngineAgent_CommitTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);

    ASSERT_EQ(EngineAgent_BeginTransaction(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle canceled =
        EngineAgent_CreateEntity(session, "CanceledBudget");
    ASSERT_NE(canceled.value, 0u);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.modified_entities, 1u);
    EXPECT_EQ(EngineAgent_CancelTransaction(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, canceled), 1);

    // 人类优先抢占：抢占期间全部变更入口返回 PREEMPTED 且不改状态。
    const int32_t countBefore = EngineAgent_GetEntityCount(session);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 1);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "Preempted").value, 0u);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), countBefore);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, txEntity), 1);
    EXPECT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 1);
    EXPECT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 0);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity), ENGINE_AGENT_OK);

    EngineAgentErrorInfo error{};
    ASSERT_EQ(EngineAgent_GetLastError(session, &error), ENGINE_AGENT_OK);
    EXPECT_NE(error.status, ENGINE_AGENT_OK);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  session, ENGINE_AGENT_PERMISSION_READ_ONLY),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, rootPath.c_str()),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_NotifyHumanInput(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_IsPreempted(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetBudgetInfo(session, &info),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    fs::remove_all(root, ec);
}

TEST(EngineAgentSchema, CatalogAndActionsValidateFailClosed) {
    using namespace Engine::Reflect;

    AgentSchemaField bad;
    std::string error;
    EXPECT_FALSE(ValidateAgentSchemaField(bad, &error));
    EXPECT_FALSE(error.empty());
    bad.name = "value";
    bad.type = AgentFieldType::Float;
    bad.hasRange = true;
    bad.minValue = 2.0;
    bad.maxValue = 1.0;
    EXPECT_FALSE(ValidateAgentSchemaField(bad));
    bad.minValue = 0.0;
    bad.maxValue = 1.0;
    EXPECT_TRUE(ValidateAgentSchemaField(bad));
    bad.name.clear();
    for (size_t i = 0; i < 64; ++i) bad.name.push_back('a');
    bad.hasRange = false;
    EXPECT_FALSE(ValidateAgentSchemaField(bad));

    AgentSchemaField boolWithRange;
    boolWithRange.name = "flag";
    boolWithRange.type = AgentFieldType::Bool;
    boolWithRange.hasRange = true;
    EXPECT_FALSE(ValidateAgentSchemaField(boolWithRange));
    AgentSchemaField enumField;
    enumField.name = "mode";
    enumField.type = AgentFieldType::Enum;
    EXPECT_FALSE(ValidateAgentSchemaField(enumField));
    enumField.enumValues = {"A", "B"};
    EXPECT_TRUE(ValidateAgentSchemaField(enumField));
    enumField.enumValues = {"A", "A"};
    EXPECT_FALSE(ValidateAgentSchemaField(enumField));
    enumField.enumValues = {"A", "B"};
    AgentSchemaField nonEnumWithEnumValues;
    nonEnumWithEnumValues.name = "x";
    nonEnumWithEnumValues.type = AgentFieldType::Float;
    nonEnumWithEnumValues.enumValues = {"A"};
    EXPECT_FALSE(ValidateAgentSchemaField(nonEnumWithEnumValues));

    AgentSchemaCatalog catalog;
    AgentComponentSchema component;
    component.name = "Health";
    AgentSchemaField current = bad;
    current.name = "current";
    current.type = AgentFieldType::Float;
    current.hasRange = true;
    current.minValue = 0.0;
    current.maxValue = 100.0;
    component.fields.push_back(current);
    component.fields.push_back(enumField);
    EXPECT_TRUE(catalog.RegisterComponent(component, &error));
    EXPECT_EQ(catalog.ComponentCount(), 1u);
    const AgentComponentSchema* found = catalog.FindComponent("Health");
    ASSERT_NE(found, nullptr);
    ASSERT_EQ(found->fields.size(), 2u);
    EXPECT_EQ(found->fields[0].name, "current");
    EXPECT_EQ(found->fields[1].type, AgentFieldType::Enum);
    EXPECT_FALSE(catalog.RegisterComponent(component, &error));
    EXPECT_EQ(catalog.ComponentCount(), 1u);
    EXPECT_EQ(catalog.GetComponent(1), nullptr);

    AgentComponentSchema duplicateFields;
    duplicateFields.name = "Dup";
    duplicateFields.fields = {current, current};
    EXPECT_FALSE(catalog.RegisterComponent(duplicateFields, &error));
    EXPECT_EQ(catalog.FindComponent("Dup"), nullptr);

    // Reflect::MetaClass 导入：字段类型/范围映射 + 非法元数据拒绝。
    struct SampleComponent {
        float speed = 1.0f;
        int count = 0;
        bool enabled = true;
        Engine::Vec3 offset{0.0f, 0.0f, 0.0f};
    };
    MetaClass meta("SampleComponent");
    meta.Field("Speed", &SampleComponent::speed, Range(0.5f, 4.0f));
    meta.Field("Count", &SampleComponent::count);
    meta.Field("Enabled", &SampleComponent::enabled);
    meta.Field("Offset", &SampleComponent::offset);

    AgentSchemaCatalog reflectCatalog;
    ASSERT_TRUE(reflectCatalog.ImportReflectClass("SampleComponent", meta, &error));
    const AgentComponentSchema* reflected =
        reflectCatalog.FindComponent("SampleComponent");
    ASSERT_NE(reflected, nullptr);
    ASSERT_EQ(reflected->fields.size(), 4u);
    EXPECT_EQ(reflected->fields[0].name, "Speed");
    EXPECT_EQ(reflected->fields[0].type, AgentFieldType::Float);
    EXPECT_TRUE(reflected->fields[0].hasRange);
    EXPECT_DOUBLE_EQ(reflected->fields[0].minValue, 0.5);
    EXPECT_DOUBLE_EQ(reflected->fields[0].maxValue, 4.0);
    EXPECT_EQ(reflected->fields[1].name, "Count");
    EXPECT_EQ(reflected->fields[1].type, AgentFieldType::Int);
    EXPECT_FALSE(reflected->fields[1].hasRange);
    EXPECT_EQ(reflected->fields[2].type, AgentFieldType::Bool);
    EXPECT_EQ(reflected->fields[3].type, AgentFieldType::Vec3);
    EXPECT_FALSE(reflectCatalog.ImportReflectClass("SampleComponent", meta, &error));

    MetaClass badMeta("BadMeta");
    badMeta.Field("", &SampleComponent::speed);
    EXPECT_FALSE(reflectCatalog.ImportReflectClass("BadMeta", badMeta, &error));
    EXPECT_EQ(reflectCatalog.FindComponent("BadMeta"), nullptr);

    AgentActionRegistry actions;
    AgentActionDescriptor action;
    EXPECT_FALSE(ValidateAgentActionDescriptor(action));
    action.name = "rotate_entity";
    action.permissionMask = ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
    action.sideEffects = AGENT_SIDE_EFFECT_SCENE_MUTATION;
    action.precondition = "entity alive";
    action.description = "Rotate an entity.";
    EXPECT_TRUE(actions.RegisterAction(action, &error));
    EXPECT_EQ(actions.ActionCount(), 1u);
    ASSERT_NE(actions.FindAction("rotate_entity"), nullptr);
    EXPECT_FALSE(actions.RegisterAction(action, &error));
    EXPECT_EQ(actions.ActionCount(), 1u);
    AgentActionDescriptor invalid = action;
    invalid.name = "zero_perm";
    invalid.permissionMask = 0;
    EXPECT_FALSE(actions.RegisterAction(invalid));
    invalid = action;
    invalid.name = "unknown_perm";
    invalid.permissionMask = 0x80000000u;
    EXPECT_FALSE(actions.RegisterAction(invalid));
    invalid = action;
    invalid.name = "unknown_effect";
    invalid.sideEffects = 1u << 31;
    EXPECT_FALSE(actions.RegisterAction(invalid));
    invalid = action;
    invalid.name = "long_pre";
    invalid.precondition.assign(128, 'p');
    EXPECT_FALSE(actions.RegisterAction(invalid));
    invalid = action;
    invalid.name = "long_desc";
    invalid.description.assign(256, 'd');
    EXPECT_FALSE(actions.RegisterAction(invalid));
    EXPECT_EQ(actions.GetAction(1), nullptr);
}

TEST(EngineAgentCapi, SchemaCatalogAndActionRegistryIntrospection) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    EXPECT_EQ(EngineAgent_GetSchemaCount(session), 1);
    EngineAgentSchemaInfo schemaInfo{};
    ASSERT_EQ(EngineAgent_GetSchemaInfo(session, 0, &schemaInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(schemaInfo.struct_size, sizeof(EngineAgentSchemaInfo));
    EXPECT_EQ(schemaInfo.field_count, 3);
    EXPECT_STREQ(schemaInfo.name, "Transform");
    EXPECT_EQ(EngineAgent_GetSchemaInfo(session, -1, &schemaInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetSchemaInfo(session, 1, &schemaInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetSchemaInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgentFieldInfo fieldInfo{};
    ASSERT_EQ(EngineAgent_GetSchemaFieldInfo(session, 0, 0, &fieldInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(fieldInfo.struct_size, sizeof(EngineAgentFieldInfo));
    EXPECT_STREQ(fieldInfo.name, "position");
    EXPECT_EQ(fieldInfo.type, static_cast<uint8_t>(AgentFieldType::Vec3));
    EXPECT_EQ(fieldInfo.has_range, 0);
    EXPECT_EQ(fieldInfo.required, 1);
    ASSERT_EQ(EngineAgent_GetSchemaFieldInfo(session, 0, 1, &fieldInfo),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(fieldInfo.name, "rotation");
    EXPECT_EQ(fieldInfo.required, 0);
    ASSERT_EQ(EngineAgent_GetSchemaFieldInfo(session, 0, 2, &fieldInfo),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(fieldInfo.name, "scale");
    EXPECT_EQ(fieldInfo.required, 1);
    EXPECT_EQ(EngineAgent_GetSchemaFieldInfo(session, 0, 3, &fieldInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetSchemaFieldInfo(session, 1, 0, &fieldInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetSchemaFieldInfo(session, 0, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    const int32_t actionCount = EngineAgent_GetActionCount(session);
    ASSERT_GE(actionCount, 9);
    bool sawCreate = false;
    bool sawValidatePath = false;
    bool sawRecordStep = false;
    for (int32_t i = 0; i < actionCount; ++i) {
        EngineAgentActionInfo info{};
        ASSERT_EQ(EngineAgent_GetActionInfo(session, i, &info), ENGINE_AGENT_OK);
        EXPECT_EQ(info.struct_size, sizeof(EngineAgentActionInfo));
        EXPECT_NE(info.name[0], '\0');
        EXPECT_NE(info.precondition[0], '\0');
        EXPECT_NE(info.description[0], '\0');
        EXPECT_NE(info.permission_mask, 0u);
        EXPECT_EQ(info.permission_mask & ~ENGINE_AGENT_PERMISSION_ALL, 0u);
        EXPECT_EQ(info.side_effects & ~static_cast<uint32_t>(AGENT_SIDE_EFFECT_ALL),
                  0u);
        const std::string name(info.name);
        if (name == "create_entity") {
            sawCreate = true;
            EXPECT_EQ(info.permission_mask,
                      static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
            EXPECT_EQ(info.side_effects,
                      static_cast<uint32_t>(AGENT_SIDE_EFFECT_SCENE_MUTATION));
        }
        if (name == "validate_path") {
            sawValidatePath = true;
            EXPECT_EQ(info.permission_mask,
                      static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_FILE_IO));
            EXPECT_EQ(info.side_effects,
                      static_cast<uint32_t>(AGENT_SIDE_EFFECT_EXTERNAL_IO));
        }
        if (name == "record_step_time") {
            sawRecordStep = true;
            EXPECT_EQ(info.permission_mask,
                      static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_RUNTIME_PLAY));
            EXPECT_EQ(info.side_effects,
                      static_cast<uint32_t>(AGENT_SIDE_EFFECT_RUNTIME_STATE));
        }
    }
    EXPECT_TRUE(sawCreate);
    EXPECT_TRUE(sawValidatePath);
    EXPECT_TRUE(sawRecordStep);
    EngineAgentActionInfo actionInfo{};
    EXPECT_EQ(EngineAgent_GetActionInfo(session, -1, &actionInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetActionInfo(session, actionCount, &actionInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetActionInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_GetSchemaCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetActionCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetSchemaInfo(session, 0, &schemaInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetActionInfo(session, 0, &actionInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(EngineAgentDeterministicStep, DeterministicRunsMatchAndFailClosed) {
    AgentDeterministicRng a(12345);
    AgentDeterministicRng b(12345);
    AgentDeterministicRng c(54321);
    bool differs = false;
    for (int i = 0; i < 16; ++i) {
        const uint64_t va = a.NextU64();
        const uint64_t vb = b.NextU64();
        const uint64_t vc = c.NextU64();
        EXPECT_EQ(va, vb);
        if (va != vc) differs = true;
    }
    EXPECT_TRUE(differs);
    const double unit = a.NextUnit();
    EXPECT_GE(unit, 0.0);
    EXPECT_LT(unit, 1.0);

    AgentDeterministicStepController controller;
    EXPECT_FALSE(controller.IsConfigured());
    EXPECT_FALSE(controller.AdvanceFrames(1));
    EXPECT_FALSE(controller.Configure(1, 0.0f));
    EXPECT_FALSE(controller.Configure(1, -0.1f));
    EXPECT_FALSE(controller.Configure(1, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(controller.Configure(1, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(controller.Configure(1, 1.5f));
    EXPECT_FALSE(controller.Configure(1, 0.016f, 0));
    ASSERT_TRUE(controller.Configure(42, 0.01f, 5));
    EXPECT_TRUE(controller.IsConfigured());
    EXPECT_EQ(controller.Seed(), 42u);
    EXPECT_FLOAT_EQ(controller.FixedDt(), 0.01f);
    EXPECT_EQ(controller.MaxFramesPerCall(), 5u);
    EXPECT_FALSE(controller.StepFrames(0, [](float, AgentDeterministicRng&) {
        return true;
    }));
    EXPECT_FALSE(controller.StepFrames(6, [](float, AgentDeterministicRng&) {
        return true;
    }));
    EXPECT_FALSE(controller.StepFrames(1, nullptr));

    struct SimState {
        double x = 0.0;
        uint64_t ticks = 0;
    };
    auto makeStep = [](SimState& state) {
        return [&state](float dt, AgentDeterministicRng& rng) {
            state.x += static_cast<double>(dt) * (1.0 + rng.NextUnit());
            ++state.ticks;
            return true;
        };
    };
    auto makeHash = [](SimState& state) {
        return [&state]() {
            return static_cast<uint64_t>(state.x * 1000000.0) ^
                   (state.ticks * 0x9E3779B97F4A7C15ull);
        };
    };

    AgentDeterministicStepController first;
    AgentDeterministicStepController second;
    ASSERT_TRUE(first.Configure(99, 0.02f, 100));
    ASSERT_TRUE(second.Configure(99, 0.02f, 100));
    SimState firstState;
    SimState secondState;
    ASSERT_TRUE(first.StepFrames(3, makeStep(firstState), makeHash(firstState)));
    ASSERT_TRUE(second.StepFrames(3, makeStep(secondState), makeHash(secondState)));
    EXPECT_EQ(first.FrameIndex(), 3u);
    EXPECT_NEAR(first.ElapsedSeconds(), 0.06, 1e-6);
    EXPECT_EQ(first.RngState(), second.RngState());
    EXPECT_EQ(first.StateHash(), second.StateHash());
    EXPECT_DOUBLE_EQ(firstState.x, secondState.x);
    EXPECT_EQ(firstState.ticks, 3u);

    AgentDeterministicStepController other;
    ASSERT_TRUE(other.Configure(100, 0.02f, 100));
    SimState otherState;
    ASSERT_TRUE(other.StepFrames(3, makeStep(otherState), makeHash(otherState)));
    EXPECT_NE(other.StateHash(), first.StateHash());

    // 回调失败：保留已完成的帧并返回 false（调用方决定是否整体回滚）。
    AgentDeterministicStepController aborting;
    ASSERT_TRUE(aborting.Configure(7, 0.01f));
    int calls = 0;
    EXPECT_FALSE(aborting.StepFrames(5, [&calls](float, AgentDeterministicRng&) {
        ++calls;
        return calls < 2;
    }));
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(aborting.FrameIndex(), 1u);

    AgentDeterministicStepController advance;
    ASSERT_TRUE(advance.Configure(5, 0.016f));
    ASSERT_TRUE(advance.AdvanceFrames(4));
    EXPECT_EQ(advance.FrameIndex(), 4u);
    EXPECT_NE(advance.StateHash(), 0u);
}

TEST(EngineAgentCapi, DeterministicStepperAndGating) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EngineAgentSessionHandle noPlay = EngineAgent_Create(&desc);
    ASSERT_NE(noPlay, nullptr);
    EXPECT_EQ(EngineAgent_ConfigureStepper(noPlay, 1, 0.016f),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_StepFrames(noPlay, 1),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EngineAgent_Destroy(noPlay);

    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle sessionA = EngineAgent_Create(&desc);
    ASSERT_NE(sessionA, nullptr);
    EngineAgentStepInfo info{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionA, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.struct_size, sizeof(EngineAgentStepInfo));
    EXPECT_EQ(info.configured, 0);
    EXPECT_EQ(EngineAgent_StepFrames(sessionA, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ConfigureStepper(sessionA, 1, 0.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ConfigureStepper(sessionA, 1, -0.1f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ConfigureStepper(sessionA, 1, 1.5f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_ConfigureStepper(sessionA, 1234u, 0.016f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionA, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.configured, 1);
    EXPECT_EQ(info.seed, 1234u);
    EXPECT_FLOAT_EQ(info.fixed_dt, 0.016f);
    EXPECT_EQ(info.max_frames_per_call, 1000000u);
    EXPECT_EQ(info.frame_index, 0u);
    EXPECT_DOUBLE_EQ(info.elapsed_seconds, 0.0);
    EXPECT_NE(info.state_hash, 0u);

    EXPECT_EQ(EngineAgent_StepFrames(sessionA, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_StepFrames(sessionA, 10), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionA, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.frame_index, 10u);
    EXPECT_NEAR(info.elapsed_seconds, 0.16, 1e-6);
    const uint64_t hashA = info.state_hash;
    EXPECT_NE(hashA, 0u);

    EngineAgentSessionHandle sessionB = EngineAgent_Create(&desc);
    ASSERT_NE(sessionB, nullptr);
    ASSERT_EQ(EngineAgent_ConfigureStepper(sessionB, 1234u, 0.016f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_StepFrames(sessionB, 10), ENGINE_AGENT_OK);
    EngineAgentStepInfo infoB{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionB, &infoB), ENGINE_AGENT_OK);
    EXPECT_EQ(infoB.state_hash, hashA);
    EXPECT_EQ(infoB.frame_index, 10u);

    EngineAgentSessionHandle sessionC = EngineAgent_Create(&desc);
    ASSERT_NE(sessionC, nullptr);
    ASSERT_EQ(EngineAgent_ConfigureStepper(sessionC, 1235u, 0.016f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_StepFrames(sessionC, 10), ENGINE_AGENT_OK);
    EngineAgentStepInfo infoC{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionC, &infoC), ENGINE_AGENT_OK);
    EXPECT_NE(infoC.state_hash, hashA);

    // 抢占期间拒绝配置与步进；解除后继续推进。
    ASSERT_EQ(EngineAgent_NotifyHumanInput(sessionA), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_ConfigureStepper(sessionA, 99u, 0.016f),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_StepFrames(sessionA, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    ASSERT_EQ(EngineAgent_ClearPreemption(sessionA), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_StepFrames(sessionA, 1), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetStepperInfo(sessionA, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.frame_index, 11u);
    EXPECT_NE(info.state_hash, hashA);
    EXPECT_EQ(EngineAgent_GetStepperInfo(sessionA, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgent_Destroy(sessionA);
    EngineAgent_Destroy(sessionB);
    EngineAgent_Destroy(sessionC);
    EXPECT_EQ(EngineAgent_ConfigureStepper(sessionA, 1, 0.016f),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_StepFrames(sessionA, 1),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetStepperInfo(sessionA, &info),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(EngineAgentBranchSandbox, ForkCommitRollbackAndNestedFailClosed) {
    struct State {
        int value = 1;
        std::vector<int> items{1, 2};
    };
    AgentSpeculativeBranchSandbox<State> sandbox(State{});
    EXPECT_EQ(sandbox.Depth(), 0u);
    EXPECT_FALSE(sandbox.IsActive());
    EXPECT_FALSE(sandbox.Commit());
    EXPECT_FALSE(sandbox.Rollback());
    EXPECT_EQ(sandbox.Working().value, 1);

    ASSERT_TRUE(sandbox.Fork());
    EXPECT_TRUE(sandbox.IsActive());
    EXPECT_EQ(sandbox.Depth(), 1u);
    sandbox.Working().value = 10;
    sandbox.Working().items.push_back(3);
    sandbox.NoteModification();
    sandbox.NoteModification();
    EXPECT_EQ(sandbox.Modifications(), 2u);
    ASSERT_TRUE(sandbox.Rollback());
    EXPECT_EQ(sandbox.Depth(), 0u);
    EXPECT_EQ(sandbox.Working().value, 1);
    EXPECT_EQ(sandbox.Working().items.size(), 2u);
    EXPECT_FALSE(sandbox.Rollback());

    // 提交：回调恰好一次，收到 before/after。
    ASSERT_TRUE(sandbox.Fork());
    sandbox.Working().value = 2;
    int undoRecords = 0;
    int beforeValue = 0;
    int afterValue = 0;
    ASSERT_TRUE(sandbox.Commit(
        [&](State before, State after) {
            ++undoRecords;
            beforeValue = before.value;
            afterValue = after.value;
        }));
    EXPECT_EQ(undoRecords, 1);
    EXPECT_EQ(beforeValue, 1);
    EXPECT_EQ(afterValue, 2);
    EXPECT_EQ(sandbox.Depth(), 0u);
    EXPECT_EQ(sandbox.Working().value, 2);

    // 嵌套：内层回滚恢复外层工作态，外层提交压缩为单条回调。
    ASSERT_TRUE(sandbox.Fork());
    sandbox.Working().value = 5;
    ASSERT_TRUE(sandbox.Fork());
    sandbox.Working().value = 9;
    ASSERT_TRUE(sandbox.Rollback());
    EXPECT_EQ(sandbox.Depth(), 1u);
    EXPECT_EQ(sandbox.Working().value, 5);
    int outerBefore = 0;
    int outerAfter = 0;
    ASSERT_TRUE(sandbox.Commit([&](State before, State after) {
        outerBefore = before.value;
        outerAfter = after.value;
    }));
    EXPECT_EQ(outerBefore, 2);
    EXPECT_EQ(outerAfter, 5);
    EXPECT_EQ(sandbox.Depth(), 0u);

    // 深度上限失败关闭。
    AgentSpeculativeBranchSandbox<State> limited(State{}, 2);
    ASSERT_TRUE(limited.Fork());
    ASSERT_TRUE(limited.Fork());
    EXPECT_FALSE(limited.Fork());
    EXPECT_EQ(limited.Depth(), 2u);
    ASSERT_TRUE(limited.Rollback());
    ASSERT_TRUE(limited.Rollback());
    EXPECT_EQ(limited.Depth(), 0u);

    // 回调抛异常：快照保留、可继续回滚。
    ASSERT_TRUE(sandbox.Fork());
    sandbox.Working().value = 7;
    EXPECT_THROW(sandbox.Commit([](State, State) {
        throw std::runtime_error("undo record failed");
    }), std::runtime_error);
    EXPECT_EQ(sandbox.Depth(), 1u);
    EXPECT_EQ(sandbox.Working().value, 7);
    ASSERT_TRUE(sandbox.Rollback());
    EXPECT_EQ(sandbox.Working().value, 5);
}

TEST(EngineAgentCapi, BranchSandboxCommitSingleUndoAndRollback) {
    Engine::UndoManager::Get().GetGlobalStack().Clear();
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    ASSERT_EQ(EngineAgent_ConfigureStepper(session, 77u, 0.01f),
              ENGINE_AGENT_OK);
    const EngineAgentEntityHandle base =
        EngineAgent_CreateEntity(session, "Base");
    ASSERT_NE(base.value, 0u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 1), ENGINE_AGENT_OK);
    EngineAgentStepInfo stepInfo{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &stepInfo), ENGINE_AGENT_OK);
    const uint64_t baseHash = stepInfo.state_hash;
    EngineAgentBranchInfo branchInfo{};
    ASSERT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(branchInfo.struct_size, sizeof(EngineAgentBranchInfo));
    EXPECT_EQ(branchInfo.depth, 0u);
    EXPECT_EQ(branchInfo.max_depth, 8u);
    EXPECT_EQ(EngineAgent_CommitBranch(session), ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetBranchInfo(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // 分支内修改 + 步进后回滚：实体与确定性步进状态完整恢复，Undo 栈不变。
    const size_t undoCountBefore = Engine::UndoManager::Get()
                                       .GetGlobalStack()
                                       .GetUndoCount();
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(branchInfo.depth, 1u);
    const EngineAgentEntityHandle branchA =
        EngineAgent_CreateEntity(session, "BranchA");
    ASSERT_NE(branchA.value, 0u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 2), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(branchInfo.modifications, 2u);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, branchA), 0);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, base), 1);
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &stepInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(stepInfo.frame_index, 1u);
    EXPECT_EQ(stepInfo.state_hash, baseHash);
    EXPECT_EQ(Engine::UndoManager::Get().GetGlobalStack().GetUndoCount(),
              undoCountBefore);

    // 分支提交：保留状态并压入单条 UndoStack 命令；Undo/Redo 可完整往返。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle branchB =
        EngineAgent_CreateEntity(session, "BranchB");
    ASSERT_NE(branchB.value, 0u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 3), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_CommitBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 2);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, branchB), 1);
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &stepInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(stepInfo.frame_index, 4u);
    const uint64_t committedHash = stepInfo.state_hash;
    const auto& undoStack = Engine::UndoManager::Get().GetGlobalStack();
    EXPECT_EQ(undoStack.GetUndoCount(), undoCountBefore + 1);
    EXPECT_NE(undoStack.GetUndoDescription().find("Agent branch commit"),
              std::string::npos);
    EXPECT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Undo());
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, branchB), 0);
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &stepInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(stepInfo.frame_index, 1u);
    EXPECT_EQ(stepInfo.state_hash, baseHash);
    EXPECT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Redo());
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 2);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, branchB), 1);
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &stepInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(stepInfo.frame_index, 4u);
    EXPECT_EQ(stepInfo.state_hash, committedHash);

    // 嵌套分支：内层回滚保留外层修改，外层提交为单条 Undo。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle outer =
        EngineAgent_CreateEntity(session, "Outer");
    ASSERT_NE(outer.value, 0u);
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle inner =
        EngineAgent_CreateEntity(session, "Inner");
    ASSERT_NE(inner.value, 0u);
    ASSERT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(branchInfo.depth, 2u);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, inner), 0);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, outer), 1);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);
    const size_t nestedUndoBefore = Engine::UndoManager::Get()
                                        .GetGlobalStack()
                                        .GetUndoCount();
    ASSERT_EQ(EngineAgent_CommitBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(Engine::UndoManager::Get().GetGlobalStack().GetUndoCount(),
              nestedUndoBefore + 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, outer), 1);
    EXPECT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(branchInfo.depth, 0u);

    // 抢占期间拒绝 Fork/Commit，但允许 Rollback 清理活动分支。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_CommitBranch(session), ENGINE_AGENT_ERR_PREEMPTED);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);

    // 分支深度上限 8：第 9 次 Fork 失败关闭。
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    }
    EXPECT_EQ(EngineAgent_ForkBranch(session),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    }
    EXPECT_EQ(EngineAgent_RollbackBranch(session),
              ENGINE_AGENT_ERR_NOT_FOUND);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_ForkBranch(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_CommitBranch(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_RollbackBranch(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetBranchInfo(session, &branchInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    // 会话销毁后撤销栈中的命令为安全空操作。
    ASSERT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Undo());
    ASSERT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Redo());
    Engine::UndoManager::Get().GetGlobalStack().Clear();
}

TEST(EngineAgentDiffSummary, AccumulatesAndRejectsInvalidEntries) {
    AgentDiffSummary summary;
    EXPECT_TRUE(summary.Empty());
    EXPECT_EQ(summary.ChangeCount(), 0u);
    EXPECT_DOUBLE_EQ(summary.CpuTotalMs(), 0.0);
    EXPECT_DOUBLE_EQ(summary.GpuTotalMs(), 0.0);

    EXPECT_FALSE(AddAgentEntityDiff(summary, 0, "x",
                                    AgentEntityChangeKind::Created));
    EXPECT_FALSE(AddAgentEntityDiff(summary, 1, std::string(64, 'n'),
                                    AgentEntityChangeKind::Created));
    EXPECT_FALSE(AddAgentEntityDiff(
        summary, 1, "x", static_cast<AgentEntityChangeKind>(99)));
    EXPECT_TRUE(AddAgentEntityDiff(summary, 1, "Alpha",
                                   AgentEntityChangeKind::Created));
    EXPECT_TRUE(AddAgentEntityDiff(summary, 1, "Alpha",
                                   AgentEntityChangeKind::Destroyed));
    EXPECT_EQ(summary.entities.size(), 2u);
    EXPECT_FALSE(summary.Empty());

    EXPECT_FALSE(AddAgentPropertyDiff(summary, 0, "Alpha", "position", "a",
                                      "b"));
    EXPECT_FALSE(AddAgentPropertyDiff(summary, 1, "Alpha", "", "a", "b"));
    EXPECT_FALSE(AddAgentPropertyDiff(summary, 1, "Alpha", "position", "a",
                                      "a"));
    EXPECT_FALSE(AddAgentPropertyDiff(summary, 1, "Alpha",
                                      std::string(64, 'p'), "a", "b"));
    EXPECT_FALSE(AddAgentPropertyDiff(summary, 1, "Alpha", "position",
                                      std::string(128, 'a'), "b"));
    EXPECT_TRUE(AddAgentPropertyDiff(summary, 1, "Alpha", "position", "0",
                                     "1"));
    ASSERT_EQ(summary.properties.size(), 1u);
    EXPECT_EQ(summary.properties[0].property, "position");

    EXPECT_FALSE(AddAgentLogDiff(summary, 2, 1, "Cat", "info ignored"));
    EXPECT_FALSE(AddAgentLogDiff(summary, 6, 1, "Cat", "level out of range"));
    EXPECT_FALSE(AddAgentLogDiff(summary, 3, 1, "Cat", ""));
    EXPECT_FALSE(AddAgentLogDiff(summary, 3, 1, std::string(64, 'c'), "msg"));
    EXPECT_TRUE(AddAgentLogDiff(summary, 3, 7, "Editor", "warning message"));
    EXPECT_TRUE(AddAgentLogDiff(summary, 4, 8, "Editor", "error message"));
    ASSERT_EQ(summary.logs.size(), 2u);
    EXPECT_EQ(summary.logs[0].level, 3u);
    EXPECT_EQ(summary.logs[1].sequence, 8u);

    EXPECT_FALSE(AddAgentPassTiming(summary, "", AgentPassKind::Cpu, 1.0));
    EXPECT_FALSE(AddAgentPassTiming(summary, std::string(64, 'p'),
                                    AgentPassKind::Cpu, 1.0));
    EXPECT_FALSE(AddAgentPassTiming(
        summary, "Tick", AgentPassKind::Cpu,
        std::numeric_limits<double>::quiet_NaN()));
    EXPECT_FALSE(AddAgentPassTiming(summary, "Tick", AgentPassKind::Cpu, -1.0));
    EXPECT_TRUE(AddAgentPassTiming(summary, "Simulation", AgentPassKind::Cpu,
                                   2.5));
    EXPECT_TRUE(AddAgentPassTiming(summary, "MainPass", AgentPassKind::Gpu,
                                   4.25));
    EXPECT_DOUBLE_EQ(summary.CpuTotalMs(), 2.5);
    EXPECT_DOUBLE_EQ(summary.GpuTotalMs(), 4.25);
    EXPECT_EQ(summary.ChangeCount(), 7u);
}

TEST(EngineAgentCapi, DiffSummaryTracksMutationsPassTimingAndBranchRollback) {
    Engine::UndoManager::Get().GetGlobalStack().Clear();
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    EngineAgentDiffInfo info{};
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.struct_size, sizeof(EngineAgentDiffInfo));
    EXPECT_EQ(info.entity_count, 0u);
    EXPECT_EQ(info.property_count, 0u);
    EXPECT_EQ(info.log_count, 0u);
    EXPECT_EQ(info.pass_count, 0u);
    EXPECT_DOUBLE_EQ(info.cpu_total_ms, 0.0);
    EXPECT_DOUBLE_EQ(info.gpu_total_ms, 0.0);
    EXPECT_EQ(EngineAgent_GetDiffInfo(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    const EngineAgentEntityHandle alpha =
        EngineAgent_CreateEntity(session, "Alpha");
    ASSERT_NE(alpha.value, 0u);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 1u);
    EngineAgentEntityDiffInfo entityDiff{};
    ASSERT_EQ(EngineAgent_GetDiffEntityInfo(session, 0, &entityDiff),
              ENGINE_AGENT_OK);
    EXPECT_EQ(entityDiff.struct_size, sizeof(EngineAgentEntityDiffInfo));
    EXPECT_EQ(entityDiff.kind,
              static_cast<uint8_t>(AgentEntityChangeKind::Created));
    EXPECT_EQ(entityDiff.handle, alpha.value);
    EXPECT_STREQ(entityDiff.name, "Alpha");
    EXPECT_EQ(EngineAgent_GetDiffEntityInfo(session, 1, &entityDiff),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetDiffEntityInfo(session, -1, &entityDiff),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetDiffEntityInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetDiffPropertyInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetDiffLogInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetDiffPassTimingInfo(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(EngineAgent_ClearDiffSummary(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 0u);

    ASSERT_EQ(EngineAgent_DestroyEntity(session, alpha), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 1u);
    ASSERT_EQ(EngineAgent_GetDiffEntityInfo(session, 0, &entityDiff),
              ENGINE_AGENT_OK);
    EXPECT_EQ(entityDiff.kind,
              static_cast<uint8_t>(AgentEntityChangeKind::Destroyed));
    EXPECT_EQ(entityDiff.handle, alpha.value);
    EXPECT_STREQ(entityDiff.name, "Alpha");
    ASSERT_EQ(EngineAgent_ClearDiffSummary(session), ENGINE_AGENT_OK);

    // Pass timing：CPU/GPU 分开累计，非法参数失败关闭。
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "Sim", 0, 2.5),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "Main", 1, 3.75),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, nullptr, 0, 1.0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "", 0, 1.0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "Bad", 2, 1.0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RecordPassTiming(
                  session, "Bad", 0,
                  std::numeric_limits<double>::quiet_NaN()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "Bad", 0, -1.0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.pass_count, 2u);
    EXPECT_DOUBLE_EQ(info.cpu_total_ms, 2.5);
    EXPECT_DOUBLE_EQ(info.gpu_total_ms, 3.75);
    EngineAgentPassTimingInfo passInfo{};
    ASSERT_EQ(EngineAgent_GetDiffPassTimingInfo(session, 0, &passInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(passInfo.struct_size, sizeof(EngineAgentPassTimingInfo));
    EXPECT_EQ(passInfo.is_gpu, 0u);
    EXPECT_STREQ(passInfo.pass_name, "Sim");
    EXPECT_DOUBLE_EQ(passInfo.milliseconds, 2.5);
    ASSERT_EQ(EngineAgent_GetDiffPassTimingInfo(session, 1, &passInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(passInfo.is_gpu, 1u);
    EXPECT_STREQ(passInfo.pass_name, "Main");
    EXPECT_DOUBLE_EQ(passInfo.milliseconds, 3.75);
    EXPECT_EQ(EngineAgent_GetDiffPassTimingInfo(session, 2, &passInfo),
              ENGINE_AGENT_ERR_NOT_FOUND);
    ASSERT_EQ(EngineAgent_ClearDiffSummary(session), ENGINE_AGENT_OK);

    // 分支回滚恢复 Diff 快照；分支提交保留 Diff 且 Undo/Redo 一起往返。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle beta =
        EngineAgent_CreateEntity(session, "Beta");
    ASSERT_NE(beta.value, 0u);
    ASSERT_EQ(EngineAgent_RecordPassTiming(session, "Tick", 0, 0.5),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 1u);
    EXPECT_EQ(info.pass_count, 1u);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, beta), 0);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 0u);
    EXPECT_EQ(info.pass_count, 0u);

    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle gamma =
        EngineAgent_CreateEntity(session, "Gamma");
    ASSERT_NE(gamma.value, 0u);
    ASSERT_EQ(EngineAgent_RecordPassTiming(session, "Sim", 0, 1.25),
              ENGINE_AGENT_OK);
    const size_t undoBefore = Engine::UndoManager::Get()
                                  .GetGlobalStack()
                                  .GetUndoCount();
    ASSERT_EQ(EngineAgent_CommitBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(Engine::UndoManager::Get().GetGlobalStack().GetUndoCount(),
              undoBefore + 1);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 1u);
    EXPECT_EQ(info.pass_count, 1u);
    EXPECT_DOUBLE_EQ(info.cpu_total_ms, 1.25);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, gamma), 1);

    ASSERT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Undo());
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, gamma), 0);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 0u);
    EXPECT_EQ(info.pass_count, 0u);
    ASSERT_TRUE(Engine::UndoManager::Get().GetGlobalStack().Redo());
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, gamma), 1);
    ASSERT_EQ(EngineAgent_GetDiffInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.entity_count, 1u);
    EXPECT_EQ(info.pass_count, 1u);
    EXPECT_DOUBLE_EQ(info.cpu_total_ms, 1.25);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_GetDiffInfo(session, &info),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ClearDiffSummary(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_RecordPassTiming(session, "Sim", 0, 1.0),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetDiffEntityInfo(session, 0, &entityDiff),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetDiffPassTimingInfo(session, 0, &passInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    Engine::UndoManager::Get().GetGlobalStack().Clear();
}

TEST(EngineAgentTrace, JsonlRoundTripAndReplayFailClosed) {
    AgentDeterministicStepController stepper;
    ASSERT_TRUE(stepper.Configure(42u, 0.01f));
    const uint64_t configureHash = stepper.StateHash();

    AgentTraceRecord configure;
    configure.sequence = 1;
    configure.kind = static_cast<uint8_t>(AgentTraceRecordKind::Action);
    configure.status = ENGINE_AGENT_OK;
    configure.seed = 42u;
    configure.fixedDt = 0.01f;
    configure.stateHash = configureHash;
    configure.action = "configure_stepper";
    configure.actorTag = "agent:trace";

    ASSERT_TRUE(stepper.AdvanceFrames(3));
    AgentTraceRecord step;
    step.sequence = 2;
    step.kind = static_cast<uint8_t>(AgentTraceRecordKind::Action);
    step.status = ENGINE_AGENT_OK;
    step.frameIndex = 3;
    step.seed = 42u;
    step.fixedDt = 0.01f;
    step.stateHash = stepper.StateHash();
    step.action = "step_frames";
    step.actorTag = "agent:trace";

    AgentTraceRecord ignoredAction;
    ignoredAction.sequence = 3;
    ignoredAction.kind =
        static_cast<uint8_t>(AgentTraceRecordKind::Action);
    ignoredAction.status = ENGINE_AGENT_ERR_PERMISSION_DENIED;
    ignoredAction.action = "create_entity";
    ignoredAction.actorTag = "agent:trace";

    std::vector<AgentTraceRecord> trace = {configure, step, ignoredAction};
    std::string jsonl;
    ASSERT_TRUE(SerializeAgentTraceToJsonl(trace, jsonl));
    EXPECT_NE(jsonl.find("configure_stepper"), std::string::npos);
    EXPECT_NE(jsonl.find("step_frames"), std::string::npos);

    std::vector<AgentTraceRecord> parsed;
    ASSERT_TRUE(ParseAgentTraceFromJsonl(jsonl, parsed));
    ASSERT_EQ(parsed.size(), 3u);
    EXPECT_EQ(parsed[0].action, "configure_stepper");
    EXPECT_EQ(parsed[1].frameIndex, 3u);
    EXPECT_EQ(parsed[1].stateHash, step.stateHash);
    EXPECT_STREQ(parsed[2].action.c_str(), "create_entity");

    uint64_t finalHash = 0;
    ASSERT_TRUE(ReplayAgentStepperTrace(parsed, finalHash));
    EXPECT_EQ(finalHash, stepper.StateHash());

    // 篡改任意记录的 state_hash 导致回放失败。
    std::vector<AgentTraceRecord> tampered = parsed;
    tampered[1].stateHash ^= 1u;
    uint64_t dummyHash = 0;
    EXPECT_FALSE(ReplayAgentStepperTrace(tampered, dummyHash));

    // 缺少 configure 记录失败关闭。
    std::vector<AgentTraceRecord> noConfigure = {step};
    EXPECT_FALSE(ReplayAgentStepperTrace(noConfigure, dummyHash));

    // JSONL 解析失败关闭且不写 out。
    std::vector<AgentTraceRecord> sentinel;
    sentinel.push_back(configure);
    EXPECT_FALSE(ParseAgentTraceFromJsonl("{ broken json", sentinel));
    ASSERT_EQ(sentinel.size(), 1u);
    EXPECT_FALSE(ParseAgentTraceFromJsonl(
        "{\"seq\":2,\"kind\":1,\"status\":0,\"frame_index\":0,\"seed\":1,"
        "\"fixed_dt\":0.01,\"state_hash\":0,\"action\":\"x\","
        "\"actor_tag\":\"a\",\"detail\":\"\"}\n"
        "{\"seq\":1,\"kind\":1,\"status\":0,\"frame_index\":0,\"seed\":1,"
        "\"fixed_dt\":0.01,\"state_hash\":0,\"action\":\"x\","
        "\"actor_tag\":\"a\",\"detail\":\"\"}\n",
        sentinel));
    EXPECT_EQ(sentinel.size(), 1u);
    EXPECT_FALSE(ParseAgentTraceFromJsonl(
        "{\"seq\":1,\"kind\":9,\"status\":0,\"frame_index\":0,\"seed\":1,"
        "\"fixed_dt\":0.01,\"state_hash\":0,\"action\":\"x\","
        "\"actor_tag\":\"a\",\"detail\":\"\"}\n",
        sentinel));
    EXPECT_FALSE(ParseAgentTraceFromJsonl(
        "{\"seq\":1,\"kind\":1,\"status\":0,\"frame_index\":0,\"seed\":1,"
        "\"fixed_dt\":-1.0,\"state_hash\":0,\"action\":\"x\","
        "\"actor_tag\":\"a\",\"detail\":\"\"}\n",
        sentinel));
    EXPECT_FALSE(ParseAgentTraceFromJsonl("not json\n", sentinel));
    std::string emptyJsonl;
    std::vector<AgentTraceRecord> emptyTrace;
    ASSERT_TRUE(SerializeAgentTraceToJsonl(emptyTrace, emptyJsonl));
    EXPECT_TRUE(emptyJsonl.empty());
    ASSERT_TRUE(ParseAgentTraceFromJsonl("", emptyTrace));
    EXPECT_TRUE(emptyTrace.empty());

    // 序列化拒绝非递增序号/非法记录。
    std::vector<AgentTraceRecord> badOrder = {configure, configure};
    std::string ignoredOutput;
    EXPECT_FALSE(SerializeAgentTraceToJsonl(badOrder, ignoredOutput));
    AgentTraceRecord badRecord = configure;
    badRecord.sequence = 2;
    badRecord.action.assign(65, 'a');
    std::vector<AgentTraceRecord> badLength = {configure, badRecord};
    EXPECT_FALSE(SerializeAgentTraceToJsonl(badLength, ignoredOutput));
}

TEST(EngineAgentCapi, TraceExportAndOfflineStepperReplay) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    EXPECT_EQ(EngineAgent_GetTraceCount(session), 0);
    ASSERT_EQ(EngineAgent_ConfigureStepper(session, 2024u, 0.02f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_StepFrames(session, 2), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle entity =
        EngineAgent_CreateEntity(session, "Traced");
    ASSERT_NE(entity.value, 0u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 3), ENGINE_AGENT_OK);
    EngineAgentStepInfo info{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &info), ENGINE_AGENT_OK);
    const uint64_t expectedFinalHash = info.state_hash;
    EXPECT_EQ(info.frame_index, 5u);

    const int32_t traceCount = EngineAgent_GetTraceCount(session);
    EXPECT_GE(traceCount, 4);
    char jsonl[65536]{};
    ASSERT_EQ(EngineAgent_ExportTraceJsonl(session, jsonl, sizeof(jsonl)),
              ENGINE_AGENT_OK);
    EXPECT_NE(std::string(jsonl).find("configure_stepper"),
              std::string::npos);
    EXPECT_NE(std::string(jsonl).find("step_frames"), std::string::npos);
    EXPECT_NE(std::string(jsonl).find("create_entity"), std::string::npos);
    EXPECT_EQ(EngineAgent_ExportTraceJsonl(session, nullptr, sizeof(jsonl)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ExportTraceJsonl(session, jsonl, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    char tiny[8]{};
    EXPECT_EQ(EngineAgent_ExportTraceJsonl(session, tiny, sizeof(tiny)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    uint64_t replayedHash = 0;
    ASSERT_EQ(EngineAgent_ReplayStepperTraceJsonl(jsonl, &replayedHash),
              ENGINE_AGENT_OK);
    EXPECT_EQ(replayedHash, expectedFinalHash);
    EXPECT_EQ(EngineAgent_ReplayStepperTraceJsonl(nullptr, &replayedHash),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ReplayStepperTraceJsonl(jsonl, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ReplayStepperTraceJsonl("{ broken", &replayedHash),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // 篡改 Trace 中的 state_hash：解析成功但回放哈希不匹配。
    std::vector<AgentTraceRecord> records;
    ASSERT_TRUE(ParseAgentTraceFromJsonl(jsonl, records));
    ASSERT_FALSE(records.empty());
    for (AgentTraceRecord& record : records) {
        if (record.action == "step_frames") {
            record.stateHash ^= 1u;
            break;
        }
    }
    std::string tamperedJsonl;
    ASSERT_TRUE(SerializeAgentTraceToJsonl(records, tamperedJsonl));
    uint64_t mismatchHash = 0;
    EXPECT_EQ(EngineAgent_ReplayStepperTraceJsonl(tamperedJsonl.c_str(),
                                                  &mismatchHash),
              ENGINE_AGENT_ERR_REPLAY_MISMATCH);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_GetTraceCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ExportTraceJsonl(session, jsonl, sizeof(jsonl)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(EngineAgentSpatialOracle, QueriesAreDeterministicAndFailClosed) {
    using Engine::Vec3;

    AgentAabb a;
    a.min = Vec3(0.0f, 0.0f, 0.0f);
    a.max = Vec3(2.0f, 2.0f, 2.0f);
    AgentAabb b;
    b.min = Vec3(1.0f, 1.0f, 1.0f);
    b.max = Vec3(3.0f, 3.0f, 3.0f);
    EXPECT_TRUE(IsValidAgentAabb(a));
    AgentAabb inverted = a;
    inverted.min.x = 3.0f;
    EXPECT_FALSE(IsValidAgentAabb(inverted));

    Vec3 normal;
    float depth = 0.0f;
    EXPECT_TRUE(ComputeAgentAabbPenetration(a, b, normal, depth));
    EXPECT_FLOAT_EQ(depth, 1.0f);
    EXPECT_FLOAT_EQ(normal.x, 1.0f);
    EXPECT_FLOAT_EQ(normal.y, 0.0f);
    AgentAabb touching;
    touching.min = Vec3(2.0f, 0.0f, 0.0f);
    touching.max = Vec3(3.0f, 2.0f, 2.0f);
    EXPECT_FALSE(ComputeAgentAabbPenetration(a, touching, normal, depth));
    EXPECT_FALSE(ComputeAgentAabbPenetration(a, inverted, normal, depth));
    EXPECT_FALSE(ComputeAgentAabbPenetration(
        a, AgentAabb{Vec3(0, 0, 0), Vec3(std::numeric_limits<float>::quiet_NaN(), 1, 1)},
        normal, depth));

    // Ray/AABB slab: entering face normal, inside origin, miss, invalid inputs.
    const Vec3 origin(-5.0f, 0.0f, 0.0f);
    float t = 0.0f;
    Vec3 hitNormal;
    ASSERT_TRUE(IntersectAgentRayAabb(
        origin, Vec3(1.0f, 0.0f, 0.0f),
        AgentAabb{Vec3(-1, -1, -1), Vec3(1, 1, 1)}, 100.0f, t, hitNormal));
    EXPECT_FLOAT_EQ(t, 4.0f);
    EXPECT_FLOAT_EQ(hitNormal.x, -1.0f);
    EXPECT_FLOAT_EQ(hitNormal.y, 0.0f);
    ASSERT_TRUE(IntersectAgentRayAabb(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
        AgentAabb{Vec3(-1, -1, -1), Vec3(1, 1, 1)}, 10.0f, t, hitNormal));
    EXPECT_FLOAT_EQ(t, 0.0f);
    EXPECT_FALSE(IntersectAgentRayAabb(
        origin, Vec3(1.0f, 0.0f, 0.0f),
        AgentAabb{Vec3(-1, -1, -1), Vec3(1, 1, 1)}, 3.0f, t, hitNormal));
    EXPECT_FALSE(IntersectAgentRayAabb(
        origin, Vec3(0.0f, 0.0f, 0.0f),
        AgentAabb{Vec3(-1, -1, -1), Vec3(1, 1, 1)}, 10.0f, t, hitNormal));
    EXPECT_FALSE(IntersectAgentRayAabb(
        origin, Vec3(1.0f, 0.0f, 0.0f),
        AgentAabb{Vec3(-1, -1, -1), Vec3(1, 1, 1)}, -1.0f, t, hitNormal));

    std::vector<AgentSpatialEntity> rayEntities = {
        {10u, AgentAabb{Vec3(-0.5f, -1.0f, -1.0f), Vec3(0.5f, 1.0f, 1.0f)}},
        {5u, AgentAabb{Vec3(-2.0f, -1.0f, -1.0f), Vec3(-1.5f, 1.0f, 1.0f)}},
        {7u, AgentAabb{Vec3(-2.0f, 5.0f, -1.0f), Vec3(2.0f, 6.0f, 1.0f)}},
    };
    std::vector<AgentRaycastHit> hits;
    ASSERT_TRUE(BatchRaycastAgentAabbs(origin, Vec3(1.0f, 0.0f, 0.0f),
                                       rayEntities, 100.0f, hits));
    ASSERT_EQ(hits.size(), 2u);
    EXPECT_EQ(hits[0].id, 5u);
    EXPECT_FLOAT_EQ(hits[0].distance, 3.0f);
    EXPECT_EQ(hits[1].id, 10u);
    EXPECT_FLOAT_EQ(hits[1].distance, 4.5f);
    EXPECT_FLOAT_EQ(hits[1].point.x, -0.5f);
    std::vector<AgentRaycastHit> sentinelHits = hits;
    std::vector<AgentSpatialEntity> duplicateIds = rayEntities;
    duplicateIds.push_back(rayEntities[0]);
    EXPECT_FALSE(BatchRaycastAgentAabbs(origin, Vec3(1.0f, 0.0f, 0.0f),
                                        duplicateIds, 100.0f, sentinelHits));
    EXPECT_EQ(sentinelHits.size(), 2u);

    std::vector<AgentSpatialEntity> overlapEntities = {
        {1u, a},
        {2u, b},
        {3u, AgentAabb{Vec3(5.0f, 5.0f, 5.0f), Vec3(6.0f, 6.0f, 6.0f)}},
    };
    std::vector<AgentAabbPair> pairs;
    ASSERT_TRUE(FindAgentAabbOverlaps(overlapEntities, pairs));
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(pairs[0].a, 1u);
    EXPECT_EQ(pairs[0].b, 2u);
    std::vector<AgentAabbPenetration> penetrations;
    ASSERT_TRUE(FindAgentAabbPenetrations(overlapEntities, penetrations));
    ASSERT_EQ(penetrations.size(), 1u);
    EXPECT_EQ(penetrations[0].a, 1u);
    EXPECT_EQ(penetrations[0].b, 2u);
    EXPECT_FLOAT_EQ(penetrations[0].depth, 1.0f);
    EXPECT_FLOAT_EQ(penetrations[0].normal.x, 1.0f);

    // Floating/support query.
    std::vector<AgentSpatialEntity> supportEntities = {
        {1u, AgentAabb{Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f)}},
        {2u, AgentAabb{Vec3(3.0f, 2.0f, 0.0f), Vec3(4.0f, 3.0f, 1.0f)}},
        {3u, AgentAabb{Vec3(0.5f, 1.0f, 0.0f), Vec3(1.5f, 2.0f, 1.0f)}},
        {4u, AgentAabb{Vec3(2.0f, 2.0f, 0.0f), Vec3(3.0f, 3.0f, 1.0f)}},
    };
    std::vector<uint64_t> floating;
    ASSERT_TRUE(FindFloatingAgentAabbs(supportEntities, 0.0f, 0.01f, floating));
    ASSERT_EQ(floating.size(), 2u);
    EXPECT_EQ(floating[0], 2u);
    EXPECT_EQ(floating[1], 4u);
    EXPECT_TRUE(IsAgentAabbSupported(supportEntities[1].bounds, 2u,
                                     supportEntities, 0.0f, 0.01f) == false);
    EXPECT_TRUE(IsAgentAabbSupported(supportEntities[2].bounds, 3u,
                                     supportEntities, 0.0f, 0.01f));
    EXPECT_FALSE(IsAgentAabbSupported(supportEntities[0].bounds, 0u,
                                      supportEntities, 0.0f, -1.0f));

    // Relative classification.
    AgentRelativeRelation relation = AgentRelativeRelation::Disjoint;
    AgentAabb insideRef{Vec3(0, 0, 0), Vec3(10, 10, 10)};
    AgentAabb insideSub{Vec3(2, 2, 2), Vec3(4, 4, 4)};
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        insideSub, insideRef, Vec3(0, 0, 1), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Inside);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        a, b, Vec3(0, 0, 1), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Overlapping);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        AgentAabb{Vec3(0, 5, 0), Vec3(1, 6, 1)},
        AgentAabb{Vec3(0, 0, 0), Vec3(1, 1, 1)}, Vec3(0, 0, 1), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Above);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        AgentAabb{Vec3(0, -6, 0), Vec3(1, -5, 1)},
        AgentAabb{Vec3(0, 0, 0), Vec3(1, 1, 1)}, Vec3(0, 0, 1), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Below);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        AgentAabb{Vec3(5, 0, 0), Vec3(6, 1, 1)},
        AgentAabb{Vec3(0, 0, 0), Vec3(1, 1, 1)}, Vec3(0, 0, 1), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Right);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        AgentAabb{Vec3(5, 0, 0), Vec3(6, 1, 1)},
        AgentAabb{Vec3(0, 0, 0), Vec3(1, 1, 1)}, Vec3(1, 0, 0), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::InFront);
    ASSERT_TRUE(ClassifyAgentRelativeRelation(
        AgentAabb{Vec3(-6, 0, 0), Vec3(-5, 1, 1)},
        AgentAabb{Vec3(0, 0, 0), Vec3(1, 1, 1)}, Vec3(1, 0, 0), relation));
    EXPECT_EQ(relation, AgentRelativeRelation::Behind);
    EXPECT_FALSE(ClassifyAgentRelativeRelation(
        inverted, a, Vec3(0, 0, 1), relation));

    // Frustum visibility from column-major OpenGL view-projection matrix.
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0,
                                0, 0, 1, 0, 0, 0, 0, 1};
    AgentFrustum frustum;
    ASSERT_TRUE(BuildAgentFrustumFromViewProjection(identity, frustum));
    EXPECT_TRUE(IsAgentAabbInFrustum(
        AgentAabb{Vec3(-0.5f, -0.5f, -0.5f), Vec3(0.5f, 0.5f, 0.5f)},
        frustum));
    EXPECT_FALSE(IsAgentAabbInFrustum(
        AgentAabb{Vec3(2, 2, 2), Vec3(3, 3, 3)}, frustum));
    std::vector<AgentSpatialEntity> frustumEntities = {
        {7u, AgentAabb{Vec3(-0.2f, -0.2f, -0.2f), Vec3(0.2f, 0.2f, 0.2f)}},
        {3u, AgentAabb{Vec3(-0.8f, -0.8f, -0.8f), Vec3(-0.4f, -0.4f, -0.4f)}},
        {9u, AgentAabb{Vec3(4, 4, 4), Vec3(5, 5, 5)}},
    };
    std::vector<uint64_t> visibleIds;
    ASSERT_TRUE(FindAgentAabbsInFrustum(frustumEntities, frustum, visibleIds));
    ASSERT_EQ(visibleIds.size(), 2u);
    EXPECT_EQ(visibleIds[0], 3u);
    EXPECT_EQ(visibleIds[1], 7u);
    EXPECT_FALSE(BuildAgentFrustumFromViewProjection(nullptr, frustum));
    const float nanMatrix[16] = {std::numeric_limits<float>::quiet_NaN()};
    EXPECT_FALSE(BuildAgentFrustumFromViewProjection(nanMatrix, frustum));

    // Occlusion query: nearest occluder wins; beyond target ignored.
    const Vec3 observer(-10.0f, 0.0f, 0.0f);
    const AgentAabb target{Vec3(4, -1, -1), Vec3(6, 1, 1)};
    std::vector<AgentSpatialEntity> occluders = {
        {4u, AgentAabb{Vec3(0, -1, -1), Vec3(1, 1, 1)}},
        {2u, AgentAabb{Vec3(-9, -0.5f, -0.5f), Vec3(-8.5f, 0.5f, 0.5f)}},
    };
    bool occluded = false;
    uint64_t occluderId = 0;
    float occluderDistance = 0.0f;
    ASSERT_TRUE(QueryAgentAabbOcclusion(observer, target, occluders, occluded,
                                        &occluderId, &occluderDistance));
    EXPECT_TRUE(occluded);
    EXPECT_EQ(occluderId, 2u);
    EXPECT_GT(occluderDistance, 0.0f);
    std::vector<AgentSpatialEntity> behindTarget = {
        {6u, AgentAabb{Vec3(8, -1, -1), Vec3(9, 1, 1)}},
    };
    ASSERT_TRUE(QueryAgentAabbOcclusion(observer, target, behindTarget,
                                        occluded, &occluderId));
    EXPECT_FALSE(occluded);
    EXPECT_EQ(occluderId, 0u);
    ASSERT_TRUE(QueryAgentAabbOcclusion(target.Center(), target, occluders,
                                        occluded, &occluderId));
    EXPECT_FALSE(occluded);
    EXPECT_FALSE(QueryAgentAabbOcclusion(
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), target,
        occluders, occluded));
    EXPECT_FALSE(QueryAgentAabbOcclusion(observer, inverted, occluders,
                                        occluded));
}

TEST(EngineAgentHealthOracle, CollectsSortedIssuesAndFailsClosed) {
    AgentHealthQuery query;
    AgentHealthEntity clean;
    clean.entityId = 5;
    clean.name = "Clean";
    query.entities.push_back(clean);
    std::vector<AgentHealthIssue> issues;
    ASSERT_TRUE(CollectAgentHealthIssues(query, issues));
    EXPECT_TRUE(issues.empty());

    AgentHealthEntity broken;
    broken.entityId = 2;
    broken.name = "Broken";
    broken.scale = Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 1.0f,
                                1.0f);
    broken.missingAssetRefs = 2;
    broken.brokenAssetRefs = 1;
    broken.zeroWeightVertices = 3;
    broken.nonNormalizedWeightVertices = 4;
    broken.uvOverlapCount = 5;
    broken.uvMaxStretch = 6.0f;
    broken.flippedNormals = 7;
    broken.nonManifoldEdges = 8;
    AgentHealthEntity huge = clean;
    huge.entityId = 9;
    huge.name = "Huge";
    huge.scale = Engine::Vec3(1000.0f, 1.0f, 1.0f);
    AgentHealthEntity tiny = clean;
    tiny.entityId = 10;
    tiny.name = "Tiny";
    tiny.scale = Engine::Vec3(0.0001f, 1.0f, 1.0f);
    query.entities = {clean, broken, huge, tiny};
    query.shaderErrors.push_back({7, "undeclared identifier"});
    query.shaderErrors.push_back({3, "type mismatch"});

    ASSERT_TRUE(CollectAgentHealthIssues(query, issues));
    EXPECT_EQ(issues.size(), 13u);
    auto findIssue = [&issues](uint64_t entityId, AgentHealthIssueCode code)
        -> const AgentHealthIssue* {
        for (const AgentHealthIssue& issue : issues) {
            if (issue.entityId == entityId && issue.code == code)
                return &issue;
        }
        return nullptr;
    };
    const AgentHealthIssue* invalid =
        findIssue(2, AgentHealthIssueCode::InvalidScale);
    ASSERT_NE(invalid, nullptr);
    EXPECT_EQ(invalid->severity, AgentHealthSeverity::Error);
    EXPECT_EQ(invalid->subject, "scale");
    EXPECT_EQ(invalid->suggestedActionId, "reset_entity_scale");
    const AgentHealthIssue* missing =
        findIssue(2, AgentHealthIssueCode::MissingAssetGuid);
    ASSERT_NE(missing, nullptr);
    EXPECT_EQ(missing->severity, AgentHealthSeverity::Warning);
    EXPECT_EQ(missing->suggestedActionId, "relink_missing_assets");
    EXPECT_NE(missing->detail.find("2"), std::string::npos);
    const AgentHealthIssue* brokenRef =
        findIssue(2, AgentHealthIssueCode::BrokenAssetReference);
    ASSERT_NE(brokenRef, nullptr);
    EXPECT_EQ(brokenRef->severity, AgentHealthSeverity::Error);
    EXPECT_EQ(brokenRef->suggestedActionId,
              "repair_broken_asset_references");
    const AgentHealthIssue* zeroWeight =
        findIssue(2, AgentHealthIssueCode::ZeroWeightVertex);
    ASSERT_NE(zeroWeight, nullptr);
    EXPECT_EQ(zeroWeight->suggestedActionId, "fix_zero_weight_vertices");
    const AgentHealthIssue* nonNormalized =
        findIssue(2, AgentHealthIssueCode::NonNormalizedWeight);
    ASSERT_NE(nonNormalized, nullptr);
    EXPECT_EQ(nonNormalized->severity, AgentHealthSeverity::Warning);
    EXPECT_EQ(nonNormalized->suggestedActionId, "normalize_skin_weights");
    const AgentHealthIssue* uvOverlap =
        findIssue(2, AgentHealthIssueCode::UvOverlap);
    ASSERT_NE(uvOverlap, nullptr);
    EXPECT_EQ(uvOverlap->suggestedActionId, "repack_uv_islands");
    const AgentHealthIssue* uvStretch =
        findIssue(2, AgentHealthIssueCode::UvStretch);
    ASSERT_NE(uvStretch, nullptr);
    EXPECT_EQ(uvStretch->suggestedActionId, "unwrap_uv_selected");
    const AgentHealthIssue* flipped =
        findIssue(2, AgentHealthIssueCode::FlippedNormal);
    ASSERT_NE(flipped, nullptr);
    EXPECT_EQ(flipped->severity, AgentHealthSeverity::Error);
    EXPECT_EQ(flipped->suggestedActionId, "recalculate_normals_outside");
    const AgentHealthIssue* nonManifold =
        findIssue(2, AgentHealthIssueCode::NonManifoldEdge);
    ASSERT_NE(nonManifold, nullptr);
    EXPECT_EQ(nonManifold->suggestedActionId,
              "repair_non_manifold_edges");
    const AgentHealthIssue* large =
        findIssue(9, AgentHealthIssueCode::LargeScale);
    ASSERT_NE(large, nullptr);
    EXPECT_EQ(large->severity, AgentHealthSeverity::Warning);
    EXPECT_EQ(large->suggestedActionId, "normalize_entity_scale");
    const AgentHealthIssue* tinyIssue =
        findIssue(10, AgentHealthIssueCode::InvalidScale);
    ASSERT_NE(tinyIssue, nullptr);
    EXPECT_EQ(tinyIssue->severity, AgentHealthSeverity::Error);
    EXPECT_EQ(tinyIssue->suggestedActionId, "reset_entity_scale");

    int shaderIssues = 0;
    std::string firstShaderSubject;
    std::string secondShaderSubject;
    for (const AgentHealthIssue& issue : issues) {
        if (issue.code == AgentHealthIssueCode::ShaderCompileError) {
            EXPECT_EQ(issue.entityId, 0u);
            EXPECT_EQ(issue.severity, AgentHealthSeverity::Error);
            EXPECT_EQ(issue.suggestedActionId, "fix_shader_compile_error");
            if (shaderIssues == 0) firstShaderSubject = issue.subject;
            if (shaderIssues == 1) secondShaderSubject = issue.subject;
            ++shaderIssues;
        }
    }
    EXPECT_EQ(shaderIssues, 2);
    EXPECT_EQ(firstShaderSubject, "node:3");
    EXPECT_EQ(secondShaderSubject, "node:7");

    // Deterministic ordering: (entityId, code, subject, detail) non-decreasing.
    for (size_t i = 1; i < issues.size(); ++i) {
        const auto& a = issues[i - 1];
        const auto& b = issues[i];
        bool ordered = false;
        if (a.entityId != b.entityId) ordered = a.entityId < b.entityId;
        else if (a.code != b.code)
            ordered = static_cast<uint8_t>(a.code) <
                      static_cast<uint8_t>(b.code);
        else if (a.subject != b.subject) ordered = a.subject < b.subject;
        else ordered = a.detail <= b.detail;
        EXPECT_TRUE(ordered);
    }

    // Fail-closed query validation: sentinel output untouched.
    std::vector<AgentHealthIssue> sentinel = issues;
    AgentHealthQuery bad = query;
    bad.scaleMin = 0.0f;
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.scaleMin = 10.0f;
    bad.scaleMax = 1.0f;
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.maxUvStretch = -1.0f;
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.entities.push_back(broken);
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.entities[0].entityId = 0;
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.entities[0].name.assign(128, 'n');
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.entities[0].uvMaxStretch =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.shaderErrors.push_back({-1, "negative node"});
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    bad = query;
    bad.shaderErrors.push_back({2, ""});
    EXPECT_FALSE(CollectAgentHealthIssues(bad, sentinel));
    EXPECT_EQ(sentinel.size(), issues.size());
}

TEST(EngineAgentFrameObservation, ZeroCopyViewsRoiDownsampleAndFailClosed) {
    const uint32_t width = 8;
    const uint32_t height = 6;
    std::vector<uint8_t> color(width * height * 4);
    std::vector<float> depth(width * height);
    std::vector<uint32_t> objectId(width * height);
    std::vector<float> normal(width * height * 3);
    std::vector<float> velocity(width * height * 2);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t pixel = y * width + x;
            color[pixel * 4 + 0] = static_cast<uint8_t>(x);
            color[pixel * 4 + 1] = static_cast<uint8_t>(y);
            color[pixel * 4 + 2] = static_cast<uint8_t>(x + y);
            color[pixel * 4 + 3] = 255;
            depth[pixel] = static_cast<float>(pixel) * 0.5f;
            objectId[pixel] = 1000u + pixel;
            normal[pixel * 3 + 0] = static_cast<float>(x) * 0.1f;
            normal[pixel * 3 + 1] = static_cast<float>(y) * 0.2f;
            normal[pixel * 3 + 2] = 1.0f;
            velocity[pixel * 2 + 0] = static_cast<float>(x) * 0.01f;
            velocity[pixel * 2 + 1] = static_cast<float>(y) * -0.01f;
        }
    }
    AgentFrameSource source;
    source.frameId = 10;
    source.width = width;
    source.height = height;
    source.color = {color.data(), width, height, 0};
    source.depth = {reinterpret_cast<const uint8_t*>(depth.data()), width,
                    height, 0};
    source.objectId = {reinterpret_cast<const uint8_t*>(objectId.data()),
                       width, height, 0};
    source.normal = {reinterpret_cast<const uint8_t*>(normal.data()), width,
                     height, 0};
    source.velocity = {reinterpret_cast<const uint8_t*>(velocity.data()),
                       width, height, 0};

    AgentFrameObserver observer;
    AgentFrameObservation observation;

    // 全通道零拷贝：视图直接指向源缓冲，不复制像素。
    ASSERT_TRUE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 0, 0,
                                 1, observation));
    EXPECT_TRUE(observation.complete);
    EXPECT_EQ(observation.frameId, 10u);
    EXPECT_EQ(observation.fullWidth, width);
    EXPECT_EQ(observation.fullHeight, height);
    EXPECT_EQ(observation.roiWidth, width);
    EXPECT_EQ(observation.roiHeight, height);
    EXPECT_EQ(observer.ObservedCount(), 1u);
    const AgentFrameChannelView* colorView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::ColorRgba8, &colorView));
    ASSERT_NE(colorView, nullptr);
    EXPECT_EQ(colorView->data, color.data());
    EXPECT_EQ(colorView->width, width);
    EXPECT_EQ(colorView->height, height);
    EXPECT_EQ(colorView->elementBytes, 4u);
    EXPECT_EQ(colorView->rowStrideBytes, width * 4);
    EXPECT_EQ(colorView->pixelStrideBytes, 4u);
    uint8_t rgba[4]{};
    ASSERT_TRUE(ReadAgentFrameColorPixel(*colorView, 2, 3, rgba));
    EXPECT_EQ(rgba[0], 2);
    EXPECT_EQ(rgba[1], 3);
    EXPECT_EQ(rgba[2], 5);
    EXPECT_EQ(rgba[3], 255);
    const AgentFrameChannelView* depthView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::LinearDepth, &depthView));
    float depthPixel = 0.0f;
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*depthView, 2, 3, depthPixel));
    EXPECT_FLOAT_EQ(depthPixel, depth[3 * width + 2]);
    const AgentFrameChannelView* idView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::ObjectId, &idView));
    uint32_t idPixel = 0;
    ASSERT_TRUE(ReadAgentFrameObjectIdPixel(*idView, 2, 3, idPixel));
    EXPECT_EQ(idPixel, objectId[3 * width + 2]);
    const AgentFrameChannelView* normalView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::WorldNormal, &normalView));
    float normalPixel[3]{};
    ASSERT_TRUE(ReadAgentFrameNormalPixel(*normalView, 2, 3, normalPixel));
    EXPECT_FLOAT_EQ(normalPixel[0], normal[(3 * width + 2) * 3 + 0]);
    EXPECT_FLOAT_EQ(normalPixel[1], normal[(3 * width + 2) * 3 + 1]);
    EXPECT_FLOAT_EQ(normalPixel[2], 1.0f);
    const AgentFrameChannelView* velocityView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::Velocity, &velocityView));
    float velocityPixel[2]{};
    ASSERT_TRUE(ReadAgentFrameVelocityPixel(*velocityView, 2, 3,
                                            velocityPixel));
    EXPECT_FLOAT_EQ(velocityPixel[0], velocity[(3 * width + 2) * 2 + 0]);
    EXPECT_FLOAT_EQ(velocityPixel[1], velocity[(3 * width + 2) * 2 + 1]);
    EXPECT_EQ(colorView->ElementAt(width, 0), nullptr);
    EXPECT_EQ(colorView->ElementAt(0, height), nullptr);

    // 按需通道：只携带 Color 时 Depth 视图保持无效。
    AgentFrameObservation colorOnly;
    ASSERT_TRUE(observer.Observe(
        source, AgentFrameChannelBit(AgentFrameChannel::ColorRgba8), 0, 0, 0,
        0, 1, colorOnly));
    EXPECT_TRUE(colorOnly.complete);
    const AgentFrameChannelView* unusedView = nullptr;
    EXPECT_TRUE(FindAgentFrameChannel(
        colorOnly, AgentFrameChannel::ColorRgba8, &unusedView));
    EXPECT_FALSE(FindAgentFrameChannel(
        colorOnly, AgentFrameChannel::LinearDepth, &unusedView));
    EXPECT_FALSE(FindAgentFrameChannel(
        colorOnly, AgentFrameChannel::LinearDepth, nullptr));

    // ROI + 降采样：视图指针/步长表达裁剪与采样，不复制像素。
    AgentFrameObservation cropped;
    ASSERT_TRUE(observer.Observe(
        source, AgentFrameChannelBit(AgentFrameChannel::ColorRgba8), 2, 1, 4,
        4, 2, cropped));
    EXPECT_EQ(cropped.roiX, 2u);
    EXPECT_EQ(cropped.roiY, 1u);
    EXPECT_EQ(cropped.roiWidth, 4u);
    EXPECT_EQ(cropped.roiHeight, 4u);
    EXPECT_EQ(cropped.downsample, 2u);
    const AgentFrameChannelView* croppedView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        cropped, AgentFrameChannel::ColorRgba8, &croppedView));
    EXPECT_EQ(croppedView->width, 2u);
    EXPECT_EQ(croppedView->height, 2u);
    EXPECT_EQ(croppedView->data, color.data() + 1 * (width * 4) + 2 * 4);
    EXPECT_EQ(croppedView->rowStrideBytes, width * 4 * 2);
    EXPECT_EQ(croppedView->pixelStrideBytes, 4 * 2);
    ASSERT_TRUE(ReadAgentFrameColorPixel(*croppedView, 1, 1, rgba));
    const uint32_t sourcePixel = 3 * width + 4;
    EXPECT_EQ(rgba[0], color[sourcePixel * 4 + 0]);
    EXPECT_EQ(rgba[1], color[sourcePixel * 4 + 1]);
    EXPECT_EQ(rgba[2], color[sourcePixel * 4 + 2]);
    EXPECT_EQ(croppedView->ElementAt(2, 0), nullptr);

    // 奇数 ROI 宽度按 ceil 计算输出尺寸，最后一个采样点仍在 ROI 内。
    AgentFrameObservation oddRoi;
    ASSERT_TRUE(observer.Observe(
        source, AgentFrameChannelBit(AgentFrameChannel::ColorRgba8), 3, 2, 3,
        3, 2, oddRoi));
    const AgentFrameChannelView* oddView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        oddRoi, AgentFrameChannel::ColorRgba8, &oddView));
    EXPECT_EQ(oddView->width, 2u);
    EXPECT_EQ(oddView->height, 2u);
    ASSERT_TRUE(ReadAgentFrameColorPixel(*oddView, 1, 1, rgba));
    const uint32_t oddSourcePixel = 4 * width + 5;
    EXPECT_EQ(rgba[0], color[oddSourcePixel * 4 + 0]);
    EXPECT_EQ(rgba[1], color[oddSourcePixel * 4 + 1]);

    // 失败关闭：所有非法请求不修改 out；过期帧拒绝，同帧 ROI 允许。
    AgentFrameObservation preserved;
    preserved.frameId = 4242;
    AgentFrameSource badSource = source;
    badSource.frameId = 0;
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    badSource = source;
    badSource.frameId = 9;  // stale
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    badSource = source;
    badSource.width = 0;
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    badSource = source;
    badSource.color.data = nullptr;
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    badSource = source;
    badSource.depth.width = width - 1;
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    badSource = source;
    badSource.normal.rowPitchBytes = width * 12 - 1;
    EXPECT_FALSE(observer.Observe(badSource, kAgentFrameChannelAll, 0, 0, 0,
                                  0, 1, preserved));
    EXPECT_FALSE(observer.Observe(source, 0, 0, 0, 0, 0, 1, preserved));
    EXPECT_FALSE(observer.Observe(source, 0x80000000u, 0, 0, 0, 0, 1,
                                  preserved));
    EXPECT_FALSE(observer.Observe(source, kAgentFrameChannelAll, 7, 0, 2, 1,
                                  1, preserved));
    EXPECT_FALSE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 2, 0,
                                  1, preserved));
    EXPECT_FALSE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 0, 0,
                                  0, preserved));
    EXPECT_FALSE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 0, 0,
                                  65, preserved));
    EXPECT_EQ(preserved.frameId, 4242u);
    EXPECT_FALSE(preserved.complete);

    // 同帧再次观察允许；Reset 后低帧号重新允许，计数清零。
    AgentFrameObservation sameFrame;
    ASSERT_TRUE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 0, 0,
                                 1, sameFrame));
    EXPECT_EQ(observer.ObservedCount(), 5u);
    observer.Reset();
    EXPECT_EQ(observer.LastFrameId(), 0u);
    EXPECT_EQ(observer.ObservedCount(), 0u);
    source.frameId = 1;
    ASSERT_TRUE(observer.Observe(source, kAgentFrameChannelAll, 0, 0, 0, 0,
                                 1, sameFrame));
}

TEST(EngineAgentFrameObservation, Stress1000ObserveActStepIsStable) {
    const uint32_t width = 160;
    const uint32_t height = 90;
    std::vector<uint8_t> color(width * height * 4);
    std::vector<float> depth(width * height);
    std::vector<uint32_t> objectId(width * height);
    std::vector<float> normal(width * height * 3);
    std::vector<float> velocity(width * height * 2);
    for (size_t i = 0; i < width * height; ++i) {
        color[i * 4 + 0] = static_cast<uint8_t>(i & 0xFF);
        color[i * 4 + 1] = static_cast<uint8_t>((i * 3) & 0xFF);
        color[i * 4 + 2] = static_cast<uint8_t>((i * 7) & 0xFF);
        color[i * 4 + 3] = 255;
        depth[i] = static_cast<float>(i % 97) * 0.125f;
        objectId[i] = static_cast<uint32_t>(i + 1);
        normal[i * 3 + 0] = 0.0f;
        normal[i * 3 + 1] = 1.0f;
        normal[i * 3 + 2] = 0.0f;
        velocity[i * 2 + 0] = 0.25f;
        velocity[i * 2 + 1] = -0.5f;
    }
    AgentFrameSource source;
    source.width = width;
    source.height = height;
    source.color = {color.data(), width, height, 0};
    source.depth = {reinterpret_cast<const uint8_t*>(depth.data()), width,
                    height, 0};
    source.objectId = {reinterpret_cast<const uint8_t*>(objectId.data()),
                       width, height, 0};
    source.normal = {reinterpret_cast<const uint8_t*>(normal.data()), width,
                     height, 0};
    source.velocity = {reinterpret_cast<const uint8_t*>(velocity.data()),
                       width, height, 0};

    auto run = [&](uint64_t seed) {
        AgentFrameObserver observer;
        AgentDeterministicStepController stepper;
        EXPECT_TRUE(stepper.Configure(seed, 1.0f / 60.0f, 2000));
        uint64_t checksum = 0;
        uint64_t simulationState = 0;
        for (uint32_t i = 0; i < 1000; ++i) {
            source.frameId = i + 1;
            const uint32_t mask =
                (i % 2 == 0) ? kAgentFrameChannelAll
                             : (AgentFrameChannelBit(AgentFrameChannel::ColorRgba8) |
                                AgentFrameChannelBit(AgentFrameChannel::LinearDepth) |
                                AgentFrameChannelBit(AgentFrameChannel::ObjectId));
            const uint32_t roiX = (i % 16) * 4;
            const uint32_t roiY = (i % 8) * 4;
            const uint32_t downsample = 1 + (i % 3);
            AgentFrameObservation observation;
            EXPECT_TRUE(observer.Observe(source, mask, roiX, roiY, 64, 32,
                                         downsample, observation));
            EXPECT_TRUE(observation.complete);
            EXPECT_EQ(observation.frameId, i + 1);
            const AgentFrameChannelView* colorView = nullptr;
            if (!FindAgentFrameChannel(
                    observation, AgentFrameChannel::ColorRgba8, &colorView)) {
                return std::make_pair(uint64_t{0}, uint64_t{0});
            }
            const uint8_t* first = colorView->ElementAt(0, 0);
            if (!first) return std::make_pair(uint64_t{0}, uint64_t{0});
            EXPECT_GE(first, color.data());
            EXPECT_LT(first, color.data() + color.size());
            float depthSample = 0.0f;
            const AgentFrameChannelView* depthView = nullptr;
            if (!FindAgentFrameChannel(
                    observation, AgentFrameChannel::LinearDepth, &depthView)) {
                return std::make_pair(uint64_t{0}, uint64_t{0});
            }
            if (!ReadAgentFrameDepthPixel(*depthView, 0, 0, depthSample)) {
                return std::make_pair(uint64_t{0}, uint64_t{0});
            }
            EXPECT_FLOAT_EQ(depthSample,
                            depth[roiY * width + roiX]);
            // Act + deterministic Step.
            simulationState = simulationState * 6364136223846793005ull +
                              static_cast<uint64_t>(depthSample * 1000.0f) +
                              observation.frameId;
            EXPECT_TRUE(stepper.AdvanceFrames(1));
            checksum ^= simulationState + stepper.StateHash();
        }
        EXPECT_EQ(observer.ObservedCount(), 1000u);
        EXPECT_EQ(observer.LastFrameId(), 1000u);
        EXPECT_EQ(stepper.FrameIndex(), 1000u);
        EXPECT_EQ(checksum, checksum);  // deterministic scalar folding
        return std::make_pair(checksum, stepper.StateHash());
    };

    const auto first = run(1234u);
    const auto second = run(1234u);
    EXPECT_EQ(first.first, second.first);
    EXPECT_EQ(first.second, second.second);
    const auto differentSeed = run(4321u);
    EXPECT_NE(first.second, differentSeed.second);
    EXPECT_LE(sizeof(AgentFrameObservation), 2048u);
}

TEST(EngineAgentBatchTools, TransformValidationAndScatterLayout) {
    using Engine::Vec3;
    AgentBatchTransform valid;
    EXPECT_TRUE(IsValidAgentBatchTransform(valid));
    AgentBatchTransform invalid = valid;
    invalid.scale.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidAgentBatchTransform(invalid));
    invalid = valid;
    invalid.rotation.z = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(IsValidAgentBatchTransform(invalid));
    invalid = valid;
    invalid.position.y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidAgentBatchTransform(invalid));

    const Vec3 origin(1.0f, 2.0f, 3.0f);
    const Vec3 spacing(2.0f, 4.0f, 6.0f);
    const Vec3 p0 = ComputeAgentScatterPosition(0, origin, spacing, 10);
    const Vec3 p9 = ComputeAgentScatterPosition(9, origin, spacing, 10);
    const Vec3 p10 = ComputeAgentScatterPosition(10, origin, spacing, 10);
    EXPECT_FLOAT_EQ(p0.x, 1.0f);
    EXPECT_FLOAT_EQ(p0.y, 2.0f);
    EXPECT_FLOAT_EQ(p0.z, 3.0f);
    EXPECT_FLOAT_EQ(p9.x, 19.0f);
    EXPECT_FLOAT_EQ(p9.z, 3.0f);
    EXPECT_FLOAT_EQ(p10.x, 1.0f);
    EXPECT_FLOAT_EQ(p10.z, 9.0f);
    EXPECT_FLOAT_EQ(ComputeAgentScatterPosition(5, origin, spacing, 0).x,
                    origin.x);
}

TEST(EngineAgentCapi, BatchPrimitivesAtomicBudgetAnd1000Entities) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    const uint32_t count = 1000;
    std::vector<EngineAgentBatchCreateDesc> createDescs(count);
    for (uint32_t i = 0; i < count; ++i) {
        EngineAgentBatchCreateDesc& d = createDescs[i];
        std::memset(&d, 0, sizeof(d));
        std::snprintf(d.name, sizeof(d.name), "Batch_%u", i);
        d.transform.position[0] = static_cast<float>(i);
        d.transform.position[1] = static_cast<float>(i) * 2.0f;
        d.transform.position[2] = static_cast<float>(i) * 3.0f;
        d.transform.scale[0] = 1.0f;
        d.transform.scale[1] = 1.0f;
        d.transform.scale[2] = 1.0f;
    }
    std::vector<EngineAgentEntityHandle> handles(count);
    const auto createStart = std::chrono::steady_clock::now();
    ASSERT_EQ(EngineAgent_BatchCreateEntities(
                  session, createDescs.data(), count, handles.data()),
              ENGINE_AGENT_OK);
    const double createMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - createStart)
            .count();
    EXPECT_LT(createMs, 250.0);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), static_cast<int32_t>(count));
    for (uint32_t i = 0; i < count; ++i) {
        ASSERT_NE(handles[i].value, 0u);
        EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, handles[i]), 1);
    }
    EngineAgentTransform outTransform{};
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[500],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 500.0f);
    EXPECT_FLOAT_EQ(outTransform.position[1], 1000.0f);
    EXPECT_FLOAT_EQ(outTransform.position[2], 1500.0f);
    EXPECT_FLOAT_EQ(outTransform.scale[0], 1.0f);
    EXPECT_EQ(EngineAgent_GetEntityTransform(session, handles[0], nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, nullptr, 1,
                                              handles.data()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, createDescs.data(), 0,
                                              handles.data()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, createDescs.data(), 1,
                                              nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // Batch transforms: 1000 updates atomic + finite validation.
    std::vector<EngineAgentBatchTransformItem> updates(count);
    for (uint32_t i = 0; i < count; ++i) {
        EngineAgentBatchTransformItem& u = updates[i];
        std::memset(&u, 0, sizeof(u));
        u.handle = handles[count - 1 - i].value;
        u.transform.position[0] = 10.0f + static_cast<float>(i);
        u.transform.position[1] = 20.0f;
        u.transform.position[2] = 30.0f;
        u.transform.rotation[1] = 45.0f;
        u.transform.scale[0] = 2.0f;
        u.transform.scale[1] = 2.0f;
        u.transform.scale[2] = 2.0f;
    }
    const auto transformStart = std::chrono::steady_clock::now();
    ASSERT_EQ(EngineAgent_BatchSetTransforms(session, updates.data(), count),
              ENGINE_AGENT_OK);
    const double transformMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - transformStart)
            .count();
    EXPECT_LT(transformMs, 250.0);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 1009.0f);
    EXPECT_FLOAT_EQ(outTransform.rotation[1], 45.0f);
    EXPECT_FLOAT_EQ(outTransform.scale[2], 2.0f);

    std::vector<EngineAgentBatchTransformItem> badUpdates = updates;
    badUpdates[999].transform.position[0] =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_BatchSetTransforms(session, badUpdates.data(),
                                             count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 1009.0f);
    std::vector<EngineAgentBatchTransformItem> dupUpdates = {
        updates[0], updates[0]};
    dupUpdates[0].transform.position[0] = 999.0f;
    EXPECT_EQ(EngineAgent_BatchSetTransforms(session, dupUpdates.data(), 2),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 1009.0f);

    // Batch properties + duplicate pair rejection.
    std::vector<EngineAgentBatchPropertyItem> props(count);
    for (uint32_t i = 0; i < count; ++i) {
        EngineAgentBatchPropertyItem& p = props[i];
        std::memset(&p, 0, sizeof(p));
        p.handle = handles[i].value;
        std::snprintf(p.key, sizeof(p.key), "mass");
        std::snprintf(p.value, sizeof(p.value), "1.5");
    }
    const auto propertiesStart = std::chrono::steady_clock::now();
    ASSERT_EQ(EngineAgent_BatchSetProperties(session, props.data(), count),
              ENGINE_AGENT_OK);
    const double propertiesMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - propertiesStart)
            .count();
    EXPECT_LT(propertiesMs, 250.0);
    char propOut[128]{};
    ASSERT_EQ(EngineAgent_GetEntityProperty(session, handles[500], "mass",
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(propOut, "1.5");
    EXPECT_EQ(EngineAgent_GetEntityProperty(session, handles[500], "missing",
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetEntityProperty(session, handles[500], nullptr,
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetEntityProperty(session, handles[500], "mass",
                                            nullptr, sizeof(propOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentBatchPropertyItem dupProps[2] = {props[0], props[0]};
    std::snprintf(dupProps[0].value, sizeof(dupProps[0].value), "9.0");
    EXPECT_EQ(EngineAgent_BatchSetProperties(session, dupProps, 2),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_GetEntityProperty(session, handles[0], "mass",
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(propOut, "1.5");

    // Align / Scatter + permission/preemption guards.
    std::vector<uint64_t> rawHandles(count);
    for (uint32_t i = 0; i < count; ++i)
        rawHandles[i] = handles[i].value;
    const auto alignStart = std::chrono::steady_clock::now();
    ASSERT_EQ(EngineAgent_BatchAlignEntities(session, rawHandles.data(),
                                             count, 1, 5.0f),
              ENGINE_AGENT_OK);
    const double alignMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - alignStart)
            .count();
    EXPECT_LT(alignMs, 250.0);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[777],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[1], 5.0f);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(session, rawHandles.data(),
                                             count, 3, 1.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[777],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[1], 5.0f);
    const float origin[3] = {0.0f, 0.0f, 0.0f};
    const float spacing[3] = {2.0f, 0.0f, 3.0f};
    const auto scatterStart = std::chrono::steady_clock::now();
    ASSERT_EQ(EngineAgent_BatchScatterEntities(
                  session, rawHandles.data(), count, origin, spacing, 10),
              ENGINE_AGENT_OK);
    const double scatterMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - scatterStart)
            .count();
    EXPECT_LT(scatterMs, 250.0);
    std::printf(
        "[BENCH] 1000-entity batch: create=%.3f ms transforms=%.3f ms "
        "properties=%.3f ms align=%.3f ms scatter=%.3f ms\n",
        createMs, transformMs, propertiesMs, alignMs, scatterMs);
#ifdef NDEBUG
    // Release target: every 1000-entity batch primitive stays under 5 ms.
    EXPECT_LT(createMs, 5.0);
    EXPECT_LT(transformMs, 5.0);
    EXPECT_LT(propertiesMs, 5.0);
    EXPECT_LT(alignMs, 5.0);
    EXPECT_LT(scatterMs, 5.0);
#endif
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 0.0f);
    EXPECT_FLOAT_EQ(outTransform.position[2], 0.0f);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[9],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 18.0f);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[10],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 0.0f);
    EXPECT_FLOAT_EQ(outTransform.position[2], 3.0f);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[999],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 18.0f);
    EXPECT_FLOAT_EQ(outTransform.position[2], 297.0f);
    EXPECT_EQ(EngineAgent_BatchScatterEntities(
                  session, rawHandles.data(), count, origin, spacing, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const float nanOrigin[3] = {
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
    EXPECT_EQ(EngineAgent_BatchScatterEntities(
                  session, rawHandles.data(), count, nanOrigin, spacing, 10),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_BatchSetTransforms(session, updates.data(), 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(session, rawHandles.data(), 1, 0,
                                             1.0f),
              ENGINE_AGENT_ERR_PREEMPTED);
    ASSERT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);

    // Branch rollback/commit covers transforms + properties.
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    EngineAgentBatchTransformItem oneUpdate =
        updates[0];
    oneUpdate.handle = handles[0].value;
    oneUpdate.transform.position[0] = 88.0f;
    ASSERT_EQ(EngineAgent_BatchSetTransforms(session, &oneUpdate, 1),
              ENGINE_AGENT_OK);
    EngineAgentBatchPropertyItem oneProp = props[0];
    std::snprintf(oneProp.value, sizeof(oneProp.value), "7.0");
    ASSERT_EQ(EngineAgent_BatchSetProperties(session, &oneProp, 1),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(outTransform.position[0], 0.0f);
    ASSERT_EQ(EngineAgent_GetEntityProperty(session, handles[0], "mass",
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(propOut, "1.5");

    // Budget-atomic batch create on a 4-entity transaction budget.
    EngineAgentCreateDesc budgetDesc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&budgetDesc), ENGINE_AGENT_OK);
    budgetDesc.max_entities_per_transaction = 4;
    EngineAgentSessionHandle budgetSession =
        EngineAgent_Create(&budgetDesc);
    ASSERT_NE(budgetSession, nullptr);
    ASSERT_EQ(EngineAgent_BeginTransaction(budgetSession), ENGINE_AGENT_OK);
    std::vector<EngineAgentBatchCreateDesc> five(5);
    std::vector<EngineAgentEntityHandle> fiveOut(5);
    for (uint32_t i = 0; i < 5; ++i) {
        std::memset(&five[i], 0, sizeof(five[i]));
        std::snprintf(five[i].name, sizeof(five[i].name), "B%u", i);
        five[i].transform.scale[0] = 1.0f;
        five[i].transform.scale[1] = 1.0f;
        five[i].transform.scale[2] = 1.0f;
    }
    EXPECT_EQ(EngineAgent_BatchCreateEntities(
                  budgetSession, five.data(), 5, fiveOut.data()),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_GetEntityCount(budgetSession), 0);
    EngineAgentBudgetInfo budgetInfo{};
    ASSERT_EQ(EngineAgent_GetBudgetInfo(budgetSession, &budgetInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(budgetInfo.modified_entities, 0u);
    ASSERT_EQ(EngineAgent_BatchCreateEntities(
                  budgetSession, five.data(), 4, fiveOut.data()),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_GetEntityCount(budgetSession), 4);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(budgetSession, &budgetInfo),
              ENGINE_AGENT_OK);
    EXPECT_EQ(budgetInfo.modified_entities, 4u);
    EngineAgent_Destroy(budgetSession);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_GetEntityTransform(session, handles[0],
                                             &outTransform),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetEntityProperty(session, handles[0], "mass",
                                            propOut, sizeof(propOut)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BatchSetTransforms(session, updates.data(), 1),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(session, rawHandles.data(), 1, 0,
                                             1.0f),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(EngineAgentPieControl, StateMachineAndInputQueueFailClosed) {
    AgentPieController pie;
    EXPECT_EQ(pie.State(), AgentPieState::Stopped);
    EXPECT_FALSE(pie.TogglePause());
    EXPECT_FALSE(pie.RequestStep());
    EXPECT_FALSE(pie.AdvanceFrame());
    EXPECT_FALSE(pie.Stop());
    ASSERT_TRUE(pie.Play());
    EXPECT_EQ(pie.State(), AgentPieState::Playing);
    EXPECT_EQ(pie.PlayCount(), 1u);
    EXPECT_FALSE(pie.Play());
    ASSERT_TRUE(pie.AdvanceFrame());
    EXPECT_EQ(pie.FrameIndex(), 1u);

    AgentInputEvent valid;
    valid.code = 65;
    valid.value = 1.0f;
    valid.device = AgentInputDevice::Keyboard;
    valid.action = AgentInputAction::Down;
    EXPECT_TRUE(pie.EnqueueInput(valid));
    valid.device = static_cast<AgentInputDevice>(99);
    EXPECT_FALSE(pie.EnqueueInput(valid));
    valid.device = AgentInputDevice::Mouse;
    valid.action = static_cast<AgentInputAction>(99);
    EXPECT_FALSE(pie.EnqueueInput(valid));
    valid.action = AgentInputAction::Axis;
    valid.value = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(pie.EnqueueInput(valid));
    valid.value = 0.25f;
    valid.code = -1;
    EXPECT_FALSE(pie.EnqueueInput(valid));
    valid.code = 0;
    valid.device = AgentInputDevice::Gamepad;
    valid.action = AgentInputAction::Axis;
    EXPECT_TRUE(pie.EnqueueInput(valid));
    EXPECT_EQ(pie.PendingInputCount(), 2u);
    ASSERT_TRUE(pie.AdvanceFrame());
    EXPECT_EQ(pie.PendingInputCount(), 1u);
    EXPECT_EQ(pie.ConsumedInputCount(), 1u);
    EXPECT_EQ(pie.FrameIndex(), 2u);

    ASSERT_TRUE(pie.TogglePause());
    EXPECT_EQ(pie.State(), AgentPieState::Paused);
    EXPECT_FALSE(pie.AdvanceFrame());
    ASSERT_TRUE(pie.RequestStep());
    EXPECT_TRUE(pie.IsStepRequested());
    ASSERT_TRUE(pie.AdvanceFrame());
    EXPECT_FALSE(pie.IsStepRequested());
    EXPECT_EQ(pie.FrameIndex(), 3u);
    EXPECT_EQ(pie.PendingInputCount(), 0u);
    EXPECT_FALSE(pie.AdvanceFrame());
    ASSERT_TRUE(pie.TogglePause());
    EXPECT_EQ(pie.State(), AgentPieState::Playing);
    ASSERT_TRUE(pie.AdvanceFrames(2));
    EXPECT_EQ(pie.FrameIndex(), 5u);
    EXPECT_FALSE(pie.AdvanceFrames(0));
    ASSERT_TRUE(pie.Stop());
    EXPECT_EQ(pie.State(), AgentPieState::Stopped);
    EXPECT_EQ(pie.FrameIndex(), 0u);
    EXPECT_EQ(pie.StopCount(), 1u);
    EXPECT_FALSE(pie.Stop());

    // Capacity failure leaves queue unchanged.
    AgentPieController full;
    ASSERT_TRUE(full.Play());
    AgentInputEvent ev;
    ev.code = 1;
    ev.value = 1.0f;
    for (size_t i = 0; i < kAgentPieInputQueueCapacity; ++i)
        ASSERT_TRUE(full.EnqueueInput(ev));
    EXPECT_FALSE(full.EnqueueInput(ev));
    EXPECT_EQ(full.PendingInputCount(), kAgentPieInputQueueCapacity);
}

TEST(EngineAgentCapi, PieAuthoritativeControlInputInjectionAndIsolation) {
    Engine::UndoManager::Get().GetGlobalStack().Clear();
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EngineAgentSessionHandle noPlay = EngineAgent_Create(&desc);
    ASSERT_NE(noPlay, nullptr);
    EXPECT_EQ(EngineAgent_PiePlay(noPlay),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_PieInjectInput(noPlay, nullptr, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgent_Destroy(noPlay);

    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(EngineAgent_ConfigureStepper(session, 55u, 0.01f),
              ENGINE_AGENT_OK);
    const EngineAgentEntityHandle editEntity =
        EngineAgent_CreateEntity(session, "EditOnly");
    ASSERT_NE(editEntity.value, 0u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 1), ENGINE_AGENT_OK);
    EngineAgentStepInfo editStep{};
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &editStep), ENGINE_AGENT_OK);
    const uint64_t editHash = editStep.state_hash;
    EXPECT_EQ(editStep.frame_index, 1u);

    EngineAgentPieInfo pieInfo{};
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.struct_size, sizeof(EngineAgentPieInfo));
    EXPECT_EQ(pieInfo.state, 0);
    EXPECT_EQ(pieInfo.step_requested, 0u);
    EXPECT_EQ(pieInfo.frame_index, 0u);
    EXPECT_EQ(pieInfo.play_count, 0u);
    EXPECT_EQ(pieInfo.stop_count, 0u);
    EXPECT_EQ(EngineAgent_GetPieInfo(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_PiePause(session), ENGINE_AGENT_ERR_INVALID_STATE);
    EXPECT_EQ(EngineAgent_PieStep(session), ENGINE_AGENT_ERR_INVALID_STATE);
    EXPECT_EQ(EngineAgent_PieStop(session), ENGINE_AGENT_OK);

    // 分支活动时拒绝 PIE Play；注入输入可在 Play 前排队。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_ERR_INVALID_STATE);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);

    EngineAgentInputEventDesc events[2]{};
    events[0].code = 65;
    events[0].value = 1.0f;
    events[0].device = 0;
    events[0].action = 0;
    events[1].code = 0;
    events[1].value = 0.5f;
    events[1].device = 1;
    events[1].action = 2;
    ASSERT_EQ(EngineAgent_PieInjectInput(session, events, 2),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.input_pending, 2u);
    EXPECT_EQ(pieInfo.input_consumed, 0u);
    EngineAgentInputEventDesc invalidEvents[1]{};
    invalidEvents[0].code = 1;
    invalidEvents[0].value = 1.0f;
    invalidEvents[0].device = 9;
    EXPECT_EQ(EngineAgent_PieInjectInput(session, invalidEvents, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    invalidEvents[0].device = 0;
    invalidEvents[0].action = 9;
    EXPECT_EQ(EngineAgent_PieInjectInput(session, invalidEvents, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    invalidEvents[0].action = 0;
    invalidEvents[0].value = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_PieInjectInput(session, invalidEvents, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, events, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, nullptr, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_ERR_INVALID_STATE);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.state, 1);
    EXPECT_EQ(pieInfo.play_count, 1u);
    const EngineAgentEntityHandle runtimeEntity =
        EngineAgent_CreateEntity(session, "RuntimeOnly");
    ASSERT_NE(runtimeEntity.value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 2);
    ASSERT_EQ(EngineAgent_StepFrames(session, 2), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.frame_index, 2u);
    EXPECT_EQ(pieInfo.input_pending, 0u);
    EXPECT_EQ(pieInfo.input_consumed, 2u);

    // Pause / Step：暂停态无 step 请求不能步进；step 只消费一帧。
    ASSERT_EQ(EngineAgent_PiePause(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.state, 2);
    EXPECT_EQ(EngineAgent_StepFrames(session, 1),
              ENGINE_AGENT_ERR_INVALID_STATE);
    ASSERT_EQ(EngineAgent_PieStep(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.step_requested, 1u);
    EXPECT_EQ(EngineAgent_StepFrames(session, 2),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.step_requested, 1u);
    ASSERT_EQ(EngineAgent_StepFrames(session, 1), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.step_requested, 0u);
    EXPECT_EQ(pieInfo.frame_index, 3u);
    EXPECT_EQ(EngineAgent_StepFrames(session, 1),
              ENGINE_AGENT_ERR_INVALID_STATE);
    ASSERT_EQ(EngineAgent_PiePause(session), ENGINE_AGENT_OK);  // resume
    ASSERT_EQ(EngineAgent_StepFrames(session, 2), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.state, 1);
    EXPECT_EQ(pieInfo.frame_index, 5u);

    // Stop 恢复编辑态隔离快照：运行时实体/步进状态/变换属性全部丢弃。
    ASSERT_EQ(EngineAgent_PieStop(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.state, 0);
    EXPECT_EQ(pieInfo.frame_index, 0u);
    EXPECT_EQ(pieInfo.stop_count, 1u);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, editEntity), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, runtimeEntity), 0);
    ASSERT_EQ(EngineAgent_GetStepperInfo(session, &editStep), ENGINE_AGENT_OK);
    EXPECT_EQ(editStep.frame_index, 1u);
    EXPECT_EQ(editStep.state_hash, editHash);

    // 抢占阻断 PIE 控制与输入注入，但 Stop 仍可清理。
    ASSERT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_PiePause(session), ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_PieStep(session), ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, events, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    ASSERT_EQ(EngineAgent_PieStop(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pieInfo), ENGINE_AGENT_OK);
    EXPECT_EQ(pieInfo.state, 0);
    EXPECT_EQ(pieInfo.play_count, 2u);
    EXPECT_EQ(pieInfo.stop_count, 2u);
    EXPECT_EQ(pieInfo.input_pending, 0u);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PiePause(session), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieStep(session), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieStop(session), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, events, 1),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetPieInfo(session, &pieInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    Engine::UndoManager::Get().GetGlobalStack().Clear();
}

TEST(EngineAgentSecurity, AdversarialNullDanglingAndPathInputsFailClosed) {
    namespace fs = std::filesystem;

    EngineAgentPieInfo pieInfo{};
    EngineAgentErrorInfo error{};
    EngineAgentEntityHandle entity{};
    EngineAgentTransform transform{};
    EXPECT_EQ(EngineAgent_PiePlay(nullptr), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PiePause(nullptr), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieStep(nullptr), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieStop(nullptr), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetPieInfo(nullptr, &pieInfo),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetEntityCount(nullptr),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_CreateEntity(nullptr, "x").value, 0u);
    EXPECT_EQ(EngineAgent_DestroyEntity(nullptr, entity),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(nullptr, entity),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BatchSetTransforms(nullptr, nullptr, 0),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(nullptr, nullptr, 0, 0, 0.0f),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieInjectInput(nullptr, nullptr, 0),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(nullptr, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EngineAgent_Destroy(nullptr);

    const fs::path root =
        fs::temp_directory_path() /
        ("engine_agent_security_root_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch()
                            .count()));
    std::error_code ec;
    fs::create_directories(root / "assets", ec);
    const fs::path outside = fs::temp_directory_path() /
                             "engine_agent_security_outside.txt";

    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask |= ENGINE_AGENT_PERMISSION_FILE_IO |
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(EngineAgent_SetProjectRoot(session, root.string().c_str()),
              ENGINE_AGENT_OK);

    char outPath[1024]{};
    const std::vector<std::string> attacks = {
        "../escape.txt",
        "assets/../../escape.txt",
        "assets/./escape.txt",
        "/absolute/outside.txt",
        outside.string(),
        "\\\\server\\share\\file.txt",
        "\\\\?\\C:\\device.txt",
        ".",
        "..",
    };
    for (const std::string& attack : attacks) {
        EXPECT_EQ(EngineAgent_ValidatePath(session, attack.c_str(), outPath,
                                           sizeof(outPath)),
                  ENGINE_AGENT_ERR_PATH_REJECTED)
            << attack.substr(0, 64);
    }
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/ok.txt", outPath,
                                       sizeof(outPath)),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_ValidatePath(session,
                                       (root / "assets" / "abs_ok.txt")
                                           .string()
                                           .c_str(),
                                       outPath, sizeof(outPath)),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/ok.txt", outPath, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    EngineAgent_Destroy(session);
    // 悬垂会话指针在全部入口都被 live-set 拒绝，不崩溃。
    EXPECT_EQ(EngineAgent_GetEntityCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/ok.txt", outPath,
                                       sizeof(outPath)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(session, nullptr, 1, 0, 0.0f),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetEntityTransform(session, EngineAgentEntityHandle{1},
                                             &transform),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetAuditCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(session, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, nullptr, 1),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    fs::remove_all(root, ec);
}

TEST(EngineAgentSecurity, AdversarialOversizedBatchesStringsAndPreemption) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask |= ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(EngineAgent_ConfigureStepper(session, 1u, 0.01f),
              ENGINE_AGENT_OK);

    const EngineAgentEntityHandle sentinel =
        EngineAgent_CreateEntity(session, "Sentinel");
    ASSERT_NE(sentinel.value, 0u);
    EngineAgentBatchTransformItem initialUpdate{};
    initialUpdate.handle = sentinel.value;
    initialUpdate.transform.position[0] = 3.0f;
    initialUpdate.transform.position[1] = 4.0f;
    initialUpdate.transform.position[2] = 5.0f;
    initialUpdate.transform.scale[0] = 1.0f;
    initialUpdate.transform.scale[1] = 1.0f;
    initialUpdate.transform.scale[2] = 1.0f;
    ASSERT_EQ(EngineAgent_BatchSetTransforms(session, &initialUpdate, 1),
              ENGINE_AGENT_OK);
    EngineAgentBatchPropertyItem initialProp{};
    initialProp.handle = sentinel.value;
    std::strcpy(initialProp.key, "keep");
    std::strcpy(initialProp.value, "yes");
    ASSERT_EQ(EngineAgent_BatchSetProperties(session, &initialProp, 1),
              ENGINE_AGENT_OK);

    // 超大 count 必须在触碰指针数组前失败关闭，不越界读、不改变状态。
    EngineAgentBatchCreateDesc oneCreate{};
    std::strcpy(oneCreate.name, "One");
    oneCreate.transform.scale[0] = 1.0f;
    oneCreate.transform.scale[1] = 1.0f;
    oneCreate.transform.scale[2] = 1.0f;
    EngineAgentEntityHandle oneHandle{};
    EXPECT_EQ(EngineAgent_BatchCreateEntities(
                  session, &oneCreate, std::numeric_limits<uint32_t>::max(),
                  &oneHandle),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, &oneCreate, 100001,
                                              &oneHandle),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchSetTransforms(
                  session, &initialUpdate,
                  std::numeric_limits<uint32_t>::max()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchSetProperties(
                  session, &initialProp,
                  std::numeric_limits<uint32_t>::max()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_BatchAlignEntities(
                  session, &sentinel.value,
                  std::numeric_limits<uint32_t>::max(), 0, 9.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const float origin[3] = {0, 0, 0};
    const float spacing[3] = {1, 1, 1};
    EXPECT_EQ(EngineAgent_BatchScatterEntities(
                  session, &sentinel.value,
                  std::numeric_limits<uint32_t>::max(), origin, spacing, 4),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);

    // 未 NUL 终止的固定字符串输入整体拒绝。
    EngineAgentBatchCreateDesc unterminatedCreate{};
    std::memset(unterminatedCreate.name, 'A',
                sizeof(unterminatedCreate.name));
    unterminatedCreate.transform.scale[0] = 1.0f;
    unterminatedCreate.transform.scale[1] = 1.0f;
    unterminatedCreate.transform.scale[2] = 1.0f;
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, &unterminatedCreate,
                                              1, &oneHandle),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentBatchPropertyItem unterminatedProp{};
    unterminatedProp.handle = sentinel.value;
    std::memset(unterminatedProp.key, 'K', sizeof(unterminatedProp.key));
    std::strcpy(unterminatedProp.value, "v");
    EXPECT_EQ(EngineAgent_BatchSetProperties(session, &unterminatedProp, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    unterminatedProp = initialProp;
    std::memset(unterminatedProp.value, 'V',
                sizeof(unterminatedProp.value));
    EXPECT_EQ(EngineAgent_BatchSetProperties(session, &unterminatedProp, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);

    // 恶意输入事件 count 超过 FIFO 容量前失败关闭。
    EngineAgentInputEventDesc oneEvent{};
    oneEvent.code = 1;
    oneEvent.value = 1.0f;
    oneEvent.device = 0;
    oneEvent.action = 0;
    EXPECT_EQ(EngineAgent_PieInjectInput(
                  session, &oneEvent,
                  std::numeric_limits<uint32_t>::max()),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, &oneEvent, 4097),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EngineAgentPieInfo pie{};
    ASSERT_EQ(EngineAgent_GetPieInfo(session, &pie), ENGINE_AGENT_OK);
    EXPECT_EQ(pie.input_pending, 0u);

    // 人类抢占中断批量/PIE：拒绝且不产生部分修改；Rollback 可清理。
    ASSERT_EQ(EngineAgent_ForkBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, &oneCreate, 1,
                                              &oneHandle),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_BatchSetTransforms(session, &initialUpdate, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_PiePlay(session), ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_PieInjectInput(session, &oneEvent, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_StepFrames(session, 1), ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 1);
    ASSERT_EQ(EngineAgent_RollbackBranch(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);

    EngineAgentTransform transform{};
    ASSERT_EQ(EngineAgent_GetEntityTransform(session, sentinel, &transform),
              ENGINE_AGENT_OK);
    EXPECT_FLOAT_EQ(transform.position[0], 3.0f);
    EXPECT_FLOAT_EQ(transform.position[1], 4.0f);
    EXPECT_FLOAT_EQ(transform.position[2], 5.0f);
    char prop[128]{};
    ASSERT_EQ(EngineAgent_GetEntityProperty(session, sentinel, "keep", prop,
                                            sizeof(prop)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(prop, "yes");
    // 大 count 攻击后正常入口仍可用。
    EXPECT_EQ(EngineAgent_BatchCreateEntities(session, &oneCreate, 1,
                                              &oneHandle),
              ENGINE_AGENT_OK);
    EXPECT_NE(oneHandle.value, 0u);
    EngineAgent_Destroy(session);
}

TEST(EngineAgentSecurity, ScriptInfiniteLoopGuardAbortsWithinBudget) {
    Engine::Scripting::LuaEngine lua;
    ASSERT_TRUE(lua.Init());
    lua.SetInstructionBudget(100000);
    const auto start = std::chrono::steady_clock::now();
    const bool ran = lua.RunString("while true do end");
    const double elapsedMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start)
            .count();
    EXPECT_FALSE(ran);
    EXPECT_LT(elapsedMs, 2000.0);
    EXPECT_EQ(lua.GetInstructionBudget(), 100000u);
    lua.Shutdown();
}

TEST(EngineAgentUvAdapter, AnalyzeUnwrapPackPinAndRepair) {
    using namespace Engine;
    Mesh mesh;
    mesh.SetVertices({
        Vertex3D{Vec3(0, 0, 0), Vec3(0, 0, 1), Vec2(0, 0)},
        Vertex3D{Vec3(1, 0, 0), Vec3(0, 0, 1), Vec2(0, 0)},
        Vertex3D{Vec3(1, 1, 0), Vec3(0, 0, 1), Vec2(0, 0)},
        Vertex3D{Vec3(0, 1, 0), Vec3(0, 0, 1), Vec2(0, 0)},
    });
    mesh.SetIndices({0, 1, 2, 0, 2, 3});
    UvDocument doc;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, doc));

    AgentUvAdapter adapter(mesh, doc);
    EXPECT_TRUE(adapter.IsValid());
    AgentUvMetrics metrics;
    ASSERT_TRUE(adapter.Analyze(metrics));
    EXPECT_GT(metrics.degenerateFaces, 0u);
    EXPECT_FALSE(AgentUvMetricsWithin(metrics));

    ASSERT_TRUE(adapter.Repair(AgentUvProjection::PlanarZ, 0.01f, &metrics));
    EXPECT_TRUE(AgentUvMetricsWithin(metrics));
    EXPECT_EQ(metrics.degenerateFaces, 0u);
    EXPECT_EQ(metrics.overlappingFaces, 0u);
    const UvDocument repairedDoc = doc;
    ASSERT_TRUE(adapter.WriteToMesh(0));
    UvDocument written;
    ASSERT_TRUE(ExtractUvDocument(mesh, 0, written));
    ASSERT_EQ(written.uvs.size(), repairedDoc.uvs.size());
    for (size_t i = 0; i < written.uvs.size(); ++i) {
        EXPECT_NEAR(written.uvs[i].x, repairedDoc.uvs[i].x, 1e-5f);
        EXPECT_NEAR(written.uvs[i].y, repairedDoc.uvs[i].y, 1e-5f);
    }
    EXPECT_FALSE(adapter.WriteToMesh(3));

    // Pins protect vertices from layout and block destructive unwrap/pack.
    ASSERT_TRUE(adapter.PinVertices({0, 3}));
    ASSERT_EQ(adapter.PinnedVertices().size(), 2u);
    EXPECT_FALSE(adapter.Unwrap(AgentUvProjection::PlanarZ));
    EXPECT_FALSE(adapter.Pack(0.01f));
    const Vec2 pinned0 = doc.uvs[0];
    const Vec2 pinned3 = doc.uvs[3];
    float unpinnedMaxV = -std::numeric_limits<float>::infinity();
    for (uint32 i = 0; i < doc.uvs.size(); ++i) {
        if (i == 0 || i == 3) continue;
        unpinnedMaxV = (std::max)(unpinnedMaxV, doc.uvs[i].y);
    }
    ASSERT_TRUE(adapter.AlignUnpinned(UvAlignAxis::V, UvAlignMode::Max));
    EXPECT_FLOAT_EQ(doc.uvs[0].x, pinned0.x);
    EXPECT_FLOAT_EQ(doc.uvs[0].y, pinned0.y);
    EXPECT_FLOAT_EQ(doc.uvs[3].x, pinned3.x);
    EXPECT_FLOAT_EQ(doc.uvs[3].y, pinned3.y);
    // Unpinned vertices end at the max of the unpinned set before align.
    EXPECT_FLOAT_EQ(doc.uvs[1].y, unpinnedMaxV);
    EXPECT_FLOAT_EQ(doc.uvs[2].y, unpinnedMaxV);
    EXPECT_FALSE(adapter.PinVertices({99}));
    EXPECT_FALSE(adapter.PinVertices({}));
    adapter.ClearPins();
    EXPECT_TRUE(adapter.PinnedVertices().empty());
    EXPECT_TRUE(adapter.Pack(0.01f));
    EXPECT_TRUE(adapter.Repair(AgentUvProjection::Box, 0.01f, &metrics));
    EXPECT_TRUE(AgentUvMetricsWithin(metrics));

    const UvDocument beforeInvalid = doc;
    EXPECT_FALSE(adapter.Unwrap(static_cast<AgentUvProjection>(255)));
    EXPECT_FALSE(adapter.Unwrap(AgentUvProjection::PlanarZ, 0.0f));
    EXPECT_FALSE(adapter.Unwrap(AgentUvProjection::PlanarZ, -1.0f));
    EXPECT_EQ(doc.uvs.size(), beforeInvalid.uvs.size());
    EXPECT_FLOAT_EQ(doc.uvs[0].x, beforeInvalid.uvs[0].x);
}

TEST(EngineAgentMaterialGraphAdapter, DagCompileAutoRepairAndPreview) {
    using namespace Engine;
    using namespace Engine::MaterialGraph;

    // 缺少 Output：编译报 compile.output.missing，自动修复新增 Output。
    AgentMaterialGraphAdapter empty;
    MaterialCompiledShader shader;
    EXPECT_FALSE(empty.Compile(shader));
    ASSERT_FALSE(shader.issues.empty());
    EXPECT_EQ(shader.issues[0].code, "compile.output.missing");
    std::vector<uint32> repaired;
    ASSERT_TRUE(empty.AutoRepairCompile(&repaired, &shader));
    ASSERT_EQ(repaired.size(), 1u);
    EXPECT_NE(FindMaterialOutputNode(empty.Graph()), nullptr);
    EXPECT_FALSE(shader.glsl.empty());

    // 缺少 texture path：编译错误携带精确 NodeId，自动修复指定节点。
    AgentMaterialGraphAdapter texGraph;
    const uint32 outId = texGraph.AddNode(MaterialNodeKind::Output, {0, 0});
    const uint32 texId =
        texGraph.AddNode(MaterialNodeKind::TextureSample, {-220, 0});
    ASSERT_NE(outId, 0u);
    ASSERT_NE(texId, 0u);
    ASSERT_NE(texGraph.AddLink(texId, 0, outId, 0), 0u);
    EXPECT_EQ(texGraph.AddLink(texId, 0, outId, 0), 0u);  // occupied input
    EXPECT_EQ(texGraph.AddLink(texId, 0, texId, 0), 0u);  // self link
    EXPECT_EQ(texGraph.AddLink(outId, 0, texId, 0), 0u);  // no output pin
    EXPECT_FALSE(texGraph.Compile(shader));
    ASSERT_FALSE(shader.issues.empty());
    const auto missingPath = std::find_if(
        shader.issues.begin(), shader.issues.end(),
        [](const MaterialGraphIssue& issue) {
            return issue.severity == MaterialIssueSeverity::Error &&
                   issue.code == "compile.texture.missingPath";
        });
    ASSERT_NE(missingPath, shader.issues.end());
    EXPECT_EQ(missingPath->nodeId, texId);
    repaired.clear();
    ASSERT_TRUE(texGraph.AutoRepairCompile(&repaired, &shader));
    ASSERT_EQ(repaired.size(), 1u);
    EXPECT_EQ(repaired[0], texId);
    const MaterialNode* fixedNode =
        FindMaterialNode(texGraph.Graph(), texId);
    ASSERT_NE(fixedNode, nullptr);
    EXPECT_EQ(fixedNode->texturePath,
              AgentMaterialGraphAdapter::kDefaultTexturePath);
    EXPECT_FALSE(shader.glsl.empty());

    // 预览确定性：相同设置两次结果逐字节一致；颜色变化导致像素差异。
    AgentMaterialGraphAdapter colorGraph;
    const uint32 cOut = colorGraph.AddNode(MaterialNodeKind::Output, {0, 0});
    const uint32 color = colorGraph.AddNode(MaterialNodeKind::Color, {-200, 0});
    ASSERT_NE(cOut, 0u);
    ASSERT_NE(color, 0u);
    ASSERT_NE(colorGraph.AddLink(color, 0, cOut, 0), 0u);
    ASSERT_TRUE(colorGraph.SetNodeValues(color, {1.0f, 0.0f, 0.0f, 1.0f}));
    EXPECT_FALSE(colorGraph.SetNodeValues(
        color, {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1}));
    MaterialPreviewSettings settings;
    settings.width = 32;
    settings.height = 32;
    MaterialPreviewImage redA;
    MaterialPreviewImage redB;
    ASSERT_TRUE(colorGraph.RenderPreview(settings, redA));
    ASSERT_TRUE(colorGraph.RenderPreview(settings, redB));
    EXPECT_TRUE(redA.Valid());
    EXPECT_EQ(redA.rgba, redB.rgba);
    MaterialPreviewImage afterRepair;
    ASSERT_TRUE(texGraph.RenderPreview(settings, afterRepair));
    EXPECT_TRUE(afterRepair.Valid());

    ASSERT_TRUE(colorGraph.SetNodeValues(color, {0.0f, 1.0f, 0.0f, 1.0f}));
    MaterialPreviewImage green;
    ASSERT_TRUE(colorGraph.RenderPreview(settings, green));
    EXPECT_NE(redA.rgba, green.rgba);

    // 节点删除清理关联 Link；无效图恢复/替换失败关闭。
    const uint32 colorLink =
        FindMaterialInputLink(colorGraph.Graph(), cOut, 0)->id;
    EXPECT_TRUE(colorGraph.RemoveLink(colorLink));
    EXPECT_TRUE(colorGraph.RemoveNode(color));
    EXPECT_TRUE(colorGraph.Graph().links.empty());
    EXPECT_FALSE(colorGraph.RemoveNode(color));
    std::vector<MaterialGraphIssue> issues;
    Engine::MaterialGraph::MaterialGraph duplicateOutputs;
    MaterialNode outA;
    outA.id = 1;
    outA.kind = MaterialNodeKind::Output;
    MaterialNode outB = outA;
    outB.id = 2;
    duplicateOutputs.nodes = {outA, outB};
    duplicateOutputs.nextNodeId = 3;
    duplicateOutputs.nextLinkId = 1;
    EXPECT_FALSE(texGraph.SetGraph(duplicateOutputs));
    EXPECT_FALSE(texGraph.RemoveNode(9999));
}

TEST(EngineAgentAnimationAdapter,
     AuthorSampleBlendRetimeReduceQuantizeAndFailClosed) {
    namespace A = Engine::Animation;

    AgentAnimationAdapter anim;
    EXPECT_TRUE(anim.IsValid());
    const uint32 posTrack =
        anim.AddTrack("Position", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(posTrack, 0u);
    ASSERT_TRUE(anim.SetTrackTarget(posTrack, "Hero", "position"));
    const uint32 rotTrack =
        anim.AddTrack("Rotation", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(rotTrack, 0u);
    ASSERT_TRUE(anim.SetTrackTarget(rotTrack, "Hero", "rotation"));
    EXPECT_EQ(anim.AddTrack("", Engine::AnimationPropertyType::Float), 0u);
    EXPECT_EQ(anim.AddTrack(
                  "BadType",
                  static_cast<Engine::AnimationPropertyType>(99)),
              0u);

    const uint32 p0 = anim.AddKeyframe(posTrack, 0.0f, {0, 0, 0, 0});
    const uint32 p1 = anim.AddKeyframe(posTrack, 1.0f, {2, 0, 0, 0});
    const uint32 p2 = anim.AddKeyframe(posTrack, 2.0f, {4, 0, 0, 0});
    ASSERT_NE(p0, 0u);
    ASSERT_NE(p1, 0u);
    ASSERT_NE(p2, 0u);
    const uint32 r0 = anim.AddKeyframe(rotTrack, 0.0f, {0, 0, 0, 0});
    const uint32 r1 = anim.AddKeyframe(rotTrack, 1.0f, {0, 1, 0, 0});
    ASSERT_NE(r0, 0u);
    ASSERT_NE(r1, 0u);
    EXPECT_FLOAT_EQ(anim.Timeline().duration, 2.0f);

    const size_t keysBeforeInvalid = anim.Timeline().tracks[0].keyframes.size();
    EXPECT_EQ(anim.AddKeyframe(posTrack, -1.0f, {1, 0, 0, 0}), 0u);
    EXPECT_EQ(anim.AddKeyframe(
                  posTrack, std::numeric_limits<float>::quiet_NaN(),
                  {1, 0, 0, 0}),
              0u);
    EXPECT_EQ(anim.AddKeyframe(
                  posTrack, 0.0f,
                  {std::numeric_limits<float>::infinity(), 0, 0, 0}),
              0u);
    EXPECT_EQ(anim.AddKeyframe(9999, 0.0f, {1, 0, 0, 0}), 0u);
    EXPECT_EQ(anim.Timeline().tracks[0].keyframes.size(), keysBeforeInvalid);
    EXPECT_EQ(anim.Timeline().tracks[0].keyframes.size(), 3u);

    std::array<float32, 4> sample{};
    ASSERT_TRUE(anim.SampleTrack(posTrack, 0.5f, sample));
    EXPECT_FLOAT_EQ(sample[0], 1.0f);
    ASSERT_TRUE(anim.SampleTrack(posTrack, 3.0f, sample));
    EXPECT_FLOAT_EQ(sample[0], 4.0f);
    ASSERT_TRUE(anim.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(anim.SampleTrack(posTrack, 2.5f, sample));
    EXPECT_FLOAT_EQ(sample[0], 1.0f);
    ASSERT_TRUE(anim.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    ASSERT_TRUE(anim.SampleTrack(posTrack, 2.5f, sample));
    EXPECT_FLOAT_EQ(sample[0], 3.0f);
    EXPECT_FALSE(anim.SetLoopMode(static_cast<Engine::AnimationLoopMode>(99)));
    ASSERT_TRUE(anim.SetLoopMode(Engine::AnimationLoopMode::Once));

    EditorAnimationPose pose;
    ASSERT_TRUE(anim.SamplePose("Hero", 0.5f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);
    EXPECT_FALSE(pose.hasScale);
    EXPECT_FLOAT_EQ(pose.position.x, 1.0f);
    EXPECT_FLOAT_EQ(pose.rotation.y, 0.5f);
    const EditorAnimationPose beforeFailedPose = pose;
    EXPECT_FALSE(anim.SamplePose("Missing", 0.5f, pose));
    EXPECT_FLOAT_EQ(pose.position.x, beforeFailedPose.position.x);

    ASSERT_TRUE(anim.SetTrackInterpolation(
        rotTrack, Engine::AnimationInterpolation::Step));
    ASSERT_TRUE(anim.SamplePose("Hero", 0.75f, pose));
    EXPECT_FLOAT_EQ(pose.rotation.y, 0.0f);
    ASSERT_TRUE(anim.SetTrackInterpolation(
        rotTrack, Engine::AnimationInterpolation::Linear));
    ASSERT_TRUE(anim.SamplePose("Hero", 0.75f, pose));
    EXPECT_FLOAT_EQ(pose.rotation.y, 0.75f);
    EXPECT_FALSE(anim.SetTrackInterpolation(
        rotTrack, static_cast<Engine::AnimationInterpolation>(7)));

    A::EditorAnimationTimeline layerTimeline;
    layerTimeline.name = "Layer";
    layerTimeline.duration = 2.0f;
    const uint32 layerTrack = A::AddEditorAnimationTrack(
        layerTimeline, "Position", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(layerTrack, 0u);
    A::EditorAnimationTrack* layerData =
        A::FindEditorAnimationTrack(layerTimeline, layerTrack);
    ASSERT_NE(layerData, nullptr);
    layerData->targetPath = "Hero";
    layerData->property = "position";
    A::EditorAnimationKeyframe layerKey0;
    layerKey0.id = 1;
    layerKey0.time = 0.0f;
    layerKey0.dimension = 3;
    layerKey0.value = {0, 0, 0, 0};
    A::EditorAnimationKeyframe layerKey1;
    layerKey1.id = 2;
    layerKey1.time = 1.0f;
    layerKey1.dimension = 3;
    layerKey1.value = {0, 4, 0, 0};
    layerData->keyframes = {layerKey0, layerKey1};
    layerTimeline.nextKeyframeId = 3;
    ASSERT_TRUE(A::ValidateEditorAnimationTimeline(layerTimeline));

    std::vector<EditorAnimationPoseLayer> layers;
    layers.push_back({&anim.Timeline(), "Hero", 1.0f, false});
    layers.push_back({&layerTimeline, "Hero", 1.0f, false});
    EditorAnimationPose blended;
    ASSERT_TRUE(AgentAnimationAdapter::BlendPoses(layers, 0.5f, blended));
    EXPECT_TRUE(blended.hasPosition);
    EXPECT_TRUE(blended.hasRotation);
    EXPECT_FLOAT_EQ(blended.position.x, 0.5f);
    EXPECT_FLOAT_EQ(blended.position.y, 1.0f);
    std::vector<EditorAnimationPoseLayer> badLayers = layers;
    badLayers.push_back(
        {&layerTimeline, "Hero", std::numeric_limits<float>::quiet_NaN(),
         false});
    const EditorAnimationPose beforeBlend = blended;
    EXPECT_FALSE(AgentAnimationAdapter::BlendPoses(badLayers, 0.5f, blended));
    EXPECT_FLOAT_EQ(blended.position.x, beforeBlend.position.x);

    ASSERT_TRUE(anim.Retime(2.0f, 0.0f));
    EXPECT_FLOAT_EQ(anim.Timeline().duration, 4.0f);
    ASSERT_EQ(anim.Timeline().tracks[0].keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(anim.Timeline().tracks[0].keyframes[1].time, 2.0f);
    ASSERT_TRUE(anim.SampleTrack(posTrack, 2.0f, sample));
    EXPECT_FLOAT_EQ(sample[0], 2.0f);
    EXPECT_FALSE(anim.Retime(0.0f, 0.0f));
    EXPECT_FALSE(anim.Retime(-1.0f, 0.0f));
    EXPECT_FALSE(
        anim.Retime(1.0f, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(anim.Retime(1.0f, -1.0f));
    EXPECT_FLOAT_EQ(anim.Timeline().duration, 4.0f);
    ASSERT_EQ(anim.Timeline().tracks[0].keyframes.size(), 3u);
    ASSERT_TRUE(anim.Retime(0.5f, 0.0f));
    EXPECT_FLOAT_EQ(anim.Timeline().duration, 2.0f);
    ASSERT_TRUE(anim.SampleTrack(posTrack, 1.0f, sample));
    EXPECT_FLOAT_EQ(sample[0], 2.0f);

    size_t remaining = 0;
    ASSERT_TRUE(anim.ReduceTrackKeys(posTrack, 0.1f, &remaining));
    EXPECT_EQ(remaining, 2u);
    ASSERT_EQ(anim.Timeline().tracks[0].keyframes.size(), 2u);
    ASSERT_TRUE(anim.SampleTrack(posTrack, 0.5f, sample));
    EXPECT_FLOAT_EQ(sample[0], 1.0f);
    const size_t keysAfterReduce = anim.Timeline().tracks[0].keyframes.size();
    EXPECT_FALSE(anim.ReduceTrackKeys(posTrack, -0.1f, &remaining));
    EXPECT_FALSE(anim.ReduceTrackKeys(9999, 0.1f, &remaining));
    EXPECT_EQ(anim.Timeline().tracks[0].keyframes.size(), keysAfterReduce);

    const uint32 qKey = anim.AddKeyframe(posTrack, 0.26f, {0.52f, 0, 0, 0});
    ASSERT_NE(qKey, 0u);
    ASSERT_TRUE(anim.QuantizeTrack(posTrack, 0.5f));
    const EditorAnimationTrack* quantized =
        A::FindEditorAnimationTrack(anim.Timeline(), posTrack);
    ASSERT_NE(quantized, nullptr);
    ASSERT_EQ(quantized->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(quantized->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(quantized->keyframes[1].time, 0.5f);
    EXPECT_FLOAT_EQ(quantized->keyframes[2].time, 2.0f);
    EXPECT_FALSE(anim.QuantizeTrack(posTrack, 0.0f));
    EXPECT_FALSE(anim.QuantizeTrack(9999, 0.5f));

    EXPECT_TRUE(anim.RemoveKeyframe(posTrack, qKey));
    EXPECT_FALSE(anim.RemoveKeyframe(posTrack, qKey));
    EXPECT_FALSE(anim.RemoveKeyframe(9999, p0));
    EXPECT_EQ(anim.Timeline().tracks[0].keyframes.size(), 2u);
    EXPECT_TRUE(anim.RemoveTrack(rotTrack));
    EXPECT_FALSE(anim.RemoveTrack(rotTrack));
    EXPECT_TRUE(anim.RemoveTrack(posTrack));
    EXPECT_TRUE(anim.Timeline().tracks.empty());
    EXPECT_FALSE(anim.SampleTrack(posTrack, 0.0f, sample));

    A::EditorAnimationTimeline invalidTimeline;
    invalidTimeline.name.clear();
    EXPECT_FALSE(anim.SetTimeline(invalidTimeline));
    EXPECT_TRUE(anim.IsValid());
    EXPECT_TRUE(anim.Timeline().tracks.empty());
}

TEST(EngineAgentRigAdapter,
     HierarchySkinWeightsPoseDeformAndFailClosed) {
    namespace R = Engine::Rig;
    using Engine::Mat4;
    using Engine::Vec3;

    AgentRigAdapter rig;
    EXPECT_FALSE(rig.HasRig());
    R::EditorRigTransform rootBind;
    rootBind.translation = Vec3(0, 0, 0);
    rootBind.scale = Vec3(1, 1, 1);
    const uint32 rootId = rig.AddBone("Root", 0, rootBind);
    ASSERT_NE(rootId, 0u);
    R::EditorRigTransform childBind;
    childBind.translation = Vec3(2, 0, 0);
    childBind.scale = Vec3(1, 1, 1);
    const uint32 childId = rig.AddBone("Child", rootId, childBind);
    ASSERT_NE(childId, 0u);
    EXPECT_GT(childId, rootId);
    EXPECT_EQ(rig.AddBone("Bad", 999, childBind), 0u);
    EXPECT_EQ(rig.AddBone("", 0, rootBind), 0u);
    EXPECT_FALSE(rig.RenameBone(childId, "Root"));
    EXPECT_TRUE(rig.RenameBone(childId, "Arm"));
    EXPECT_FALSE(rig.SetParent(rootId, childId));
    EXPECT_TRUE(rig.SetParent(childId, 0));
    EXPECT_TRUE(rig.SetParent(childId, rootId));
    R::EditorRigTransform invalidPose;
    invalidPose.scale.x = 0.0f;
    EXPECT_FALSE(rig.SetBoneLocalPose(childId, invalidPose));

    const Vec3 originalPositions[3] = {Vec3(0, 0, 0), Vec3(1, 0, 0),
                                       Vec3(2, 0, 0)};
    EXPECT_FALSE(rig.SetVertexPositions(
        {Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)}));
    ASSERT_TRUE(rig.SetVertexPositions(
        {originalPositions[0], originalPositions[1], originalPositions[2]}));
    ASSERT_TRUE(rig.AutoBindFromBindPose(4));
    EXPECT_TRUE(rig.IsValid());
    ASSERT_EQ(rig.Skin().boneCount, 2u);
    ASSERT_EQ(rig.Skin().vertexPositions.size(), 3u);
    float32 childWeightAtTip = 0.0f;
    for (int slot = 0; slot < 4; ++slot) {
        if (rig.Skin().boneIndices[2][slot] == 1u)
            childWeightAtTip += rig.Skin().weights[2][slot];
    }
    EXPECT_GT(childWeightAtTip, 0.99f);
    for (size_t v = 0; v < 3u; ++v) {
        float sum = 0.0f;
        for (int slot = 0; slot < 4; ++slot)
            sum += rig.Skin().weights[v][slot];
        EXPECT_NEAR(sum, 1.0f, 1e-4f);
    }
    EXPECT_FALSE(rig.AutoBindFromBindPose(0));
    EXPECT_FALSE(rig.AutoBindFromBindPose(5));

    std::vector<SkinWeightIssue> issues;
    ASSERT_TRUE(rig.DiagnoseWeights(issues));
    EXPECT_TRUE(issues.empty());

    std::vector<Mat4> world;
    std::vector<Mat4> skinning;
    ASSERT_TRUE(rig.EvaluatePose(world, skinning));
    ASSERT_EQ(skinning.size(), 2u);
    std::vector<Vec3> deformed;
    ASSERT_TRUE(rig.DeformVertices(deformed));
    ASSERT_EQ(deformed.size(), 3u);
    for (size_t i = 0; i < 3u; ++i) {
        EXPECT_NEAR(deformed[i].x, originalPositions[i].x, 1e-3f);
        EXPECT_NEAR(deformed[i].y, originalPositions[i].y, 1e-3f);
        EXPECT_NEAR(deformed[i].z, originalPositions[i].z, 1e-3f);
    }

    R::EditorRigTransform raised = childBind;
    raised.translation = Vec3(5, 0, 0);
    ASSERT_TRUE(rig.SetBoneLocalPose(childId, raised));
    ASSERT_TRUE(rig.DeformVertices(deformed));
    EXPECT_NEAR(deformed[0].x, 0.0f, 0.01f);
    EXPECT_GT(deformed[2].x, 4.9f);
    EXPECT_LT(deformed[2].x, 5.1f);
    const R::EditorRigBone* raisedBone =
        R::FindRigBone(rig.Rig(), childId);
    ASSERT_NE(raisedBone, nullptr);
    EXPECT_NEAR(raisedBone->localPose.translation.x, 5.0f, 1e-5f);
    ASSERT_TRUE(rig.ResetPoseToBind());
    ASSERT_TRUE(rig.DeformVertices(deformed));
    EXPECT_NEAR(deformed[2].x, 2.0f, 1e-3f);

    Engine::Skeleton skeleton;
    ASSERT_TRUE(rig.BuildRuntimeSkeleton(skeleton));
    EXPECT_EQ(skeleton.GetBoneCount(), 2u);
    EXPECT_EQ(skeleton.GetSkinningMatrices().size(), 2u);

    // 未归一化文档可通过 NormalizeWeights 修复，非法结构失败关闭。
    R::EditorSkinWeightDocument raw;
    raw.boneCount = 2;
    raw.vertexPositions = {Vec3(0, 0, 0), Vec3(2, 0, 0)};
    raw.boneIndices = {std::array<uint32, 4>{1, 0, 0, 0},
                       std::array<uint32, 4>{1, 0, 0, 0}};
    raw.weights = {std::array<float32, 4>{0.25f, 0.25f, 0.0f, 0.0f},
                   std::array<float32, 4>{0.5f, 0.0f, 0.0f, 0.0f}};
    ASSERT_TRUE(rig.SetSkin(raw));
    EXPECT_FALSE(rig.IsValid());
    size_t normalized = 0;
    ASSERT_TRUE(rig.NormalizeWeights(&normalized));
    EXPECT_EQ(normalized, 2u);
    EXPECT_TRUE(rig.IsValid());
    EXPECT_NEAR(rig.Skin().weights[0][0], 0.5f, 1e-6f);
    EXPECT_NEAR(rig.Skin().weights[0][1], 0.5f, 1e-6f);
    EXPECT_NEAR(rig.Skin().weights[1][0], 1.0f, 1e-6f);
    EXPECT_FALSE(rig.NormalizeWeights(&normalized));
    R::EditorSkinWeightDocument badRaw = raw;
    badRaw.boneCount = 3;
    EXPECT_FALSE(rig.SetSkin(badRaw));
    badRaw = raw;
    badRaw.weights[0][0] = -0.1f;
    EXPECT_FALSE(rig.SetSkin(badRaw));
    badRaw = raw;
    badRaw.boneIndices.resize(1);
    EXPECT_FALSE(rig.SetSkin(badRaw));
    EXPECT_NEAR(rig.Skin().weights[0][0], 0.5f, 1e-6f);
    EXPECT_FALSE(rig.SetRig(R::EditorRigHierarchy{}));

    // 未加权顶点诊断。
    R::EditorSkinWeightDocument unweighted;
    unweighted.boneCount = 2;
    unweighted.vertexPositions = {Vec3(0, 0, 0), Vec3(1, 0, 0)};
    unweighted.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0},
                              std::array<uint32, 4>{0, 0, 0, 0}};
    unweighted.weights = {std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f},
                          std::array<float32, 4>{0.0f, 0.0f, 0.0f, 0.0f}};
    ASSERT_TRUE(rig.SetSkin(unweighted));
    EXPECT_TRUE(rig.IsValid());
    issues.clear();
    ASSERT_TRUE(rig.DiagnoseWeights(issues));
    ASSERT_EQ(issues.size(), 1u);
    EXPECT_EQ(issues[0].code, "unweighted_vertex");
    EXPECT_EQ(issues[0].vertexIndex, 1u);

    // 清理：丢弃小于阈值与超出影响数上限的权重并归一化。
    R::EditorSkinWeightDocument cleanupDoc;
    cleanupDoc.boneCount = 2;
    cleanupDoc.vertexPositions = {Vec3(0, 0, 0)};
    cleanupDoc.boneIndices = {std::array<uint32, 4>{0, 1, 0, 1}};
    cleanupDoc.weights = {
        std::array<float32, 4>{0.8f, 0.1f, 0.08f, 0.02f}};
    ASSERT_TRUE(cleanupDoc.IsValid());
    ASSERT_TRUE(rig.SetSkin(cleanupDoc));
    ASSERT_TRUE(rig.CleanupWeights(0.05f, 2));
    EXPECT_NEAR(rig.Skin().weights[0][0], 0.8f / 0.9f, 1e-5f);
    EXPECT_NEAR(rig.Skin().weights[0][1], 0.1f / 0.9f, 1e-5f);
    EXPECT_FLOAT_EQ(rig.Skin().weights[0][2], 0.0f);
    EXPECT_FLOAT_EQ(rig.Skin().weights[0][3], 0.0f);
    const auto cleanupWeights = rig.Skin().weights;
    EXPECT_FALSE(rig.CleanupWeights(0.05f, 0));
    EXPECT_FALSE(rig.CleanupWeights(0.05f, 5));
    EXPECT_FALSE(rig.CleanupWeights(-0.1f, 2));
    EXPECT_EQ(rig.Skin().weights, cleanupWeights);

    // 平滑：邻接平均并保持归一化，非法三角/参数不改文档。
    R::EditorSkinWeightDocument meshDoc;
    meshDoc.boneCount = 2;
    meshDoc.vertexPositions = {Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0)};
    meshDoc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0},
                           std::array<uint32, 4>{1, 0, 0, 0},
                           std::array<uint32, 4>{0, 1, 0, 0}};
    meshDoc.weights = {std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f},
                       std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f},
                       std::array<float32, 4>{0.5f, 0.5f, 0.0f, 0.0f}};
    ASSERT_TRUE(meshDoc.IsValid());
    ASSERT_TRUE(rig.SetSkin(meshDoc));
    ASSERT_TRUE(rig.SmoothWeights({0, 1, 2}, 1, 0.5f));
    EXPECT_TRUE(rig.IsValid());
    EXPECT_NEAR(rig.Skin().weights[0][0], 0.625f, 1e-4f);
    EXPECT_NEAR(rig.Skin().weights[0][1], 0.375f, 1e-4f);
    const auto smoothWeights = rig.Skin().weights;
    EXPECT_FALSE(rig.SmoothWeights({0, 1, 9}, 1, 0.5f));
    EXPECT_FALSE(rig.SmoothWeights({0, 1, 2}, 0, 0.5f));
    EXPECT_FALSE(rig.SmoothWeights({0, 1, 2}, 1, 1.5f));
    EXPECT_EQ(rig.Skin().weights, smoothWeights);

    // 镜像：按几何轴镜像顶点权重，非法轴/容差失败关闭。
    R::EditorSkinWeightDocument mirrorDoc;
    mirrorDoc.boneCount = 2;
    mirrorDoc.vertexPositions = {Vec3(-1, 0, 0), Vec3(1, 0, 0)};
    mirrorDoc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0},
                             std::array<uint32, 4>{1, 0, 0, 0}};
    mirrorDoc.weights = {std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f},
                         std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f}};
    ASSERT_TRUE(mirrorDoc.IsValid());
    ASSERT_TRUE(rig.SetSkin(mirrorDoc));
    size_t mirrored = 0;
    ASSERT_TRUE(rig.MirrorWeights(0, 0.01f, &mirrored));
    EXPECT_EQ(mirrored, 2u);
    EXPECT_EQ(rig.Skin().boneIndices[0][0], 1u);
    EXPECT_EQ(rig.Skin().boneIndices[1][0], 0u);
    const auto mirrorWeights = rig.Skin().weights;
    EXPECT_FALSE(rig.MirrorWeights(3, 0.01f, &mirrored));
    EXPECT_FALSE(rig.MirrorWeights(0, 0.0f, &mirrored));
    EXPECT_EQ(rig.Skin().weights, mirrorWeights);

    // 删除骨骼：权重合并到存活根骨骼并重映射索引，最后一个骨骼不可删除。
    ASSERT_EQ(rig.Rig().bones.size(), 2u);
    ASSERT_TRUE(rig.RemoveBone(childId));
    EXPECT_EQ(rig.Rig().bones.size(), 1u);
    EXPECT_EQ(rig.Skin().boneCount, 1u);
    EXPECT_TRUE(rig.IsValid());
    for (size_t v = 0; v < rig.Skin().vertexPositions.size(); ++v) {
        for (int slot = 0; slot < 4; ++slot) {
            if (rig.Skin().weights[v][static_cast<size_t>(slot)] > 0.0f)
                EXPECT_LT(rig.Skin().boneIndices[v][static_cast<size_t>(slot)],
                          1u);
        }
    }
    EXPECT_FALSE(rig.RemoveBone(rootId));
    EXPECT_FALSE(rig.RemoveBone(9999));
}

TEST(EngineAgentSculptAdapter,
     ImportBrushStrokeMaskCompositingAndFailClosed) {
    namespace S = Engine::Sculpt;
    using Engine::Vec3;

    auto makePlane = []() { return Engine::Mesh::CreatePlane(2.0f, 2.0f); };

    AgentSculptAdapter sculpt;
    const std::vector<SculptIssue> emptyIssues = sculpt.Diagnose();
    ASSERT_FALSE(emptyIssues.empty());
    EXPECT_EQ(emptyIssues[0].code, "empty_mesh");

    Engine::Mesh plane = makePlane();
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Relief"));
    EXPECT_TRUE(sculpt.IsValid());
    EXPECT_EQ(sculpt.GetMesh().name, "Relief");
    EXPECT_EQ(sculpt.GetMesh().vertices.size(), 4u);
    EXPECT_EQ(sculpt.GetMesh().TriangleCount(), 2u);
    EXPECT_TRUE(sculpt.Diagnose().empty());

    Engine::Mesh exported;
    ASSERT_TRUE(sculpt.ExportMesh(exported));
    ASSERT_EQ(exported.GetVertices().size(), 4u);
    ASSERT_EQ(exported.GetIndices().size(), 6u);
    for (size_t i = 0; i < 4u; ++i) {
        EXPECT_NEAR(exported.GetVertices()[i].position.x,
                    plane.GetVertices()[i].position.x, 1e-6f);
        EXPECT_NEAR(exported.GetVertices()[i].position.y,
                    plane.GetVertices()[i].position.y, 1e-6f);
        EXPECT_NEAR(exported.GetVertices()[i].position.z,
                    plane.GetVertices()[i].position.z, 1e-6f);
    }
    EXPECT_FALSE(sculpt.ImportMesh(Engine::Mesh{}));
    EXPECT_TRUE(sculpt.IsValid());

    // X 轴镜像笔刷：中心 (1,0,-1) 与其镜像 (-1,0,-1) 同步抬升。
    S::SculptBrushParams mirrorBrush;
    mirrorBrush.type = S::SculptBrushType::Draw;
    mirrorBrush.center = Vec3(1, 0, -1);
    mirrorBrush.radius = 0.5f;
    mirrorBrush.strength = 0.2f;
    mirrorBrush.falloff = 1.0f;
    mirrorBrush.mirrorMask = 1u;
    ASSERT_TRUE(sculpt.ApplyBrush(mirrorBrush));
    EXPECT_NEAR(sculpt.GetMesh().vertices[0].position.y, 0.2f, 1e-4f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].position.y, 0.2f, 1e-4f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[2].position.y, 0.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[3].position.y, 0.0f);
    for (const S::SculptVertex& vertex : sculpt.GetMesh().vertices) {
        EXPECT_NEAR(Engine::Vec3::Length(vertex.normal), 1.0f, 1e-3f);
    }

    // 非法笔刷参数失败关闭且不改动网格。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Relief"));
    const S::EditorSculptMesh beforeInvalidBrush = sculpt.GetMesh();
    S::SculptBrushParams badBrush = mirrorBrush;
    badBrush.radius = 0.0f;
    EXPECT_FALSE(sculpt.ApplyBrush(badBrush));
    badBrush = mirrorBrush;
    badBrush.type = static_cast<S::SculptBrushType>(99);
    EXPECT_FALSE(sculpt.ApplyBrush(badBrush));
    badBrush = mirrorBrush;
    badBrush.mirrorMask = 8u;
    EXPECT_FALSE(sculpt.ApplyBrush(badBrush));
    badBrush = mirrorBrush;
    badBrush.center = Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0);
    EXPECT_FALSE(sculpt.ApplyBrush(badBrush));
    for (size_t i = 0; i < 4u; ++i) {
        EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[i].position.y,
                        beforeInvalidBrush.vertices[i].position.y);
        EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[i].mask,
                        beforeInvalidBrush.vertices[i].mask);
    }

    // 锁定顶点不参与笔刷/遮罩。
    ASSERT_TRUE(sculpt.SetLocked({0}, true));
    EXPECT_FALSE(sculpt.SetLocked({99}, true));
    S::SculptBrushParams lockedBrush;
    lockedBrush.type = S::SculptBrushType::Draw;
    lockedBrush.center = Vec3(-1, 0, -1);
    lockedBrush.radius = 2.5f;
    lockedBrush.strength = 0.2f;
    lockedBrush.falloff = 1.0f;
    ASSERT_TRUE(sculpt.ApplyBrush(lockedBrush));
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].position.y, 0.0f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].position.y, 0.04f, 1e-4f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[2].position.y, 0.0f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[3].position.y, 0.04f, 1e-4f);

    // 笔画：Inflate 抬升顶点且重算法线；空/非法笔画拒绝。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Stroke"));
    S::SculptStroke stroke;
    S::SculptStrokePoint strokePoint;
    strokePoint.position = Vec3(1, 0, -1);
    strokePoint.time = 0.0f;
    strokePoint.brush.type = S::SculptBrushType::Inflate;
    strokePoint.brush.center = strokePoint.position;
    strokePoint.brush.radius = 0.5f;
    strokePoint.brush.strength = 0.5f;
    strokePoint.brush.falloff = 1.0f;
    S::BeginSculptStroke(stroke, strokePoint);
    ASSERT_TRUE(sculpt.ApplyStroke(stroke));
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].position.y, 0.25f, 1e-4f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].position.y, 0.0f);
    S::SculptStroke emptyStroke;
    EXPECT_FALSE(sculpt.ApplyStroke(emptyStroke));
    S::SculptStroke badStroke;
    S::SculptStrokePoint badPoint = strokePoint;
    badPoint.brush.radius = 0.0f;
    S::BeginSculptStroke(badStroke, badPoint);
    const S::EditorSculptMesh beforeBadStroke = sculpt.GetMesh();
    EXPECT_FALSE(sculpt.ApplyStroke(badStroke));
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].position.y,
                beforeBadStroke.vertices[1].position.y, 1e-6f);
    badPoint = strokePoint;
    badPoint.time = std::numeric_limits<float>::quiet_NaN();
    S::BeginSculptStroke(badStroke, badPoint);
    EXPECT_FALSE(sculpt.ApplyStroke(badStroke));

    // 遮罩：Painted 区域、锁定保护、反相、清除、扩展/收缩/模糊。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Mask"));
    ASSERT_TRUE(sculpt.SetLocked({0}, true));
    ASSERT_TRUE(sculpt.PaintMask(Vec3(-1, 0, -1), 2.5f, 1.0f));
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].mask, 0.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[1].mask, 1.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[2].mask, 0.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[3].mask, 1.0f);
    ASSERT_TRUE(sculpt.InvertMask());
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].mask, 0.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[1].mask, 0.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[2].mask, 1.0f);
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[3].mask, 0.0f);
    ASSERT_TRUE(sculpt.ClearMask());
    for (const S::SculptVertex& vertex : sculpt.GetMesh().vertices)
        EXPECT_FLOAT_EQ(vertex.mask, 0.0f);
    ASSERT_TRUE(sculpt.PaintMask(Vec3(1, 0, 1), 0.2f, 0.8f));
    ASSERT_TRUE(sculpt.GrowMask(1, 0.5f));
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].mask, 0.0f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].mask, 0.4f, 1e-5f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[2].mask, 0.8f, 1e-5f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[3].mask, 0.4f, 1e-5f);
    ASSERT_TRUE(sculpt.ShrinkMask(1, 0.5f));
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].mask, 0.4f, 1e-5f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[2].mask, 0.6f, 1e-5f);
    const auto masksBeforeInvalid =
        std::vector<float32>{sculpt.GetMesh().vertices[0].mask,
                             sculpt.GetMesh().vertices[1].mask,
                             sculpt.GetMesh().vertices[2].mask,
                             sculpt.GetMesh().vertices[3].mask};
    EXPECT_FALSE(sculpt.GrowMask(0, 0.5f));
    EXPECT_FALSE(sculpt.GrowMask(1, 0.0f));
    EXPECT_FALSE(sculpt.GrowMask(1, 1.5f));
    EXPECT_FALSE(sculpt.GrowMask(65, 0.5f));
    EXPECT_FALSE(sculpt.ShrinkMask(0, 0.5f));
    EXPECT_FALSE(sculpt.ShrinkMask(1, -0.5f));
    EXPECT_FALSE(sculpt.BlurMask(0));
    EXPECT_FALSE(sculpt.BlurMask(65));
    for (size_t i = 0; i < 4u; ++i) {
        EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[i].mask,
                        masksBeforeInvalid[i]);
    }
    ASSERT_TRUE(sculpt.ClearMask());
    ASSERT_TRUE(sculpt.PaintMask(Vec3(1, 0, 1), 0.2f, 0.8f));
    ASSERT_TRUE(sculpt.BlurMask(1));
    EXPECT_FLOAT_EQ(sculpt.GetMesh().vertices[0].mask, 0.0f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[1].mask, 0.2f, 1e-5f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[2].mask, 0.4f, 1e-5f);
    EXPECT_NEAR(sculpt.GetMesh().vertices[3].mask, 0.2f, 1e-5f);
    EXPECT_FALSE(sculpt.PaintMask(Vec3(0, 0, 0), 0.0f, 0.5f));
    EXPECT_FALSE(sculpt.PaintMask(Vec3(0, 0, 0), 1.0f,
                                  std::numeric_limits<float>::quiet_NaN()));

    // 细分：四边形 2 三角 -> 8 三角 9 顶点；越界迭代/空网格拒绝。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Subdiv"));
    ASSERT_TRUE(sculpt.Subdivide(1));
    EXPECT_EQ(sculpt.GetMesh().TriangleCount(), 8u);
    EXPECT_EQ(sculpt.GetMesh().vertices.size(), 9u);
    EXPECT_TRUE(sculpt.IsValid());
    EXPECT_FALSE(sculpt.Subdivide(0));
    EXPECT_FALSE(sculpt.Subdivide(4));
    EXPECT_EQ(sculpt.GetMesh().TriangleCount(), 8u);

    // 抽取：同网格单元内顶点合并，重复调用无合并时失败关闭。
    S::EditorSculptMesh closeMesh;
    closeMesh.name = "Close";
    closeMesh.vertices = {
        S::SculptVertex{Vec3(0.1f, 0, 0), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(0.2f, 0, 0), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(1.0f, 0, 0), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(0.0f, 0, 1), Vec3(0, 1, 0), 0.0f, false},
    };
    closeMesh.triangles = {0, 2, 3, 1, 2, 3};
    ASSERT_TRUE(sculpt.SetMesh(closeMesh));
    ASSERT_TRUE(sculpt.Decimate(1.0f));
    EXPECT_EQ(sculpt.GetMesh().vertices.size(), 3u);
    EXPECT_TRUE(sculpt.IsValid());
    EXPECT_FALSE(sculpt.Decimate(1.0f));
    EXPECT_FALSE(sculpt.Decimate(0.0f));

    // 对称：仅保留正半轴三角并镜像生成反向绕序对面。
    S::EditorSculptMesh halfMesh;
    halfMesh.name = "Half";
    halfMesh.vertices = {
        S::SculptVertex{Vec3(1, 0, 0), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(2, 0, 0), Vec3(0, 1, 0), 0.0f, false},
        S::SculptVertex{Vec3(1, 0, 1), Vec3(0, 1, 0), 0.0f, false},
    };
    halfMesh.triangles = {0, 1, 2};
    ASSERT_TRUE(sculpt.SetMesh(halfMesh));
    ASSERT_TRUE(sculpt.Symmetrize(0, true, 1e-4f));
    EXPECT_EQ(sculpt.GetMesh().vertices.size(), 6u);
    EXPECT_EQ(sculpt.GetMesh().TriangleCount(), 2u);
    EXPECT_TRUE(sculpt.IsValid());
    EXPECT_FALSE(sculpt.Symmetrize(4, true, 1e-4f));
    const size_t halfTriangleCount = sculpt.GetMesh().TriangleCount();
    EXPECT_FALSE(sculpt.Symmetrize(0, true, 0.0f));
    EXPECT_EQ(sculpt.GetMesh().TriangleCount(), halfTriangleCount);

    // 平滑与非法网格失败关闭。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Smooth"));
    ASSERT_TRUE(sculpt.ApplyBrush(mirrorBrush));
    ASSERT_TRUE(sculpt.Smooth(1));
    EXPECT_TRUE(sculpt.IsValid());
    for (const S::SculptVertex& vertex : sculpt.GetMesh().vertices) {
        EXPECT_TRUE(std::isfinite(vertex.position.x));
        EXPECT_TRUE(std::isfinite(vertex.position.y));
        EXPECT_TRUE(std::isfinite(vertex.position.z));
    }
    EXPECT_FALSE(sculpt.Smooth(0));
    EXPECT_FALSE(sculpt.Smooth(65));
    S::EditorSculptMesh brokenMesh = closeMesh;
    brokenMesh.triangles[0] = 99;
    EXPECT_FALSE(sculpt.SetMesh(brokenMesh));
    EXPECT_TRUE(sculpt.IsValid());

    // 导出到程序化网格适配器并分析结果一致。
    ASSERT_TRUE(sculpt.ImportMesh(plane, "Relief"));
    Engine::Mesh sculptExported;
    ASSERT_TRUE(sculpt.ExportMesh(sculptExported));
    AgentProceduralMeshAdapter analysis;
    ASSERT_TRUE(analysis.SetMesh(sculptExported));
    MeshStatistics stats;
    ASSERT_TRUE(analysis.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 2u);
}

TEST(EngineAgentProceduralMeshAdapter,
     PrimitivesAnalysisCleanupOriginAndMeshOps) {
    using Engine::Mat4;
    using Engine::Mesh;
    using Engine::Vec3;

    AgentProceduralMeshAdapter proc;
    EXPECT_FALSE(proc.IsValid());
    MeshStatistics stats;
    stats.vertexCount = 777u;
    EXPECT_FALSE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 777u);

    EXPECT_FALSE(proc.CreateCube(0.0f));
    EXPECT_FALSE(proc.CreateCube(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(proc.CreateSphere(1.0f, 2));
    EXPECT_FALSE(proc.CreateSphere(1.0f, 1000));
    EXPECT_FALSE(proc.CreateSphere(-1.0f, 8));
    EXPECT_FALSE(proc.CreatePlane(0.0f, 1.0f));
    EXPECT_FALSE(proc.CreatePlane(1.0f, -1.0f));
    EXPECT_FALSE(proc.CreateCylinder(1.0f, 1.0f, 2));
    EXPECT_FALSE(proc.IsValid());

    // 立方体：24 顶点 / 12 三角 / 边长 2 / 面积 24 / 体积 8。
    ASSERT_TRUE(proc.CreateCube(2.0f));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 24u);
    EXPECT_EQ(stats.triangleCount, 12u);
    EXPECT_NEAR(stats.boundsSize.x, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.y, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.z, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.surfaceArea, 24.0f, 1e-4f);
    EXPECT_NEAR(stats.signedVolume, 8.0f, 1e-4f);

    // 平移烘焙 -> 居中回原点；非法矩阵失败关闭。
    Mat4 translate;
    translate.data[12] = 5.0f;
    ASSERT_TRUE(proc.BakeTransform(translate));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_NEAR(stats.boundsMin.x, 4.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsMax.x, 6.0f, 1e-5f);
    Vec3 center;
    ASSERT_TRUE(proc.CenterToOrigin(&center));
    EXPECT_NEAR(center.x, 5.0f, 1e-5f);
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_NEAR(stats.boundsMin.x, -1.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsMax.x, 1.0f, 1e-5f);
    Mat4 badTransform;
    badTransform.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(proc.BakeTransform(badTransform));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_NEAR(stats.boundsMin.x, -1.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsMax.x, 1.0f, 1e-5f);

    // 球体与平面统计。
    ASSERT_TRUE(proc.CreateSphere(1.0f, 8));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 81u);
    EXPECT_EQ(stats.triangleCount, 128u);
    EXPECT_NEAR(stats.boundsSize.x, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.y, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.z, 2.0f, 1e-5f);
    EXPECT_GT(stats.degenerateTriangleCount, 0u);

    ASSERT_TRUE(proc.CreatePlane(2.0f, 3.0f));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 2u);
    EXPECT_NEAR(stats.boundsSize.x, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.y, 0.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.z, 3.0f, 1e-5f);
    EXPECT_NEAR(stats.surfaceArea, 6.0f, 1e-5f);

    ASSERT_TRUE(proc.CreateCylinder(1.0f, 2.0f, 8));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_GT(stats.vertexCount, 0u);
    EXPECT_GT(stats.triangleCount, 0u);
    EXPECT_NEAR(stats.boundsSize.y, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.x, 2.0f, 1e-5f);
    EXPECT_NEAR(stats.boundsSize.z, 2.0f, 1e-5f);

    // 清理：退化面、重复面、游离顶点全部移除且报告准确。
    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    Engine::Mesh dirty = proc.GetMesh();
    std::vector<uint32> dirtyIndices = dirty.GetIndices();
    dirtyIndices.insert(dirtyIndices.end(), {0, 1, 2, 0, 0, 1});
    dirty.SetIndices(dirtyIndices);
    std::vector<Engine::Vertex3D> dirtyVertices = dirty.GetVertices();
    dirtyVertices.push_back(dirtyVertices[0]);
    dirty.SetVertices(dirtyVertices);
    ASSERT_TRUE(proc.SetMesh(dirty));
    MeshCleanupOptions badOptions;
    badOptions.weldByDistance = true;
    badOptions.weldThreshold = 0.0f;
    EXPECT_FALSE(proc.Cleanup(badOptions));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, 4u);
    MeshCleanupOptions options;
    options.weldByDistance = false;
    options.removeDegenerateFaces = true;
    options.removeDuplicateFaces = true;
    options.removeInteriorFaces = true;
    options.removeLooseVertices = true;
    MeshCleanupReport report;
    ASSERT_TRUE(proc.Cleanup(options, &report));
    EXPECT_EQ(report.verticesBefore, 5u);
    EXPECT_EQ(report.verticesAfter, 4u);
    EXPECT_EQ(report.facesBefore, 4u);
    EXPECT_EQ(report.facesAfter, 2u);
    EXPECT_EQ(report.removedDegenerateFaces, 1u);
    EXPECT_EQ(report.removedDuplicateFaces, 1u);
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 2u);

    // 比例编辑：选中顶点 1.0，邻点按线性衰减；非法参数失败关闭。
    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    ASSERT_TRUE(proc.ProportionalTranslate(
        {0}, Vec3(0, 1, 0), 3.0f, Engine::ProportionalFalloff::Linear));
    const std::vector<Engine::Vertex3D>& propVerts =
        proc.GetMesh().GetVertices();
    EXPECT_NEAR(propVerts[0].position.y, 1.0f, 1e-5f);
    EXPECT_NEAR(propVerts[1].position.y, 1.0f / 3.0f, 1e-4f);
    EXPECT_NEAR(propVerts[2].position.y,
                1.0f - std::sqrt(8.0f) / 3.0f, 1e-4f);
    EXPECT_NEAR(propVerts[3].position.y, 1.0f / 3.0f, 1e-4f);
    EXPECT_FALSE(proc.ProportionalTranslate(
        {0}, Vec3(0, 0, 0), 3.0f, Engine::ProportionalFalloff::Linear));
    EXPECT_FALSE(proc.ProportionalTranslate(
        {}, Vec3(0, 1, 0), 3.0f, Engine::ProportionalFalloff::Linear));
    EXPECT_FALSE(proc.ProportionalTranslate(
        {99}, Vec3(0, 1, 0), 3.0f, Engine::ProportionalFalloff::Linear));
    EXPECT_FALSE(proc.ProportionalTranslate(
        {0}, Vec3(0, 1, 0), 0.0f, Engine::ProportionalFalloff::Linear));
    ASSERT_TRUE(proc.Analyze(stats));
    const size_t triAfterProp = stats.triangleCount;

    // 细分 / 挤出 / 倒角 / 对称 / 重算法线。
    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    ASSERT_TRUE(proc.SubdivideFaces({0}));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, 5u);
    const size_t triAfterSubdivide = stats.triangleCount;
    EXPECT_FALSE(proc.SubdivideFaces({999}));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, triAfterSubdivide);

    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    ASSERT_TRUE(proc.ExtrudeFaces({0}, Vec3(0, 1, 0)));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_GT(stats.triangleCount, 2u);
    const size_t triAfterExtrude = stats.triangleCount;
    EXPECT_FALSE(proc.ExtrudeFaces({999}, Vec3(0, 1, 0)));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, triAfterExtrude);

    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    ASSERT_TRUE(proc.ExtrudeFacesAlongNormals({0}, 0.5f));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_GT(stats.triangleCount, 2u);
    EXPECT_FALSE(proc.ExtrudeFacesAlongNormals({0},
        std::numeric_limits<float>::quiet_NaN()));

    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    ASSERT_TRUE(proc.BevelFaces({0}, 0.25f, 0.1f, 2u));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_GT(stats.triangleCount, 2u);
    const size_t triAfterBevel = stats.triangleCount;
    EXPECT_FALSE(proc.BevelFaces({0}, 1.5f, 0.1f));
    EXPECT_FALSE(proc.BevelFaces({0}, 0.25f, 0.1f, 0u));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, triAfterBevel);

    Mesh tri;
    tri.SetVertices({
        Engine::Vertex3D{Vec3(1, 0, 0), Vec3(0, 1, 0), Engine::Vec2()},
        Engine::Vertex3D{Vec3(2, 0, 0), Vec3(0, 1, 0), Engine::Vec2()},
        Engine::Vertex3D{Vec3(1, 0, 1), Vec3(0, 1, 0), Engine::Vec2()},
    });
    tri.SetIndices({0, 1, 2});
    ASSERT_TRUE(proc.SetMesh(tri));
    ASSERT_TRUE(proc.Symmetrize(0, true, 1e-4f));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 6u);
    EXPECT_EQ(stats.triangleCount, 2u);
    EXPECT_FALSE(proc.Symmetrize(4, true, 1e-4f));
    EXPECT_FALSE(proc.Symmetrize(0, true, 0.0f));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.triangleCount, 2u);

    ASSERT_TRUE(proc.CreatePlane(2.0f, 2.0f));
    Mesh zeroNormalPlane = proc.GetMesh();
    std::vector<Engine::Vertex3D> zeroNormals =
        zeroNormalPlane.GetVertices();
    for (Engine::Vertex3D& vertex : zeroNormals)
        vertex.normal = Vec3(0, 0, 0);
    zeroNormalPlane.SetVertices(zeroNormals);
    ASSERT_TRUE(proc.SetMesh(zeroNormalPlane));
    ASSERT_TRUE(proc.RecalculateNormals());
    EXPECT_GT(std::fabs(proc.GetMesh().GetVertices()[0].normal.y), 0.9f);
    AgentProceduralMeshAdapter emptyProc;
    EXPECT_FALSE(emptyProc.RecalculateNormals());

    // 松散部件：拆分、移除小组件、保留最大组件。
    Mesh combined = Mesh::CreatePlane(2.0f, 2.0f);
    auto combinedVerts = combined.GetVertices();
    combinedVerts.push_back(Engine::Vertex3D{
        Vec3(10, 0, 0), Vec3(0, 1, 0), Engine::Vec2()});
    combinedVerts.push_back(Engine::Vertex3D{
        Vec3(11, 0, 0), Vec3(0, 1, 0), Engine::Vec2()});
    combinedVerts.push_back(Engine::Vertex3D{
        Vec3(10, 0, 1), Vec3(0, 1, 0), Engine::Vec2()});
    combined.SetVertices(combinedVerts);
    auto combinedIndices = combined.GetIndices();
    combinedIndices.insert(combinedIndices.end(), {4, 5, 6});
    combined.SetIndices(combinedIndices);
    ASSERT_TRUE(proc.SetMesh(combined));
    std::vector<Mesh> parts;
    ASSERT_TRUE(proc.SplitComponents(parts));
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0].GetVertices().size(), 4u);
    EXPECT_EQ(parts[1].GetVertices().size(), 3u);
    std::vector<Mesh> untouchedParts;
    untouchedParts.push_back(tri);
    EXPECT_FALSE(emptyProc.SplitComponents(untouchedParts));
    EXPECT_EQ(untouchedParts.size(), 1u);
    ASSERT_TRUE(proc.RemoveSmallComponents(4u));
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 2u);
    EXPECT_FALSE(proc.RemoveSmallComponents(4u));
    ASSERT_TRUE(proc.SetMesh(combined));
    ASSERT_TRUE(proc.KeepLargestComponent());
    ASSERT_TRUE(proc.Analyze(stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 2u);
    EXPECT_FALSE(proc.KeepLargestComponent());
    EXPECT_EQ(triAfterProp, 2u);
}

TEST(EngineAgentCpp20Sdk, SessionHandlesSpansBranchScopeAndEndToEnd) {
    namespace sdk = engine_agent::sdk;
    namespace fs = std::filesystem;
    using sdk::BranchScope;
    using sdk::EntityHandle;
    using sdk::Session;
    using sdk::SessionOptions;

    static_assert(EntityHandle::Kind() == ENGINE_AGENT_HANDLE_KIND_ENTITY);
    static_assert(sdk::AssetHandle::Kind() == ENGINE_AGENT_HANDLE_KIND_ASSET);
    static_assert(sdk::NodeHandle::Kind() == ENGINE_AGENT_HANDLE_KIND_NODE);
    static_assert(sdk::BoneHandle::Kind() == ENGINE_AGENT_HANDLE_KIND_BONE);
    static_assert(sdk::TrackHandle::Kind() == ENGINE_AGENT_HANDLE_KIND_TRACK);
    static_assert(sizeof(EntityHandle) == sizeof(EngineAgentEntityHandle));
    static_assert(sdk::kMaxBatchItems == 100000u);
    static_assert(sdk::kMaxPieInputEvents == 4096u);

    EntityHandle emptyHandle;
    EXPECT_FALSE(emptyHandle.Valid());
    EXPECT_FALSE(static_cast<bool>(emptyHandle));
    EntityHandle rawHandle{EngineAgentEntityHandle{42}};
    EXPECT_TRUE(rawHandle.Valid());
    EXPECT_EQ(rawHandle.Value(), 42u);
    EXPECT_EQ(rawHandle, EntityHandle(42u));
    EXPECT_EQ(Session::AbiVersion(), ENGINE_AGENT_ABI_VERSION);

    SessionOptions badOptions;
    badOptions.actorTag = "";
    auto bad = Session::Create(badOptions);
    EXPECT_FALSE(bad.ok());
    EXPECT_EQ(bad.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(bad.message().empty());
    badOptions = SessionOptions{};
    badOptions.actorTag = std::string(ENGINE_AGENT_ACTOR_TAG_CAP, 'a');
    EXPECT_FALSE(Session::Create(badOptions).ok());
    badOptions = SessionOptions{};
    badOptions.permissionMask = 0x80000000u;
    EXPECT_FALSE(Session::Create(badOptions).ok());
    badOptions = SessionOptions{};
    badOptions.maxEntitiesPerTransaction = 0;
    EXPECT_FALSE(Session::Create(badOptions).ok());

    SessionOptions options;
    options.permissionMask = ENGINE_AGENT_PERMISSION_ALL;
    options.actorTag = "agent:sdk-test";
    auto created = Session::Create(options);
    ASSERT_TRUE(created.ok());
    Session session = std::move(created.value());
    ASSERT_TRUE(session.Valid());
    auto tag = session.ActorTag();
    ASSERT_TRUE(tag.ok());
    EXPECT_EQ(tag.value(), "agent:sdk-test");
    auto mask = session.PermissionMask();
    ASSERT_TRUE(mask.ok());
    EXPECT_EQ(mask.value(), ENGINE_AGENT_PERMISSION_ALL);
    EXPECT_TRUE(
        session.CheckPermission(ENGINE_AGENT_PERMISSION_FILE_IO).ok());

    auto entityResult = session.CreateEntity("Hero");
    ASSERT_TRUE(entityResult.ok());
    EntityHandle hero = entityResult.value();
    EXPECT_TRUE(hero.Valid());
    auto valid = session.IsEntityHandleValid(hero);
    ASSERT_TRUE(valid.ok());
    EXPECT_TRUE(valid.value());
    auto count = session.EntityCount();
    ASSERT_TRUE(count.ok());
    EXPECT_EQ(count.value(), 1);
    auto tempEntity = session.CreateEntity("Temp");
    ASSERT_TRUE(tempEntity.ok());
    EntityHandle stale = tempEntity.value();
    ASSERT_TRUE(session.DestroyEntity(stale).ok());
    auto staleValid = session.IsEntityHandleValid(stale);
    ASSERT_TRUE(staleValid.ok());
    EXPECT_FALSE(staleValid.value());
    EXPECT_EQ(session.DestroyEntity(stale).code(),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    auto auditCount = session.AuditCount();
    ASSERT_TRUE(auditCount.ok());
    EXPECT_GT(auditCount.value(), 0);
    auto auditEntry = session.AuditEntry(0);
    ASSERT_TRUE(auditEntry.ok());
    EXPECT_STREQ(auditEntry.value().actor_tag, "agent:sdk-test");
    EXPECT_NE(auditEntry.value().action[0], '\0');
    auto schemaCount = session.SchemaCount();
    ASSERT_TRUE(schemaCount.ok());
    EXPECT_GT(schemaCount.value(), 0);
    auto schemaInfo = session.SchemaInfo(0);
    ASSERT_TRUE(schemaInfo.ok());
    EXPECT_GT(schemaInfo.value().field_count, 0);
    auto actionCount = session.ActionCount();
    ASSERT_TRUE(actionCount.ok());
    EXPECT_GT(actionCount.value(), 0);
    auto actionInfo = session.ActionInfo(0);
    ASSERT_TRUE(actionInfo.ok());
    EXPECT_NE(actionInfo.value().name[0], '\0');

    const fs::path root =
        fs::temp_directory_path() /
        ("engine_agent_sdk_root_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch()
                            .count()));
    std::error_code ec;
    fs::create_directories(root / "assets", ec);
    ASSERT_TRUE(session.SetProjectRoot(root.string()).ok());
    auto resolved = session.ValidatePath("assets/ok.txt");
    ASSERT_TRUE(resolved.ok());
    EXPECT_TRUE(fs::path(resolved.value()).is_absolute());
    char pathBuffer[1024]{};
    ASSERT_TRUE(session
                    .ValidatePathInto(
                        "assets/ok.txt",
                        std::span<char>(pathBuffer, sizeof(pathBuffer)))
                    .ok());
    EXPECT_EQ(std::string(pathBuffer), resolved.value());
    char tinyPath[2]{};
    auto tinyPathStatus = session.ValidatePathInto(
        "assets/ok.txt", std::span<char>(tinyPath, sizeof(tinyPath)));
    EXPECT_FALSE(tinyPathStatus.ok());
    EXPECT_EQ(tinyPathStatus.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    auto escaped = session.ValidatePath("../escape.txt");
    EXPECT_FALSE(escaped.ok());
    EXPECT_EQ(escaped.code(), ENGINE_AGENT_ERR_PATH_REJECTED);

    ASSERT_TRUE(session.BeginTransaction().ok());
    ASSERT_TRUE(session.RecordEntityModifications(1).ok());
    auto budget = session.BudgetInfo();
    ASSERT_TRUE(budget.ok());
    EXPECT_EQ(budget.value().transaction_active, 1);
    EXPECT_EQ(budget.value().modified_entities, 1u);
    ASSERT_TRUE(session.CommitTransaction().ok());
    budget = session.BudgetInfo();
    ASSERT_TRUE(budget.ok());
    EXPECT_EQ(budget.value().transaction_active, 0);

    ASSERT_TRUE(session.ConfigureStepper(42u, 0.01f).ok());
    ASSERT_TRUE(session.StepFrames(2u).ok());
    auto stepInfo = session.StepperInfo();
    ASSERT_TRUE(stepInfo.ok());
    EXPECT_EQ(stepInfo.value().seed, 42u);
    EXPECT_EQ(stepInfo.value().frame_index, 2u);
    EXPECT_NE(stepInfo.value().state_hash, 0u);
    auto traceCount = session.TraceCount();
    ASSERT_TRUE(traceCount.ok());
    EXPECT_GT(traceCount.value(), 0);
    auto trace = session.ExportTraceJsonl();
    ASSERT_TRUE(trace.ok());
    EXPECT_FALSE(trace.value().empty());
    auto replayHash =
        Session::ReplayStepperTraceJsonl(trace.value());
    ASSERT_TRUE(replayHash.ok());
    EXPECT_EQ(replayHash.value(), stepInfo.value().state_hash);
    char smallTrace[8]{};
    auto smallTraceStatus = session.ExportTraceJsonlInto(
        std::span<char>(smallTrace, sizeof(smallTrace)));
    EXPECT_FALSE(smallTraceStatus.ok());
    EXPECT_EQ(smallTraceStatus.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    std::vector<char> traceBuffer(trace.value().size() + 1u, '\0');
    ASSERT_TRUE(session
                    .ExportTraceJsonlInto(std::span<char>(
                        traceBuffer.data(), traceBuffer.size()))
                    .ok());
    EXPECT_EQ(std::string(traceBuffer.data()), trace.value());
    auto badReplay = Session::ReplayStepperTraceJsonl("not jsonl");
    EXPECT_FALSE(badReplay.ok());
    EXPECT_EQ(badReplay.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    std::array<EngineAgentBatchCreateDesc, 2> createItems{};
    std::strcpy(createItems[0].name, "BatchA");
    std::strcpy(createItems[1].name, "BatchB");
    for (EngineAgentBatchCreateDesc& item : createItems) {
        item.transform.scale[0] = 1.0f;
        item.transform.scale[1] = 1.0f;
        item.transform.scale[2] = 1.0f;
    }
    auto batchCreated = session.BatchCreateEntities(
        std::span<const EngineAgentBatchCreateDesc>(createItems));
    ASSERT_TRUE(batchCreated.ok());
    ASSERT_EQ(batchCreated.value().size(), 2u);
    const std::vector<EntityHandle> handles = batchCreated.value();
    ASSERT_TRUE(handles[0].Valid());
    ASSERT_TRUE(handles[1].Valid());
    const EntityHandle batchA = handles[0];
    const EntityHandle batchB = handles[1];
    auto countAfterBatch = session.EntityCount();
    ASSERT_TRUE(countAfterBatch.ok());
    EXPECT_EQ(countAfterBatch.value(), 3);

    std::array<EngineAgentBatchTransformItem, 2> transformItems{};
    transformItems[0].handle = batchA.Value();
    transformItems[0].transform.position[0] = 1.0f;
    transformItems[0].transform.position[1] = 2.0f;
    transformItems[0].transform.position[2] = 3.0f;
    transformItems[0].transform.scale[0] = 1.0f;
    transformItems[0].transform.scale[1] = 1.0f;
    transformItems[0].transform.scale[2] = 1.0f;
    transformItems[1].handle = batchB.Value();
    transformItems[1].transform.position[0] = 4.0f;
    transformItems[1].transform.position[1] = 5.0f;
    transformItems[1].transform.position[2] = 6.0f;
    transformItems[1].transform.scale[0] = 1.0f;
    transformItems[1].transform.scale[1] = 1.0f;
    transformItems[1].transform.scale[2] = 1.0f;
    ASSERT_TRUE(session
                    .BatchSetTransforms(std::span<
                        const EngineAgentBatchTransformItem>(
                        transformItems))
                    .ok());
    auto transformA = session.EntityTransform(batchA);
    ASSERT_TRUE(transformA.ok());
    EXPECT_FLOAT_EQ(transformA.value().position[0], 1.0f);
    EXPECT_FLOAT_EQ(transformA.value().position[2], 3.0f);

    std::array<EngineAgentBatchPropertyItem, 2> propItems{};
    propItems[0].handle = batchA.Value();
    std::strcpy(propItems[0].key, "hp");
    std::strcpy(propItems[0].value, "100");
    propItems[1].handle = batchB.Value();
    std::strcpy(propItems[1].key, "hp");
    std::strcpy(propItems[1].value, "200");
    ASSERT_TRUE(session
                    .BatchSetProperties(std::span<
                        const EngineAgentBatchPropertyItem>(propItems))
                    .ok());
    auto propA = session.EntityProperty(batchA, "hp");
    ASSERT_TRUE(propA.ok());
    EXPECT_EQ(propA.value(), "100");
    char propBuffer[64]{};
    ASSERT_TRUE(session
                    .EntityPropertyInto(
                        batchA, "hp",
                        std::span<char>(propBuffer, sizeof(propBuffer)))
                    .ok());
    EXPECT_STREQ(propBuffer, "100");
    char tinyProp[2]{};
    auto tinyPropStatus = session.EntityPropertyInto(
        batchA, "hp", std::span<char>(tinyProp, sizeof(tinyProp)));
    EXPECT_FALSE(tinyPropStatus.ok());
    EXPECT_EQ(tinyPropStatus.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    char abiTinyProp[2]{};
    EXPECT_EQ(EngineAgent_GetEntityProperty(session.Native(), batchA.Raw(),
                                            "hp", abiTinyProp,
                                            sizeof(abiTinyProp)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    const std::array<EntityHandle, 2> batchHandles{batchA, batchB};
    ASSERT_TRUE(session
                    .BatchAlignEntities(
                        std::span<const EntityHandle>(batchHandles), 0,
                        7.0f)
                    .ok());
    transformA = session.EntityTransform(batchA);
    ASSERT_TRUE(transformA.ok());
    EXPECT_FLOAT_EQ(transformA.value().position[0], 7.0f);
    ASSERT_TRUE(session
                    .BatchScatterEntities(
                        std::span<const EntityHandle>(batchHandles),
                        std::array<float, 3>{0.0f, 0.0f, 0.0f},
                        std::array<float, 3>{2.0f, 3.0f, 4.0f}, 2)
                    .ok());
    transformA = session.EntityTransform(batchA);
    ASSERT_TRUE(transformA.ok());
    for (int axis = 0; axis < 3; ++axis)
        EXPECT_TRUE(std::isfinite(transformA.value().position[axis]));
    std::vector<EntityHandle> tooManyHandles(100001u);
    EXPECT_EQ(session
                  .BatchAlignEntities(
                      std::span<const EntityHandle>(tooManyHandles), 0, 0.0f)
                  .code(),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    ASSERT_TRUE(session.PiePlay().ok());
    std::array<EngineAgentInputEventDesc, 1> inputEvents{};
    inputEvents[0].code = 1;
    inputEvents[0].value = 1.0f;
    inputEvents[0].device = 0;
    inputEvents[0].action = 0;
    ASSERT_TRUE(session
                    .PieInjectInput(std::span<const EngineAgentInputEventDesc>(
                        inputEvents))
                    .ok());
    auto pie = session.PieInfo();
    ASSERT_TRUE(pie.ok());
    EXPECT_EQ(pie.value().state, 1);
    EXPECT_EQ(pie.value().input_pending, 1u);
    ASSERT_TRUE(session.PieStop().ok());
    std::vector<EngineAgentInputEventDesc> tooManyEvents(4097u);
    EXPECT_EQ(session
                  .PieInjectInput(std::span<const EngineAgentInputEventDesc>(
                      tooManyEvents))
                  .code(),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_TRUE(session.ClearDiffSummary().ok());
    auto diff = session.DiffInfo();
    ASSERT_TRUE(diff.ok());

    // BranchScope: nested RAII rollback, explicit commit/rollback, preemption
    // failure.
    auto setHp = [&](const char* value) {
        std::array<EngineAgentBatchPropertyItem, 1> item{};
        item[0].handle = batchA.Value();
        std::strcpy(item[0].key, "hp");
        std::strncpy(item[0].value, value, sizeof(item[0].value) - 1u);
        return session.BatchSetProperties(
            std::span<const EngineAgentBatchPropertyItem>(item));
    };
    {
        auto outerResult = session.Branch();
        ASSERT_TRUE(outerResult.ok());
        BranchScope outer = std::move(outerResult.value());
        EXPECT_TRUE(outer.Active());
        ASSERT_TRUE(setHp("outer").ok());
        {
            auto innerResult = session.Branch();
            ASSERT_TRUE(innerResult.ok());
            BranchScope inner = std::move(innerResult.value());
            ASSERT_TRUE(setHp("inner").ok());
            auto innerValue = session.EntityProperty(batchA, "hp");
            ASSERT_TRUE(innerValue.ok());
            EXPECT_EQ(innerValue.value(), "inner");
        }
        auto afterInnerRollback = session.EntityProperty(batchA, "hp");
        ASSERT_TRUE(afterInnerRollback.ok());
        EXPECT_EQ(afterInnerRollback.value(), "outer");
        ASSERT_TRUE(outer.Commit().ok());
        EXPECT_FALSE(outer.Active());
        EXPECT_EQ(outer.Commit().code(), ENGINE_AGENT_ERR_INVALID_STATE);
    }
    auto committedProperty = session.EntityProperty(batchA, "hp");
    ASSERT_TRUE(committedProperty.ok());
    EXPECT_EQ(committedProperty.value(), "outer");
    {
        auto scopeResult = session.Branch();
        ASSERT_TRUE(scopeResult.ok());
        BranchScope scope = std::move(scopeResult.value());
        ASSERT_TRUE(setHp("rolled-back").ok());
        ASSERT_TRUE(scope.Rollback().ok());
        EXPECT_FALSE(scope.Active());
        EXPECT_EQ(scope.Rollback().code(), ENGINE_AGENT_ERR_INVALID_STATE);
    }
    auto rolledBackProperty = session.EntityProperty(batchA, "hp");
    ASSERT_TRUE(rolledBackProperty.ok());
    EXPECT_EQ(rolledBackProperty.value(), "outer");

    ASSERT_TRUE(session.NotifyHumanInput().ok());
    auto preemptedResult = session.Branch();
    EXPECT_FALSE(preemptedResult.ok());
    EXPECT_EQ(preemptedResult.code(), ENGINE_AGENT_ERR_PREEMPTED);
    BranchScope directScope(session.Native());
    EXPECT_FALSE(directScope.Active());
    EXPECT_EQ(directScope.Error().code(), ENGINE_AGENT_ERR_PREEMPTED);
    auto preempted = session.IsPreempted();
    ASSERT_TRUE(preempted.ok());
    EXPECT_TRUE(preempted.value());
    auto blocked = session.CreateEntity("Blocked");
    EXPECT_FALSE(blocked.ok());
    EXPECT_EQ(blocked.code(), ENGINE_AGENT_ERR_PREEMPTED);
    ASSERT_TRUE(session.ClearPreemption().ok());
    preempted = session.IsPreempted();
    ASSERT_TRUE(preempted.ok());
    EXPECT_FALSE(preempted.value());
    EXPECT_TRUE(session.IsEntityHandleValid(hero).ok());

    fs::remove_all(root, ec);
}

TEST(EngineAgentOracleCAbi, SpatialAndHealthMatchCoreAndFailClosed) {
    auto vec = [](float x, float y, float z) {
        return EngineAgentVec3{x, y, z};
    };
    auto box = [&](float ax, float ay, float az, float bx, float by,
                   float bz) {
        return EngineAgentAabb{vec(ax, ay, az), vec(bx, by, bz)};
    };

    EXPECT_EQ(ENGINE_AGENT_RELATIVE_DISJOINT,
              static_cast<int>(AgentRelativeRelation::Disjoint));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_INSIDE,
              static_cast<int>(AgentRelativeRelation::Inside));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_OVERLAPPING,
              static_cast<int>(AgentRelativeRelation::Overlapping));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_ABOVE,
              static_cast<int>(AgentRelativeRelation::Above));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_BELOW,
              static_cast<int>(AgentRelativeRelation::Below));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_LEFT,
              static_cast<int>(AgentRelativeRelation::Left));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_RIGHT,
              static_cast<int>(AgentRelativeRelation::Right));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_IN_FRONT,
              static_cast<int>(AgentRelativeRelation::InFront));
    EXPECT_EQ(ENGINE_AGENT_RELATIVE_BEHIND,
              static_cast<int>(AgentRelativeRelation::Behind));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_SEVERITY_INFO,
              static_cast<int>(AgentHealthSeverity::Info));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_SEVERITY_WARNING,
              static_cast<int>(AgentHealthSeverity::Warning));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_SEVERITY_ERROR,
              static_cast<int>(AgentHealthSeverity::Error));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_MISSING_ASSET_GUID,
              static_cast<int>(AgentHealthIssueCode::MissingAssetGuid));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_BROKEN_ASSET_REFERENCE,
              static_cast<int>(AgentHealthIssueCode::BrokenAssetReference));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_ZERO_WEIGHT_VERTEX,
              static_cast<int>(AgentHealthIssueCode::ZeroWeightVertex));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_NON_NORMALIZED_WEIGHT,
              static_cast<int>(AgentHealthIssueCode::NonNormalizedWeight));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_UV_OVERLAP,
              static_cast<int>(AgentHealthIssueCode::UvOverlap));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_UV_STRETCH,
              static_cast<int>(AgentHealthIssueCode::UvStretch));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_FLIPPED_NORMAL,
              static_cast<int>(AgentHealthIssueCode::FlippedNormal));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_NON_MANIFOLD_EDGE,
              static_cast<int>(AgentHealthIssueCode::NonManifoldEdge));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_SHADER_COMPILE_ERROR,
              static_cast<int>(AgentHealthIssueCode::ShaderCompileError));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_LARGE_SCALE,
              static_cast<int>(AgentHealthIssueCode::LargeScale));
    EXPECT_EQ(ENGINE_AGENT_HEALTH_ISSUE_INVALID_SCALE,
              static_cast<int>(AgentHealthIssueCode::InvalidScale));

    // ── Spatial: raycast ────────────────────────────────────────────────
    const EngineAgentVec3 origin = vec(-5.0f, 0.0f, 0.0f);
    const EngineAgentVec3 direction = vec(1.0f, 0.0f, 0.0f);
    std::array<EngineAgentSpatialEntity, 3> rayEntities{};
    rayEntities[0].id = 10;
    rayEntities[0].bounds = box(-0.5f, -1, -1, 0.5f, 1, 1);
    rayEntities[1].id = 5;
    rayEntities[1].bounds = box(-2, -1, -1, -1.5f, 1, 1);
    rayEntities[2].id = 7;
    rayEntities[2].bounds = box(-2, 5, -1, 2, 6, 1);

    uint32_t count = 999;
    ASSERT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, rayEntities.data(), 3, 100.0f,
                  nullptr, 0, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 2u);
    std::array<EngineAgentRaycastHit, 2> hits{};
    hits[0].id = 777;
    uint32_t smallCount = 55;
    EXPECT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, rayEntities.data(), 3, 100.0f,
                  hits.data(), 1, &smallCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(smallCount, 55u);
    EXPECT_EQ(hits[0].id, 777u);
    ASSERT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, rayEntities.data(), 3, 100.0f,
                  hits.data(), 2, &count),
              ENGINE_AGENT_OK);
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(hits[0].id, 5u);
    EXPECT_FLOAT_EQ(hits[0].distance, 3.0f);
    EXPECT_EQ(hits[1].id, 10u);
    EXPECT_FLOAT_EQ(hits[1].distance, 4.5f);
    EXPECT_FLOAT_EQ(hits[1].point.x, -0.5f);
    EXPECT_FLOAT_EQ(hits[1].normal.x, -1.0f);
    EXPECT_EQ(hits[1].reserved, 0u);

    std::array<EngineAgentSpatialEntity, 4> duplicateEntities{};
    for (size_t i = 0; i < 3; ++i) duplicateEntities[i] = rayEntities[i];
    duplicateEntities[3] = rayEntities[0];
    count = 55;
    hits[0].id = 777;
    EXPECT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, duplicateEntities.data(), 4, 100.0f,
                  hits.data(), 2, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(count, 55u);
    EXPECT_EQ(hits[0].id, 777u);
    EXPECT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, rayEntities.data(), 100001u, 100.0f,
                  nullptr, 0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SpatialRaycast(
                  &origin, &direction, rayEntities.data(), 3, 100.0f,
                  nullptr, 1, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // ── Spatial: overlaps / penetrations ───────────────────────────────
    std::array<EngineAgentSpatialEntity, 3> overlapEntities{};
    overlapEntities[0].id = 1;
    overlapEntities[0].bounds = box(0, 0, 0, 2, 2, 2);
    overlapEntities[1].id = 2;
    overlapEntities[1].bounds = box(1, 1, 1, 3, 3, 3);
    overlapEntities[2].id = 3;
    overlapEntities[2].bounds = box(5, 5, 5, 6, 6, 6);

    ASSERT_EQ(EngineAgent_SpatialFindAabbOverlaps(
                  overlapEntities.data(), 3, nullptr, 0, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 1u);
    std::array<EngineAgentAabbPair, 1> pairs{};
    pairs[0].a = 99;
    ASSERT_EQ(EngineAgent_SpatialFindAabbOverlaps(
                  overlapEntities.data(), 3, pairs.data(), 1, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(pairs[0].a, 1u);
    EXPECT_EQ(pairs[0].b, 2u);
    smallCount = 77;
    EXPECT_EQ(EngineAgent_SpatialFindAabbOverlaps(
                  overlapEntities.data(), 3, pairs.data(), 0, &smallCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(smallCount, 77u);
    EXPECT_EQ(EngineAgent_SpatialFindAabbOverlaps(
                  overlapEntities.data(), 1025u, nullptr, 0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(EngineAgent_SpatialFindAabbPenetrations(
                  overlapEntities.data(), 3, nullptr, 0, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 1u);
    std::array<EngineAgentAabbPenetration, 1> penetrations{};
    ASSERT_EQ(EngineAgent_SpatialFindAabbPenetrations(
                  overlapEntities.data(), 3, penetrations.data(), 1, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(penetrations[0].a, 1u);
    EXPECT_EQ(penetrations[0].b, 2u);
    EXPECT_FLOAT_EQ(penetrations[0].depth, 1.0f);
    EXPECT_FLOAT_EQ(penetrations[0].normal.x, 1.0f);

    // ── Spatial: support / floating ─────────────────────────────────────
    std::array<EngineAgentSpatialEntity, 4> supportEntities{};
    supportEntities[0].id = 1;
    supportEntities[0].bounds = box(0, 0, 0, 1, 1, 1);
    supportEntities[1].id = 2;
    supportEntities[1].bounds = box(3, 2, 0, 4, 3, 1);
    supportEntities[2].id = 3;
    supportEntities[2].bounds = box(0.5f, 1, 0, 1.5f, 2, 1);
    supportEntities[3].id = 4;
    supportEntities[3].bounds = box(2, 2, 0, 3, 3, 1);
    ASSERT_EQ(EngineAgent_SpatialFindFloatingEntities(
                  supportEntities.data(), 4, 0.0f, 0.01f, nullptr, 0,
                  &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 2u);
    std::array<uint64_t, 2> floating{};
    ASSERT_EQ(EngineAgent_SpatialFindFloatingEntities(
                  supportEntities.data(), 4, 0.0f, 0.01f, floating.data(), 2,
                  &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(floating[0], 2u);
    EXPECT_EQ(floating[1], 4u);
    EXPECT_EQ(EngineAgent_SpatialFindFloatingEntities(
                  supportEntities.data(), 4, 0.0f, -1.0f, nullptr, 0,
                  &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    int32_t supported = 123;
    const EngineAgentAabb unsupportedBox = supportEntities[1].bounds;
    ASSERT_EQ(EngineAgent_SpatialIsSupported(
                  &unsupportedBox, 2, supportEntities.data(), 4, 0.0f,
                  0.01f, &supported),
              ENGINE_AGENT_OK);
    EXPECT_EQ(supported, 0);
    const EngineAgentAabb supportedBox = supportEntities[2].bounds;
    ASSERT_EQ(EngineAgent_SpatialIsSupported(
                  &supportedBox, 3, supportEntities.data(), 4, 0.0f, 0.01f,
                  &supported),
              ENGINE_AGENT_OK);
    EXPECT_EQ(supported, 1);
    supported = 123;
    EXPECT_EQ(EngineAgent_SpatialIsSupported(
                  &supportedBox, 3, supportEntities.data(), 4, 0.0f, -1.0f,
                  &supported),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(supported, 123);

    // ── Spatial: relative classification ────────────────────────────────
    uint8_t relation = 255;
    const EngineAgentAabb insideRef = box(0, 0, 0, 10, 10, 10);
    const EngineAgentAabb insideSub = box(2, 2, 2, 4, 4, 4);
    const EngineAgentVec3 forwardZ = vec(0, 0, 1);
    ASSERT_EQ(EngineAgent_SpatialClassifyRelation(
                  &insideSub, &insideRef, &forwardZ, &relation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(relation, ENGINE_AGENT_RELATIVE_INSIDE);
    const EngineAgentAabb boxA = box(0, 0, 0, 2, 2, 2);
    const EngineAgentAabb boxB = box(1, 1, 1, 3, 3, 3);
    ASSERT_EQ(EngineAgent_SpatialClassifyRelation(
                  &boxA, &boxB, &forwardZ, &relation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(relation, ENGINE_AGENT_RELATIVE_OVERLAPPING);
    const EngineAgentAabb rightBox = box(5, 0, 0, 6, 1, 1);
    const EngineAgentAabb unitBox = box(0, 0, 0, 1, 1, 1);
    const EngineAgentVec3 forwardX = vec(1, 0, 0);
    ASSERT_EQ(EngineAgent_SpatialClassifyRelation(
                  &rightBox, &unitBox, &forwardX, &relation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(relation, ENGINE_AGENT_RELATIVE_IN_FRONT);
    ASSERT_EQ(EngineAgent_SpatialClassifyRelation(
                  &rightBox, &unitBox, &forwardZ, &relation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(relation, ENGINE_AGENT_RELATIVE_RIGHT);
    const EngineAgentAabb aboveBox = box(0, 5, 0, 1, 6, 1);
    ASSERT_EQ(EngineAgent_SpatialClassifyRelation(
                  &aboveBox, &unitBox, &forwardZ, &relation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(relation, ENGINE_AGENT_RELATIVE_ABOVE);
    const EngineAgentAabb invertedPoint =
        box(1, 1, 1, 0, 0, 0);
    relation = 77;
    EXPECT_EQ(EngineAgent_SpatialClassifyRelation(
                  &invertedPoint, &unitBox, &forwardZ, &relation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(relation, 77);

    // ── Spatial: frustum ────────────────────────────────────────────────
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0,
                                0, 0, 1, 0, 0, 0, 0, 1};
    std::array<EngineAgentSpatialEntity, 3> frustumEntities{};
    frustumEntities[0].id = 7;
    frustumEntities[0].bounds = box(-0.2f, -0.2f, -0.2f, 0.2f, 0.2f, 0.2f);
    frustumEntities[1].id = 3;
    frustumEntities[1].bounds = box(-0.8f, -0.8f, -0.8f, -0.4f, -0.4f, -0.4f);
    frustumEntities[2].id = 9;
    frustumEntities[2].bounds = box(4, 4, 4, 5, 5, 5);
    ASSERT_EQ(EngineAgent_SpatialFindAabbsInFrustum(
                  frustumEntities.data(), 3, identity, nullptr, 0, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 2u);
    std::array<uint64_t, 2> visible{};
    ASSERT_EQ(EngineAgent_SpatialFindAabbsInFrustum(
                  frustumEntities.data(), 3, identity, visible.data(), 2,
                  &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(visible[0], 3u);
    EXPECT_EQ(visible[1], 7u);
    float nanMatrix[16] = {0};
    nanMatrix[0] = std::numeric_limits<float>::quiet_NaN();
    count = 33;
    EXPECT_EQ(EngineAgent_SpatialFindAabbsInFrustum(
                  frustumEntities.data(), 3, nanMatrix, visible.data(), 2,
                  &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(count, 33u);

    // ── Spatial: occlusion ──────────────────────────────────────────────
    const EngineAgentVec3 observer = vec(-10.0f, 0.0f, 0.0f);
    const EngineAgentAabb target = box(4, -1, -1, 6, 1, 1);
    std::array<EngineAgentSpatialEntity, 2> occluders{};
    occluders[0].id = 4;
    occluders[0].bounds = box(0, -1, -1, 1, 1, 1);
    occluders[1].id = 2;
    occluders[1].bounds = box(-9, -0.5f, -0.5f, -8.5f, 0.5f, 0.5f);
    EngineAgentSpatialOcclusion occlusion{};
    ASSERT_EQ(EngineAgent_SpatialQueryOcclusion(
                  &observer, &target, occluders.data(), 2, &occlusion),
              ENGINE_AGENT_OK);
    EXPECT_EQ(occlusion.struct_size, sizeof(EngineAgentSpatialOcclusion));
    EXPECT_EQ(occlusion.occluded, 1u);
    EXPECT_EQ(occlusion.occluder_id, 2u);
    EXPECT_GT(occlusion.distance, 0.0f);
    std::array<EngineAgentSpatialEntity, 1> behindTarget{};
    behindTarget[0].id = 6;
    behindTarget[0].bounds = box(8, -1, -1, 9, 1, 1);
    occlusion.occluded = 7;
    occlusion.occluder_id = 88;
    occlusion.distance = -3.0f;
    ASSERT_EQ(EngineAgent_SpatialQueryOcclusion(
                  &observer, &target, behindTarget.data(), 1, &occlusion),
              ENGINE_AGENT_OK);
    EXPECT_EQ(occlusion.occluded, 0u);
    EXPECT_EQ(occlusion.occluder_id, 0u);
    EXPECT_FLOAT_EQ(occlusion.distance, 0.0f);
    const EngineAgentVec3 nanObserver =
        vec(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    occlusion.occluded = 7;
    occlusion.occluder_id = 88;
    occlusion.distance = -3.0f;
    EXPECT_EQ(EngineAgent_SpatialQueryOcclusion(
                  &nanObserver, &target, occluders.data(), 2, &occlusion),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(occlusion.occluded, 7u);
    EXPECT_EQ(occlusion.occluder_id, 88u);
    EXPECT_FLOAT_EQ(occlusion.distance, -3.0f);

    // ── Health oracle ───────────────────────────────────────────────────
    EngineAgentHealthEntity clean{};
    clean.entity_id = 5;
    std::strcpy(clean.name, "Clean");
    clean.scale[0] = clean.scale[1] = clean.scale[2] = 1.0f;
    clean.uv_max_stretch = 1.0f;
    count = 77;
    ASSERT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, nullptr, 0, 0.001f, 100.0f, 3.0f, nullptr, 0,
                  &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 0u);
    count = 77;
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, nullptr, 0, 0.001f, 100.0f, 3.0f, nullptr, 1,
                  &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(count, 77u);

    EngineAgentHealthEntity broken{};
    broken.entity_id = 2;
    std::strcpy(broken.name, "Broken");
    broken.scale[0] = std::numeric_limits<float>::quiet_NaN();
    broken.scale[1] = broken.scale[2] = 1.0f;
    broken.missing_asset_refs = 2;
    broken.broken_asset_refs = 1;
    broken.zero_weight_vertices = 3;
    broken.non_normalized_weight_vertices = 4;
    broken.uv_overlap_count = 5;
    broken.uv_max_stretch = 6.0f;
    broken.flipped_normals = 7;
    broken.non_manifold_edges = 8;
    EngineAgentHealthEntity huge{};
    huge.entity_id = 9;
    std::strcpy(huge.name, "Huge");
    huge.scale[0] = 1000.0f;
    huge.scale[1] = huge.scale[2] = 1.0f;
    huge.uv_max_stretch = 1.0f;
    EngineAgentHealthEntity tiny{};
    tiny.entity_id = 10;
    std::strcpy(tiny.name, "Tiny");
    tiny.scale[0] = 0.0001f;
    tiny.scale[1] = tiny.scale[2] = 1.0f;
    tiny.uv_max_stretch = 1.0f;
    std::array<EngineAgentHealthEntity, 4> healthEntities{
        clean, broken, huge, tiny};
    std::array<EngineAgentHealthShaderError, 2> shaderErrors{};
    shaderErrors[0].node_id = 7;
    std::strcpy(shaderErrors[0].message, "undeclared identifier");
    shaderErrors[1].node_id = 3;
    std::strcpy(shaderErrors[1].message, "type mismatch");

    ASSERT_EQ(EngineAgent_HealthCollectIssues(
                  healthEntities.data(), 4, shaderErrors.data(), 2, 0.001f,
                  100.0f, 3.0f, nullptr, 0, &count),
              ENGINE_AGENT_OK);
    EXPECT_EQ(count, 13u);
    std::array<EngineAgentHealthIssueDesc, 13> issues{};
    issues[0].entity_id = 777;
    smallCount = 88;
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  healthEntities.data(), 4, shaderErrors.data(), 2, 0.001f,
                  100.0f, 3.0f, issues.data(), 1, &smallCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(smallCount, 88u);
    EXPECT_EQ(issues[0].entity_id, 777u);
    ASSERT_EQ(EngineAgent_HealthCollectIssues(
                  healthEntities.data(), 4, shaderErrors.data(), 2, 0.001f,
                  100.0f, 3.0f, issues.data(), 13, &count),
              ENGINE_AGENT_OK);
    ASSERT_EQ(count, 13u);
    auto findIssue = [&issues](uint64_t entityId,
                               EngineAgentHealthIssueDesc* out) {
        for (EngineAgentHealthIssueDesc& issue : issues) {
            if (issue.entity_id == entityId &&
                (out == nullptr || issue.code == out->code)) {
                if (out != nullptr) *out = issue;
                return &issue;
            }
        }
        return static_cast<EngineAgentHealthIssueDesc*>(nullptr);
    };
    EngineAgentHealthIssueDesc probe{};
    probe.code = ENGINE_AGENT_HEALTH_ISSUE_INVALID_SCALE;
    ASSERT_NE(findIssue(2, &probe), nullptr);
    EXPECT_EQ(probe.severity, ENGINE_AGENT_HEALTH_SEVERITY_ERROR);
    EXPECT_STREQ(probe.subject, "scale");
    EXPECT_STREQ(probe.suggested_action_id, "reset_entity_scale");
    probe.code = ENGINE_AGENT_HEALTH_ISSUE_MISSING_ASSET_GUID;
    ASSERT_NE(findIssue(2, &probe), nullptr);
    EXPECT_EQ(probe.severity, ENGINE_AGENT_HEALTH_SEVERITY_WARNING);
    EXPECT_STREQ(probe.suggested_action_id, "relink_missing_assets");
    EXPECT_NE(std::string(probe.detail).find("2"), std::string::npos);
    probe.code = ENGINE_AGENT_HEALTH_ISSUE_SHADER_COMPILE_ERROR;
    ASSERT_NE(findIssue(0, &probe), nullptr);
    EXPECT_STREQ(probe.detail, "type mismatch");
    EXPECT_STREQ(probe.suggested_action_id, "fix_shader_compile_error");
    auto compareIssue = [](const EngineAgentHealthIssueDesc& left,
                           const EngineAgentHealthIssueDesc& right) {
        if (left.entity_id != right.entity_id)
            return left.entity_id < right.entity_id;
        if (left.code != right.code) return left.code < right.code;
        const int subjectCmp = std::strcmp(left.subject, right.subject);
        if (subjectCmp != 0) return subjectCmp < 0;
        return std::strcmp(left.detail, right.detail) < 0;
    };
    for (size_t i = 1; i < issues.size(); ++i)
        EXPECT_TRUE(compareIssue(issues[i - 1], issues[i]));

    // Health invalid inputs all fail closed with untouched outputs.
    std::array<EngineAgentHealthEntity, 2> duplicateHealth{clean, clean};
    count = 31;
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  duplicateHealth.data(), 2, nullptr, 0, 0.001f, 100.0f,
                  3.0f, nullptr, 0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(count, 31u);
    EngineAgentHealthEntity unterminated = clean;
    std::memset(unterminated.name, 'A', sizeof(unterminated.name));
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &unterminated, 1, nullptr, 0, 0.001f, 100.0f, 3.0f, nullptr,
                  0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, nullptr, 0, 0.0f, 100.0f, 3.0f, nullptr, 0,
                  &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentHealthShaderError emptyMessage{};
    emptyMessage.node_id = 1;
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, &emptyMessage, 1, 0.001f, 100.0f, 3.0f, nullptr,
                  0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentHealthShaderError unterminatedMessage = emptyMessage;
    unterminatedMessage.node_id = 1;
    std::memset(unterminatedMessage.message, 'B',
                sizeof(unterminatedMessage.message));
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, &unterminatedMessage, 1, 0.001f, 100.0f, 3.0f,
                  nullptr, 0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentHealthShaderError negativeNode{};
    negativeNode.node_id = -1;
    std::strcpy(negativeNode.message, "bad");
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, &negativeNode, 1, 0.001f, 100.0f, 3.0f, nullptr,
                  0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 100001u, nullptr, 0, 0.001f, 100.0f, 3.0f, nullptr,
                  0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_HealthCollectIssues(
                  &clean, 1, shaderErrors.data(), 100001u, 0.001f, 100.0f,
                  3.0f, nullptr, 0, &count),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
}

TEST(EngineAgentCpp20SdkOracles, SpatialAndHealthWrappersRoundTrip) {
    namespace sdk = engine_agent::sdk;
    const sdk::Vec3 origin{-5.0f, 0.0f, 0.0f};
    const sdk::Vec3 direction{1.0f, 0.0f, 0.0f};
    std::array<sdk::SpatialEntity, 3> entities{{
        {10u, sdk::Aabb{{-0.5f, -1, -1}, {0.5f, 1, 1}}},
        {5u, sdk::Aabb{{-2, -1, -1}, {-1.5f, 1, 1}}},
        {7u, sdk::Aabb{{-2, 5, -1}, {2, 6, 1}}},
    }};
    auto hits = sdk::SpatialOracle::Raycast(origin, direction, entities,
                                            100.0f);
    ASSERT_TRUE(hits.ok()) << hits.message();
    ASSERT_EQ(hits.value().size(), 2u);
    EXPECT_EQ(hits.value()[0].id, 5u);
    EXPECT_FLOAT_EQ(hits.value()[0].distance, 3.0f);
    EXPECT_EQ(hits.value()[1].id, 10u);
    EXPECT_FLOAT_EQ(hits.value()[1].point.x, -0.5f);
    EXPECT_FLOAT_EQ(hits.value()[1].normal.x, -1.0f);

    std::array<sdk::SpatialEntity, 3> overlaps{{
        {1u, sdk::Aabb{{0, 0, 0}, {2, 2, 2}}},
        {2u, sdk::Aabb{{1, 1, 1}, {3, 3, 3}}},
        {3u, sdk::Aabb{{5, 5, 5}, {6, 6, 6}}},
    }};
    auto pairs = sdk::SpatialOracle::FindAabbOverlaps(overlaps);
    ASSERT_TRUE(pairs.ok());
    ASSERT_EQ(pairs.value().size(), 1u);
    EXPECT_EQ(pairs.value()[0].a, 1u);
    EXPECT_EQ(pairs.value()[0].b, 2u);
    auto penetrations = sdk::SpatialOracle::FindAabbPenetrations(overlaps);
    ASSERT_TRUE(penetrations.ok());
    ASSERT_EQ(penetrations.value().size(), 1u);
    EXPECT_FLOAT_EQ(penetrations.value()[0].depth, 1.0f);
    EXPECT_FLOAT_EQ(penetrations.value()[0].normal.x, 1.0f);

    std::array<sdk::SpatialEntity, 4> support{{
        {1u, sdk::Aabb{{0, 0, 0}, {1, 1, 1}}},
        {2u, sdk::Aabb{{3, 2, 0}, {4, 3, 1}}},
        {3u, sdk::Aabb{{0.5f, 1, 0}, {1.5f, 2, 1}}},
        {4u, sdk::Aabb{{2, 2, 0}, {3, 3, 1}}},
    }};
    auto floating = sdk::SpatialOracle::FindFloatingEntities(
        support, 0.0f, 0.01f);
    ASSERT_TRUE(floating.ok());
    ASSERT_EQ(floating.value().size(), 2u);
    EXPECT_EQ(floating.value()[0], 2u);
    EXPECT_EQ(floating.value()[1], 4u);
    auto supported = sdk::SpatialOracle::IsSupported(
        support[1].bounds, 2u, support, 0.0f, 0.01f);
    ASSERT_TRUE(supported.ok());
    EXPECT_FALSE(supported.value());
    auto invalidSupported = sdk::SpatialOracle::IsSupported(
        support[1].bounds, 2u, support, 0.0f, -1.0f);
    EXPECT_FALSE(invalidSupported.ok());
    EXPECT_EQ(invalidSupported.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    auto relation = sdk::SpatialOracle::ClassifyRelation(
        sdk::Aabb{{2, 2, 2}, {4, 4, 4}},
        sdk::Aabb{{0, 0, 0}, {10, 10, 10}}, sdk::Vec3{0, 0, 1});
    ASSERT_TRUE(relation.ok());
    EXPECT_EQ(relation.value(), sdk::RelativeRelation::Inside);
    const std::array<float, 16> identity = {1, 0, 0, 0, 0, 1, 0, 0,
                                            0, 0, 1, 0, 0, 0, 0, 1};
    std::array<sdk::SpatialEntity, 2> frustumEntities{{
        {7u, sdk::Aabb{{-0.2f, -0.2f, -0.2f}, {0.2f, 0.2f, 0.2f}}},
        {3u, sdk::Aabb{{-0.8f, -0.8f, -0.8f}, {-0.4f, -0.4f, -0.4f}}},
    }};
    auto visible = sdk::SpatialOracle::FindAabbsInFrustum(frustumEntities,
                                                          identity);
    ASSERT_TRUE(visible.ok());
    ASSERT_EQ(visible.value().size(), 2u);
    EXPECT_EQ(visible.value()[0], 3u);
    EXPECT_EQ(visible.value()[1], 7u);

    std::array<sdk::SpatialEntity, 2> occluders{{
        {4u, sdk::Aabb{{0, -1, -1}, {1, 1, 1}}},
        {2u, sdk::Aabb{{-9, -0.5f, -0.5f}, {-8.5f, 0.5f, 0.5f}}},
    }};
    auto occlusion = sdk::SpatialOracle::QueryOcclusion(
        sdk::Vec3{-10.0f, 0.0f, 0.0f},
        sdk::Aabb{{4, -1, -1}, {6, 1, 1}}, occluders);
    ASSERT_TRUE(occlusion.ok());
    EXPECT_TRUE(occlusion.value().occluded);
    EXPECT_EQ(occlusion.value().occluderId, 2u);

    sdk::HealthEntity broken;
    broken.entityId = 2;
    broken.name = "Broken";
    broken.scale = sdk::Vec3{std::numeric_limits<float>::quiet_NaN(), 1, 1};
    broken.missingAssetRefs = 2;
    broken.uvMaxStretch = 6.0f;
    sdk::HealthEntity clean;
    clean.entityId = 5;
    clean.name = "Clean";
    std::array<sdk::HealthEntity, 2> healthEntities{clean, broken};
    std::array<sdk::HealthShaderError, 1> shaderErrors{{
        {7, "undeclared identifier"},
    }};
    auto issues = sdk::HealthOracle::CollectIssues(healthEntities,
                                                   shaderErrors);
    ASSERT_TRUE(issues.ok()) << issues.message();
    ASSERT_EQ(issues.value().size(), 4u);
    EXPECT_EQ(issues.value()[0].entityId, 0u);
    EXPECT_EQ(issues.value()[0].code, sdk::HealthIssueCode::ShaderCompileError);
    EXPECT_EQ(issues.value()[1].entityId, 2u);
    EXPECT_EQ(issues.value()[1].severity, sdk::HealthSeverity::Warning);
    EXPECT_EQ(issues.value()[1].code, sdk::HealthIssueCode::MissingAssetGuid);
    EXPECT_EQ(issues.value()[1].suggestedActionId, "relink_missing_assets");
    EXPECT_EQ(issues.value()[3].code, sdk::HealthIssueCode::InvalidScale);
    EXPECT_EQ(issues.value()[3].severity, sdk::HealthSeverity::Error);
    EXPECT_EQ(issues.value()[3].suggestedActionId, "reset_entity_scale");
    sdk::HealthShaderError emptyMessage{1, ""};
    auto invalidHealth =
        sdk::HealthOracle::CollectIssues(healthEntities,
                                         std::span<const sdk::HealthShaderError>(
                                             &emptyMessage, 1));
    EXPECT_FALSE(invalidHealth.ok());
    EXPECT_EQ(invalidHealth.code(), ENGINE_AGENT_ERR_INVALID_ARGUMENT);
}

TEST(EngineAgentFrameObserverCAbi, ZeroCopyObservationAndFailClosed) {
    constexpr uint32_t W = 8;
    constexpr uint32_t H = 6;
    std::vector<uint8_t> color(W * H * 4);
    for (size_t i = 0; i < color.size(); ++i)
        color[i] = static_cast<uint8_t>((i * 7u + 3u) % 251u);
    std::vector<float> depth(W * H);
    for (size_t i = 0; i < depth.size(); ++i)
        depth[i] = static_cast<float>(i) * 0.5f;
    std::vector<uint32_t> objectId(W * H);
    for (size_t i = 0; i < objectId.size(); ++i)
        objectId[i] = static_cast<uint32_t>(i + 100);
    std::vector<float> normal(W * H * 3);
    for (size_t i = 0; i < normal.size(); ++i)
        normal[i] = static_cast<float>(i) * 0.25f;
    std::vector<float> velocity(W * H * 2);
    for (size_t i = 0; i < velocity.size(); ++i)
        velocity[i] = static_cast<float>(i) * 0.125f;

    auto address = [](const void* pointer) {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pointer));
    };
    EngineAgentFrameSource source{};
    source.frame_id = 5;
    source.width = W;
    source.height = H;
    source.color = {address(color.data()), W, H, 0};
    source.depth = {address(depth.data()), W, H, 0};
    source.object_id = {address(objectId.data()), W, H, 0};
    source.normal = {address(normal.data()), W, H, 0};
    source.velocity = {address(velocity.data()), W, H, 0};

    EngineAgentFrameObserverHandle observer =
        EngineAgent_CreateFrameObserver();
    ASSERT_NE(observer, nullptr);
    uint64_t observed = 0;
    ASSERT_EQ(EngineAgent_GetFrameObserverCount(observer, &observed),
              ENGINE_AGENT_OK);
    EXPECT_EQ(observed, 0u);
    EXPECT_EQ(EngineAgent_GetFrameObserverCount(observer, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgentFrameObservation observation{};
    observation.frame_id = 777;
    ASSERT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &source, ENGINE_AGENT_FRAME_CHANNEL_ALL, 1, 1, 4,
                  4, 2, &observation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(observation.struct_size,
              sizeof(EngineAgentFrameObservation));
    EXPECT_EQ(observation.requested_mask, ENGINE_AGENT_FRAME_CHANNEL_ALL);
    EXPECT_EQ(observation.full_width, W);
    EXPECT_EQ(observation.full_height, H);
    EXPECT_EQ(observation.roi_x, 1u);
    EXPECT_EQ(observation.roi_y, 1u);
    EXPECT_EQ(observation.roi_width, 4u);
    EXPECT_EQ(observation.roi_height, 4u);
    EXPECT_EQ(observation.downsample, 2u);
    EXPECT_EQ(observation.complete, 1u);
    EXPECT_EQ(observation.frame_id, 5u);

    const EngineAgentFrameChannelView& colorView = observation.channels[0];
    EXPECT_EQ(colorView.channel, ENGINE_AGENT_FRAME_CHANNEL_COLOR);
    EXPECT_EQ(colorView.element_bytes, 4u);
    EXPECT_EQ(colorView.width, 2u);
    EXPECT_EQ(colorView.height, 2u);
    EXPECT_EQ(colorView.row_stride_bytes, 64u);
    EXPECT_EQ(colorView.pixel_stride_bytes, 8u);
    EXPECT_EQ(colorView.valid, 1u);
    EXPECT_EQ(colorView.data, address(color.data()) + 1u * (W * 4u) + 1u * 4u);
    const uint8_t* colorPtr =
        reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(
            colorView.data));
    EXPECT_EQ(colorPtr[0], color[(1u * W + 1u) * 4u]);
    EXPECT_EQ(colorPtr[colorView.pixel_stride_bytes],
              color[(1u * W + 3u) * 4u]);
    EXPECT_EQ(colorPtr[colorView.row_stride_bytes],
              color[(3u * W + 1u) * 4u]);
    // Mutating caller memory is visible immediately through the view.
    color[(1u * W + 1u) * 4u] = 200;
    EXPECT_EQ(colorPtr[0], 200);

    const EngineAgentFrameChannelView& depthView = observation.channels[1];
    EXPECT_EQ(depthView.element_bytes, 4u);
    EXPECT_EQ(depthView.data, address(depth.data()) + (1u * W + 1u) * 4u);
    EXPECT_EQ(depthView.width, 2u);
    EXPECT_EQ(depthView.height, 2u);
    EXPECT_EQ(depthView.row_stride_bytes, 64u);
    EXPECT_EQ(depthView.pixel_stride_bytes, 8u);
    const float* depthPtr =
        reinterpret_cast<const float*>(static_cast<uintptr_t>(
            depthView.data));
    EXPECT_FLOAT_EQ(depthPtr[0], depth[1u * W + 1u]);
    EXPECT_FLOAT_EQ(depthPtr[2], depth[1u * W + 3u]);
    EXPECT_FLOAT_EQ(depthPtr[16], depth[3u * W + 1u]);
    EXPECT_EQ(observation.channels[2].channel,
              ENGINE_AGENT_FRAME_CHANNEL_OBJECT_ID);
    EXPECT_EQ(observation.channels[2].element_bytes, 4u);
    EXPECT_EQ(observation.channels[2].pixel_stride_bytes, 8u);
    EXPECT_EQ(observation.channels[3].element_bytes, 12u);
    EXPECT_EQ(observation.channels[3].pixel_stride_bytes, 24u);
    EXPECT_EQ(observation.channels[3].row_stride_bytes, 192u);
    EXPECT_EQ(observation.channels[4].element_bytes, 8u);
    EXPECT_EQ(observation.channels[4].pixel_stride_bytes, 16u);
    EXPECT_EQ(observation.channels[4].row_stride_bytes, 128u);
    ASSERT_EQ(EngineAgent_GetFrameObserverCount(observer, &observed),
              ENGINE_AGENT_OK);
    EXPECT_EQ(observed, 1u);

    // Reset permits lower frame ids; stale ids fail closed and preserve out.
    ASSERT_EQ(EngineAgent_ResetFrameObserver(observer), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetFrameObserverCount(observer, &observed),
              ENGINE_AGENT_OK);
    EXPECT_EQ(observed, 0u);
    EngineAgentFrameSource oldSource = source;
    oldSource.frame_id = 4;
    ASSERT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &oldSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 1, &observation),
              ENGINE_AGENT_OK);
    EngineAgentFrameSource staleSource = source;
    staleSource.frame_id = 3;
    EngineAgentFrameObservation failed{};
    failed.struct_size = 123;
    failed.frame_id = 777;
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &staleSource, ENGINE_AGENT_FRAME_CHANNEL_ALL, 0,
                  0, 0, 0, 1, &failed),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(failed.struct_size, 123u);
    EXPECT_EQ(failed.frame_id, 777u);

    // Missing requested channels reject; subset succeeds with absent views.
    EngineAgentFrameSource colorOnly = source;
    colorOnly.frame_id = 6;
    colorOnly.depth = EngineAgentFrameSurface{};
    colorOnly.object_id = EngineAgentFrameSurface{};
    colorOnly.normal = EngineAgentFrameSurface{};
    colorOnly.velocity = EngineAgentFrameSurface{};
    failed.struct_size = 123;
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &colorOnly, ENGINE_AGENT_FRAME_CHANNEL_ALL, 0, 0,
                  0, 0, 1, &failed),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(failed.struct_size, 123u);
    ASSERT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &colorOnly, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 1, &observation),
              ENGINE_AGENT_OK);
    EXPECT_EQ(observation.channels[0].valid, 1u);
    EXPECT_EQ(observation.channels[0].width, W);
    EXPECT_EQ(observation.channels[0].height, H);
    for (int i = 1; i < 5; ++i) {
        EXPECT_EQ(observation.channels[i].valid, 0u);
        EXPECT_EQ(observation.channels[i].data, 0u);
    }

    // Invalid inputs and malformed surfaces fail closed.
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, nullptr, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0, 0,
                  0, 0, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &colorOnly, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 1, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentFrameSource badSource = colorOnly;
    badSource.frame_id = 7;
    badSource.color.row_pitch_bytes = W * 4u - 1u;
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    badSource = colorOnly;
    badSource.frame_id = 7;
    badSource.color.row_pitch_bytes = UINT64_MAX;
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    badSource = colorOnly;
    badSource.frame_id = 7;
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 0, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0,
                  0, 0, 0, 65, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 7,
                  0, 2, 1, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &badSource, 0, 0, 0, 0, 0, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgent_DestroyFrameObserver(observer);
    EngineAgent_DestroyFrameObserver(observer);
    EngineAgent_DestroyFrameObserver(nullptr);
    EXPECT_EQ(EngineAgent_FrameObserverObserve(
                  observer, &source, ENGINE_AGENT_FRAME_CHANNEL_COLOR, 0, 0,
                  0, 0, 1, &observation),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetFrameObserverCount(observer, &observed),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ResetFrameObserver(observer),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ResetFrameObserver(
                  reinterpret_cast<EngineAgentFrameObserverHandle>(1)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

TEST(EngineAgentDomainCAbi, CoreAdaptersMatchCppAndFailClosed) {
    const std::vector<EngineAgentVec3> quadPositions = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {1.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f}};
    const std::vector<uint32_t> quadIndices = {0, 1, 2, 2, 3, 0};
    const std::vector<uint32_t> outOfRangeIndices = {0, 1, 9};

    // ── UV adapter ────────────────────────────────────────────────────
    EngineAgentUvHandle uv = EngineAgent_UvCreate(
        quadPositions.data(), 4u, quadIndices.data(), 6u, nullptr);
    ASSERT_NE(uv, nullptr);
    EXPECT_EQ(EngineAgent_UvCreate(nullptr, 4u, quadIndices.data(), 6u,
                                   nullptr),
              nullptr);
    EXPECT_EQ(EngineAgent_UvCreate(quadPositions.data(), 0u,
                                   quadIndices.data(), 6u, nullptr),
              nullptr);
    EXPECT_EQ(EngineAgent_UvCreate(quadPositions.data(), 4u,
                                   quadIndices.data(), 2u, nullptr),
              nullptr);
    EXPECT_EQ(EngineAgent_UvCreate(quadPositions.data(), 4u,
                                   outOfRangeIndices.data(), 3u, nullptr),
              nullptr);
    const std::vector<float> nanUvs = {
        0.0f, 0.0f, 0.0f, 0.0f,
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 0.0f};
    EXPECT_EQ(EngineAgent_UvCreate(quadPositions.data(), 4u,
                                   quadIndices.data(), 6u, nanUvs.data()),
              nullptr);
    std::vector<EngineAgentVec3> nanPositions = quadPositions;
    nanPositions[0].x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_UvCreate(nanPositions.data(), 4u,
                                   quadIndices.data(), 6u, nullptr),
              nullptr);

    EngineAgentUvMetrics uvMetrics{};
    ASSERT_EQ(EngineAgent_UvAnalyze(uv, &uvMetrics), ENGINE_AGENT_OK);
    EXPECT_EQ(uvMetrics.degenerate_faces, 2u);
    EXPECT_EQ(uvMetrics.overlapping_faces, 0u);
    EXPECT_NEAR(uvMetrics.max_area_distortion, 2.0f, 1e-5f);
    EXPECT_NEAR(uvMetrics.max_angle_distortion_degrees, 180.0f, 1e-4f);
    EXPECT_NEAR(uvMetrics.max_overlap_fraction, 0.0f, 1e-6f);
    EngineAgentUvMetrics untouchedUv{};
    untouchedUv.degenerate_faces = 77u;
    EXPECT_EQ(EngineAgent_UvRepair(uv, ENGINE_AGENT_UV_PROJECTION_PLANAR_X,
                                   0.01f, 1.0f, 15.0f, 1e-4f, &untouchedUv),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedUv.degenerate_faces, 77u);
    EXPECT_EQ(EngineAgent_UvRepair(uv, 99, 0.01f, 1.0f, 15.0f, 1e-4f,
                                   &untouchedUv),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_UvRepair(uv, ENGINE_AGENT_UV_PROJECTION_PLANAR_Z,
                                   0.01f,
                                   std::numeric_limits<float>::quiet_NaN(),
                                   15.0f, 1e-4f, &uvMetrics),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_UvRepair(uv, ENGINE_AGENT_UV_PROJECTION_PLANAR_Z,
                                   0.01f, 1.0f, 15.0f, 1e-4f, &uvMetrics),
              ENGINE_AGENT_OK);
    EXPECT_EQ(uvMetrics.degenerate_faces, 0u);
    EXPECT_EQ(uvMetrics.overlapping_faces, 0u);
    EXPECT_LE(uvMetrics.max_area_distortion, 1.0f);
    EXPECT_NEAR(uvMetrics.max_angle_distortion_degrees, 0.0f, 1e-4f);
    uint32_t uvCount = 0;
    ASSERT_EQ(EngineAgent_UvGetUvs(uv, nullptr, 0u, &uvCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(uvCount, 4u);
    std::vector<float> uvFlat(8, -1.0f);
    ASSERT_EQ(EngineAgent_UvGetUvs(uv, uvFlat.data(), 4u, &uvCount),
              ENGINE_AGENT_OK);
    EXPECT_GE(uvFlat[0], 0.0f);
    EXPECT_LE(uvFlat[0], 1.0f);
    EXPECT_GE(uvFlat[1], 0.0f);
    EXPECT_LE(uvFlat[1], 1.0f);
    uint32_t untouchedCount = 999u;
    EXPECT_EQ(EngineAgent_UvGetUvs(uv, uvFlat.data(), 3u, &untouchedCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedCount, 999u);
    EXPECT_EQ(EngineAgent_UvGetUvs(uv, uvFlat.data(), 4u, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_UvGetUvs(uv, nullptr, 4u, &untouchedCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_UvGetUvs(nullptr, nullptr, 0u, &uvCount),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_UvAnalyze(nullptr, &uvMetrics),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_UvAnalyze(uv, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgent_UvDestroy(uv);
    EngineAgent_UvDestroy(uv);
    EngineAgent_UvDestroy(nullptr);
    EXPECT_EQ(EngineAgent_UvAnalyze(uv, &uvMetrics),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    // ── Material graph adapter ────────────────────────────────────────
    EngineAgentMaterialGraphHandle material =
        EngineAgent_MaterialGraphCreate();
    ASSERT_NE(material, nullptr);
    int32_t compiled = 7;
    char glsl[16384] = {};
    EngineAgentMaterialIssue issues[16] = {};
    uint32_t issueCount = 0;
    ASSERT_EQ(EngineAgent_MaterialGraphCompile(
                  material, &compiled, glsl, static_cast<int32_t>(sizeof(glsl)),
                  issues, 16u, &issueCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(compiled, 0);
    EXPECT_EQ(glsl[0], '\0');
    ASSERT_GE(issueCount, 1u);
    bool sawMissingOutput = false;
    for (uint32_t i = 0; i < issueCount; ++i) {
        if (std::strcmp(issues[i].code, "compile.output.missing") == 0) {
            sawMissingOutput = true;
            EXPECT_EQ(issues[i].severity, 1u);
            EXPECT_NE(issues[i].message[0], '\0');
        }
    }
    EXPECT_TRUE(sawMissingOutput);
    issueCount = 0;

    compiled = 7;
    uint32_t untouchedIssues = 99u;
    EXPECT_EQ(EngineAgent_MaterialGraphAutoRepairCompile(
                  material, 8, &compiled, glsl, 2, issues, 16u,
                  &untouchedIssues),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(compiled, 7);
    EXPECT_EQ(untouchedIssues, 99u);
    EXPECT_EQ(EngineAgent_MaterialGraphAutoRepairCompile(
                  material, 0, &compiled, glsl,
                  static_cast<int32_t>(sizeof(glsl)), issues, 16u,
                  &untouchedIssues),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MaterialGraphAutoRepairCompile(
                  material, 65, &compiled, glsl,
                  static_cast<int32_t>(sizeof(glsl)), issues, 16u,
                  &untouchedIssues),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MaterialGraphAutoRepairCompile(
                  material, 8, &compiled, glsl,
                  static_cast<int32_t>(sizeof(glsl)), issues, 16u,
                  &issueCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(compiled, 1);
    EXPECT_NE(std::strstr(glsl, "MaterialGraphSurface"), nullptr);

    EngineAgent_MaterialGraphDestroy(material);
    material = EngineAgent_MaterialGraphCreate();
    ASSERT_NE(material, nullptr);
    uint32_t outputId = 0;
    uint32_t colorId = 0;
    uint32_t untouchedNode = 55u;
    EXPECT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, nullptr, "x", 0.0f, 0.0f, &untouchedNode),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedNode, 55u);
    EXPECT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, "NoSuchKind", "x", 0.0f, 0.0f, &untouchedNode),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedNode, 55u);
    ASSERT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, "Color", "Tint", -200.0f, 0.0f, &colorId),
              ENGINE_AGENT_OK);
    EXPECT_NE(colorId, 0u);
    ASSERT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, "Output", "Main", 0.0f, 0.0f, &outputId),
              ENGINE_AGENT_OK);
    EXPECT_NE(outputId, 0u);
    EXPECT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, "Output", "Dup", 0.0f, 0.0f, &untouchedNode),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedNode, 55u);

    uint32_t linkId = 0;
    uint32_t untouchedLink = 66u;
    EXPECT_EQ(EngineAgent_MaterialGraphAddLink(
                  material, colorId, 0u, 999u, 0u, &untouchedLink),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedLink, 66u);
    ASSERT_EQ(EngineAgent_MaterialGraphAddLink(material, colorId, 0u,
                                               outputId, 0u, &linkId),
              ENGINE_AGENT_OK);
    EXPECT_NE(linkId, 0u);
    const float materialValues[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    ASSERT_EQ(EngineAgent_MaterialGraphSetNodeValues(material, colorId,
                                                     materialValues),
              ENGINE_AGENT_OK);
    const float nanValues[4] = {
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f};
    EXPECT_EQ(EngineAgent_MaterialGraphSetNodeValues(material, colorId,
                                                     nanValues),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MaterialGraphSetNodeValues(material, 999u,
                                                     materialValues),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MaterialGraphSetNodeValues(material, colorId,
                                                     nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    compiled = 7;
    issueCount = 99u;
    EXPECT_EQ(EngineAgent_MaterialGraphCompile(
                  material, &compiled, glsl, 16, issues, 16u, &issueCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(compiled, 7);
    EXPECT_EQ(issueCount, 99u);
    ASSERT_EQ(EngineAgent_MaterialGraphCompile(
                  material, &compiled, glsl,
                  static_cast<int32_t>(sizeof(glsl)), issues, 16u,
                  &issueCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(compiled, 1);
    EXPECT_EQ(issueCount, 0u);
    EXPECT_NE(std::strstr(glsl, "MaterialGraphSurface"), nullptr);
    EXPECT_EQ(EngineAgent_MaterialGraphCompile(
                  material, nullptr, glsl, static_cast<int32_t>(sizeof(glsl)),
                  issues, 16u, &issueCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    uint32_t textureId = 0;
    ASSERT_EQ(EngineAgent_MaterialGraphAddNode(
                  material, "TextureSample", "Tex", -400.0f, 0.0f,
                  &textureId),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MaterialGraphSetTexturePath(
                  material, textureId, "textures/grid.png"),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_MaterialGraphSetTexturePath(material, textureId, ""),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_MaterialGraphSetTexturePath(material, 999u,
                                                      "textures/grid.png"),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MaterialGraphSetTexturePath(material, textureId,
                                                      nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MaterialGraphCompile(nullptr, &compiled, glsl,
                                               static_cast<int32_t>(
                                                   sizeof(glsl)),
                                               issues, 16u, &issueCount),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EngineAgent_MaterialGraphDestroy(material);
    EngineAgent_MaterialGraphDestroy(material);
    EXPECT_EQ(EngineAgent_MaterialGraphCompile(material, &compiled, glsl,
                                               static_cast<int32_t>(
                                                   sizeof(glsl)),
                                               issues, 16u, &issueCount),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    // ── Animation adapter ─────────────────────────────────────────────
    EngineAgentAnimationHandle animation = EngineAgent_AnimationCreate();
    ASSERT_NE(animation, nullptr);
    uint32_t trackId = 0;
    uint32_t untouchedTrack = 77u;
    EXPECT_EQ(EngineAgent_AnimationAddTrack(animation, nullptr,
                                            ENGINE_AGENT_ANIMATION_PROPERTY_FLOAT,
                                            "Hero", "x", &untouchedTrack),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedTrack, 77u);
    EXPECT_EQ(EngineAgent_AnimationAddTrack(animation, "Bad", 9, "Hero", "x",
                                            &untouchedTrack),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedTrack, 77u);
    ASSERT_EQ(EngineAgent_AnimationAddTrack(
                  animation, "Position",
                  ENGINE_AGENT_ANIMATION_PROPERTY_VEC3, "Hero", "position",
                  &trackId),
              ENGINE_AGENT_OK);
    EXPECT_EQ(trackId, 1u);
    uint32_t keyframeId = 0;
    const float keyZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float keyTwo[4] = {2.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_EQ(EngineAgent_AnimationAddKeyframe(animation, trackId, 0.0f,
                                               keyZero, &keyframeId),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_AnimationAddKeyframe(animation, trackId, 1.0f,
                                               keyTwo, &keyframeId),
              ENGINE_AGENT_OK);
    uint32_t untouchedKey = 88u;
    EXPECT_EQ(EngineAgent_AnimationAddKeyframe(animation, 999u, 0.0f, keyZero,
                                               &untouchedKey),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedKey, 88u);
    EXPECT_EQ(EngineAgent_AnimationAddKeyframe(animation, trackId, -1.0f,
                                               keyZero, &untouchedKey),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const float nanKey[4] = {std::numeric_limits<float>::quiet_NaN(), 0.0f,
                             0.0f, 0.0f};
    EXPECT_EQ(EngineAgent_AnimationAddKeyframe(animation, trackId, 1.0f,
                                               nanKey, &untouchedKey),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_AnimationAddKeyframe(animation, trackId, 1.0f,
                                               nullptr, &untouchedKey),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentAnimationPose pose{};
    ASSERT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 0.5f, &pose),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(pose.position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(pose.position.y, 0.0f, 1e-6f);
    EXPECT_EQ(pose.has_position, 1u);
    EXPECT_EQ(pose.has_rotation, 0u);
    EXPECT_EQ(pose.has_scale, 0u);
    ASSERT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 1.0f, &pose),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(pose.position.x, 2.0f, 1e-5f);
    EngineAgentAnimationPose untouchedPose{};
    untouchedPose.position = {7.0f, 8.0f, 9.0f};
    untouchedPose.has_position = 42u;
    EXPECT_EQ(EngineAgent_AnimationSamplePose(animation, "Missing", 0.5f,
                                              &untouchedPose),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_FLOAT_EQ(untouchedPose.position.x, 7.0f);
    EXPECT_EQ(untouchedPose.has_position, 42u);
    EXPECT_EQ(EngineAgent_AnimationSamplePose(animation, nullptr, 0.5f, &pose),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 0.5f,
                                              nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_AnimationRetime(animation, 0.0f, 0.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_AnimationRetime(
                  animation, std::numeric_limits<float>::quiet_NaN(), 0.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_AnimationRetime(animation, 2.0f, 0.0f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 1.0f, &pose),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(pose.position.x, 1.0f, 1e-5f);
    ASSERT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 2.0f, &pose),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(pose.position.x, 2.0f, 1e-5f);
    EngineAgent_AnimationDestroy(animation);
    EngineAgent_AnimationDestroy(animation);
    EXPECT_EQ(EngineAgent_AnimationSamplePose(animation, "Hero", 1.0f, &pose),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_AnimationRetime(nullptr, 1.0f, 0.0f),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    // ── Rig adapter ───────────────────────────────────────────────────
    EngineAgentRigHandle rig = EngineAgent_RigCreate();
    ASSERT_NE(rig, nullptr);
    uint32_t rootBone = 0;
    uint32_t childBone = 0;
    uint32_t untouchedBone = 99u;
    EXPECT_EQ(EngineAgent_RigAddBone(rig, nullptr, 0u, nullptr, nullptr,
                                     nullptr, &untouchedBone),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RigAddBone(rig, "Orphan", 999u, nullptr, nullptr,
                                     nullptr, &untouchedBone),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedBone, 99u);
    ASSERT_EQ(EngineAgent_RigAddBone(rig, "Root", 0u, nullptr, nullptr,
                                     nullptr, &rootBone),
              ENGINE_AGENT_OK);
    const EngineAgentVec3 childTranslation{2.0f, 0.0f, 0.0f};
    ASSERT_EQ(EngineAgent_RigAddBone(rig, "Child", rootBone, &childTranslation,
                                     nullptr, nullptr, &childBone),
              ENGINE_AGENT_OK);
    const std::vector<EngineAgentVec3> rigVertices = {
        {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};
    EXPECT_EQ(EngineAgent_RigSetVertexPositions(rig, nullptr, 2u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    std::vector<EngineAgentVec3> nanRigVertices = rigVertices;
    nanRigVertices[0].y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_RigSetVertexPositions(rig, nanRigVertices.data(),
                                                2u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_RigSetVertexPositions(rig, rigVertices.data(), 2u),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_RigAutoBind(rig, 0u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RigAutoBind(rig, 5u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_RigAutoBind(rig, 4u), ENGINE_AGENT_OK);
    uint32_t rigCount = 0;
    ASSERT_EQ(EngineAgent_RigDeformVertices(rig, nullptr, 0u, &rigCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(rigCount, 2u);
    std::vector<EngineAgentVec3> deformed(2);
    ASSERT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 2u,
                                            &rigCount),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(deformed[0].x, -1.0f, 1e-5f);
    EXPECT_NEAR(deformed[1].x, 1.0f, 1e-5f);
    uint32_t untouchedRigCount = 123u;
    EXPECT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 1u,
                                            &untouchedRigCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedRigCount, 123u);
    EXPECT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 2u, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const EngineAgentVec3 posedTranslation{5.0f, 0.0f, 0.0f};
    const EngineAgentVec3 zeroScale{0.0f, 0.0f, 0.0f};
    EXPECT_EQ(EngineAgent_RigSetBoneLocalPose(rig, 999u, &posedTranslation,
                                              nullptr, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_RigSetBoneLocalPose(rig, childBone,
                                              &posedTranslation, nullptr,
                                              &zeroScale),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_RigSetBoneLocalPose(rig, childBone,
                                              &posedTranslation, nullptr,
                                              nullptr),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 2u,
                                            &rigCount),
              ENGINE_AGENT_OK);
    EXPECT_GT(deformed[1].x, 2.0f);
    EXPECT_NEAR(deformed[0].x, -0.25f, 0.05f);
    ASSERT_EQ(EngineAgent_RigResetPoseToBind(rig), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 2u,
                                            &rigCount),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(deformed[1].x, 1.0f, 1e-5f);
    EngineAgentMaterialGraphHandle wrongType =
        EngineAgent_MaterialGraphCreate();
    ASSERT_NE(wrongType, nullptr);
    EXPECT_EQ(EngineAgent_RigResetPoseToBind(
                  reinterpret_cast<EngineAgentRigHandle>(wrongType)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_MaterialGraphAddNode(
                  reinterpret_cast<EngineAgentMaterialGraphHandle>(rig),
                  "Color", "x", 0.0f, 0.0f, &untouchedBone),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EngineAgent_MaterialGraphDestroy(wrongType);
    EngineAgent_RigDestroy(rig);
    EngineAgent_RigDestroy(rig);
    EXPECT_EQ(EngineAgent_RigDeformVertices(rig, deformed.data(), 2u,
                                            &rigCount),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_RigResetPoseToBind(rig),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    // ── Sculpt adapter ────────────────────────────────────────────────
    EngineAgentSculptHandle sculpt = EngineAgent_SculptCreateFromMesh(
        quadPositions.data(), nullptr, 4u, quadIndices.data(), 6u, "Relief");
    ASSERT_NE(sculpt, nullptr);
    EXPECT_EQ(EngineAgent_SculptCreateFromMesh(
                  quadPositions.data(), nullptr, 4u, outOfRangeIndices.data(),
                  3u, "Bad"),
              nullptr);
    EXPECT_EQ(EngineAgent_SculptCreateFromMesh(
                  quadPositions.data(), nullptr, 0u, quadIndices.data(), 6u,
                  "Bad"),
              nullptr);
    uint32_t sculptVertices = 0;
    uint32_t sculptTriangles = 0;
    ASSERT_EQ(EngineAgent_SculptGetCounts(sculpt, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptVertices, 4u);
    EXPECT_EQ(sculptTriangles, 2u);
    const uint32_t lockedIndex = 0u;
    const uint32_t badLockedIndex = 99u;
    EXPECT_EQ(EngineAgent_SculptSetLocked(sculpt, &badLockedIndex, 1u, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptSetLocked(sculpt, nullptr, 1u, 1),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_SculptSetLocked(sculpt, &lockedIndex, 1u, 1),
              ENGINE_AGENT_OK);
    EngineAgentSculptBrush brush{};
    brush.type = ENGINE_AGENT_SCULPT_BRUSH_DRAW;
    brush.radius = 1.5f;
    brush.strength = 0.2f;
    brush.falloff = 1.0f;
    brush.center = {0.0f, 0.0f, 0.0f};
    brush.flatten_normal = {0.0f, 1.0f, 0.0f};
    ASSERT_EQ(EngineAgent_SculptApplyBrush(sculpt, &brush), ENGINE_AGENT_OK);
    EngineAgentSculptBrush badBrush = brush;
    badBrush.type = 99;
    EXPECT_EQ(EngineAgent_SculptApplyBrush(sculpt, &badBrush),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    badBrush = brush;
    badBrush.center.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_SculptApplyBrush(sculpt, &badBrush),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    badBrush = brush;
    badBrush.radius = 0.0f;
    EXPECT_EQ(EngineAgent_SculptApplyBrush(sculpt, &badBrush),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptApplyBrush(sculpt, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const EngineAgentVec3 maskCenter{0.0f, 0.0f, 0.0f};
    ASSERT_EQ(EngineAgent_SculptPaintMask(sculpt, &maskCenter, 2.0f, 0.5f),
              ENGINE_AGENT_OK);
    const EngineAgentVec3 nanCenter{
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
    EXPECT_EQ(EngineAgent_SculptPaintMask(sculpt, &nanCenter, 2.0f, 0.5f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptPaintMask(sculpt, &maskCenter, 0.0f, 0.5f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptPaintMask(sculpt, &maskCenter, 2.0f,
                                          std::numeric_limits<float>::quiet_NaN()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    uint32_t sculptVertexCount = 0;
    ASSERT_EQ(EngineAgent_SculptExportVertices(sculpt, nullptr, 0u,
                                               &sculptVertexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptVertexCount, 4u);
    std::vector<EngineAgentSculptVertex> sculptVertexData(4);
    ASSERT_EQ(EngineAgent_SculptExportVertices(sculpt, sculptVertexData.data(),
                                               4u, &sculptVertexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptVertexData[0].locked, 1u);
    EXPECT_NEAR(sculptVertexData[0].position.y, 0.0f, 1e-6f);
    EXPECT_GT(sculptVertexData[1].position.y, 0.0f);
    EXPECT_GT(sculptVertexData[1].mask, 0.0f);
    uint32_t untouchedSculptCount = 456u;
    EXPECT_EQ(EngineAgent_SculptExportVertices(sculpt,
                                               sculptVertexData.data(), 3u,
                                               &untouchedSculptCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedSculptCount, 456u);
    uint32_t sculptIndexCount = 0;
    ASSERT_EQ(EngineAgent_SculptExportIndices(sculpt, nullptr, 0u,
                                              &sculptIndexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptIndexCount, 6u);
    std::vector<uint32_t> sculptIndexData(6);
    ASSERT_EQ(EngineAgent_SculptExportIndices(sculpt,
                                              sculptIndexData.data(), 6u,
                                              &sculptIndexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_SculptExportIndices(sculpt, sculptIndexData.data(),
                                              5u, &untouchedSculptCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedSculptCount, 456u);
    EXPECT_EQ(EngineAgent_SculptSubdivide(sculpt, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptSubdivide(sculpt, 4),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_SculptSubdivide(sculpt, 1), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_SculptGetCounts(sculpt, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptTriangles, 8u);
    EXPECT_GT(sculptVertices, 4u);
    const uint32_t subdividedTriangles = sculptTriangles;
    EXPECT_EQ(EngineAgent_SculptSubdivide(sculpt, 4),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_SculptGetCounts(sculpt, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptTriangles, subdividedTriangles);

    const std::vector<EngineAgentVec3> halfPositions = {
        {1.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}};
    const std::vector<uint32_t> halfIndices = {0, 1, 2};
    EngineAgentSculptHandle halfSculpt = EngineAgent_SculptCreateFromMesh(
        halfPositions.data(), nullptr, 3u, halfIndices.data(), 3u, "Half");
    ASSERT_NE(halfSculpt, nullptr);
    EXPECT_EQ(EngineAgent_SculptSymmetrize(halfSculpt, 5, 1, 1e-4f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SculptSymmetrize(halfSculpt, 0, 1, 0.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_SculptSymmetrize(halfSculpt, 0, 1, 1e-4f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_SculptGetCounts(halfSculpt, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(sculptVertices, 6u);
    EXPECT_EQ(sculptTriangles, 2u);
    EngineAgent_SculptDestroy(halfSculpt);
    EngineAgent_SculptDestroy(sculpt);
    EngineAgent_SculptDestroy(sculpt);
    EXPECT_EQ(EngineAgent_SculptGetCounts(sculpt, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_SculptSubdivide(sculpt, 1),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_SculptGetCounts(nullptr, &sculptVertices,
                                          &sculptTriangles),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    // ── Procedural mesh adapter ───────────────────────────────────────
    EngineAgentDomainMeshHandle mesh = EngineAgent_MeshCreate();
    ASSERT_NE(mesh, nullptr);
    uint32_t meshVertices = 99u;
    uint32_t meshTriangles = 99u;
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshVertices, 0u);
    EXPECT_EQ(meshTriangles, 0u);
    EngineAgentDomainMeshStats stats{};
    EXPECT_EQ(EngineAgent_MeshAnalyze(mesh, &stats),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentVec3 emptyCenter{};
    EXPECT_EQ(EngineAgent_MeshCenterToOrigin(mesh, &emptyCenter),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshCreatePrimitive(mesh, 99, 2.0f, 0.0f, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshCreatePrimitive(
                  mesh, ENGINE_AGENT_MESH_PRIMITIVE_PLANE, 0.0f, 1.0f, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshCreatePrimitive(
                  mesh, ENGINE_AGENT_MESH_PRIMITIVE_SPHERE, 0.0f, 0.0f, 8),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshCreatePrimitive(
                  mesh, ENGINE_AGENT_MESH_PRIMITIVE_CUBE, 2.0f, 0.0f, 0),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MeshAnalyze(mesh, &stats), ENGINE_AGENT_OK);
    EXPECT_EQ(stats.struct_size, sizeof(EngineAgentDomainMeshStats));
    EXPECT_EQ(stats.vertex_count, 24u);
    EXPECT_EQ(stats.triangle_count, 12u);
    EXPECT_NEAR(stats.surface_area, 24.0f, 1e-4f);
    EXPECT_NEAR(stats.signed_volume, 8.0f, 1e-4f);
    EXPECT_NEAR(stats.bounds_min.x, -1.0f, 1e-5f);
    EXPECT_NEAR(stats.bounds_min.y, -1.0f, 1e-5f);
    EXPECT_NEAR(stats.bounds_min.z, -1.0f, 1e-5f);
    EXPECT_NEAR(stats.bounds_max.x, 1.0f, 1e-5f);
    EXPECT_NEAR(stats.bounds_max.y, 1.0f, 1e-5f);
    EXPECT_NEAR(stats.bounds_max.z, 1.0f, 1e-5f);
    EXPECT_EQ(stats.is_closed_manifold, 0u);

    const float translate[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        5.0f, 0.0f, 0.0f, 1.0f};
    float nanMatrix[16] = {};
    nanMatrix[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(EngineAgent_MeshBakeTransform(mesh, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshBakeTransform(mesh, nanMatrix),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshBakeTransform(mesh, translate), ENGINE_AGENT_OK);
    EngineAgentVec3 bakedCenter{};
    ASSERT_EQ(EngineAgent_MeshCenterToOrigin(mesh, &bakedCenter),
              ENGINE_AGENT_OK);
    EXPECT_NEAR(bakedCenter.x, 5.0f, 1e-4f);
    EXPECT_NEAR(bakedCenter.y, 0.0f, 1e-5f);
    EXPECT_NEAR(bakedCenter.z, 0.0f, 1e-5f);
    ASSERT_EQ(EngineAgent_MeshAnalyze(mesh, &stats), ENGINE_AGENT_OK);
    EXPECT_NEAR(stats.bounds_min.x, -1.0f, 1e-4f);

    uint32_t meshPositionCount = 0;
    ASSERT_EQ(EngineAgent_MeshExportPositions(mesh, nullptr, 0u,
                                              &meshPositionCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshPositionCount, 24u);
    std::vector<EngineAgentVec3> meshPositions(24);
    ASSERT_EQ(EngineAgent_MeshExportPositions(mesh, meshPositions.data(), 24u,
                                              &meshPositionCount),
              ENGINE_AGENT_OK);
    uint32_t untouchedMeshCount = 321u;
    EXPECT_EQ(EngineAgent_MeshExportPositions(mesh, meshPositions.data(), 23u,
                                              &untouchedMeshCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedMeshCount, 321u);
    uint32_t meshIndexCount = 0;
    ASSERT_EQ(EngineAgent_MeshExportIndices(mesh, nullptr, 0u,
                                            &meshIndexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshIndexCount, 36u);
    std::vector<uint32_t> meshIndices(36);
    ASSERT_EQ(EngineAgent_MeshExportIndices(mesh, meshIndices.data(), 36u,
                                            &meshIndexCount),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_MeshExportIndices(mesh, meshIndices.data(), 35u,
                                            &untouchedMeshCount),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(untouchedMeshCount, 321u);

    ASSERT_EQ(EngineAgent_MeshCreatePrimitive(
                  mesh, ENGINE_AGENT_MESH_PRIMITIVE_PLANE, 2.0f, 2.0f, 0),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshVertices, 4u);
    EXPECT_EQ(meshTriangles, 2u);
    uint32_t face = 0u;
    uint32_t badFace = 9999u;
    EXPECT_EQ(EngineAgent_MeshSubdivideFaces(mesh, nullptr, 1u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshSubdivideFaces(mesh, &face, 1u),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshTriangles, 5u);
    EXPECT_EQ(EngineAgent_MeshSubdivideFaces(mesh, &badFace, 1u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshTriangles, 5u);

    ASSERT_EQ(EngineAgent_MeshCreatePrimitive(
                  mesh, ENGINE_AGENT_MESH_PRIMITIVE_CUBE, 2.0f, 0.0f, 0),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MeshSymmetrize(
                  mesh, 0, 1, std::numeric_limits<float>::quiet_NaN()),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshSymmetrize(mesh, 5, 1, 1e-4f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshSymmetrize(mesh, 0, 1, 1e-4f),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshVertices, 8u);
    EXPECT_EQ(meshTriangles, 4u);
    EXPECT_EQ(EngineAgent_MeshSymmetrize(mesh, 0, 1, 0.0f),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_OK);
    EXPECT_EQ(meshVertices, 8u);
    EXPECT_EQ(meshTriangles, 4u);
    EXPECT_EQ(EngineAgent_MeshAnalyze(mesh, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshCenterToOrigin(mesh, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshGetCounts(mesh, nullptr, &meshTriangles),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_MeshAnalyze(nullptr, &stats),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_MeshCreatePrimitive(
                  nullptr, ENGINE_AGENT_MESH_PRIMITIVE_CUBE, 2.0f, 0.0f, 0),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EngineAgent_MeshDestroy(mesh);
    EngineAgent_MeshDestroy(mesh);
    EngineAgent_MeshDestroy(nullptr);
    EXPECT_EQ(EngineAgent_MeshAnalyze(mesh, &stats),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_MeshGetCounts(mesh, &meshVertices, &meshTriangles),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
}

}  // namespace
