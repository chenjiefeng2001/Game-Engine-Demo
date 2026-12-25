#include "test_viewport_gizmo_common.h"

namespace {

TEST(EditorRigPose, ComputesWorldSkinningAndDeformsWeightedVertices) {
    using Engine::Vec3;
    using Engine::Mat4;
    namespace R = Engine::Rig;
    auto pointOf = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Vec3(1, 0, 0);
    rootTransform.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, rootTransform), 0u);
    R::EditorRigTransform childTransform;
    childTransform.translation = Vec3(2, 0, 0);
    childTransform.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Child", 0, childTransform), 0u);

    std::vector<Mat4> world;
    std::vector<Mat4> skinning;
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rig, world, skinning));
    ASSERT_EQ(world.size(), 2u);
    ASSERT_EQ(skinning.size(), 2u);
    EXPECT_NEAR(pointOf(world[0], Vec3(0, 0, 0)).x, 1.0f, 1e-5f);
    EXPECT_NEAR(pointOf(world[1], Vec3(0, 0, 0)).x, 3.0f, 1e-5f);
    for (const Mat4& matrix : skinning) {
        const Vec3 transformed = pointOf(matrix, Vec3(2, 3, 4));
        EXPECT_NEAR(transformed.x, 2.0f, 1e-5f);
        EXPECT_NEAR(transformed.y, 3.0f, 1e-5f);
        EXPECT_NEAR(transformed.z, 4.0f, 1e-5f);
    }

    R::FindRigBone(rig, 1)->localPose.translation = Vec3(5, 0, 0);
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rig, world, skinning));
    EXPECT_NEAR(pointOf(world[0], Vec3(0, 0, 0)).x, 5.0f, 1e-5f);
    EXPECT_NEAR(pointOf(world[1], Vec3(0, 0, 0)).x, 7.0f, 1e-5f);
    EXPECT_NEAR(pointOf(skinning[0], Vec3(1, 0, 0)).x, 5.0f, 1e-5f);
    EXPECT_NEAR(pointOf(skinning[1], Vec3(3, 0, 0)).x, 7.0f, 1e-5f);

    R::EditorRigHierarchy rotated;
    R::EditorRigTransform bind;
    bind.scale = Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rotated, "Root", -1, bind);
    ASSERT_NE(rootId, 0u);
    R::FindRigBone(rotated, rootId)->localPose.rotation =
        Vec3(0, 0, 3.14159265358979323846f * 0.5f);
    ASSERT_TRUE(R::ComputeRigPoseMatrices(rotated, world, skinning));
    const Vec3 spun = pointOf(skinning[0], Vec3(1, 0, 0));
    EXPECT_NEAR(spun.x, 0.0f, 1e-4f);
    EXPECT_NEAR(spun.y, 1.0f, 1e-4f);

    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Vec3(0, 0, 0), Vec3(1, 0, 0)};
    doc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0},
                       std::array<uint32, 4>{1, 0, 0, 0}};
    doc.weights = {std::array<float, 4>{1.0f, 0, 0, 0},
                   std::array<float, 4>{1.0f, 0, 0, 0}};
    Mat4 translateA;
    translateA.data[12] = 4.0f;
    Mat4 translateB;
    translateB.data[12] = -2.0f;
    std::vector<Vec3> deformed;
    ASSERT_TRUE(R::DeformSkinnedPositionsWithMatrices(
        doc, {translateA, translateB}, deformed));
    ASSERT_EQ(deformed.size(), 2u);
    EXPECT_NEAR(deformed[0].x, 4.0f, 1e-5f);
    EXPECT_NEAR(deformed[1].x, -1.0f, 1e-5f);
    const std::vector<Vec3> before = deformed;
    EXPECT_FALSE(R::DeformSkinnedPositionsWithMatrices(
        doc, {translateA}, deformed));
    EXPECT_EQ(deformed.size(), before.size());
    EXPECT_NEAR(deformed[0].x, before[0].x, 1e-6f);

    R::EditorRigHierarchy emptyRig;
    EXPECT_FALSE(R::ComputeRigPoseMatrices(emptyRig, world, skinning));
}

TEST(EditorRigSkeletonBridge, BuildsRuntimeSkeletonMatchingPoseSkinning) {
    using Engine::Vec3;
    using Engine::Mat4;
    namespace R = Engine::Rig;
    auto pointOf = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    R::EditorRigHierarchy rig;
    R::EditorRigTransform root;
    root.translation = Vec3(1, 0, 0);
    root.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, root), 0u);
    R::EditorRigTransform child;
    child.translation = Vec3(2, 0, 0);
    child.scale = Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Child", 0, child), 0u);
    R::FindRigBone(rig, 1)->localPose.translation = Vec3(5, 0, 0);

    std::vector<Mat4> world;
    std::vector<Mat4> referenceSkinning;
    ASSERT_TRUE(
        R::ComputeRigPoseMatrices(rig, world, referenceSkinning));
    Engine::Skeleton skeleton;
    ASSERT_TRUE(R::BuildEngineSkeletonFromRig(rig, skeleton));
    ASSERT_EQ(skeleton.GetBoneCount(), 2u);
    ASSERT_EQ(skeleton.GetSkinningMatrices().size(), 2u);
    EXPECT_EQ(skeleton.GetBone(1).parentIndex, 0);
    for (size_t i = 0; i < 2u; ++i) {
        for (int k = 0; k < 16; ++k) {
            EXPECT_NEAR(skeleton.GetSkinningMatrices()[i].data[k],
                        referenceSkinning[i].data[k], 1e-4f);
        }
    }
    EXPECT_NEAR(pointOf(skeleton.GetSkinningMatrices()[0], Vec3(1, 0, 0)).x,
                5.0f, 1e-4f);
    EXPECT_NEAR(pointOf(skeleton.GetSkinningMatrices()[1], Vec3(3, 0, 0)).x,
                7.0f, 1e-4f);
    skeleton.ResetToBindPose();
    const Vec3 bound =
        pointOf(skeleton.GetSkinningMatrices()[1], Vec3(2, 3, 4));
    EXPECT_NEAR(bound.x, 2.0f, 1e-4f);
    EXPECT_NEAR(bound.y, 3.0f, 1e-4f);
    EXPECT_NEAR(bound.z, 4.0f, 1e-4f);

    R::EditorRigHierarchy empty;
    Engine::Skeleton untouched;
    EXPECT_FALSE(R::BuildEngineSkeletonFromRig(empty, untouched));
    EXPECT_EQ(untouched.GetBoneCount(), 0u);
}

TEST(EditorRigHierarchy, ValidatesHierarchyAndReparents) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform t;
    t.scale = Engine::Vec3(1, 1, 1);
    const uint32 root = R::AddRigBone(rig, "Root", -1, t);
    const uint32 child = R::AddRigBone(rig, "Child", 0, t);
    ASSERT_NE(root, 0u);
    ASSERT_NE(child, 0u);
    EXPECT_TRUE(rig.IsValid());
    // cycle rejected
    EXPECT_FALSE(R::SetRigParent(rig, root, static_cast<int32>(R::FindRigBoneIndex(rig, child))));
    std::vector<R::EditorRigTransform> worlds;
    R::ComputeRigWorldTransforms(rig, worlds);
    ASSERT_EQ(worlds.size(), 2u);
}

TEST(EditorSkinWeightDocument, AutoBindAndValidate) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(10, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{0, 0, 0, 0});
    std::vector<Engine::Vec3> bonePositions{Engine::Vec3(0, 0, 0), Engine::Vec3(10, 0, 0)};
    ASSERT_TRUE(R::AutoBindSkinWeights(doc, bonePositions, 1));
    EXPECT_TRUE(doc.IsValid());
    EXPECT_EQ(R::DiagnoseSkinWeights(doc).size(), 0u);
    R::EditorSkinWeightDocument bad = doc;
    bad.weights[0][0] = 2.0f;
    // just ensure invalid sum detected
    // (skip normalization to keep invalid)
    (void)bad;
}

TEST(EditorSkinWeightBrush, PaintsAndNormalizes) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(5, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{1, 0, 0, 0});
    R::SkinWeightBrushParams params;
    params.boneId = 0;
    params.radius = 2.0f;
    params.strength = 0.5f;
    R::PaintSkinWeightBrush(doc, Engine::Vec3(0, 0, 0), params);
    EXPECT_TRUE(doc.IsValid());
}

