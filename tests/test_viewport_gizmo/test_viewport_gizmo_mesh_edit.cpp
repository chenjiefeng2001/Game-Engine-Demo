#include "test_viewport_gizmo_common.h"

namespace {

// 9.336: native mesh edit topology/vertex operations + viewport wrappers.
TEST(ViewportPanelMeshEdit, PureMoveDeleteExtrudeSplitAndSnapshots) {
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    ASSERT_TRUE(mesh.IsValid());
    const size_t baseVerts = mesh.GetVertexCount();
    const size_t baseIndices = mesh.GetIndexCount();
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Move vertex 0; invalid index / non-finite rejects atomically.
    const Engine::Vec3 beforePos = mesh.GetVertices()[0].position;
    ASSERT_TRUE(Engine::MoveMeshVertices(mesh, {0, 0},
                                         Engine::Vec3(1.0f, 2.0f, 3.0f)));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, beforePos.x + 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.z, beforePos.z + 3.0f, 1e-5f);
    EXPECT_FALSE(Engine::MoveMeshVertices(mesh, {9999},
                                          Engine::Vec3(1, 0, 0)));
    EXPECT_FALSE(Engine::MoveMeshVertices(
        mesh, {0}, Engine::Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));

    // Snapshot round-trip restores vertices/indices/spans.
    const Engine::MeshGeometryData snapshot = Engine::CaptureMeshGeometry(mesh);
    ASSERT_TRUE(Engine::DeleteMeshFaces(mesh, {0}));
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices - 3u);
    EXPECT_FALSE(Engine::DeleteMeshFaces(mesh, {99999}));
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices - 3u);
    Engine::RestoreMeshGeometry(mesh, snapshot);
    EXPECT_EQ(mesh.GetIndexCount(), baseIndices);
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, beforePos.x + 1.0f, 1e-5f);

    // Delete vertices compacts and drops faces referencing them.
    ASSERT_TRUE(Engine::DeleteMeshVertices(mesh, {0}));
    EXPECT_EQ(mesh.GetVertexCount(), baseVerts - 1u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_TRUE(mesh.GetSpans().empty());

    // Extrude one face: +3 vertices, +7 faces (top + 3 side quads=2 tris each).
    Engine::Mesh extruded = Engine::Mesh::CreateCube(1.0f);
    const size_t faceCount = extruded.GetIndexCount() / 3;
    const auto oldVerts = extruded.GetVertices();
    const auto firstFace = std::vector<Engine::Vertex3D>{
        oldVerts[extruded.GetIndices()[0]],
        oldVerts[extruded.GetIndices()[1]],
        oldVerts[extruded.GetIndices()[2]]};
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(extruded, {0},
                                         Engine::Vec3(0.0f, 0.5f, 0.0f)));
    EXPECT_EQ(extruded.GetVertexCount(), baseVerts + 3u);
    EXPECT_EQ(extruded.GetIndexCount(), baseIndices + 21u);
    EXPECT_EQ(extruded.GetIndexCount() / 3, faceCount + 7u);
    for (size_t i = 0; i < 3; ++i) {
        const auto& moved = extruded.GetVertices()[baseVerts + i];
        EXPECT_NEAR(moved.position.x, firstFace[i].position.x, 1e-5f);
        EXPECT_NEAR(moved.position.y, firstFace[i].position.y + 0.5f, 1e-5f);
    }
    EXPECT_FALSE(Engine::ExtrudeMeshFaces(
        extruded, {0},
        Engine::Vec3(std::numeric_limits<float>::infinity(), 0, 0)));

    // Split one face edge: midpoint appended and triangle split in two.
    Engine::Mesh split = Engine::Mesh::CreateCube(1.0f);
    const uint32 a = split.GetIndices()[0];
    const uint32 b = split.GetIndices()[1];
    ASSERT_TRUE(Engine::SplitMeshEdges(split, {{a, b}}));
    EXPECT_EQ(split.GetVertexCount(), baseVerts + 1u);
    EXPECT_EQ(split.GetIndexCount(), baseIndices + 3u);
    const auto& mid = split.GetVertices().back().position;
    const auto& pa = split.GetVertices()[a].position;
    const auto& pb = split.GetVertices()[b].position;
    EXPECT_NEAR(mid.x, (pa.x + pb.x) * 0.5f, 1e-5f);
    EXPECT_NEAR(mid.y, (pa.y + pb.y) * 0.5f, 1e-5f);
    EXPECT_TRUE(Engine::ValidateMeshIndices(split));
    EXPECT_FALSE(Engine::SplitMeshEdges(split, {{a, a}}));

    // Element mapping helpers.
    const Engine::Mesh ref = Engine::Mesh::CreateCube(1.0f);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Vertex, 3, 0).size(), 1u);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Edge, 0, 0).size(), 2u);
    EXPECT_EQ(Engine::MeshVertexIndicesForElement(
                  ref, Engine::SelectionMode::Face, 0, 0).size(), 3u);
    const auto edgeFaces = Engine::MeshFaceIndicesForElement(
        ref, Engine::SelectionMode::Edge, 0, 0);
    ASSERT_FALSE(edgeFaces.empty());
    uint32 ea = 0, eb = 0;
    EXPECT_TRUE(Engine::MeshEdgeEndpointsForElement(ref, 0, ea, eb));
    EXPECT_EQ(ea, ref.GetIndices()[0]);
    EXPECT_EQ(eb, ref.GetIndices()[1]);
}

TEST(ViewportPanelMeshEdit, TopologyEditsRebuildMaterialSpans) {
    const auto makeTwoMaterialMesh = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
        Engine::MeshSpan a;
        a.firstIndex = 0;
        a.indexCount = 3;
        a.materialIndex = 0;
        a.nodeName = "PartA";
        a.sourceTransform[12] = 1.0f;
        Engine::MeshSpan b;
        b.firstIndex = 3;
        b.indexCount = 3;
        b.materialIndex = 1;
        b.nodeName = "PartB";
        b.sourceTransform[12] = 2.0f;
        mesh.SetSpans({a, b});
        return mesh;
    };

    Engine::Mesh delFace = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::DeleteMeshFaces(delFace, {0}));
    ASSERT_EQ(delFace.GetIndices().size(), 3u);
    ASSERT_EQ(delFace.GetSpans().size(), 1u);
    EXPECT_EQ(delFace.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(delFace.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(delFace.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(delFace.GetSpans()[0].nodeName, "PartB");
    EXPECT_FLOAT_EQ(delFace.GetSpans()[0].sourceTransform[12], 2.0f);

    Engine::Mesh delVert = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::DeleteMeshVertices(delVert, {0}));
    EXPECT_TRUE(Engine::ValidateMeshIndices(delVert));
    ASSERT_EQ(delVert.GetIndices().size(), 3u);
    ASSERT_EQ(delVert.GetSpans().size(), 1u);
    EXPECT_EQ(delVert.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(delVert.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(delVert.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(delVert.GetSpans()[0].nodeName, "PartB");
    EXPECT_FLOAT_EQ(delVert.GetSpans()[0].sourceTransform[12], 2.0f);

    Engine::Mesh extruded = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(extruded, {0},
                                         Engine::Vec3(0.0f, 0.0f, 1.0f)));
    ASSERT_EQ(extruded.GetIndices().size(), 27u);
    ASSERT_EQ(extruded.GetSpans().size(), 3u);
    EXPECT_EQ(extruded.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(extruded.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[0].nodeName, "PartA");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[0].sourceTransform[12], 1.0f);
    EXPECT_EQ(extruded.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(extruded.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(extruded.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(extruded.GetSpans()[1].nodeName, "PartB");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[1].sourceTransform[12], 2.0f);
    EXPECT_EQ(extruded.GetSpans()[2].firstIndex, 6u);
    EXPECT_EQ(extruded.GetSpans()[2].indexCount, 21u);
    EXPECT_EQ(extruded.GetSpans()[2].materialIndex, 0u);
    EXPECT_EQ(extruded.GetSpans()[2].nodeName, "PartA");
    EXPECT_FLOAT_EQ(extruded.GetSpans()[2].sourceTransform[12], 1.0f);

    Engine::Mesh beveled = makeTwoMaterialMesh();
    ASSERT_TRUE(Engine::BevelMeshFaces(beveled, {0}, 0.25f, 0.1f, 1u));
    ASSERT_EQ(beveled.GetIndices().size(), 24u);
    ASSERT_EQ(beveled.GetSpans().size(), 2u);
    EXPECT_EQ(beveled.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(beveled.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(beveled.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(beveled.GetSpans()[0].nodeName, "PartB");
    EXPECT_EQ(beveled.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(beveled.GetSpans()[1].indexCount, 21u);
    EXPECT_EQ(beveled.GetSpans()[1].materialIndex, 0u);
    EXPECT_EQ(beveled.GetSpans()[1].nodeName, "PartA");
    EXPECT_FLOAT_EQ(beveled.GetSpans()[1].sourceTransform[12], 1.0f);

    Engine::Mesh split = makeTwoMaterialMesh();
    const auto splitIdx = split.GetIndices();
    ASSERT_TRUE(Engine::SplitMeshEdges(split, {{splitIdx[0], splitIdx[1]}}));
    ASSERT_EQ(split.GetIndices().size(), 9u);
    ASSERT_EQ(split.GetSpans().size(), 2u);
    EXPECT_EQ(split.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(split.GetSpans()[0].indexCount, 6u);
    EXPECT_EQ(split.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(split.GetSpans()[0].nodeName, "PartA");
    EXPECT_EQ(split.GetSpans()[1].firstIndex, 6u);
    EXPECT_EQ(split.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(split.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(split.GetSpans()[1].nodeName, "PartB");

    // Same material but distinct primitive metadata must not merge.
    Engine::Mesh sameMaterial = makeTwoMaterialMesh();
    auto sameSpans = sameMaterial.GetSpans();
    sameSpans[1].materialIndex = 0;
    sameMaterial.SetSpans(sameSpans);
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(sameMaterial, {0},
                                         Engine::Vec3(0.0f, 0.0f, 1.0f)));
    ASSERT_EQ(sameMaterial.GetSpans().size(), 3u);
    EXPECT_EQ(sameMaterial.GetSpans()[0].nodeName, "PartA");
    EXPECT_EQ(sameMaterial.GetSpans()[1].nodeName, "PartB");
    EXPECT_EQ(sameMaterial.GetSpans()[2].nodeName, "PartA");
    EXPECT_EQ(sameMaterial.GetSpans()[2].indexCount, 21u);

    // Meshes without spans keep the historical empty-span result.
    Engine::Mesh noSpans = Engine::Mesh::CreateCube(1.0f);
    ASSERT_TRUE(Engine::DeleteMeshFaces(noSpans, {0}));
    EXPECT_TRUE(noSpans.GetSpans().empty());
}

TEST(ViewportPanelMeshEdit, ViewportMethodsEditSelectedMeshAndRejectInvalid) {
    auto obj = std::make_shared<Engine::GameObject>("Editable");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto resetMesh = [&]() {
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(1.0f)));
    };
    resetMesh();
    Engine::ViewportPanel vp("mesh-edit");
    vp.SetSelectedObject(obj);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    EXPECT_TRUE(vp.CanEditSelectedMeshElement());
    const Engine::Vec3 p0 = mc->GetMesh()->GetVertices()[0].position;
    EXPECT_TRUE(vp.MoveSelectedMeshElement(Engine::Vec3(0.25f, -0.5f, 1.0f)));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, p0.x + 0.25f, 1e-5f);
    EXPECT_FALSE(vp.MoveSelectedMeshElement(Engine::Vec3(0, 0, 0)));

    // Extrude is face-only; vertex mode rejects without mutation.
    EXPECT_FALSE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0, 0, 1)));
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    const size_t beforeExtrude = mc->GetMesh()->GetVertexCount();
    EXPECT_TRUE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), beforeExtrude + 3u);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());

    // Delete face mode.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    const size_t beforeDelete = mc->GetMesh()->GetIndexCount();
    EXPECT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), beforeDelete - 3u);
    EXPECT_FALSE(vp.DeleteSelectedMeshElements());

    // Split edge mode.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    const size_t beforeSplit = mc->GetMesh()->GetVertexCount();
    EXPECT_TRUE(vp.SplitSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), beforeSplit + 1u);
    EXPECT_FALSE(vp.CanEditSelectedMeshElement());
}


// 9.338: multi sub-element selection + batch mesh operations.
TEST(ViewportPanelMeshEdit, MultiSubElementSelectionAppliesToAllElements) {
    auto obj = std::make_shared<Engine::GameObject>("MultiEdit");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto resetMesh = [&]() {
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(1.0f)));
    };
    resetMesh();
    Engine::ViewportPanel vp("multi-mesh-edit");
    vp.SetSelectedObject(obj);
    const size_t baseVerts = mc->GetMesh()->GetVertexCount();
    const size_t baseIndices = mc->GetMesh()->GetIndexCount();

    // Vertex mode: additive selection dedupes, moves both vertices.
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    const Engine::Vec3 v0 = mc->GetMesh()->GetVertices()[0].position;
    const Engine::Vec3 v1 = mc->GetMesh()->GetVertices()[1].position;
    ASSERT_TRUE(vp.MoveSelectedMeshElement(Engine::Vec3(1.0f, 0.0f, 0.0f)));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, v0.x + 1.0f, 1e-5f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, v1.x + 1.0f, 1e-5f);

    // Delete both selected vertices.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts - 2u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    // Delete two faces.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.DeleteSelectedMeshElements());
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), baseIndices - 6u);

    // Extrude two faces: each adds 3 vertices and 7 triangles.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ExtrudeSelectedMeshFace(Engine::Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts + 6u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), baseIndices + 42u);

    // Split two distinct edges.
    resetMesh();
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    const auto& idx = mc->GetMesh()->GetIndices();
    const uint32 a0 = idx[0], b0 = idx[1];
    int secondEdge = -1;
    for (int face = 1; face < 4; ++face) {
        const uint32 a = idx[face * 3];
        const uint32 b = idx[face * 3 + 1];
        if ((a == a0 && b == b0) || (a == b0 && b == a0)) continue;
        secondEdge = face * 3;
        break;
    }
    ASSERT_GE(secondEdge, 0);
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Edge,
                              static_cast<uint32>(secondEdge), 0, 0.0f});
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.SplitSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), baseVerts + 2u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
}