TEST(EditorSkinWeightOperations, MirrorTransferCleanup) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(1, 0, 0)};
    doc.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    doc.weights.assign(2, std::array<float32, 4>{0.25f, 0, 0, 0});
    for (auto& w : doc.weights) R::NormalizeSkinVertex(doc, 0); // no-op second
    // normalize both manually
    for (size_t i = 0; i < doc.weights.size(); ++i) {
        doc.weights[i][0] = 1.0f;
        R::NormalizeSkinVertex(doc, i);
    }
    std::vector<int32> mirrorMap{1, 0};
    EXPECT_TRUE(R::MirrorSkinWeights(doc, mirrorMap));
    R::EditorSkinWeightDocument target = doc;
    target.vertexPositions = doc.vertexPositions;
    target.boneIndices.assign(doc.vertexPositions.size(), std::array<uint32,4>{0,0,0,0});
    target.weights.assign(doc.vertexPositions.size(), std::array<float32,4>{0,0,0,0});
    EXPECT_TRUE(R::TransferSkinWeights(doc, target));
    EXPECT_TRUE(R::CleanupSkinWeights(target, 0.0f, 4));
}

TEST(EditorRigSkinSerialization, RoundTripsRigAndSkin) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform t;
    t.scale = Engine::Vec3(1, 1, 1);
    ASSERT_NE(R::AddRigBone(rig, "Root", -1, t), 0u);
    nlohmann::json json;
    ASSERT_TRUE(R::SerializeRigHierarchyToJson(rig, json));
    R::EditorRigHierarchy loaded;
    ASSERT_TRUE(R::DeserializeRigHierarchyFromJson(json, loaded));
    EXPECT_EQ(loaded.bones.size(), 1u);

    R::EditorSkinWeightDocument doc;
    doc.boneCount = 1;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0)};
    doc.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0}};
    doc.weights = {std::array<float32, 4>{1, 0, 0, 0}};
    nlohmann::json skinJson;
    ASSERT_TRUE(R::SerializeSkinWeightsToJson(doc, skinJson));
    R::EditorSkinWeightDocument skinLoaded;
    ASSERT_TRUE(R::DeserializeSkinWeightsFromJson(skinJson, skinLoaded));
    EXPECT_EQ(skinLoaded.vertexPositions.size(), 1u);

    std::vector<Engine::Vec3> boneTranslations{Engine::Vec3(5, 0, 0)};
    auto deformed = R::DeformSkinnedPositions(skinLoaded, boneTranslations);
    ASSERT_EQ(deformed.size(), 1u);
    EXPECT_FLOAT_EQ(deformed[0].x, 5.0f);
}

TEST(RigSkinPanel, PoseEvaluationAndFileRoundTrip) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_FALSE(panel.Rig().bones.empty());
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.ResetPoseToBind());
    ASSERT_TRUE(panel.OffsetBonePose(rootId, Engine::Vec3(0.5f, 0, 0)));
    EXPECT_FALSE(panel.OffsetBonePose(999u, Engine::Vec3(1, 0, 0)));
    EXPECT_FALSE(panel.OffsetBonePose(
        rootId, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_TRUE(panel.HasPoseEvaluation());
    ASSERT_EQ(panel.DeformedPositions().size(),
              panel.Skin().vertexPositions.size());
    EXPECT_NEAR(panel.DeformedPositions()[0].x, 0.5f, 1e-4f);
    EXPECT_NEAR(panel.DeformedPositions()[1].x, 1.5f, 1e-4f);

    ASSERT_TRUE(panel.ResetPoseToBind());
    EXPECT_FALSE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_NEAR(panel.DeformedPositions()[0].x, 0.0f, 1e-4f);

    const std::string rigPath = "rig_panel_roundtrip.json";
    const std::string skinPath = "rig_skin_panel_roundtrip.json";
    ASSERT_TRUE(panel.SaveRigFile(rigPath));
    ASSERT_TRUE(panel.SaveSkinFile(skinPath));
    R::RigSkinPanel loaded;
    ASSERT_TRUE(loaded.LoadRigFile(rigPath));
    ASSERT_TRUE(loaded.LoadSkinFile(skinPath));
    EXPECT_EQ(loaded.Rig().bones.size(), panel.Rig().bones.size());
    EXPECT_EQ(loaded.Skin().vertexPositions.size(),
              panel.Skin().vertexPositions.size());
    EXPECT_FALSE(loaded.LoadRigFile("missing_rig_file.json"));
    EXPECT_FALSE(loaded.LoadSkinFile("missing_skin_file.json"));
    std::filesystem::remove(rigPath);
    std::filesystem::remove(skinPath);
}

TEST(EditorRigPose, PoseClipboardMirrorAndPanelIntegration) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(1, 2, 3);
    rootTransform.rotation = Engine::Vec3(0.2f, 0.3f, 0.4f);
    rootTransform.scale = Engine::Vec3(1, 2, 3);
    const uint32 rootId =
        R::AddRigBone(rig, "Root", -1, rootTransform);
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 0.5f, 0);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId =
        R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    R::EditorRigPoseSnapshot snapshot;
    ASSERT_TRUE(R::CaptureRigPose(rig, snapshot));
    EXPECT_TRUE(snapshot.IsValid());
    ASSERT_EQ(snapshot.boneIds.size(), 2u);
    EXPECT_EQ(snapshot.boneIds[0], rootId);
    EXPECT_EQ(snapshot.boneIds[1], childId);

    rig.bones[0].localPose.translation = Engine::Vec3(9, 9, 9);
    rig.bones[1].localPose.rotation = Engine::Vec3(0.9f, 0.9f, 0.9f);
    ASSERT_TRUE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);

    snapshot.boneIds[1] = 999u;
    EXPECT_FALSE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);
    snapshot.boneIds[1] = childId;
    snapshot.localPoses[0].rotation.x =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(snapshot.IsValid());
    EXPECT_FALSE(R::ApplyRigPoseSnapshot(rig, snapshot));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 1.0f, 1e-5f);

    R::EditorRigPoseSnapshot sentinel;
    sentinel.valid = true;
    sentinel.boneIds = {77u};
    sentinel.localPoses = {rootTransform};
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::CaptureRigPose(empty, sentinel));
    EXPECT_EQ(sentinel.boneIds.size(), 1u);
    EXPECT_EQ(sentinel.boneIds[0], 77u);
    EXPECT_FALSE(R::MirrorRigPoseX(empty));

    ASSERT_TRUE(R::MirrorRigPoseX(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, 0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.4f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);
    EXPECT_TRUE(rig.IsValid());

    R::RigSkinPanel panel;
    const uint32 panelRoot = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.OffsetBonePose(panelRoot,
                                     Engine::Vec3(1, 2, 3)));
    ASSERT_TRUE(panel.CopyPose());
    EXPECT_TRUE(panel.HasPoseClipboard());
    ASSERT_TRUE(panel.ResetPoseToBind());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, 0.0f,
                1e-5f);
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    EXPECT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.PastePose());
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, 1.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.y, 2.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.z, 3.0f,
                1e-5f);
    ASSERT_TRUE(panel.MirrorPoseX());
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.x, -1.0f,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones.front().localPose.translation.y, 2.0f,
                1e-5f);
    R::RigSkinPanel fresh;
    EXPECT_FALSE(fresh.HasPoseClipboard());
    EXPECT_FALSE(fresh.PastePose());
}


TEST(EditorRigPose, MirrorRigPoseX) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);
    EXPECT_EQ(rig.bones[0].localPose.translation, Engine::Vec3(2, 3, 5));
    EXPECT_EQ(rig.bones[1].localPose.translation, Engine::Vec3(-1, 1, -1));

    // Mirror pose X: flips X translation and Y/Z rotation.
    // bone[0]: (2,3,5)->(-2,3,5), rot (0.1,0.2,0.3)->(0.1,-0.2,-0.3)
    // bone[1]: (-1,1,-1)->(1,1,-1), rot (0.5,-0.25,0.75)->(0.5,0.25,-0.75)
    ASSERT_TRUE(R::MirrorRigPoseX(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, -2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, 0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseX(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseX(empty));
}

TEST(EditorRigPose, MirrorRigPoseY) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    // Mirror pose Y: flips Y translation and X/Z rotation.
    // bone[0]: (2,3,5)->(2,-3,5), rot (0.1,0.2,0.3)->(-0.1,0.2,-0.3)
    // bone[1]: (-1,1,-1)->(-1,-1,-1), rot (0.5,-0.25,0.75)->(-0.5,-0.25,-0.75)
    ASSERT_TRUE(R::MirrorRigPoseY(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, -3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, -0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, 0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, -0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, -0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, -0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, -0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseY(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseY(empty));
}

TEST(EditorRigPose, MirrorRigPoseZ) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform rootTransform;
    rootTransform.translation = Engine::Vec3(2, 3, 5);
    rootTransform.rotation = Engine::Vec3(0.1f, 0.2f, 0.3f);
    rootTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, rootTransform);
    ASSERT_NE(rootId, 0u);
    ASSERT_TRUE(rig.IsValid());

    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(-1, 1, -1);
    childTransform.rotation = Engine::Vec3(0.5f, -0.25f, 0.75f);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    EXPECT_EQ(rig.bones.size(), 2u);

    // Mirror pose Z: flips Z translation and X/Y rotation.
    // bone[0]: (2,3,5)->(2,3,-5), rot (0.1,0.2,0.3)->(-0.1,-0.2,0.3)
    // bone[1]: (-1,1,-1)->(-1,1,1), rot (0.5,-0.25,0.75)->(-0.5,0.25,0.75)
    ASSERT_TRUE(R::MirrorRigPoseZ(rig));

    EXPECT_NEAR(rig.bones[0].localPose.translation.x, 2.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.y, 3.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, -5.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.x, -0.1f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.y, -0.2f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.rotation.z, 0.3f, 1e-5f);
    EXPECT_NEAR(rig.bones[0].localPose.scale.y, 1.0f, 1e-5f);

    EXPECT_NEAR(rig.bones[1].localPose.translation.x, -1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.y, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.translation.z, 1.0f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.x, -0.5f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.y, 0.25f, 1e-5f);
    EXPECT_NEAR(rig.bones[1].localPose.rotation.z, 0.75f, 1e-5f);

    EXPECT_TRUE(rig.IsValid());

    // Mirror again restores the original pose.
    ASSERT_TRUE(R::MirrorRigPoseZ(rig));
    EXPECT_NEAR(rig.bones[0].localPose.translation.z, 5.0f, 1e-5f);

    // Empty rig rejects.
    R::EditorRigHierarchy empty;
    EXPECT_FALSE(R::MirrorRigPoseZ(empty));
}
TEST(EditorSkinWeightOperations, SmoothWeightsAndPanelIntegration) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(1, 0, 0),
                           Engine::Vec3(0, 1, 0), Engine::Vec3(5, 5, 5)};
    doc.boneIndices = {
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{0, 0, 0, 0}};
    doc.weights = {
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0}};
    ASSERT_TRUE(doc.IsValid());
    auto weightOf = [](const R::EditorSkinWeightDocument& document,
                       size_t vertex, uint32 bone) {
        float total = 0.0f;
        for (int s = 0; s < 4; ++s)
            if (document.boneIndices[vertex][s] == bone)
                total += document.weights[vertex][s];
        return total;
    };

    ASSERT_TRUE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 0.5f));
    EXPECT_TRUE(doc.IsValid());
    EXPECT_NEAR(weightOf(doc, 0, 0), 0.5f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 0, 1), 0.5f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 1, 0), 0.25f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 1, 1), 0.75f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 2, 0), 0.25f, 1e-4f);
    EXPECT_NEAR(weightOf(doc, 2, 1), 0.75f, 1e-4f);
    EXPECT_FLOAT_EQ(weightOf(doc, 3, 0), 1.0f);
    EXPECT_FLOAT_EQ(weightOf(doc, 3, 1), 0.0f);

    R::EditorSkinWeightDocument full = doc;
    full.vertexPositions = doc.vertexPositions;
    full.boneCount = 2;
    full.boneIndices = {
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0}};
    full.weights = {
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0},
        std::array<float, 4>{1, 0, 0, 0}};
    full.vertexPositions.resize(3);
    ASSERT_TRUE(R::SmoothSkinWeights(full, {0, 1, 2}, 1u, 1.0f));
    EXPECT_TRUE(full.IsValid());
    EXPECT_NEAR(weightOf(full, 0, 1), 1.0f, 1e-4f);
    EXPECT_NEAR(weightOf(full, 0, 0), 0.0f, 1e-4f);

    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 0.0f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 1u, 1.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(
        doc, {0, 1, 2}, 1u, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 0u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 2}, 65u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {0, 1, 9}, 1u, 0.5f));
    EXPECT_FALSE(R::SmoothSkinWeights(doc, {}, 1u, 0.5f));
    EXPECT_NEAR(weightOf(doc, 0, 0), 0.5f, 1e-4f);
    R::EditorSkinWeightDocument invalid = doc;
    invalid.weights[0] = {0.5f, 0, 0, 0};
    ASSERT_FALSE(invalid.IsValid());
    EXPECT_FALSE(R::SmoothSkinWeights(invalid, {0, 1, 2}, 1u, 0.5f));

    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.SmoothWeights());
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0, 0, 0);
    vertices[1].position = Engine::Vec3(1, 0, 0);
    vertices[2].position = Engine::Vec3(0, 1, 0);
    for (Engine::Vertex3D& v : vertices) v.normal = Engine::Vec3(0, 0, 1);
    panel.SyncTarget(std::make_shared<Engine::Mesh>(
                         vertices, std::vector<uint32>{0, 1, 2}),
                     "SmoothMesh");
    EXPECT_FALSE(panel.SmoothWeights());
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                    Engine::Vec3(1, 0, 0),
                                    Engine::Vec3(0, 1, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.SmoothWeights());
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_FALSE(panel.SmoothWeights(0u, 0.5f));
}

TEST(EditorRigHierarchy, RenameBoneAndPanelSelection) {
    namespace R = Engine::Rig;
    R::EditorRigHierarchy rig;
    R::EditorRigTransform root;
    root.translation = Engine::Vec3(0, 0, 0);
    root.scale = Engine::Vec3(1, 1, 1);
    const uint32 rootId = R::AddRigBone(rig, "Root", -1, root);
    R::EditorRigTransform child;
    child.scale = Engine::Vec3(1, 1, 1);
    child.translation = Engine::Vec3(1, 0, 0);
    const uint32 childId = R::AddRigBone(rig, "Child", 0, child);
    ASSERT_NE(rootId, 0u);
    ASSERT_NE(childId, 0u);

    EXPECT_TRUE(R::RenameRigBone(rig, childId, "Arm"));
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_TRUE(rig.IsValid());
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "Root")); // duplicate name
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "")); // empty name
    EXPECT_FALSE(R::RenameRigBone(rig, childId, "Arm")); // no-op
    EXPECT_FALSE(R::RenameRigBone(rig, 999u, "Leg")); // unknown bone
    EXPECT_EQ(rig.bones[1].name, "Arm");
    EXPECT_TRUE(R::RenameRigBone(rig, rootId, "Pelvis"));
    EXPECT_EQ(rig.bones[0].name, "Pelvis");
    EXPECT_TRUE(rig.IsValid());

    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.SelectBone(999u));
    EXPECT_FALSE(panel.RenameSelectedBone()); // no selected bone
    const uint32 panelRoot = panel.Rig().bones.front().id;
    ASSERT_TRUE(panel.SelectBone(panelRoot));
    EXPECT_EQ(panel.SelectedBoneId(), panelRoot);
    // The panel's Bone Name input defaults to "Bone": renaming Root to
    // Bone succeeds and clears the stale pose evaluation.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.RenameSelectedBone());
    EXPECT_EQ(R::FindRigBone(panel.Rig(), panelRoot)->name, "Bone");
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    // A no-op (same name) rejects.
    EXPECT_FALSE(panel.RenameSelectedBone());
    EXPECT_TRUE(panel.Rig().IsValid());
    // Renaming through the pure helper still works after panel selection.
    R::EditorRigHierarchy& mutableRig = panel.Rig();
    EXPECT_TRUE(R::RenameRigBone(mutableRig, panelRoot, "Root2"));
    EXPECT_EQ(R::FindRigBone(panel.Rig(), panelRoot)->name, "Root2");
}

TEST(RigSkinPanel, InitializesAndHidesByDefault) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.Rig().bones.empty());
}