// 9.340: loop cut / face bevel / per-face-normal extrusion.
TEST(ViewportPanelMeshEdit, LoopCutBevelAndPerFaceNormalExtrude) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                v.texCoord = Engine::Vec2(x * 0.5f, y * 0.5f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };

    Engine::Mesh grid = makeGrid();
    const auto loop = Engine::FindMeshEdgeLoop(grid, 3, 4);
    const std::vector<std::pair<uint32_t, uint32_t>> expected{
        {6, 7}, {3, 7}, {3, 4}, {0, 4}, {0, 1}};
    EXPECT_EQ(loop, expected);
    const auto unknown = Engine::FindMeshEdgeLoop(grid, 20, 10);
    ASSERT_EQ(unknown.size(), 1u);
    EXPECT_EQ(unknown[0], std::make_pair(uint32_t{10}, uint32_t{20}));

    ASSERT_TRUE(Engine::LoopCutMeshEdges(grid, 3, 4));
    EXPECT_EQ(grid.GetVertexCount(), 14u);
    EXPECT_EQ(grid.GetIndexCount(), 48u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(grid));
    Engine::Mesh fresh = makeGrid();
    EXPECT_FALSE(Engine::LoopCutMeshEdges(fresh, 3, 3));
    EXPECT_FALSE(Engine::LoopCutMeshEdges(fresh, 9, 10));
    EXPECT_EQ(fresh.GetVertexCount(), 9u);
    EXPECT_EQ(fresh.GetIndexCount(), 24u);

    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    const auto cubeVerts = cube.GetVertices();
    const auto cubeIndices = cube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(cube, {0}, 0.25f, 0.0f));
    EXPECT_EQ(cube.GetVertexCount(), 27u);
    EXPECT_EQ(cube.GetIndexCount(), 54u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(cube));
    const Engine::Vec3& ba = cubeVerts[cubeIndices[0]].position;
    const Engine::Vec3& bb = cubeVerts[cubeIndices[1]].position;
    const Engine::Vec3& bc = cubeVerts[cubeIndices[2]].position;
    const Engine::Vec3 centroid((ba.x + bb.x + bc.x) / 3.0f,
                                (ba.y + bb.y + bc.y) / 3.0f,
                                (ba.z + bb.z + bc.z) / 3.0f);
    for (uint32 i = 0; i < 3; ++i) {
        const Engine::Vec3& oldP = cubeVerts[cubeIndices[i]].position;
        const Engine::Vec3& newP = cube.GetVertices()[24 + i].position;
        EXPECT_NEAR(newP.x, oldP.x + (centroid.x - oldP.x) * 0.25f, 1e-5f);
        EXPECT_NEAR(newP.y, oldP.y + (centroid.y - oldP.y) * 0.25f, 1e-5f);
        EXPECT_NEAR(newP.z, oldP.z + (centroid.z - oldP.z) * 0.25f, 1e-5f);
    }
    const size_t cubeVertsBefore = cube.GetVertexCount();
    const size_t cubeIndicesBefore = cube.GetIndexCount();
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.0f, 0.20f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 1.0f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(
        cube, {0}, 0.2f, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {}, 0.2f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {999}, 0.2f, 0.0f));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.2f, 0.0f, 0u));
    EXPECT_FALSE(Engine::BevelMeshFaces(cube, {0}, 0.2f, 0.0f, 17u));
    EXPECT_EQ(cube.GetVertexCount(), cubeVertsBefore);
    EXPECT_EQ(cube.GetIndexCount(), cubeIndicesBefore);

    // 9.345: multi-segment bevel subdivides the rim with a quarter-ellipse
    // profile; segments=1 stays the single chamfer band.
    Engine::Mesh multiCube = Engine::Mesh::CreateCube(1.0f);
    const auto multiVerts = multiCube.GetVertices();
    const auto multiIndices = multiCube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(multiCube, {0}, 0.25f, 0.5f, 2u));
    EXPECT_EQ(multiCube.GetVertexCount(), 30u);
    EXPECT_EQ(multiCube.GetIndexCount(), 72u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(multiCube));
    const Engine::Vec3& mp0 = multiVerts[multiIndices[0]].position;
    const Engine::Vec3& mp1 = multiVerts[multiIndices[1]].position;
    const Engine::Vec3& mp2 = multiVerts[multiIndices[2]].position;
    const Engine::Vec3 mcentroid((mp0.x + mp1.x + mp2.x) / 3.0f,
                                 (mp0.y + mp1.y + mp2.y) / 3.0f,
                                 (mp0.z + mp1.z + mp2.z) / 3.0f);
    const float inset45 = 0.25f * 0.70710678f;
    const float depth45 = 0.5f * (1.0f - 0.70710678f);
    const Engine::Vec3& ring1 = multiCube.GetVertices()[24].position;
    EXPECT_NEAR(ring1.x, mp0.x + (mcentroid.x - mp0.x) * inset45, 1e-5f);
    EXPECT_NEAR(ring1.y, mp0.y + (mcentroid.y - mp0.y) * inset45, 1e-5f);
    EXPECT_NEAR(ring1.z, mp0.z + depth45, 1e-5f);
    const Engine::Vec3& ring2 = multiCube.GetVertices()[27].position;
    EXPECT_NEAR(ring2.x, mp0.x + (mcentroid.x - mp0.x) * 0.25f, 1e-5f);
    EXPECT_NEAR(ring2.y, mp0.y + (mcentroid.y - mp0.y) * 0.25f, 1e-5f);
    EXPECT_NEAR(ring2.z, mp0.z + 0.5f, 1e-5f);

    Engine::Mesh depthCube = Engine::Mesh::CreateCube(1.0f);
    const auto depthVerts = depthCube.GetVertices();
    const auto depthIndices = depthCube.GetIndices();
    ASSERT_TRUE(Engine::BevelMeshFaces(depthCube, {2}, 0.5f, 0.5f));
    for (uint32 i = 0; i < 3; ++i) {
        const Engine::Vec3& oldP =
            depthVerts[depthIndices[6 + i]].position;
        const Engine::Vec3& newP =
            depthCube.GetVertices()[depthVerts.size() + i].position;
        EXPECT_NEAR(newP.z, oldP.z - 0.5f, 1e-5f);
    }

    Engine::Mesh degenerate;
    std::vector<Engine::Vertex3D> line(3);
    line[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    line[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    line[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    degenerate.SetVertices(line);
    degenerate.SetIndices({0, 1, 2});
    EXPECT_FALSE(Engine::BevelMeshFaces(degenerate, {0}, 0.25f, 0.0f));
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(degenerate, {0}, 0.5f));
    EXPECT_EQ(degenerate.GetVertexCount(), 3u);

    Engine::Mesh extruded = Engine::Mesh::CreateCube(1.0f);
    const auto extVerts = extruded.GetVertices();
    const auto extIndices = extruded.GetIndices();
    ASSERT_TRUE(Engine::ExtrudeMeshFacesAlongNormals(extruded, {0, 2}, 0.5f));
    EXPECT_EQ(extruded.GetVertexCount(), 30u);
    EXPECT_EQ(extruded.GetIndexCount(), 78u);
    for (uint32 i = 0; i < 3; ++i) {
        EXPECT_NEAR(extruded.GetVertices()[24 + i].position.z,
                    extVerts[extIndices[i]].position.z + 0.5f, 1e-5f);
        EXPECT_NEAR(extruded.GetVertices()[27 + i].position.z,
                    extVerts[extIndices[6 + i]].position.z - 0.5f, 1e-5f);
    }
    const size_t extVertsBefore = extruded.GetVertexCount();
    const size_t extIndicesBefore = extruded.GetIndexCount();
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(
        extruded, {0}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::ExtrudeMeshFacesAlongNormals(extruded, {999}, 1.0f));
    EXPECT_EQ(extruded.GetVertexCount(), extVertsBefore);
    EXPECT_EQ(extruded.GetIndexCount(), extIndicesBefore);
}

TEST(ViewportPanelMeshEdit, SubdivideSplitsFacesAndSharesMidpoints) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    // Subdividing only the first face leaves the neighbour untouched.
    Engine::Mesh one = makeQuad();
    ASSERT_TRUE(Engine::SubdivideMeshFaces(one, {0}));
    EXPECT_EQ(one.GetIndexCount(), 3u * 5u);  // four children + neighbour
    EXPECT_EQ(one.GetVertexCount(), 4u + 3u); // three edge midpoints
    EXPECT_TRUE(Engine::ValidateMeshIndices(one));

    // Subdividing both faces shares the diagonal midpoint: five edges total.
    Engine::Mesh both = makeQuad();
    ASSERT_TRUE(Engine::SubdivideMeshFaces(both, {0, 1}));
    EXPECT_EQ(both.GetIndexCount(), 3u * 8u);
    EXPECT_EQ(both.GetVertexCount(), 4u + 5u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(both));
    // Appended midpoints: (0,1), (1,2), (2,0), then (2,3), (3,1).
    EXPECT_NEAR(both.GetVertices()[5].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(both.GetVertices()[5].position.y, 0.5f, 1e-5f);

    // Rejections leave the mesh untouched (empty list, out-of-range face).
    Engine::Mesh rejected = makeQuad();
    EXPECT_FALSE(Engine::SubdivideMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::SubdivideMeshFaces(rejected, {2}));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);

    // Children inherit the parent's material span.
    Engine::Mesh spanMesh = makeQuad();
    Engine::MeshSpan a;
    a.firstIndex = 0;
    a.indexCount = 3;
    a.materialIndex = 0;
    a.nodeName = "A";
    Engine::MeshSpan b;
    b.firstIndex = 3;
    b.indexCount = 3;
    b.materialIndex = 1;
    b.nodeName = "B";
    spanMesh.SetSpans({a, b});
    ASSERT_TRUE(Engine::SubdivideMeshFaces(spanMesh, {1}));
    ASSERT_EQ(spanMesh.GetSpans().size(), 2u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(spanMesh.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(spanMesh.GetSpans()[1].materialIndex, 1u);
    EXPECT_EQ(spanMesh.GetSpans()[1].indexCount, 12u);
    EXPECT_EQ(spanMesh.GetSpans()[1].nodeName, "B");
}

TEST(ViewportPanelMeshEdit, MergeByDistanceWeldsAndDropsDegenerateFaces) {
    const auto makeMesh = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 0.0f, 0.0f); // duplicate of 1
        vertices[4].position = Engine::Vec3(0.0f, 1.0f, 0.0f); // duplicate of 2
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 3, 4});
    };

    Engine::Mesh mesh = makeMesh();
    // 3 welds into 1, making the second face (1,1,4) degenerate; 4 is then
    // unreferenced and compacted away.
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(mesh, {1, 3, 4}, 0.001f));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_EQ(mesh.GetIndices()[0], 0u);
    EXPECT_EQ(mesh.GetIndices()[1], 1u);
    EXPECT_EQ(mesh.GetIndices()[2], 2u);

    // Threshold is strict: far apart vertices are left alone.
    Engine::Mesh far = makeMesh();
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(far, {1, 3}, 0.0f) == false);
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(far, {0, 1}, 0.5f));
    EXPECT_EQ(far.GetVertexCount(), 5u) << "0 and 1 are 1.0 apart";

    // Rejections leave the mesh untouched.
    Engine::Mesh rejected = makeMesh();
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(rejected, {}, 0.001f));
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(
        rejected, {1}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::MergeMeshVerticesByDistance(rejected, {99}, 0.001f));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 5u);

    // Spans survive: the kept face inherits its material.
    Engine::Mesh spanMesh = makeMesh();
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 3;
    span.materialIndex = 2;
    span.nodeName = "Kept";
    spanMesh.SetSpans({span});
    ASSERT_TRUE(Engine::MergeMeshVerticesByDistance(spanMesh, {1, 3, 4}, 0.001f));
    ASSERT_EQ(spanMesh.GetSpans().size(), 1u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(spanMesh.GetSpans()[0].nodeName, "Kept");
}

TEST(ViewportPanelMeshEdit, FlipFacesReversesWindingAndExclusiveNormals) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) {
            v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
            v.tangent = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        }
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    // Flipping one face reverses its winding; only the vertex exclusive to it
    // gets a negated normal (shared vertices keep the neighbour's average).
    Engine::Mesh one = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(one, {0}));
    EXPECT_EQ(one.GetIndices()[0], 0u);
    EXPECT_EQ(one.GetIndices()[1], 2u);
    EXPECT_EQ(one.GetIndices()[2], 1u);
    EXPECT_EQ(one.GetIndices()[3], 1u) << "the neighbour keeps its winding";
    EXPECT_FLOAT_EQ(one.GetVertices()[0].normal.z, -1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[0].tangent.w, -1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[1].normal.z, 1.0f);
    EXPECT_FLOAT_EQ(one.GetVertices()[2].normal.z, 1.0f);

    // Flipping both makes every vertex exclusive: all normals flip.
    Engine::Mesh all = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(all, {0, 1}));
    for (int i = 0; i < 4; ++i)
        EXPECT_FLOAT_EQ(all.GetVertices()[i].normal.z, -1.0f) << i;

    // Duplicate indices collapse; rejections leave the mesh untouched.
    Engine::Mesh dup = makeQuad();
    ASSERT_TRUE(Engine::FlipMeshFaces(dup, {0, 0}));
    EXPECT_EQ(dup.GetIndices()[1], 2u);
    Engine::Mesh rejected = makeQuad();
    EXPECT_FALSE(Engine::FlipMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::FlipMeshFaces(rejected, {4}));
    EXPECT_EQ(rejected.GetIndices()[1], 1u);
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].normal.z, 1.0f);
}

TEST(ViewportPanelMeshEdit, AssignMaterialRebuildsAndMergesSpans) {
    const auto makeQuad = []() {
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3});
    };

    Engine::Mesh mesh = makeQuad();
    Engine::MeshSpan base;
    base.firstIndex = 0;
    base.indexCount = 6;
    base.materialIndex = 0;
    base.nodeName = "Base";
    mesh.SetSpans({base});

    // Splitting one face out into its own slot.
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(mesh, {1}, 2));
    ASSERT_EQ(mesh.GetSpans().size(), 2u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 0u);
    EXPECT_EQ(mesh.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(mesh.GetSpans()[1].materialIndex, 2u);
    EXPECT_EQ(mesh.GetSpans()[1].indexCount, 3u);
    EXPECT_EQ(mesh.GetSpans()[1].nodeName, "Base") << "metadata is inherited";

    // Assigning the original slot back merges the faces again.
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(mesh, {1}, 0));
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].indexCount, 6u);

    // A face without span coverage gains one.
    Engine::Mesh uncovered = makeQuad();
    ASSERT_TRUE(Engine::AssignMeshFaceMaterial(uncovered, {1}, 5));
    ASSERT_EQ(uncovered.GetSpans().size(), 1u);
    EXPECT_EQ(uncovered.GetSpans()[0].firstIndex, 3u);
    EXPECT_EQ(uncovered.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(uncovered.GetSpans()[0].materialIndex, 5u);

    // Rejections leave the spans untouched.
    Engine::Mesh rejected = makeQuad();
    rejected.SetSpans({base});
    EXPECT_FALSE(Engine::AssignMeshFaceMaterial(rejected, {}, 1));
    EXPECT_FALSE(Engine::AssignMeshFaceMaterial(rejected, {7}, 1));
    ASSERT_EQ(rejected.GetSpans().size(), 1u);
    EXPECT_EQ(rejected.GetSpans()[0].materialIndex, 0u);
}

TEST(ViewportPanelMeshEdit, CollapseEdgesWeldsEndpointsAndDropsDegenerateFaces) {
    const auto makeMesh = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
        vertices[4].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3, 0, 3, 4});
    };

    // Edge id 1 is triangle 0's (1,2) edge. Both triangles sharing it become
    // degenerate; the third survives and unused vertices are compacted.
    Engine::Mesh mesh = makeMesh();
    ASSERT_TRUE(Engine::CollapseMeshEdges(mesh, {1}));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Chained edges collapse into a single survivor.
    Engine::Mesh chain = makeMesh();
    ASSERT_TRUE(Engine::CollapseMeshEdges(chain, {0, 1}));
    EXPECT_TRUE(Engine::ValidateMeshIndices(chain));

    // Rejections leave the mesh untouched.
    Engine::Mesh rejected = makeMesh();
    EXPECT_FALSE(Engine::CollapseMeshEdges(rejected, {}));
    EXPECT_FALSE(Engine::CollapseMeshEdges(rejected, {9999}));
    EXPECT_EQ(rejected.GetIndexCount(), 9u);
    EXPECT_EQ(rejected.GetVertexCount(), 5u);

    // Spans survive: the kept face keeps its material.
    Engine::Mesh spanMesh = makeMesh();
    Engine::MeshSpan span;
    span.firstIndex = 6;
    span.indexCount = 3;
    span.materialIndex = 3;
    span.nodeName = "Third";
    spanMesh.SetSpans({span});
    ASSERT_TRUE(Engine::CollapseMeshEdges(spanMesh, {1}));
    ASSERT_EQ(spanMesh.GetSpans().size(), 1u);
    EXPECT_EQ(spanMesh.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(spanMesh.GetSpans()[0].nodeName, "Third");
}