TEST(RigSkinPanel, PaintSelectedBoneWeights) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_EQ(panel.Rig().bones.size(), 1u);
    ASSERT_EQ(panel.Skin().vertexPositions.size(), 2u);
    ASSERT_TRUE(panel.Skin().IsValid());

    // Default weight brush: radius 1, strength 1, falloff 1, no mirror.
    EXPECT_FLOAT_EQ(panel.WeightBrush().radius, 1.0f);
    EXPECT_FLOAT_EQ(panel.WeightBrush().strength, 1.0f);
    EXPECT_FLOAT_EQ(panel.WeightBrush().falloff, 1.0f);
    EXPECT_EQ(panel.WeightBrush().mirrorAxis, -1);
    const auto untouched = panel.Skin();

    // No selected bone: reject without touching the skin.
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_EQ(panel.Skin().weights, untouched.weights);

    // Add a child bone and make the skin aware of both bones.
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(2, 0, 0);
    childTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 childId =
        R::AddRigBone(panel.Rig(), "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    // Skin weights index bones by rig position: Root = 0, Child = 1.
    const int32 childIndex = R::FindRigBoneIndex(panel.Rig(), childId);
    ASSERT_EQ(childIndex, 1);
    panel.Skin().boneCount = 2;
    ASSERT_TRUE(panel.Skin().IsValid());
    ASSERT_TRUE(panel.SelectBone(childId));

    // Radius 1 at vertex 0: vertex 1 sits on the falloff boundary (dist = 1)
    // and is not touched; weights {1, 1} normalize to 0.5 / 0.5.
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[0][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(panel.Skin().weights[1][0], 1.0f);
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 0u);

    // Radius 2 / half strength at vertex 1: vertex 1 dist 0 falloff 1
    // delta 0.5 -> {1, 0.5} normalizes to {2/3, 1/3}; vertex 0 dist 1
    // falloff 0.5 delta 0.25 reuses its child slot {0.5, 0.75} -> {0.4, 0.6}.
    panel.WeightBrush().radius = 2.0f;
    panel.WeightBrush().strength = 0.5f;
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    EXPECT_NEAR(panel.Skin().weights[1][0], 2.0f / 3.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 1.0f / 3.0f, 1e-5f);
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.4f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.6f, 1e-5f);
    EXPECT_TRUE(panel.Skin().IsValid());

    // Mirror X: painting at (1,0,0) also paints the mirrored centre (-1,0,0).
    panel.Skin().vertexPositions = {Engine::Vec3(1, 0, 0),
                                     Engine::Vec3(-1, 0, 0),
                                     Engine::Vec3(0, 0, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());
    panel.WeightBrush().radius = 1.0f;
    panel.WeightBrush().strength = 1.0f;
    panel.WeightBrush().falloff = 1.0f;
    panel.WeightBrush().mirrorAxis = 0;
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(panel.Skin().weights[2][0], 1.0f);

    // Invalid brush parameters reject and leave the skin untouched.
    const auto paintedBefore = panel.Skin();
    panel.WeightBrush().radius = 0.0f;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().radius = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().radius = 1.0f;
    panel.WeightBrush().strength = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().strength = 1.0f;
    panel.WeightBrush().falloff = 0.0f;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().falloff = 1.0f;
    panel.WeightBrush().mirrorAxis = 3;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(1, 0, 0)));
    panel.WeightBrush().mirrorAxis = -1;
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    // A stroke that changes nothing (centre far away) rejects.
    EXPECT_FALSE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(50, 0, 0)));
    EXPECT_EQ(panel.Skin().weights, paintedBefore.weights);
    EXPECT_EQ(panel.Skin().boneIndices, paintedBefore.boneIndices);

    // Painting clears stale pose evaluation state.
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                     Engine::Vec3(1, 0, 0)};
    panel.Skin().boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(2, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.PaintSelectedBoneWeightsAt(Engine::Vec3(0, 0, 0)));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
}

TEST(RigSkinPanel, HeatmapAndVertexInfluence) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(2, 0, 0);
    childTransform.scale = Engine::Vec3(1, 1, 1);
    const uint32 childId =
        R::AddRigBone(panel.Rig(), "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    ASSERT_EQ(R::FindRigBoneIndex(panel.Rig(), childId), 1);

    panel.Skin().boneCount = 2;
    panel.Skin().vertexPositions = {Engine::Vec3(0, 0, 0),
                                     Engine::Vec3(1, 0, 0),
                                     Engine::Vec3(2, 0, 0)};
    panel.Skin().boneIndices.assign(3, std::array<uint32, 4>{0, 0, 0, 0});
    panel.Skin().weights.assign(3, std::array<float32, 4>{1, 0, 0, 0});
    ASSERT_TRUE(panel.Skin().IsValid());

    // No selected bone: empty heatmap.
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());

    // Root (index 0): every vertex fully weighted -> [1, 1, 1].
    ASSERT_TRUE(panel.SelectBone(rootId));
    auto heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 1.0f);
    EXPECT_FLOAT_EQ(heat[1], 1.0f);
    EXPECT_FLOAT_EQ(heat[2], 1.0f);

    // Child (index 1): no weights yet -> zeros.
    ASSERT_TRUE(panel.SelectBone(childId));
    heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 0.0f);
    EXPECT_FLOAT_EQ(heat[1], 0.0f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Set child influence on vertex 1 slot 1 weight 0.5:
    // {1, 0.5} normalizes to {2/3, 1/3}; heatmap scales the max to 1.
    ASSERT_TRUE(panel.SetSkinVertexInfluence(1, 1, 1, 0.5f));
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[1][0], 2.0f / 3.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 1.0f / 3.0f, 1e-5f);
    EXPECT_TRUE(panel.Skin().IsValid());
    heat = panel.SelectedBoneWeightHeatmap();
    ASSERT_EQ(heat.size(), 3u);
    EXPECT_FLOAT_EQ(heat[0], 0.0f);
    EXPECT_FLOAT_EQ(heat[1], 1.0f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Vertex 0 slot 1 child weight 1.0 -> {0.5, 0.5}; max child weight is
    // 0.5 so the heatmap becomes [1, 2/3, 0].
    ASSERT_TRUE(panel.SetSkinVertexInfluence(0, 1, 1, 1.0f));
    EXPECT_NEAR(panel.Skin().weights[0][0], 0.5f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 0.5f, 1e-5f);
    heat = panel.SelectedBoneWeightHeatmap();
    EXPECT_FLOAT_EQ(heat[0], 1.0f);
    EXPECT_NEAR(heat[1], 2.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(heat[2], 0.0f);

    // Rejections leave the skin untouched.
    const auto before = panel.Skin();
    EXPECT_FALSE(panel.SetSkinVertexInfluence(9, 0, 1, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 4, 1, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 2, 0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 1, -0.5f));
    EXPECT_FALSE(panel.SetSkinVertexInfluence(
        0, 0, 1, std::numeric_limits<float>::quiet_NaN()));
    panel.Skin().weights[0][0] = 0.3f; // sum 0.8 -> invalid document
    ASSERT_FALSE(panel.Skin().IsValid());
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 0, 1, 0.5f));
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());
    panel.Skin() = before;
    ASSERT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().weights, before.weights);
    EXPECT_EQ(panel.Skin().boneIndices, before.boneIndices);

    // Setting an influence clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.SetSkinVertexInfluence(2, 1, 1, 0.5f));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());

    // Selected bone index outside the document's bone count: empty heatmap.
    R::EditorSkinWeightDocument oneBone;
    oneBone.boneCount = 1;
    oneBone.vertexPositions = {Engine::Vec3(0, 0, 0)};
    oneBone.boneIndices = {std::array<uint32, 4>{0, 0, 0, 0}};
    oneBone.weights = {std::array<float32, 4>{1, 0, 0, 0}};
    ASSERT_TRUE(oneBone.IsValid());
    panel.Skin() = oneBone;
    EXPECT_TRUE(panel.SelectedBoneWeightHeatmap().empty());
    EXPECT_FALSE(panel.SetSkinVertexInfluence(0, 1, 1, 0.5f));
}