TEST(ViewportPanelMeshEdit, DissolveVertexFillsRingWithFan) {
    const auto makeFan = []() {
        std::vector<Engine::Vertex3D> vertices(5);
        vertices[0].position = Engine::Vec3(0.7f, 0.7f, 0.0f);
        vertices[1].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
        vertices[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
        vertices[3].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
        vertices[4].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
        for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
        return Engine::Mesh(vertices, {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1});
    };

    Engine::Mesh mesh = makeFan();
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 12;
    span.materialIndex = 2;
    span.nodeName = "Fan";
    mesh.SetSpans({span});
    ASSERT_TRUE(Engine::DissolveMeshVertices(mesh, {0}));
    EXPECT_EQ(mesh.GetVertexCount(), 4u) << "the dissolved centre is compacted";
    EXPECT_EQ(mesh.GetIndexCount(), 6u) << "ring filled with a 2-triangle fan";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(mesh.GetSpans()[0].nodeName, "Fan");

    // Non-manifold ring (two disjoint fans) rejects without mutating.
    std::vector<Engine::Vertex3D> nv(5);
    nv[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    nv[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    nv[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    nv[3].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    nv[4].position = Engine::Vec3(2.0f, 1.0f, 0.0f);
    Engine::Mesh nonManifold(nv, {0, 1, 2, 0, 3, 4});
    EXPECT_FALSE(Engine::DissolveMeshVertices(nonManifold, {0}));
    EXPECT_EQ(nonManifold.GetIndexCount(), 6u);

    // Adjacent selected vertices and invalid input reject untouched.
    Engine::Mesh adjacent = makeFan();
    EXPECT_FALSE(Engine::DissolveMeshVertices(adjacent, {0, 1}));
    EXPECT_EQ(adjacent.GetIndexCount(), 12u);
    Engine::Mesh rejected = makeFan();
    EXPECT_FALSE(Engine::DissolveMeshVertices(rejected, {}));
    EXPECT_FALSE(Engine::DissolveMeshVertices(rejected, {99}));
    EXPECT_EQ(rejected.GetVertexCount(), 5u);
}

TEST(ViewportPanelMeshEdit, BoxProjectUvsAlongDominantNormals) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[0].normal = Engine::Vec3(1.0f, 0.0f, 0.0f); // +X -> (z, y)
    vertices[1].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[1].normal = Engine::Vec3(0.0f, 1.0f, 0.0f); // +Y -> (x, z)
    vertices[2].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[2].normal = Engine::Vec3(0.0f, 0.0f, 1.0f); // +Z -> (x, y)
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::BoxProjectMeshUvs(mesh, 2.0f));
    const auto& v = mesh.GetVertices();
    EXPECT_NEAR(v[0].texCoord.x, 2.0f, 1e-5f) << "z / tileSize";
    EXPECT_NEAR(v[0].texCoord.y, 1.5f, 1e-5f) << "y / tileSize";
    EXPECT_NEAR(v[1].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(v[1].texCoord.y, 2.0f, 1e-5f);
    EXPECT_NEAR(v[2].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(v[2].texCoord.y, 1.5f, 1e-5f);

    // Degenerate normal falls back to the Z projection; invalid tile rejects.
    std::vector<Engine::Vertex3D> flat(3);
    flat[0].position = Engine::Vec3(1.0f, 2.0f, 9.0f);
    Engine::Mesh fallback(flat, {0, 1, 2});
    ASSERT_TRUE(Engine::BoxProjectMeshUvs(fallback, 1.0f));
    EXPECT_NEAR(fallback.GetVertices()[0].texCoord.x, 1.0f, 1e-5f);
    EXPECT_NEAR(fallback.GetVertices()[0].texCoord.y, 2.0f, 1e-5f);
    Engine::Mesh rejected(flat, {0, 1, 2});
    EXPECT_FALSE(Engine::BoxProjectMeshUvs(rejected, 0.0f));
    EXPECT_FALSE(Engine::BoxProjectMeshUvs(
        rejected, std::numeric_limits<float>::infinity()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, PlanarProjectUvsAlongFixedAxis) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].position = Engine::Vec3(2.0f, 3.0f, 4.0f);
    vertices[1].position = Engine::Vec3(-1.0f, 5.0f, 0.5f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::X, 2.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f) << "z / 2";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 1.5f, 1e-5f) << "y / 2";
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.25f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 2.5f, 1e-5f);

    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::Y, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f) << "x";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 4.0f, 1e-5f) << "z";

    ASSERT_TRUE(Engine::PlanarProjectMeshUvs(
        mesh, Engine::UvProjectionAxis::Z, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 3.0f, 1e-5f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::PlanarProjectMeshUvs(
        rejected, Engine::UvProjectionAxis::Z, -1.0f));
    EXPECT_FALSE(Engine::PlanarProjectMeshUvs(
        rejected, Engine::UvProjectionAxis::Z,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, DuplicateFacesAppendsDetachedCopies) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 6;
    span.materialIndex = 4;
    span.nodeName = "Src";
    mesh.SetSpans({span});

    ASSERT_TRUE(Engine::DuplicateMeshFaces(mesh, {0}));
    EXPECT_EQ(mesh.GetIndexCount(), 9u);
    EXPECT_EQ(mesh.GetVertexCount(), 7u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    const auto& indices = mesh.GetIndices();
    // The copy references the appended vertices with equal positions.
    EXPECT_EQ(indices[6], 4u);
    EXPECT_EQ(indices[7], 5u);
    EXPECT_EQ(indices[8], 6u);
    for (int corner = 0; corner < 3; ++corner) {
        const auto& original = mesh.GetVertices()[indices[corner]].position;
        const auto& copy = mesh.GetVertices()[indices[6 + corner]].position;
        EXPECT_FLOAT_EQ(original.x, copy.x);
        EXPECT_FLOAT_EQ(original.y, copy.y);
    }
    ASSERT_EQ(mesh.GetSpans().size(), 1u);
    EXPECT_EQ(mesh.GetSpans()[0].materialIndex, 4u);
    EXPECT_EQ(mesh.GetSpans()[0].nodeName, "Src");

    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::DuplicateMeshFaces(rejected, {}));
    EXPECT_FALSE(Engine::DuplicateMeshFaces(rejected, {5}));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, ModifierStackAppliesInOrderAndIsAllOrNothing) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    const auto makeMesh = [&]() { return Engine::Mesh(vertices, {0, 1, 2, 1, 2, 3}); };

    // Empty stack is a successful no-op.
    Engine::Mesh empty = makeMesh();
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(empty, {}));
    EXPECT_EQ(empty.GetIndexCount(), 6u);

    // Subdivide then weld: subdivide doubles the faces (8), weld folds the
    // coincident midpoints back where edges are shared.
    Engine::Mesh stacked = makeMesh();
    std::vector<Engine::MeshModifier> stack;
    stack.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    stack.push_back({Engine::MeshModifierType::WeldByDistance, 0.01f, true});
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(stacked, stack));
    EXPECT_TRUE(Engine::ValidateMeshIndices(stacked));
    EXPECT_GT(stacked.GetIndexCount(), 6u);

    // Disabled entries are skipped.
    Engine::Mesh single = makeMesh();
    std::vector<Engine::MeshModifier> onlySubdivide;
    onlySubdivide.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    onlySubdivide.push_back({Engine::MeshModifierType::FlipFaces, 0.0f, false});
    ASSERT_TRUE(Engine::ApplyMeshModifierStack(single, onlySubdivide));
    EXPECT_EQ(single.GetIndexCount(), 24u);

    // A failing modifier leaves the mesh untouched (all-or-nothing).
    Engine::Mesh rejected = makeMesh();
    std::vector<Engine::MeshModifier> failing;
    failing.push_back({Engine::MeshModifierType::Subdivide, 0.0f, true});
    failing.push_back({Engine::MeshModifierType::WeldByDistance,
                       std::numeric_limits<float>::quiet_NaN(), true});
    EXPECT_FALSE(Engine::ApplyMeshModifierStack(rejected, failing));
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, TransformVerticesAppliesMat4ToSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(3.0f, 0.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    Engine::Mat4 translate;
    translate.data[12] = 5.0f;
    ASSERT_TRUE(Engine::TransformMeshVertices(mesh, {1}, translate));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].position.x, 7.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.x, 3.0f);
    // Translation leaves normals untouched (and normalised).
    EXPECT_NEAR(mesh.GetVertices()[1].normal.x, 1.0f, 1e-5f);

    Engine::Mat4 scale;
    scale.data[0] = 2.0f;
    scale.data[5] = 2.0f;
    scale.data[10] = 2.0f;
    ASSERT_TRUE(Engine::TransformMeshVertices(mesh, {0, 2}, scale));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, 2.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.x, 6.0f);

    // Singular matrices and bad indices reject without mutating.
    Engine::Mesh rejected(vertices, {0, 1, 2});
    Engine::Mat4 singular = Engine::Mat4::Zero();
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {0}, singular));
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {9}, translate));
    EXPECT_FALSE(Engine::TransformMeshVertices(rejected, {}, translate));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, RecalculateNormalsFromIncidentFaces) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(9.0f, 9.0f, 9.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(mesh));
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(mesh.GetVertices()[i].normal.x, 0.0f, 1e-5f) << i;
        EXPECT_NEAR(mesh.GetVertices()[i].normal.y, 0.0f, 1e-5f) << i;
        EXPECT_NEAR(mesh.GetVertices()[i].normal.z, 1.0f, 1e-5f) << i;
    }

    // Reversed winding gives the opposite normal.
    Engine::Mesh reversed(vertices, {0, 2, 1});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(reversed));
    EXPECT_NEAR(reversed.GetVertices()[0].normal.z, -1.0f, 1e-5f);

    // Degenerate faces keep the previous normal.
    std::vector<Engine::Vertex3D> flat(3);
    flat[0].normal = Engine::Vec3(0.0f, 1.0f, 0.0f);
    Engine::Mesh degenerate(flat, {0, 1, 2});
    ASSERT_TRUE(Engine::RecalculateMeshNormals(degenerate));
    EXPECT_NEAR(degenerate.GetVertices()[0].normal.y, 1.0f, 1e-5f);

    // Invalid indices reject without mutating.
    std::vector<Engine::Vertex3D> one(1);
    Engine::Mesh invalid(one, {0, 1, 1});
    EXPECT_FALSE(Engine::RecalculateMeshNormals(invalid));
}

TEST(ViewportPanelMeshEdit, SnapVerticesToGridRoundsSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.4f, -0.6f, 1.5f);
    vertices[1].position = Engine::Vec3(2.4f, 0.1f, -1.4f);
    vertices[2].position = Engine::Vec3(-0.2f, 0.2f, 0.2f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::SnapMeshVerticesToGrid(mesh, {0, 1}, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, -1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.z, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.z, -1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[2].position.x, -0.2f, 1e-5f)
        << "unselected vertices are untouched";

    // Sub-unit grid and rejections.
    ASSERT_TRUE(Engine::SnapMeshVerticesToGrid(mesh, {2}, 0.5f));
    EXPECT_NEAR(mesh.GetVertices()[2].position.x, 0.0f, 1e-5f);
    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {}, 1.0f));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(
        rejected, {0}, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::SnapMeshVerticesToGrid(rejected, {9}, 1.0f));
    EXPECT_NEAR(rejected.GetVertices()[0].position.x, 0.4f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, PivotMatricesRotateAndScaleAboutACenter) {
    const Engine::Vec3 center(1.0f, 2.0f, 3.0f);
    Engine::Mat4 rotate;
    ASSERT_TRUE(Engine::MakeRotationAroundZ(center, 90.0f, rotate));
    // A point one unit right of the centre maps to one unit above it.
    const float x = center.x + 1.0f, y = center.y;
    const float rx = rotate.data[0] * x + rotate.data[4] * y + rotate.data[12];
    const float ry = rotate.data[1] * x + rotate.data[5] * y + rotate.data[13];
    EXPECT_NEAR(rx, center.x, 1e-4f);
    EXPECT_NEAR(ry, center.y + 1.0f, 1e-4f);
    // The centre itself is invariant.
    const float cx = rotate.data[0] * center.x + rotate.data[4] * center.y +
                     rotate.data[12];
    const float cy = rotate.data[1] * center.x + rotate.data[5] * center.y +
                     rotate.data[13];
    EXPECT_NEAR(cx, center.x, 1e-4f);
    EXPECT_NEAR(cy, center.y, 1e-4f);

    Engine::Mat4 scale;
    ASSERT_TRUE(Engine::MakeScaleAbout(center, 2.0f, scale));
    const float sx = scale.data[0] * x + scale.data[12];
    const float sy = scale.data[5] * y + scale.data[13];
    EXPECT_NEAR(sx, center.x + 2.0f, 1e-4f);
    EXPECT_NEAR(sy, center.y, 1e-4f);
    EXPECT_NEAR(scale.data[10] * center.z + scale.data[14], center.z, 1e-4f);

    // Rejections.
    Engine::Mat4 out;
    EXPECT_FALSE(Engine::MakeRotationAroundZ(center,
                                             std::numeric_limits<float>::quiet_NaN(),
                                             out));
    EXPECT_FALSE(Engine::MakeScaleAbout(center, 0.0f, out));
    EXPECT_FALSE(Engine::MakeScaleAbout(
        Engine::Vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f),
        2.0f, out));
}

TEST(ViewportPanelMeshEdit, MergeAtCenterCollapsesSelectedVertices) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(5.0f, 5.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});

    ASSERT_TRUE(Engine::MergeMeshVerticesAtCenter(mesh, {0, 1}));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    // The survivor sits at the centroid of 0 and 1.
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 0.0f, 1e-5f);

    // Fewer than two distinct vertices, empty input or bad indices reject.
    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0, 0}));
    EXPECT_FALSE(Engine::MergeMeshVerticesAtCenter(rejected, {0, 9}));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
}