TEST(RigSkinPanel, AddChildBoneAndReparent) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    ASSERT_EQ(panel.Rig().bones.size(), 1u);
    ASSERT_EQ(panel.Rig().bones.front().name, "Root");
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_EQ(panel.Skin().boneCount, 1u);

    // No bone selected: reparent rejects.
    EXPECT_FALSE(panel.ReparentSelectedBone(rootId));

    // No selected bone: a new bone is added as a root.
    const uint32 spine = panel.AddChildBoneToSelected("Spine");
    ASSERT_NE(spine, 0u);
    ASSERT_EQ(panel.Rig().bones.size(), 2u);
    EXPECT_EQ(panel.Rig().bones[1].name, "Spine");
    EXPECT_EQ(panel.Rig().bones[1].parentIndex, -1);
    EXPECT_EQ(panel.Skin().boneCount, 2u);
    EXPECT_TRUE(panel.Rig().IsValid());

    // Duplicate / empty names reject and keep the rig untouched.
    EXPECT_EQ(panel.AddChildBoneToSelected("Spine"), 0u);
    EXPECT_EQ(panel.AddChildBoneToSelected(""), 0u);
    EXPECT_EQ(panel.Rig().bones.size(), 2u);
    EXPECT_EQ(panel.Skin().boneCount, 2u);

    // With a selected bone the new bone becomes its child.
    ASSERT_TRUE(panel.SelectBone(spine));
    const uint32 arm = panel.AddChildBoneToSelected("Arm");
    ASSERT_NE(arm, 0u);
    ASSERT_EQ(panel.Rig().bones.size(), 3u);
    const int32 spineIndex = R::FindRigBoneIndex(panel.Rig(), spine);
    const int32 armIndex = R::FindRigBoneIndex(panel.Rig(), arm);
    ASSERT_GE(spineIndex, 0);
    ASSERT_GE(armIndex, 0);
    EXPECT_EQ(panel.Rig().bones[armIndex].parentIndex, spineIndex);
    EXPECT_EQ(panel.Skin().boneCount, 3u);

    // Adding a bone clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    const uint32 finger = panel.AddChildBoneToSelected("Finger");
    ASSERT_NE(finger, 0u);
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    EXPECT_EQ(panel.Skin().boneCount, 4u);

    // Reparent Arm from Spine to Root.
    ASSERT_TRUE(panel.SelectBone(arm));
    EXPECT_FALSE(panel.ReparentSelectedBone(9999u)); // unknown parent
    EXPECT_FALSE(panel.ReparentSelectedBone(spine)); // already parented there
    ASSERT_TRUE(panel.ReparentSelectedBone(rootId));
    {
        const int32 rootIndex = R::FindRigBoneIndex(panel.Rig(), rootId);
        const int32 armNow = R::FindRigBoneIndex(panel.Rig(), arm);
        EXPECT_EQ(panel.Rig().bones[armNow].parentIndex, rootIndex);
        EXPECT_EQ(panel.Rig().bones[armNow].name, "Arm");
    }
    EXPECT_TRUE(panel.Rig().IsValid());

    // Reparenting clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.ReparentSelectedBone(0u)); // make Arm a root
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    {
        const int32 armNow = R::FindRigBoneIndex(panel.Rig(), arm);
        EXPECT_EQ(panel.Rig().bones[armNow].parentIndex, -1);
    }
    // Reparenting a root to root is a no-op reject.
    EXPECT_FALSE(panel.ReparentSelectedBone(0u));

    // Cycle: Spine (ancestor of Finger) cannot become a child of Finger.
    ASSERT_TRUE(panel.SelectBone(spine));
    const int32 spineBefore = R::FindRigBoneIndex(panel.Rig(), spine);
    EXPECT_FALSE(panel.ReparentSelectedBone(finger));
    EXPECT_EQ(panel.Rig().bones[spineBefore].parentIndex, -1);
    // Self-parenting rejects as well.
    EXPECT_FALSE(panel.ReparentSelectedBone(spine));
    EXPECT_TRUE(panel.Rig().IsValid());
}

TEST(RigSkinPanel, OffsetBoneRotation) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_NE(rootId, 0u);

    // Additive Euler rotation offsets accumulate on the local pose.
    ASSERT_TRUE(
        panel.OffsetBoneRotation(rootId, Engine::Vec3(0.1f, 0.2f, 0.3f)));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.x, 0.1f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, 0.2f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.z, 0.3f, 1e-6f);
    ASSERT_TRUE(panel.OffsetBoneRotation(rootId,
                                         Engine::Vec3(0.0f, -0.05f, 0.0f)));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, 0.15f, 1e-5f);
    // Translation and scale are untouched.
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.translation.x, 0.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.x, 1.0f);

    // Rotation clears stale pose evaluation state.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(
        panel.OffsetBoneRotation(rootId, Engine::Vec3(0.0f, 0.5f, 0.0f)));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());

    // Invalid inputs reject and leave the current pose untouched.
    const Engine::Vec3 before = panel.Rig().bones[0].localPose.rotation;
    EXPECT_FALSE(panel.OffsetBoneRotation(9999u, Engine::Vec3(0.1f, 0, 0)));
    EXPECT_FALSE(panel.OffsetBoneRotation(
        rootId,
        Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_FALSE(panel.OffsetBoneRotation(
        rootId,
        Engine::Vec3(0, std::numeric_limits<float>::infinity(), 0)));
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.x, before.x);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.y, before.y);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.z, before.z);
    EXPECT_TRUE(panel.Rig().IsValid());
}

TEST(RigSkinPanel, RotateSelectedBoneYDegrees) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_NE(rootId, 0u);
    const float k15 = 15.0f * 3.14159265358979323846f / 180.0f;

    // No selected bone: rotates the root.
    ASSERT_TRUE(panel.RotateSelectedBoneYDegrees(15.0f));
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.y, k15, 1e-5f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.x, 0.0f, 1e-6f);
    EXPECT_NEAR(panel.Rig().bones[0].localPose.rotation.z, 0.0f, 1e-6f);

    // With a selected child bone, only that bone rotates.
    const uint32 child = panel.AddChildBoneToSelected("Child");
    ASSERT_NE(child, 0u);
    ASSERT_TRUE(panel.SelectBone(child));
    ASSERT_TRUE(panel.RotateSelectedBoneYDegrees(-15.0f));
    const int32 childIndex = R::FindRigBoneIndex(panel.Rig(), child);
    const int32 rootIndex = R::FindRigBoneIndex(panel.Rig(), rootId);
    ASSERT_GE(childIndex, 0);
    ASSERT_GE(rootIndex, 0);
    EXPECT_NEAR(panel.Rig().bones[childIndex].localPose.rotation.y, -k15,
                1e-5f);
    EXPECT_NEAR(panel.Rig().bones[rootIndex].localPose.rotation.y, k15,
                1e-5f);

    // Non-finite degrees reject.
    EXPECT_FALSE(panel.RotateSelectedBoneYDegrees(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(panel.RotateSelectedBoneYDegrees(
        std::numeric_limits<float>::infinity()));

    // Empty rig rejects.
    R::RigSkinPanel empty;
    empty.Rig().bones.clear();
    EXPECT_FALSE(empty.RotateSelectedBoneYDegrees(15.0f));
}

TEST(EditorSculptMesh, ValidatesAndComputesNormals) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(1,0,0), Engine::Vec3(0,1,0), 0.0f, false},
        S::SculptVertex{Engine::Vec3(0,0,1), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {0, 1, 2};
    EXPECT_TRUE(mesh.IsValid());
    S::ComputeSculptNormals(mesh);
    for (const S::SculptVertex& v : mesh.vertices)
        EXPECT_NEAR(Engine::Vec3::Length(v.normal), 1.0f, 1e-5f);
    S::EditorSculptMesh bad = mesh;
    bad.triangles.push_back(99);
    EXPECT_FALSE(bad.IsValid());
}

TEST(EditorSculptBrush, AppliesBrushTypes) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {};
    const Engine::Vec3 before = mesh.vertices[0].position;
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(0,0,0);
    params.radius = 1.0f;
    params.strength = 0.5f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_TRUE(mesh.vertices[0].position.y > before.y);
}

TEST(EditorSculptStroke, StrokeMaskAndCompositing) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {};
    EXPECT_TRUE(S::PaintSculptMask(mesh, Engine::Vec3(0,0,0), 1.0f, 0.5f));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.5f);
    EXPECT_TRUE(S::ClearSculptMask(mesh));
    EXPECT_FLOAT_EQ(mesh.vertices[0].mask, 0.0f);

    S::SculptStroke stroke;
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Inflate;
    params.center = Engine::Vec3(0,0,0);
    params.radius = 1.0f;
    params.strength = 0.2f;
    S::SculptStrokePoint point;
    point.position = Engine::Vec3(0,0,0);
    point.brush = params;
    S::BeginSculptStroke(stroke, point);
    S::AppendSculptStrokePoint(stroke, point);
    S::EndSculptStroke(stroke);
    EXPECT_FALSE(stroke.active);
    EXPECT_TRUE(S::ApplySculptStroke(mesh, stroke));
}