TEST(ViewportPanelMeshEdit, MergeToActiveVertexWeldAndViewportWrapper) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(5.0f, 5.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    const std::vector<uint32> baseIndices{0, 1, 2, 1, 2, 3};

    Engine::Mesh mesh(vertices, baseIndices);
    ASSERT_TRUE(Engine::MergeMeshVerticesToTarget(mesh, {0, 1}, 1u));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 2.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 0.0f, 1e-5f);

    Engine::Mesh rejected(vertices, baseIndices);
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0}, 0u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {1, 1}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 9}, 1u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 1}, 9u));
    EXPECT_FALSE(Engine::MergeMeshVerticesToTarget(rejected, {0, 1, 2}, 1u));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(rejected));

    auto obj = std::make_shared<Engine::GameObject>("MergeActiveObject");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(vertices, baseIndices));
    Engine::ViewportPanel vp("merge-active");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.MergeSelectedMeshVerticesToActive());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, 2.0f, 1e-5f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.MergeSelectedMeshVerticesToActive());
    vp.SetSelectionMode(Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.MergeSelectedMeshVerticesToActive());
}

TEST(ViewportPanelMeshEdit, InvertVertexColorsSelectionAndWholeMesh) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    vertices[0].color = Vec4(0.2f, 0.4f, 0.6f, 0.8f);
    vertices[1].color = Vec4(1.0f, 0.0f, 0.25f, 1.0f);
    vertices[2].color = Vec4(0.5f, 0.5f, 0.5f, 0.5f);
    vertices[3].color = Vec4(0.0f, 0.1f, 0.9f, 1.0f);
    Mesh mesh(vertices, {0, 1, 2, 0, 2, 3});

    // RGB invert keeps alpha.
    Mesh rgbMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(rgbMesh, {0, 1}));
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.x, 0.8f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.y, 0.6f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.z, 0.4f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[0].color.w, 0.8f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.x, 0.0f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.y, 1.0f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[1].color.z, 0.75f, 1e-6f);
    EXPECT_FLOAT_EQ(rgbMesh.GetVertices()[1].color.w, 1.0f);
    // Untouched vertices keep their colors.
    EXPECT_NEAR(rgbMesh.GetVertices()[2].color.x, 0.5f, 1e-6f);
    EXPECT_NEAR(rgbMesh.GetVertices()[3].color.z, 0.9f, 1e-6f);

    // RGBA invert flips alpha too.
    Mesh rgbaMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(rgbaMesh, {0}, true));
    EXPECT_NEAR(rgbaMesh.GetVertices()[0].color.w, 0.2f, 1e-6f);
    EXPECT_NEAR(rgbaMesh.GetVertices()[0].color.x, 0.8f, 1e-6f);

    // Rejections: empty selection, out-of-range vertex, non-finite color.
    Mesh rejected = mesh;
    EXPECT_FALSE(InvertMeshVertexColors(rejected, {}));
    EXPECT_FALSE(InvertMeshVertexColors(rejected, {9u}));
    std::vector<Vertex3D> badVerts = vertices;
    badVerts[1].color.x = std::numeric_limits<float>::quiet_NaN();
    Mesh badMesh(badVerts, mesh.GetIndices());
    EXPECT_FALSE(InvertMeshVertexColors(badMesh, {1u}));
    // Double inversion is a no-op rejection (colors unchanged).
    Mesh doubleMesh = mesh;
    ASSERT_TRUE(InvertMeshVertexColors(doubleMesh, {0u, 1u, 2u, 3u}));
    EXPECT_FALSE(InvertMeshVertexColors(doubleMesh, {0u, 1u, 2u, 3u}) ==
                 false)
        << "second inversion should succeed (values change back)";
    EXPECT_NEAR(doubleMesh.GetVertices()[0].color.x, 0.2f, 1e-5f);
    EXPECT_NEAR(rejected.GetVertices()[0].color.x, 0.2f, 1e-6f);

    // Viewport: sub-element selection inverts only the selection; without
    // selection it falls back to every referenced vertex.
    auto obj = std::make_shared<GameObject>("InvertColorObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("invert-color");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(false));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.x, 0.8f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].color.x, 1.0f, 1e-6f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    // No selection: whole-mesh fallback (all four referenced vertices).
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(true));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.x, 0.2f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].color.w, 0.2f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].color.z, 0.1f, 1e-6f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].color.w, 0.0f, 1e-6f);
    // Object mode still allows whole-mesh inversion.
    vp.SetSelectionMode(SelectionMode::Object);
    ASSERT_TRUE(vp.InvertSelectedMeshVertexColors(false));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[2].color.x, 0.5f, 1e-6f);
    ViewportPanel emptyVp("invert-color-empty");
    EXPECT_FALSE(emptyVp.InvertSelectedMeshVertexColors(false));
}

TEST(ViewportPanelMeshEdit, TransformUvsAppliesScaleAndOffset) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(1.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::TransformMeshUvs(mesh, Engine::Vec2(0.1f, -0.1f), 2.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.6f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.9f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 2.1f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::TransformMeshUvs(rejected, Engine::Vec2(0.0f, 0.0f), 0.0f));
    EXPECT_FALSE(Engine::TransformMeshUvs(
        rejected, Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f),
        1.0f));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, InsetFacesKeepsRimAndRejectsInvalidFraction) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    const size_t vertexCount = mesh.GetVertexCount();

    ASSERT_TRUE(Engine::InsetMeshFaces(mesh, {0}, 0.25f));
    EXPECT_GT(mesh.GetVertexCount(), vertexCount)
        << "the rim adds vertices next to the shrunk cap";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {0}, 1.0f));
    EXPECT_FALSE(Engine::InsetMeshFaces(
        rejected, {0}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(Engine::InsetMeshFaces(rejected, {9}, 0.25f));
    EXPECT_EQ(rejected.GetVertexCount(), 3u);
}

TEST(ViewportPanelMeshEdit, MirrorVerticesFlipsAxisAndWindingWhenFullySelected) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 1.0f, 0.0f);
    vertices[2].position = Engine::Vec3(3.0f, 0.0f, 0.0f);
    vertices[3].position = Engine::Vec3(4.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(1.0f, 0.0f, 0.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});

    // Partial selection: only the chosen vertices move, winding stays.
    ASSERT_TRUE(Engine::MirrorMeshVertices(mesh, {0}, 0));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].normal.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].position.x, 2.0f);
    EXPECT_EQ(mesh.GetIndices()[1], 1u);

    // Fully selected face: mirroring reverses its winding.
    Engine::Mesh all(vertices, {0, 1, 2, 1, 2, 3});
    ASSERT_TRUE(Engine::MirrorMeshVertices(all, {0, 1, 2}, 0));
    EXPECT_EQ(all.GetIndices()[0], 0u);
    EXPECT_EQ(all.GetIndices()[1], 2u);
    EXPECT_EQ(all.GetIndices()[2], 1u);
    EXPECT_EQ(all.GetIndices()[3], 1u) << "the other face is untouched";

    // Y axis and rejections.
    Engine::Mesh yMesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::MirrorMeshVertices(yMesh, {1}, 1));
    EXPECT_FLOAT_EQ(yMesh.GetVertices()[1].position.y, -1.0f);
    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {0}, 3));
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {}, 0));
    EXPECT_FALSE(Engine::MirrorMeshVertices(rejected, {9}, 0));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, SymmetrizeKeepsOneSideAndMirrorsTheOther) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);  // on the plane
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);  // +X side
    vertices[2].position = Engine::Vec3(2.0f, 1.0f, 0.0f);  // +X side
    vertices[3].position = Engine::Vec3(-2.0f, 1.0f, 0.0f); // -X side (dropped)
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 0, 3, 2});

    ASSERT_TRUE(Engine::SymmetrizeMesh(mesh, 0, true));
    EXPECT_EQ(mesh.GetIndexCount(), 6u) << "kept face + its mirror";
    EXPECT_EQ(mesh.GetVertexCount(), 5u)
        << "the on-plane vertex is shared, the +X vertices get copies";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    // The mirrored face has the same orientation as the kept one.
    const auto signedArea = [&](size_t face) {
        const auto& idx = mesh.GetIndices();
        const auto& pos = mesh.GetVertices();
        const float ax = pos[idx[face + 1]].position.x - pos[idx[face]].position.x;
        const float ay = pos[idx[face + 1]].position.y - pos[idx[face]].position.y;
        const float bx = pos[idx[face + 2]].position.x - pos[idx[face]].position.x;
        const float by = pos[idx[face + 2]].position.y - pos[idx[face]].position.y;
        return ax * by - ay * bx;
    };
    EXPECT_GT(signedArea(0), 0.0f);
    EXPECT_GT(signedArea(3), 0.0f) << "mirrored winding stays outward";
    EXPECT_EQ(mesh.GetIndices()[3], mesh.GetIndices()[0])
        << "the on-plane vertex is shared";

    // A mesh with no kept face rejects; bad axis rejects.
    std::vector<Engine::Vertex3D> negativeOnly(3);
    negativeOnly[0].position = Engine::Vec3(-1.0f, 0.0f, 0.0f);
    negativeOnly[1].position = Engine::Vec3(-2.0f, 0.0f, 0.0f);
    negativeOnly[2].position = Engine::Vec3(-1.0f, 1.0f, 0.0f);
    Engine::Mesh rejected(negativeOnly, {0, 1, 2});
    EXPECT_FALSE(Engine::SymmetrizeMesh(rejected, 0, true));
    EXPECT_FALSE(Engine::SymmetrizeMesh(rejected, 3, true));
    EXPECT_EQ(rejected.GetIndexCount(), 3u);
}

TEST(ViewportPanelMeshEdit, UnwrapProjectsPerFaceAndPacksIntoUnitSquare) {
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    const size_t faceCount = mesh.GetIndexCount() / 3;
    ASSERT_GE(faceCount, 2u);
    Engine::MeshSpan span;
    span.firstIndex = 0;
    span.indexCount = 3;
    span.materialIndex = 1;
    span.nodeName = "Slot";
    mesh.SetSpans({span});

    ASSERT_TRUE(Engine::UnwrapMeshUvs(mesh, 0.05f));
    EXPECT_EQ(mesh.GetIndexCount(), faceCount * 3);
    EXPECT_EQ(mesh.GetVertexCount(), faceCount * 3) << "no shared UV vertices";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    for (const auto& v : mesh.GetVertices()) {
        EXPECT_GE(v.texCoord.x, 0.0f);
        EXPECT_LE(v.texCoord.x, 1.0f);
        EXPECT_GE(v.texCoord.y, 0.0f);
        EXPECT_LE(v.texCoord.y, 1.0f);
    }
    EXPECT_FALSE(mesh.GetSpans().empty()) << "materials survive the unwrap";

    Engine::Mesh rejected = Engine::Mesh::CreateCube(1.0f);
    EXPECT_FALSE(Engine::UnwrapMeshUvs(rejected, -0.1f));
    EXPECT_FALSE(Engine::UnwrapMeshUvs(rejected, 0.5f));
    EXPECT_FALSE(Engine::UnwrapMeshUvs(
        rejected, std::numeric_limits<float>::quiet_NaN()));
}

TEST(ViewportPanelMeshEdit, ModifierStackEditsAreBoundsChecked) {
    Engine::MeshModifierStack stack;
    EXPECT_TRUE(stack.Empty());
    EXPECT_TRUE(stack.Add({Engine::MeshModifierType::Subdivide, 0.0f, true}));
    EXPECT_TRUE(
        stack.Add({Engine::MeshModifierType::WeldByDistance, 0.05f, true}));
    EXPECT_EQ(stack.Size(), 2u);

    EXPECT_FALSE(stack.Move(0, 5));
    EXPECT_TRUE(stack.Move(1, 0));
    EXPECT_EQ(stack.modifiers[0].type, Engine::MeshModifierType::WeldByDistance);
    EXPECT_TRUE(stack.SetEnabled(0, false));
    EXPECT_FALSE(stack.SetEnabled(2, false));
    EXPECT_FALSE(stack.SetAmount(0, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_TRUE(stack.SetAmount(0, 0.02f));
    EXPECT_FALSE(stack.Remove(9));
    EXPECT_TRUE(stack.Remove(0));
    EXPECT_EQ(stack.Size(), 1u);

    // Apply runs the remaining Subdivide modifier on a scratch copy.
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    const size_t before = mesh.GetIndexCount();
    EXPECT_TRUE(stack.Apply(mesh));
    EXPECT_GT(mesh.GetIndexCount(), before);

    // A failing modifier rolls the mesh back.
    Engine::MeshModifierStack broken;
    EXPECT_TRUE(
        broken.Add({Engine::MeshModifierType::WeldByDistance, -1.0f, true}));
    Engine::Mesh untouched = Engine::Mesh::CreateCube(1.0f);
    const size_t untouchedCount = untouched.GetIndexCount();
    EXPECT_FALSE(broken.Apply(untouched));
    EXPECT_EQ(untouched.GetIndexCount(), untouchedCount);
}

TEST(ViewportPanelMeshEdit, SubElementSelectAllNoneInvert) {
    auto obj = std::make_shared<Engine::GameObject>("SelectAll");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f)));
    Engine::ViewportPanel vp("sub-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    const uint32 faceCount =
        static_cast<uint32>(mc->GetMesh()->GetIndices().size() / 3);

    ASSERT_TRUE(vp.SelectAllMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount);

    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.InvertMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount - 1);

    ASSERT_TRUE(vp.ClearMeshSubElementSelection());
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.ClearMeshSubElementSelection());

    // Edge mode enumerates three corner ids per face.
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectAllMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), faceCount * 3u);

    // Object mode has no sub-element universe.
    vp.SetSelectionMode(Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.SelectAllMeshSubElements());
    EXPECT_FALSE(vp.InvertMeshSubElementSelection());
}

TEST(ViewportPanelMeshEdit, SelectFacesByMaterialUsesSpanCoverage) {
    auto obj = std::make_shared<Engine::GameObject>("ByMaterial");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto mesh = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f));
    Engine::MeshSpan a;
    a.firstIndex = 0;
    a.indexCount = 6;
    a.materialIndex = 0;
    Engine::MeshSpan b;
    b.firstIndex = 6;
    b.indexCount = 3;
    b.materialIndex = 1;
    mesh->SetSpans({a, b});
    mc->SetMesh(mesh);

    Engine::ViewportPanel vp("select-by-material");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Face);

    ASSERT_TRUE(vp.SelectMeshFacesByMaterial(1));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 2u);

    ASSERT_TRUE(vp.SelectMeshFacesByMaterial(0));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);

    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(9));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u)
        << "a rejected slot keeps the previous selection";

    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(0));
}

TEST(ViewportPanelMeshEdit, GrowAndShrinkSubElementSelection) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };
    auto obj = std::make_shared<Engine::GameObject>("Grow");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeGrid()));
    Engine::ViewportPanel vp("grow");
    vp.SetSelectedObject(obj);

    vp.SetSelectionMode(Engine::SelectionMode::Face);
    vp.SetSelectedSubElement({Engine::SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.GrowMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u)
        << "face 0 plus the two faces sharing one of its edges";
    ASSERT_TRUE(vp.ShrinkMeshSubElementSelection());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 0u);

    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.GrowMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 4u)
        << "vertex 0 plus its edge neighbours 1, 3 and 4";
    ASSERT_TRUE(vp.ShrinkMeshSubElementSelection());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
}

TEST(ViewportPanelMeshEdit, ConnectVerticesCreatesFaceAndRejectsDuplicates) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    // The existing face rejects in any corner order.
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {2, 0, 1}));
    EXPECT_EQ(mesh.GetIndexCount(), 3u);

    ASSERT_TRUE(Engine::ConnectMeshVertices(mesh, {1, 2, 3}));
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
    EXPECT_EQ(mesh.GetIndices()[3], 1u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Duplicate, degenerate, duplicate corner and out-of-range rejections.
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {1, 2, 3}));
    std::vector<Engine::Vertex3D> collinear(3);
    collinear[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    collinear[2].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    Engine::Mesh flat(collinear, {});
    EXPECT_FALSE(Engine::ConnectMeshVertices(flat, {0, 1, 2}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 1}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 0, 1}));
    EXPECT_FALSE(Engine::ConnectMeshVertices(mesh, {0, 1, 9}));
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
}

TEST(ViewportPanelMeshEdit, DeleteLooseVerticesCompactsAndReports) {
    std::vector<Engine::Vertex3D> vertices(5);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(9.0f, 9.0f, 9.0f); // loose
    vertices[4].position = Engine::Vec3(8.0f, 8.0f, 8.0f); // loose
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::RemoveLooseMeshVertices(mesh));
    EXPECT_EQ(mesh.GetVertexCount(), 3u);
    EXPECT_EQ(mesh.GetIndexCount(), 3u);
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));

    // Nothing loose: the second call reports no change.
    EXPECT_FALSE(Engine::RemoveLooseMeshVertices(mesh));

    // Invalid indices reject.
    std::vector<Engine::Vertex3D> one(1);
    Engine::Mesh invalid(one, {0, 1, 2});
    EXPECT_FALSE(Engine::RemoveLooseMeshVertices(invalid));
}

TEST(ViewportPanelMeshEdit, SelectLinkedReachesTheWholeComponent) {
    auto makeTwoIslands = []() {
        std::vector<Engine::Vertex3D> vertices(6);
        for (int i = 0; i < 6; ++i)
            vertices[i].position = Engine::Vec3(static_cast<float>(i), 0.0f, 0.0f);
        // Two disconnected triangles: {0,1,2} and {3,4,5}.
        return Engine::Mesh(vertices, {0, 1, 2, 3, 4, 5});
    };
    auto obj = std::make_shared<Engine::GameObject>("Linked");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeTwoIslands()));
    Engine::ViewportPanel vp("linked");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Vertex);
    vp.SetSelectedSubElement({Engine::SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.SelectLinkedMeshSubElements());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u)
        << "the triangle around vertex 1 is one component";
    EXPECT_FALSE(vp.SelectLinkedMeshSubElements())
        << "nothing more to grow once the component is complete";
}