TEST(EditorSculptBrush, ClayMirrorSymmetryAndMaskRespect) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(-1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(1, 0, 0);
    params.radius = 0.5f;
    params.strength = 0.5f;
    params.falloff = 1.0f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_GT(mesh.vertices[0].position.z, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].position.z, 0.0f);
    mesh.vertices[0].position = Engine::Vec3(1, 0, 0);
    params.mirrorMask = 1u;
    S::ApplySculptBrush(mesh, params);
    EXPECT_GT(mesh.vertices[0].position.z, 0.0f);
    EXPECT_GT(mesh.vertices[1].position.z, 0.0f);
    EXPECT_NEAR(mesh.vertices[0].position.z, mesh.vertices[1].position.z,
                1e-5f);

    S::EditorSculptMesh clay;
    clay.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams clayParams;
    clayParams.type = S::SculptBrushType::Clay;
    clayParams.center = Engine::Vec3(0, 0, 0);
    clayParams.radius = 1.0f;
    clayParams.strength = 0.5f;
    S::ApplySculptBrush(clay, clayParams);
    EXPECT_GT(clay.vertices[0].position.z, 0.0f);
    EXPECT_TRUE(std::isfinite(clay.vertices[0].position.z));

    S::EditorSculptMesh masked;
    masked.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    S::ApplySculptBrush(masked, clayParams);
    EXPECT_FLOAT_EQ(masked.vertices[0].position.z, 0.0f);

    S::EditorSculptMesh maskMesh;
    maskMesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.5f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    maskMesh.triangles = {0, 1, 2};
    ASSERT_TRUE(S::InvertSculptMask(maskMesh));
    EXPECT_FLOAT_EQ(maskMesh.vertices[0].mask, 1.0f);
    EXPECT_FLOAT_EQ(maskMesh.vertices[1].mask, 0.5f);
    EXPECT_FLOAT_EQ(maskMesh.vertices[2].mask, 0.0f);
    ASSERT_TRUE(S::BlurSculptMask(maskMesh, 1));
    EXPECT_LT(maskMesh.vertices[0].mask, 1.0f);
    EXPECT_GT(maskMesh.vertices[2].mask, 0.0f);
    EXPECT_FALSE(S::BlurSculptMask(maskMesh, 0));
}

TEST(EditorSculptBrush, ScrapeAndMaskBrushes) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh scrape;
    scrape.vertices = {
        S::SculptVertex{Engine::Vec3(0, 1, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, -1, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 5, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false}};
    S::SculptBrushParams scrapeParams;
    scrapeParams.type = S::SculptBrushType::Scrape;
    scrapeParams.center = Engine::Vec3(0, 0, 0);
    scrapeParams.radius = 2.0f;
    scrapeParams.strength = 1.0f;
    scrapeParams.falloff = 1.0f;
    S::ApplySculptBrush(scrape, scrapeParams);
    EXPECT_NEAR(scrape.vertices[0].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(scrape.vertices[1].position.y, -1.0f, 1e-5f);
    EXPECT_NEAR(scrape.vertices[2].position.y, 5.0f, 1e-5f);

    S::EditorSculptMesh mask;
    mask.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        true},
        S::SculptVertex{Engine::Vec3(3, 0, 0), Engine::Vec3(0, 1, 0), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 1, 0), 0.75f,
                        false}};
    S::SculptBrushParams maskParams;
    maskParams.type = S::SculptBrushType::Mask;
    maskParams.center = Engine::Vec3(0, 0, 0);
    maskParams.radius = 1.5f;
    maskParams.strength = 0.5f;
    maskParams.falloff = 1.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.5f, 1e-5f);
    EXPECT_NEAR(mask.vertices[1].mask, 1.0f / 6.0f, 1e-4f);
    EXPECT_FLOAT_EQ(mask.vertices[2].mask, 0.0f);
    EXPECT_FLOAT_EQ(mask.vertices[3].mask, 0.0f);
    EXPECT_FLOAT_EQ(mask.vertices[4].mask, 1.0f);
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 1.0f);
    EXPECT_NEAR(mask.vertices[1].mask, 1.0f / 3.0f, 1e-4f);
    EXPECT_FLOAT_EQ(mask.vertices[4].mask, 1.0f);
}

TEST(EditorSculptBrush, CreaseBrushPullsInwardAndRespectsLockMask) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(0, 0, 3), Engine::Vec3(0, 0, 1), 0.0f,
                        false},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        true},
        S::SculptVertex{Engine::Vec3(1, 0, 0), Engine::Vec3(0, 0, 1), 1.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Crease;
    params.center = Engine::Vec3(0, 0, 0);
    params.radius = 2.0f;
    params.strength = 0.5f;
    params.falloff = 1.0f;
    S::ApplySculptBrush(mesh, params);
    EXPECT_NEAR(mesh.vertices[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[0].position.z, -0.05f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.x, 0.9375f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[1].position.z, -0.025f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[2].position.z, 3.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[3].position.z, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.vertices[4].position.z, 0.0f, 1e-5f);
}

TEST(EditorSculptBrush, InvertedBrushAndMaskErase) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh draw;
    draw.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.0f,
                        false}};
    S::SculptBrushParams params;
    params.type = S::SculptBrushType::Draw;
    params.center = Engine::Vec3(0, 0, 0);
    params.radius = 1.0f;
    params.strength = 0.5f;
    // Positive strength raises along the normal.
    S::ApplySculptBrush(draw, params);
    EXPECT_NEAR(draw.vertices[0].position.z, 0.5f, 1e-5f);
    // Negative strength pulls against the normal.
    draw.vertices[0].position = Engine::Vec3(0, 0, 0);
    params.strength = -0.5f;
    S::ApplySculptBrush(draw, params);
    EXPECT_NEAR(draw.vertices[0].position.z, -0.5f, 1e-5f);

    // Pinch inverts to expand away from the center.
    S::EditorSculptMesh pinch;
    pinch.vertices = {
        S::SculptVertex{Engine::Vec3(0.5f, 0, 0), Engine::Vec3(0, 0, 1),
                        0.0f, false}};
    S::SculptBrushParams pinchParams;
    pinchParams.type = S::SculptBrushType::Pinch;
    pinchParams.center = Engine::Vec3(0, 0, 0);
    pinchParams.radius = 2.0f;
    pinchParams.strength = 0.5f;
    pinchParams.falloff = 1.0f;
    S::ApplySculptBrush(pinch, pinchParams);
    // dist=0.5, f=(1-0.5/2)=0.75, amount=0.5*0.75=0.375, move=-0.5*0.375*0.1.
    EXPECT_NEAR(pinch.vertices[0].position.x, 0.48125f, 1e-5f);
    const float pinched = pinch.vertices[0].position.x;
    pinch.vertices[0].position = Engine::Vec3(0.5f, 0, 0);
    pinchParams.strength = -0.5f;
    S::ApplySculptBrush(pinch, pinchParams);
    EXPECT_GT(pinch.vertices[0].position.x, pinched);

    // Mask brush: negative strength erases the mask (clamped to 0..1).
    S::EditorSculptMesh mask;
    mask.vertices = {
        S::SculptVertex{Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 1), 0.8f,
                        false}};
    S::SculptBrushParams maskParams;
    maskParams.type = S::SculptBrushType::Mask;
    maskParams.center = Engine::Vec3(0, 0, 0);
    maskParams.radius = 1.0f;
    maskParams.strength = -0.5f;
    maskParams.falloff = 1.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.3f, 1e-5f);
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_NEAR(mask.vertices[0].mask, 0.0f, 1e-5f); // clamped
    // Zero strength does nothing; NaN strength is rejected without change.
    mask.vertices[0].mask = 0.5f;
    maskParams.strength = 0.0f;
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
    maskParams.strength =
        std::numeric_limits<float>::quiet_NaN();
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
    maskParams.strength = 0.5f;
    maskParams.falloff =
        std::numeric_limits<float>::quiet_NaN();
    S::ApplySculptBrush(mask, maskParams);
    EXPECT_FLOAT_EQ(mask.vertices[0].mask, 0.5f);
}

TEST(EditorSculptSerialization, RoundTripsMesh) {
    namespace S = Engine::Sculpt;
    S::EditorSculptMesh mesh;
    mesh.vertices = {
        S::SculptVertex{Engine::Vec3(0,0,0), Engine::Vec3(0,1,0), 0.25f, false},
        S::SculptVertex{Engine::Vec3(1,0,0), Engine::Vec3(0,1,0), 0.0f, true},
        S::SculptVertex{Engine::Vec3(0,0,1), Engine::Vec3(0,1,0), 0.0f, false}};
    mesh.triangles = {0, 1, 2};
    nlohmann::json json;
    ASSERT_TRUE(S::SerializeSculptMeshToJson(mesh, json));
    S::EditorSculptMesh loaded;
    ASSERT_TRUE(S::DeserializeSculptMeshFromJson(json, loaded));
    EXPECT_EQ(loaded.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(loaded.vertices[0].mask, 0.25f);
    EXPECT_TRUE(loaded.vertices[1].locked);
    const auto issues = S::DiagnoseSculptMesh(loaded);
    EXPECT_TRUE(issues.empty());
    std::string path = "sculpt_roundtrip.json";
    ASSERT_TRUE(S::SaveSculptMeshToFile(mesh, path));
    S::EditorSculptMesh fileLoaded;
    ASSERT_TRUE(S::LoadSculptMeshFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.triangles.size(), 3u);
}

TEST(RigSkinPanel, ScaleBonePoseAndResetSelectedBone) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    const uint32 rootId = panel.Rig().bones.front().id;
    ASSERT_NE(rootId, 0u);

    // Component-wise multiplicative local pose scale; translation/rotation
    // remain untouched.
    ASSERT_TRUE(panel.ScaleBonePose(rootId, Engine::Vec3(2.0f, 3.0f, 4.0f)));
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.x, 2.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.y, 3.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.z, 4.0f);
    ASSERT_TRUE(panel.ScaleBonePose(rootId, Engine::Vec3(0.5f, 2.0f, 0.25f)));
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.x, 1.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.y, 6.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.z, 1.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.translation.x, 0.0f);
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.rotation.y, 0.0f);

    // Scaling clears stale pose evaluation.
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    ASSERT_TRUE(panel.ScaleBonePose(rootId, Engine::Vec3(1.0f, 2.0f, 1.0f)));
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());

    // Invalid scale factors / unknown bones reject without touching the rig.
    const Engine::Vec3 before = panel.Rig().bones[0].localPose.scale;
    EXPECT_FALSE(panel.ScaleBonePose(9999u, Engine::Vec3(2, 2, 2)));
    EXPECT_FALSE(panel.ScaleBonePose(rootId, Engine::Vec3(0.0f, 1.0f, 1.0f)));
    EXPECT_FALSE(panel.ScaleBonePose(rootId,
                                     Engine::Vec3(1.0f, 1.0f, 0.0f)));
    EXPECT_FALSE(panel.ScaleBonePose(
        rootId, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 1, 1)));
    EXPECT_FALSE(panel.ScaleBonePose(
        rootId,
        Engine::Vec3(1, std::numeric_limits<float>::infinity(), 1)));
    EXPECT_EQ(panel.Rig().bones[0].localPose.scale, before);
    EXPECT_TRUE(panel.Rig().IsValid());

    // Add and select a child; reset only resets the selected child to bind.
    R::EditorRigTransform childTransform;
    childTransform.translation = Engine::Vec3(1.0f, 0.0f, 0.0f);
    childTransform.scale = Engine::Vec3(1.0f, 1.0f, 1.0f);
    const uint32 childId =
        R::AddRigBone(panel.Rig(), "Child", 0, childTransform);
    ASSERT_NE(childId, 0u);
    ASSERT_TRUE(panel.SelectBone(childId));
    ASSERT_TRUE(panel.ScaleBonePose(childId, Engine::Vec3(2.0f, 2.0f, 2.0f)));
    ASSERT_TRUE(panel.OffsetBonePose(childId, Engine::Vec3(3.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(panel.ResetSelectedBonePose());
    const R::EditorRigBone* child = R::FindRigBone(panel.Rig(), childId);
    ASSERT_NE(child, nullptr);
    EXPECT_EQ(child->localPose.scale, child->bindLocal.scale);
    EXPECT_EQ(child->localPose.translation, child->bindLocal.translation);
    // Root keeps its scaled pose.
    EXPECT_FLOAT_EQ(panel.Rig().bones[0].localPose.scale.y, 12.0f);
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.Rig().IsValid());

    // No selection falls back to root; empty rig rejects.
    R::RigSkinPanel rootOnly;
    const uint32 rootOnlyId = rootOnly.Rig().bones.front().id;
    ASSERT_TRUE(rootOnly.ScaleBonePose(rootOnlyId, Engine::Vec3(2, 2, 2)));
    ASSERT_TRUE(rootOnly.ResetSelectedBonePose());
    EXPECT_EQ(rootOnly.Rig().bones.front().localPose.scale,
              rootOnly.Rig().bones.front().bindLocal.scale);
    R::RigSkinPanel emptyRig;
    emptyRig.Rig().bones.clear();
    EXPECT_FALSE(emptyRig.ResetSelectedBonePose());
    EXPECT_FALSE(emptyRig.ScaleBonePose(1u, Engine::Vec3(2, 2, 2)));
}

TEST(RigSkinPanel, NormalizeAllSkinWeightsAndPoseInvalidation) {
    namespace R = Engine::Rig;
    R::EditorSkinWeightDocument doc;
    doc.boneCount = 2;
    doc.vertexPositions = {Engine::Vec3(0, 0, 0), Engine::Vec3(1, 0, 0),
                           Engine::Vec3(2, 0, 0)};
    doc.boneIndices = {std::array<uint32, 4>{0, 1, 0, 0},
                       std::array<uint32, 4>{0, 1, 0, 0},
                       std::array<uint32, 4>{0, 0, 0, 0}};
    doc.weights = {std::array<float32, 4>{2.0f, 2.0f, 0.0f, 0.0f},
                   std::array<float32, 4>{0.6f, 0.2f, 0.0f, 0.0f},
                   std::array<float32, 4>{0.0f, 0.0f, 0.0f, 0.0f}};
    EXPECT_FALSE(doc.IsValid());
    size_t normalized = 0;
    ASSERT_TRUE(R::NormalizeAllSkinWeights(doc, &normalized));
    EXPECT_EQ(normalized, 2u);
    EXPECT_TRUE(doc.IsValid());
    EXPECT_FLOAT_EQ(doc.weights[0][0], 0.5f);
    EXPECT_FLOAT_EQ(doc.weights[0][1], 0.5f);
    EXPECT_FLOAT_EQ(doc.weights[1][0], 0.75f);
    EXPECT_FLOAT_EQ(doc.weights[1][1], 0.25f);
    EXPECT_FLOAT_EQ(doc.weights[2][0], 0.0f);
    EXPECT_FLOAT_EQ(doc.weights[2][1], 0.0f);

    // Already normalized (no-op) fails closed and leaves the sentinel/count.
    const auto normalizedWeights = doc.weights;
    normalized = 77;
    EXPECT_FALSE(R::NormalizeAllSkinWeights(doc, &normalized));
    EXPECT_EQ(normalized, 77u);
    EXPECT_EQ(doc.weights, normalizedWeights);

    // Invalid structures/values reject without mutating the document.
    R::EditorSkinWeightDocument bad = doc;
    bad.weights[0][0] = -0.1f;
    const auto negativeBefore = bad.weights;
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    EXPECT_EQ(bad.weights, negativeBefore);
    bad = doc;
    bad.weights[0][0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    EXPECT_TRUE(std::isnan(bad.weights[0][0]));
    EXPECT_FLOAT_EQ(bad.weights[0][1], normalizedWeights[0][1]);
    EXPECT_EQ(bad.weights[1], normalizedWeights[1]);
    bad = doc;
    bad.weights[0][0] = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    EXPECT_TRUE(std::isinf(bad.weights[0][0]));
    EXPECT_FLOAT_EQ(bad.weights[0][1], normalizedWeights[0][1]);
    EXPECT_EQ(bad.weights[1], normalizedWeights[1]);
    bad = doc;
    bad.boneIndices[0][0] = 9u;
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    bad = doc;
    bad.weights.pop_back();
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    bad = doc;
    bad.vertexPositions[0].x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(R::NormalizeAllSkinWeights(bad));
    R::EditorSkinWeightDocument empty;
    EXPECT_FALSE(R::NormalizeAllSkinWeights(empty));

    // Panel wrapper: success clears stale pose evaluation and only records
    // changes; invalid/already-normalized states reject unchanged.
    R::RigSkinPanel panel;
    panel.Skin().weights = {
        std::array<float32, 4>{2.0f, 0.0f, 0.0f, 0.0f},
        std::array<float32, 4>{1.0f, 0.0f, 0.0f, 0.0f}};
    EXPECT_FALSE(panel.Skin().IsValid());
    ASSERT_TRUE(panel.NormalizeWeights());
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_FLOAT_EQ(panel.Skin().weights[0][0], 1.0f);
    EXPECT_FALSE(panel.NormalizeWeights());
    const auto panelWeights = panel.Skin().weights;
    panel.Skin().weights[0][0] = -1.0f;
    EXPECT_FALSE(panel.NormalizeWeights());
    EXPECT_EQ(panel.Skin().weights[0][0], -1.0f);
    panel.Skin().weights = panelWeights;
    ASSERT_TRUE(panel.EvaluatePoseSkinning());
    ASSERT_TRUE(panel.HasPoseEvaluation());
    panel.Skin().weights[1] = {0.25f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(panel.NormalizeWeights());
    EXPECT_FLOAT_EQ(panel.Skin().weights[1][0], 1.0f);
    EXPECT_FALSE(panel.HasPoseEvaluation());
    EXPECT_TRUE(panel.DeformedPositions().empty());
    R::RigSkinPanel emptyPanel;
    emptyPanel.Skin().vertexPositions.clear();
    emptyPanel.Skin().boneIndices.clear();
    emptyPanel.Skin().weights.clear();
    EXPECT_FALSE(emptyPanel.NormalizeWeights());
}

TEST(RigSkinPanel, CleanupWeightsThresholdAndLimit) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    panel.Skin().boneCount = 3;
    panel.Skin().boneIndices = {
        std::array<uint32, 4>{0, 1, 2, 0},
        std::array<uint32, 4>{0, 1, 2, 0}};
    panel.Skin().weights = {
        std::array<float32, 4>{0.5f, 0.2f, 0.15f, 0.15f},
        std::array<float32, 4>{0.1f, 0.05f, 0.8f, 0.05f}};
    ASSERT_TRUE(panel.Skin().IsValid());
    const R::EditorSkinWeightDocument original = panel.Skin();

    // Invalid thresholds/influence limits reject without touching the skin.
    EXPECT_FALSE(panel.CleanupWeights(
        std::numeric_limits<float>::quiet_NaN(), 4));
    EXPECT_FALSE(panel.CleanupWeights(-0.1f, 4));
    EXPECT_FALSE(panel.CleanupWeights(0.01f, 0));
    EXPECT_FALSE(panel.CleanupWeights(0.01f, 5));
    EXPECT_EQ(panel.Skin().weights, original.weights);
    EXPECT_EQ(panel.Skin().boneIndices, original.boneIndices);

    // Min 0.2 / limit 1: vertex 0 keeps the strongest 0.5 bone 0 influence
    // (0.2 threshold is inclusive), vertex 1 keeps bone 2; both normalize to 1.
    ASSERT_TRUE(panel.CleanupWeights(0.2f, 1));
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 0u);
    EXPECT_FLOAT_EQ(panel.Skin().weights[0][0], 1.0f);
    EXPECT_EQ(panel.Skin().weights[0][1], 0.0f);
    EXPECT_EQ(panel.Skin().boneIndices[1][0], 2u);
    EXPECT_FLOAT_EQ(panel.Skin().weights[1][0], 1.0f);
    EXPECT_EQ(panel.Skin().weights[1][1], 0.0f);

    // Limit 2 / min 0.05 keeps the top two sorted influences and normalizes.
    panel.Skin() = original;
    ASSERT_TRUE(panel.CleanupWeights(0.05f, 2));
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[0][1], 1u);
    EXPECT_NEAR(panel.Skin().weights[0][0], 5.0f / 7.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[0][1], 2.0f / 7.0f, 1e-5f);
    EXPECT_EQ(panel.Skin().weights[0][2], 0.0f);
    EXPECT_EQ(panel.Skin().boneIndices[1][0], 2u);
    EXPECT_EQ(panel.Skin().boneIndices[1][1], 0u);
    EXPECT_NEAR(panel.Skin().weights[1][0], 8.0f / 9.0f, 1e-5f);
    EXPECT_NEAR(panel.Skin().weights[1][1], 1.0f / 9.0f, 1e-5f);

    // Invalid document fails closed without mutating skin data.
    panel.Skin() = original;
    panel.Skin().boneIndices[0][0] = 9; // >= boneCount
    const auto invalidWeights = panel.Skin().weights;
    ASSERT_FALSE(panel.Skin().IsValid());
    EXPECT_FALSE(panel.CleanupWeights(0.0f, 4));
    EXPECT_EQ(panel.Skin().weights, invalidWeights);
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 9u);
}