TEST(ViewportPanelMeshEdit, EdgeLoopSelectionFollowsTheLoopFinder) {
    auto makeGrid = []() {
        Engine::Mesh mesh;
        std::vector<Engine::Vertex3D> vertices;
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                Engine::Vertex3D v;
                v.position = Engine::Vec3(static_cast<float>(x),
                                          static_cast<float>(y), 0.0f);
                v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
                vertices.push_back(v);
            }
        }
        mesh.SetVertices(vertices);
        mesh.SetIndices({0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
                         3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7});
        return mesh;
    };
    auto obj = std::make_shared<Engine::GameObject>("LoopSelect");
    auto* mc = obj->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Engine::Mesh>(makeGrid()));
    Engine::ViewportPanel vp("loop-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(Engine::SelectionMode::Edge);
    // Face 1 edge 1 = (4, 3).
    vp.SetSelectedSubElement({Engine::SelectionMode::Edge, 4, 1, 0.0f});

    const auto loop = Engine::FindMeshEdgeLoop(*mc->GetMesh(), 3, 4);
    ASSERT_FALSE(loop.empty());
    const auto key = [](uint32 x, uint32 y) {
        return (static_cast<uint64>((std::min)(x, y)) << 32) |
               static_cast<uint64>((std::max)(x, y));
    };
    std::unordered_set<uint64> loopKeys;
    for (const auto& [x, y] : loop) loopKeys.insert(key(x, y));

    ASSERT_TRUE(vp.SelectMeshEdgeLoop());
    EXPECT_GT(vp.GetSelectedSubElements().size(), 1u);
    for (const auto& hit : vp.GetSelectedSubElements()) {
        uint32 a = 0, b = 0;
        ASSERT_TRUE(Engine::MeshEdgeEndpointsForElement(*mc->GetMesh(),
                                                        hit.index, a, b));
        EXPECT_TRUE(loopKeys.count(key(a, b)))
            << "selected edge " << a << "-" << b << " is not part of the loop";
    }

    // Modes without edges reject.
    vp.SetSelectionMode(Engine::SelectionMode::Face);
    EXPECT_FALSE(vp.SelectMeshEdgeLoop());
}

TEST(ViewportPanelMeshEdit, SmoothVerticesMovesTowardNeighbourAverage) {
    std::vector<Engine::Vertex3D> vertices(5);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(2.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    vertices[3].position = Engine::Vec3(2.0f, 2.0f, 0.0f);
    vertices[4].position = Engine::Vec3(9.0f, 9.0f, 9.0f); // isolated
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 3, 2});

    // Vertex 0 has neighbours 1 and 2: with factor 1 it lands on their mean.
    ASSERT_TRUE(Engine::SmoothMeshVertices(mesh, {0}, 1.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(mesh.GetVertices()[0].position.y, 1.0f, 1e-5f);
    // Half factor moves halfway.
    Engine::Mesh half(vertices, {0, 1, 2, 1, 3, 2});
    ASSERT_TRUE(Engine::SmoothMeshVertices(half, {0}, 0.5f));
    EXPECT_NEAR(half.GetVertices()[0].position.x, 0.5f, 1e-5f);
    // The isolated vertex has no neighbours and stays put.
    ASSERT_TRUE(Engine::SmoothMeshVertices(half, {4}, 1.0f));
    EXPECT_NEAR(half.GetVertices()[4].position.x, 9.0f, 1e-5f);

    Engine::Mesh rejected(vertices, {0, 1, 2, 1, 3, 2});
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {}, 0.5f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {0}, 0.0f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {0}, 1.5f));
    EXPECT_FALSE(Engine::SmoothMeshVertices(rejected, {9}, 0.5f));
    EXPECT_NEAR(rejected.GetVertices()[0].position.x, 0.0f, 1e-5f);
}

TEST(ViewportPanelMeshEdit, SelectionModeShortcutsMapDigits) {
    Engine::ViewportPanel vp("shortcuts");
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(1));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Vertex);
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(1)) << "no change, no work";
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(2));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Edge);
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(3));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Face);
    EXPECT_TRUE(vp.ApplySelectionModeShortcut(4));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Object);
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(0));
    EXPECT_FALSE(vp.ApplySelectionModeShortcut(9));
    EXPECT_EQ(vp.GetSelectionMode(), Engine::SelectionMode::Object);
}

TEST(ViewportPanelMeshEdit, ExtrudeBoundaryEdgesBuildsAConnectedStrip) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});

    // Edge ids 0 and 1 are (0,1) and (1,2): a chain sharing vertex 1.
    ASSERT_TRUE(Engine::ExtrudeMeshBoundaryEdges(mesh, {0, 1}, 0.5f));
    EXPECT_EQ(mesh.GetIndexCount(), 15u) << "1 original + 2 strips of 2 faces";
    EXPECT_EQ(mesh.GetVertexCount(), 6u) << "one shared copy per chain vertex";
    EXPECT_TRUE(Engine::ValidateMeshIndices(mesh));
    for (uint32 v = 3; v < 6; ++v)
        EXPECT_NEAR(mesh.GetVertices()[v].position.z, 0.5f, 1e-5f);
    // The first strip traverses the shared edge opposite to the source face.
    EXPECT_EQ(mesh.GetIndices()[3], 1u);
    EXPECT_EQ(mesh.GetIndices()[4], 0u);

    // Interior (two-face) edges reject: the quad's diagonal is id 1.
    std::vector<Engine::Vertex3D> quadVertices(4);
    quadVertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    quadVertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    quadVertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    Engine::Mesh quad(quadVertices, {0, 1, 2, 1, 2, 3});
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {1}, 0.5f));
    EXPECT_EQ(quad.GetIndexCount(), 6u);
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(
        quad, {0}, std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {}, 0.5f));
    EXPECT_FALSE(Engine::ExtrudeMeshBoundaryEdges(quad, {999}, 0.5f));
}

TEST(ViewportPanelMeshEdit, SetVertexColorTargetsSelectionOnly) {
    std::vector<Engine::Vertex3D> vertices(3);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(
        Engine::SetMeshVertexColor(mesh, {0, 2}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].color.y, 0.0f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[1].color.y, 1.0f)
        << "unselected vertices keep the default white";
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].color.y, 0.0f);

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(
        Engine::SetMeshVertexColor(rejected, {}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FALSE(Engine::SetMeshVertexColor(
        rejected, {0}, Engine::Vec4(std::numeric_limits<float>::quiet_NaN(),
                                    0, 0, 1)));
    EXPECT_FALSE(
        Engine::SetMeshVertexColor(rejected, {9}, Engine::Vec4(1, 0, 0, 1)));
    EXPECT_FLOAT_EQ(rejected.GetVertices()[0].color.y, 1.0f);
}

TEST(ViewportPanelMeshEdit, FlipUvsMirrorsAroundPivotOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.75f);
    vertices[1].texCoord = Engine::Vec2(0.6f, 0.1f);
    Engine::Mesh mesh(vertices, {0, 1, 0});

    ASSERT_TRUE(Engine::FlipMeshUvs(mesh, true));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.75f, 1e-6f)
        << "shared vertex flips exactly once";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.4f, 1e-6f);

    ASSERT_TRUE(Engine::FlipMeshUvs(mesh, false));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.25f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::FlipMeshUvs(
        rejected, true,
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.5f)));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, RotateUvsAroundPivotOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.75f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(0.5f, 0.25f);
    Engine::Mesh mesh(vertices, {0, 1, 0});

    ASSERT_TRUE(Engine::RotateMeshUvs(mesh, 90.0f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.5f, 1e-6f)
        << "shared vertex rotates exactly once";
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.75f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 0.5f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::RotateMeshUvs(
        rejected, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.75f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, SnapUvsToGridRoundsOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(2);
    vertices[0].texCoord = Engine::Vec2(0.31f, 0.62f);
    vertices[1].texCoord = Engine::Vec2(0.24f, 0.05f);
    Engine::Mesh mesh(vertices, {0, 1, 0});
    ASSERT_TRUE(Engine::SnapMeshUvsToGrid(mesh, 0.25f));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.5f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 0.25f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 0.0f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 0});
    EXPECT_FALSE(Engine::SnapMeshUvsToGrid(rejected, 0.0f));
    EXPECT_FALSE(Engine::SnapMeshUvsToGrid(
        rejected, std::numeric_limits<float>::infinity()));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.31f, 1e-6f);
}

TEST(ViewportPanelMeshEdit, NormalizeUvsFitsBoundsOncePerVertex) {
    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].texCoord = Engine::Vec2(0.25f, 0.5f);
    vertices[1].texCoord = Engine::Vec2(0.75f, 1.0f);
    vertices[2].texCoord = Engine::Vec2(0.5f, 0.75f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::NormalizeMeshUvs(mesh));
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.x, 0.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[0].texCoord.y, 0.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.x, 1.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[1].texCoord.y, 1.0f, 1e-6f);
    EXPECT_NEAR(mesh.GetVertices()[2].texCoord.x, 0.5f, 1e-6f);

    Engine::Mesh padded(vertices, {0, 1, 2});
    ASSERT_TRUE(Engine::NormalizeMeshUvs(padded, 0.1f));
    EXPECT_NEAR(padded.GetVertices()[0].texCoord.x, 0.1f, 1e-6f);
    EXPECT_NEAR(padded.GetVertices()[1].texCoord.x, 0.9f, 1e-6f);

    Engine::Mesh rejected(vertices, {0, 1, 2});
    EXPECT_FALSE(Engine::NormalizeMeshUvs(rejected, -0.1f));
    EXPECT_FALSE(Engine::NormalizeMeshUvs(rejected, 0.5f));
    EXPECT_NEAR(rejected.GetVertices()[0].texCoord.x, 0.25f, 1e-6f);
}

} // namespace