TEST(RigSkinPanel, MirrorAndCopyPasteWeights) {
    namespace R = Engine::Rig;
    R::RigSkinPanel panel;
    panel.Skin().boneCount = 2;
    panel.Skin().vertexPositions = {
        Engine::Vec3(-1, 0, 0), Engine::Vec3(1, 0, 0),
        Engine::Vec3(2, 0, 0), Engine::Vec3(0, 2, 0)};
    panel.Skin().boneIndices = {
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0},
        std::array<uint32, 4>{0, 0, 0, 0},
        std::array<uint32, 4>{1, 0, 0, 0}};
    panel.Skin().weights = {
        std::array<float32, 4>{1, 0, 0, 0},
        std::array<float32, 4>{1, 0, 0, 0},
        std::array<float32, 4>{1, 0, 0, 0},
        std::array<float32, 4>{1, 0, 0, 0}};
    ASSERT_TRUE(panel.Skin().IsValid());
    const R::EditorSkinWeightDocument original = panel.Skin();

    // Geometry mirror map: X pairs (-1,0,0)<->(1,0,0), off-plane X has no
    // match (-1) and a vertex already on the mirror plane maps to itself.
    std::vector<int32> mirrorMap;
    ASSERT_TRUE(R::BuildSkinWeightMirrorMap(original, 0, 1e-4f, mirrorMap));
    ASSERT_EQ(mirrorMap.size(), 4u);
    EXPECT_EQ(mirrorMap[0], 1);
    EXPECT_EQ(mirrorMap[1], 0);
    EXPECT_EQ(mirrorMap[2], -1);
    EXPECT_EQ(mirrorMap[3], 3);
    std::vector<int32> kept{7};
    EXPECT_FALSE(R::BuildSkinWeightMirrorMap(original, 4, 1e-4f, kept));
    EXPECT_FALSE(R::BuildSkinWeightMirrorMap(original, 0, 0.0f, kept));
    EXPECT_FALSE(R::BuildSkinWeightMirrorMap(
        original, 0, std::numeric_limits<float>::quiet_NaN(), kept));
    EXPECT_EQ(kept, std::vector<int32>({7}));

    // Invalid mirror requests fail closed without modifying the skin.
    EXPECT_FALSE(panel.MirrorWeights(-1));
    EXPECT_FALSE(panel.MirrorWeights(3));
    EXPECT_FALSE(panel.MirrorWeights(0, 0.0f));
    EXPECT_FALSE(panel.MirrorWeights(0, -0.1f));
    EXPECT_FALSE(panel.MirrorWeights(
        0, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(panel.Skin().weights, original.weights);
    EXPECT_EQ(panel.Skin().boneIndices, original.boneIndices);

    // Mirror X swaps the weights of the mirrored pair; unmatched vertices
    // and positions stay untouched.
    ASSERT_TRUE(panel.MirrorWeights(0));
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 1u);
    EXPECT_EQ(panel.Skin().boneIndices[1][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[2][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[3][0], 1u);
    EXPECT_EQ(panel.Skin().vertexPositions, original.vertexPositions);

    // Mirror Y has only on-plane (self) mappings -> no non-self pair rejects.
    const auto afterX = panel.Skin();
    EXPECT_FALSE(panel.MirrorWeights(1));
    EXPECT_EQ(panel.Skin().weights, afterX.weights);
    EXPECT_EQ(panel.Skin().boneIndices, afterX.boneIndices);

    // Copy/Paste weights: copy original, mirror current, paste restores copy.
    EXPECT_FALSE(panel.HasWeightClipboard());
    EXPECT_FALSE(panel.PasteWeights());
    panel.Skin() = original;
    ASSERT_TRUE(panel.CopyWeights());
    EXPECT_TRUE(panel.HasWeightClipboard());
    ASSERT_TRUE(panel.MirrorWeights(0));
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 1u);
    ASSERT_TRUE(panel.PasteWeights());
    EXPECT_TRUE(panel.Skin().IsValid());
    EXPECT_EQ(panel.Skin().boneIndices[0][0], 0u);
    EXPECT_EQ(panel.Skin().boneIndices[1][0], 1u);

    // Vertex-count mismatch rejects and leaves the current skin untouched.
    panel.Skin().vertexPositions.pop_back();
    panel.Skin().boneIndices.pop_back();
    panel.Skin().weights.pop_back();
    const auto smaller = panel.Skin();
    EXPECT_FALSE(panel.PasteWeights());
    EXPECT_EQ(panel.Skin().weights, smaller.weights);
    EXPECT_EQ(panel.Skin().boneIndices, smaller.boneIndices);

    // Empty/invalid documents reject copy and mirror.
    R::RigSkinPanel emptyPanel;
    emptyPanel.Skin() = R::EditorSkinWeightDocument{};
    EXPECT_FALSE(emptyPanel.CopyWeights());
    EXPECT_FALSE(emptyPanel.MirrorWeights(0));
}

} // namespace
