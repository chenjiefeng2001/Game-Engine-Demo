#include "test_viewport_gizmo_common.h"
#include "Engine/Editor/EditorMeshComponents.h"
#include "Engine/Editor/EditorMeshSeparation.h"
#include "Engine/Editor/EditorMeshAnalysis.h"
#include "Engine/Editor/EditorMeshJoin.h"

namespace {

namespace {
Engine::Mesh MakeUnitOpenQuad(float xOffset = 0.0f, bool reversed = false) {
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(xOffset + 0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(xOffset + 1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(xOffset + 1.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(xOffset + 0.0f, 1.0f, 0.0f);
    for (int i = 0; i < 4; ++i) {
        vertices[i].normal = Engine::Vec3(0.0f, 0.0f, reversed ? -1.0f : 1.0f);
        vertices[i].texCoord = Engine::Vec2(static_cast<float>(i % 2),
                                            static_cast<float>(i / 2));
    }
    std::vector<uint32> indices =
        reversed ? std::vector<uint32>{0, 2, 1, 0, 3, 2}
                 : std::vector<uint32>{0, 1, 2, 0, 2, 3};
    return Engine::Mesh(vertices, indices);
}

Engine::Mesh MakeWeldedBox() {
    std::vector<Engine::Vertex3D> vertices(8);
    vertices[0].position = Engine::Vec3(-1, -1, -1);
    vertices[1].position = Engine::Vec3(1, -1, -1);
    vertices[2].position = Engine::Vec3(1, 1, -1);
    vertices[3].position = Engine::Vec3(-1, 1, -1);
    vertices[4].position = Engine::Vec3(-1, -1, 1);
    vertices[5].position = Engine::Vec3(1, -1, 1);
    vertices[6].position = Engine::Vec3(1, 1, 1);
    vertices[7].position = Engine::Vec3(-1, 1, 1);
    for (int i = 0; i < 8; ++i)
        vertices[i].normal = Engine::Vec3(0, 1, 0);
    std::vector<uint32> indices = {
        0, 2, 1, 0, 3, 2, // -Z
        4, 5, 6, 4, 6, 7, // +Z
        0, 1, 5, 0, 5, 4, // -Y
        3, 6, 2, 3, 7, 6, // +Y
        0, 7, 3, 0, 4, 7, // -X
        1, 2, 6, 1, 6, 5  // +X
    };
    return Engine::Mesh(vertices, indices);
}
} // namespace

TEST(EditorMeshTopologyOps, FindsFillsAndBridgesBoundaryLoops) {
    using namespace Engine;
    Mesh open = MakeUnitOpenQuad();
    const auto loops = FindMeshBoundaryLoops(open);
    ASSERT_EQ(loops.size(), 1u);
    ASSERT_EQ(loops[0].vertices.size(), 4u);
    ASSERT_TRUE(FillMeshHoles(open));
    EXPECT_EQ(open.GetVertexCount(), 5u);
    EXPECT_EQ(open.GetIndexCount(), 18u);
    EXPECT_TRUE(FindMeshBoundaryLoops(open).empty());
    for (uint32 face = 0; face < 6u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(open, face, normal));
        EXPECT_NEAR(normal.z, face < 2u ? 1.0f : -1.0f, 1e-5f);
    }
    EXPECT_FALSE(FillMeshHoles(open));

    Mesh left = MakeUnitOpenQuad(0.0f, false);
    const Mesh right = MakeUnitOpenQuad(2.0f, false);
    std::vector<Vertex3D> bridgedVertices = left.GetVertices();
    bridgedVertices.insert(bridgedVertices.end(), right.GetVertices().begin(),
                           right.GetVertices().end());
    std::vector<uint32> bridgedIndices = left.GetIndices();
    for (uint32 index : right.GetIndices()) bridgedIndices.push_back(index + 4u);
    Mesh bridged(std::move(bridgedVertices), std::move(bridgedIndices));
    ASSERT_EQ(FindMeshBoundaryLoops(bridged).size(), 2u);
    ASSERT_TRUE(BridgeMeshHoles(bridged));
    EXPECT_EQ(bridged.GetIndexCount(), 36u);
    EXPECT_TRUE(FindMeshBoundaryLoops(bridged).empty());
    EXPECT_FALSE(BridgeMeshHoles(bridged));

    // Mismatched loop sizes reject and leave the mesh untouched.
    std::vector<Vertex3D> triVerts(3);
    triVerts[0].position = Vec3(0, 0, 0);
    triVerts[1].position = Vec3(1, 0, 0);
    triVerts[2].position = Vec3(0, 1, 0);
    Mesh tri(triVerts, {0, 1, 2});
    const uint32 beforeIndexCount = tri.GetIndexCount();
    EXPECT_FALSE(BridgeMeshBoundaryLoops(tri, {0, 1, 2}, {0, 1}));
    EXPECT_EQ(tri.GetIndexCount(), beforeIndexCount);
}

TEST(EditorMeshTopologyOps, MirrorsArraysRandomizesShearsAndInflates) {
    using namespace Engine;
    Mesh mirrored = MakeUnitOpenQuad(1.0f, false);
    ASSERT_TRUE(MirrorMeshGeometry(mirrored, 0, 0.0f));
    EXPECT_EQ(mirrored.GetVertexCount(), 8u);
    EXPECT_EQ(mirrored.GetIndexCount(), 12u);
    for (uint32 i = 4u; i < 8u; ++i)
        EXPECT_LT(mirrored.GetVertices()[i].position.x, 0.0f);
    Mesh welded = MakeUnitOpenQuad(1.0f, false);
    std::vector<Vertex3D> seamVerts(3);
    seamVerts[0].position = Vec3(0, 0, 0);
    seamVerts[1].position = Vec3(1, 0, 0);
    seamVerts[2].position = Vec3(0, 1, 0);
    Mesh seam(seamVerts, {0, 1, 2});
    ASSERT_TRUE(MirrorMeshGeometry(seam, 0, 0.001f));
    EXPECT_EQ(seam.GetVertexCount(), 4u);
    EXPECT_EQ(seam.GetIndexCount(), 6u);
    EXPECT_FALSE(MirrorMeshGeometry(seam, 3, 0.0f));

    Mesh arrayed = MakeUnitOpenQuad();
    ASSERT_TRUE(ArrayMeshGeometry(arrayed, 0, 3u, 2.0f));
    EXPECT_EQ(arrayed.GetVertexCount(), 12u);
    EXPECT_EQ(arrayed.GetIndexCount(), 18u);
    EXPECT_FLOAT_EQ(arrayed.GetVertices()[4].position.x, 2.0f);
    EXPECT_FLOAT_EQ(arrayed.GetVertices()[8].position.x, 4.0f);
    EXPECT_FALSE(ArrayMeshGeometry(arrayed, 0, 0u, 1.0f));
    EXPECT_FALSE(ArrayMeshGeometry(arrayed, 1, 257u, 1.0f));

    Mesh randomized = MakeUnitOpenQuad();
    const Vec3 before = randomized.GetVertices()[1].position;
    ASSERT_TRUE(RandomizeMeshVertices(randomized, {1}, 0.1f, 42u));
    const Vec3 first = randomized.GetVertices()[1].position;
    EXPECT_NE(first.x, before.x);
    Mesh randomizedAgain = MakeUnitOpenQuad();
    ASSERT_TRUE(RandomizeMeshVertices(randomizedAgain, {1}, 0.1f, 42u));
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.x, first.x);
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.y, first.y);
    EXPECT_FLOAT_EQ(randomizedAgain.GetVertices()[1].position.z, first.z);
    EXPECT_FALSE(RandomizeMeshVertices(randomized, {1}, 0.0f, 42u));
    EXPECT_FALSE(RandomizeMeshVertices(randomized, {99u}, 0.1f, 42u));

    Mesh sheared = MakeUnitOpenQuad();
    ASSERT_TRUE(ShearMeshVertices(sheared, {2}, 0, 1, 2.0f, Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(sheared.GetVertices()[2].position.x, 3.0f);
    EXPECT_FALSE(ShearMeshVertices(sheared, {2}, 0, 0, 1.0f, Vec3(0, 0, 0)));
    EXPECT_FALSE(ShearMeshVertices(sheared, {2}, 0, 1, 0.0f, Vec3(0, 0, 0)));

    Mesh inflated = MakeUnitOpenQuad();
    ASSERT_TRUE(InflateMeshVertices(inflated, {0, 1, 2, 3}, 0.5f));
    for (const Vertex3D& v : inflated.GetVertices())
        EXPECT_FLOAT_EQ(v.position.z, 0.5f);
    EXPECT_FALSE(InflateMeshVertices(inflated, {0}, 0.0f));
}

TEST(EditorMeshTopologyOps, ModifierStackSupportsMainstreamModifiers) {
    using namespace Engine;
    Mesh mirrored = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Mirror, 0.0f, true, 0, 1u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(mirrored, mods));
    EXPECT_EQ(mirrored.GetVertexCount(), 8u);

    Mesh arrayed = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Array, 2.0f, true, 0, 3u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(arrayed, mods));
    EXPECT_EQ(arrayed.GetVertexCount(), 12u);

    Mesh beveled = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Bevel, 0.1f, true, 0, 1u, 1u});
    ASSERT_TRUE(ApplyMeshModifierStack(beveled, mods));
    EXPECT_GT(beveled.GetIndexCount(), 6u);

    Mesh smoothed = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Smooth, 0.5f, true, 0, 1u, 2u});
    ASSERT_TRUE(ApplyMeshModifierStack(smoothed, mods));
    EXPECT_TRUE(ValidateMeshIndices(smoothed));

    Mesh inflated = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Inflate, 0.25f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(inflated, mods));
    EXPECT_FLOAT_EQ(inflated.GetVertices()[0].position.z, 0.25f);

    Mesh filled = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::FillHoles, 0.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(filled, mods));
    EXPECT_EQ(filled.GetVertexCount(), 5u);
    EXPECT_EQ(filled.GetIndexCount(), 18u);

    Mesh rejected = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Mirror, 0.001f, true, 7, 1u, 1u});
    EXPECT_FALSE(ApplyMeshModifierStack(rejected, mods));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);

    MeshModifierStack stack;
    ASSERT_TRUE(stack.Add({MeshModifierType::Array, 1.0f, true, 0, 3u, 1u}));
    EXPECT_FALSE(stack.SetAxis(0, 3));
    EXPECT_TRUE(stack.SetAxis(0, 2));
    EXPECT_EQ(stack.modifiers[0].axis, 2);
    EXPECT_FALSE(stack.SetCount(0, 0u));
    EXPECT_TRUE(stack.SetCount(0, 4u));
    EXPECT_EQ(stack.modifiers[0].count, 4u);
    EXPECT_FALSE(stack.SetSegments(0, 17u));
    EXPECT_TRUE(stack.SetSegments(0, 2u));
    EXPECT_EQ(stack.modifiers[0].segments, 2u);
}

TEST(EditorMeshTopologyOps, PokeAndSolidifyMaintainManifoldTopology) {
    using namespace Engine;
    Mesh poked = MakeUnitOpenQuad();
    ASSERT_TRUE(PokeMeshFaces(poked, {0}));
    EXPECT_EQ(poked.GetVertexCount(), 5u);
    EXPECT_EQ(poked.GetIndexCount(), 12u);
    for (uint32 face = 0; face < 4u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(poked, face, normal));
        EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
    }
    const Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(PokeMeshFaces(poked, {}));
    Mesh badFace = unchanged;
    EXPECT_FALSE(PokeMeshFaces(badFace, {99u}));
    EXPECT_EQ(badFace.GetIndexCount(), unchanged.GetIndexCount());
    EXPECT_EQ(badFace.GetVertexCount(), unchanged.GetVertexCount());

    Mesh solidified = MakeUnitOpenQuad();
    ASSERT_TRUE(SolidifyMesh(solidified, 0.1f));
    EXPECT_EQ(solidified.GetVertexCount(), 8u);
    EXPECT_EQ(solidified.GetIndexCount(), 36u);
    EXPECT_TRUE(FindMeshBoundaryLoops(solidified).empty());
    for (uint32 face = 0; face < 12u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(solidified, face, normal));
        if (face < 2u)
            EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
        else if (face < 4u)
            EXPECT_NEAR(normal.z, -1.0f, 1e-5f);
        else
            EXPECT_NEAR(normal.z, 0.0f, 1e-5f);
    }
    Engine::Mesh rejectSolid = unchanged;
    EXPECT_FALSE(SolidifyMesh(rejectSolid, 0.0f));
    EXPECT_FALSE(SolidifyMesh(rejectSolid, -1.0f));
    EXPECT_FALSE(SolidifyMesh(
        rejectSolid, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(rejectSolid.GetIndexCount(), unchanged.GetIndexCount());

    Mesh modifierPoked = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Poke, 0.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(modifierPoked, mods));
    EXPECT_EQ(modifierPoked.GetIndexCount(), 18u);
    Mesh modifierSolid = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Solidify, 0.1f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(modifierSolid, mods));
    EXPECT_EQ(modifierSolid.GetIndexCount(), 36u);
    Mesh modifierReject = unchanged;
    mods.clear();
    mods.push_back({MeshModifierType::Poke, 0.0f, true});
    mods.push_back({MeshModifierType::Solidify, 0.0f, true});
    EXPECT_FALSE(ApplyMeshModifierStack(modifierReject, mods));
    EXPECT_EQ(modifierReject.GetIndexCount(), unchanged.GetIndexCount());
    EXPECT_EQ(modifierReject.GetVertexCount(), unchanged.GetVertexCount());
}

TEST(EditorMeshSelectionTools, SelectsBoundaryNonManifoldLooseAndFilters) {
    using namespace Engine;
    Mesh open = MakeUnitOpenQuad();
    MeshSelectionElements elements;
    ASSERT_TRUE(FindMeshBoundarySelection(open, elements));
    EXPECT_EQ(elements.vertices.size(), 4u);
    EXPECT_EQ(elements.edges.size(), 4u);
    EXPECT_EQ(elements.faces.size(), 2u);
    EXPECT_FALSE(FindMeshNonManifoldSelection(open, elements));

    Mesh box = MakeWeldedBox();
    EXPECT_FALSE(FindMeshBoundarySelection(box, elements));
    EXPECT_FALSE(FindMeshNonManifoldSelection(box, elements));
    EXPECT_FALSE(FindMeshLooseSelection(box, elements));

    std::vector<Vertex3D> looseVertices = box.GetVertices();
    Vertex3D loose;
    loose.position = Vec3(4.0f, 4.0f, 4.0f);
    looseVertices.push_back(loose);
    Mesh boxWithLoose(looseVertices, box.GetIndices());
    ASSERT_TRUE(FindMeshLooseSelection(boxWithLoose, elements));
    ASSERT_EQ(elements.vertices.size(), 1u);
    EXPECT_EQ(elements.vertices[0], 8u);

    std::vector<Vertex3D> nmVertices(5);
    nmVertices[0].position = Vec3(0, 0, 0);
    nmVertices[1].position = Vec3(1, 0, 0);
    nmVertices[2].position = Vec3(0, 1, 0);
    nmVertices[3].position = Vec3(0, -1, 0);
    nmVertices[4].position = Vec3(0.5f, 0, 1);
    Mesh nonManifold(nmVertices, {0, 1, 2, 0, 1, 3, 0, 1, 4});
    ASSERT_TRUE(FindMeshNonManifoldSelection(nonManifold, elements));
    EXPECT_EQ(elements.vertices.size(), 2u);
    EXPECT_EQ(elements.edges.size(), 1u);
    EXPECT_EQ(elements.faces.size(), 3u);

    std::vector<uint32> faces;
    ASSERT_TRUE(FindMeshFacesByNormal(box, Vec3(0, 0, 1), 5.0f, faces));
    ASSERT_EQ(faces.size(), 2u);
    EXPECT_FALSE(FindMeshFacesByNormal(box, Vec3(0, 0, 0), 5.0f, faces));
    EXPECT_FALSE(FindMeshFacesByNormal(box, Vec3(0, 0, 1), 200.0f, faces));
    ASSERT_TRUE(FindMeshFacesByArea(box, 1.9f, 2.1f, faces));
    EXPECT_EQ(faces.size(), 12u);
    EXPECT_FALSE(FindMeshFacesByArea(box, 3.0f, 4.0f, faces));
    EXPECT_FALSE(FindMeshFacesByArea(box, -1.0f, 2.0f, faces));
}

TEST(EditorMeshSelectionTools, SelectsRandomElementsDeterministically) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    MeshSelectionElements elements;
    // Invalid inputs reject and leave the output untouched.
    MeshSelectionElements sentinel;
    sentinel.vertices = {99u};
    EXPECT_FALSE(FindMeshRandomSelection(box, SelectionMode::Object, 0.5f, 1u,
                                         sentinel));
    EXPECT_FALSE(FindMeshRandomSelection(box, SelectionMode::Vertex, 0.0f, 1u,
                                         sentinel));
    EXPECT_FALSE(FindMeshRandomSelection(box, SelectionMode::Vertex, -0.1f, 1u,
                                         sentinel));
    EXPECT_FALSE(FindMeshRandomSelection(box, SelectionMode::Vertex, 1.1f, 1u,
                                         sentinel));
    EXPECT_FALSE(FindMeshRandomSelection(
        box, SelectionMode::Vertex, std::numeric_limits<float>::quiet_NaN(),
        1u, sentinel));
    EXPECT_FALSE(FindMeshRandomSelection(
        box, SelectionMode::Vertex, std::numeric_limits<float>::infinity(),
        1u, sentinel));
    EXPECT_EQ(sentinel.vertices, std::vector<uint32>({99u}));
    Mesh emptyMesh;
    EXPECT_FALSE(FindMeshRandomSelection(emptyMesh, SelectionMode::Vertex, 0.5f,
                                         1u, sentinel));

    // Fraction 1 selects every candidate in sorted order.
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Vertex, 1.0f, 7u,
                                        elements));
    ASSERT_EQ(elements.vertices.size(), 8u);
    EXPECT_TRUE(std::is_sorted(elements.vertices.begin(),
                               elements.vertices.end()));
    EXPECT_EQ(elements.vertices.front(), 0u);
    EXPECT_EQ(elements.vertices.back(), 7u);
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Face, 1.0f, 7u,
                                        elements));
    EXPECT_EQ(elements.faces.size(), 12u);
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Edge, 1.0f, 7u,
                                        elements));
    EXPECT_EQ(elements.edges.size(), 18u);
    EXPECT_TRUE(std::is_sorted(elements.edges.begin(), elements.edges.end()));
    EXPECT_EQ(std::adjacent_find(elements.edges.begin(), elements.edges.end()),
              elements.edges.end());

    // Fixed seed is reproducible and lower fractions are strict subsets.
    MeshSelectionElements quarter;
    MeshSelectionElements half;
    MeshSelectionElements halfAgain;
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Vertex, 0.25f,
                                        123u, quarter));
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Vertex, 0.50f,
                                        123u, half));
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Vertex, 0.50f,
                                        123u, halfAgain));
    EXPECT_EQ(half.vertices, halfAgain.vertices);
    EXPECT_FALSE(quarter.vertices.empty());
    EXPECT_LT(quarter.vertices.size(), 8u);
    EXPECT_TRUE(std::includes(half.vertices.begin(), half.vertices.end(),
                              quarter.vertices.begin(),
                              quarter.vertices.end()));
    MeshSelectionElements faces;
    ASSERT_TRUE(FindMeshRandomSelection(box, SelectionMode::Face, 0.5f, 7u,
                                        faces));
    EXPECT_FALSE(faces.faces.empty());
    EXPECT_LT(faces.faces.size(), 12u);
    EXPECT_TRUE(std::is_sorted(faces.faces.begin(), faces.faces.end()));
}

TEST(ViewportPanelMeshEdit, SelectionFiltersIntegrateWithViewport) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("SelectionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    std::vector<Vertex3D> vertices = MakeUnitOpenQuad().GetVertices();
    Vertex3D loose;
    loose.position = Vec3(5, 5, 5);
    vertices.push_back(loose);
    mc->SetMesh(std::make_shared<Mesh>(vertices, MakeUnitOpenQuad().GetIndices()));
    ViewportPanel vp("selection-filters");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshBoundary());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 4u);
    ASSERT_TRUE(vp.SelectMeshLooseVertices());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 4u);

    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshFacesByNormal(Vec3(0, 0, 1), 5.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    ASSERT_TRUE(vp.SelectMeshFacesByArea(0.4f, 0.6f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_FALSE(vp.SelectMeshFacesByArea(10.0f, 20.0f));
}

TEST(ViewportPanelMeshEdit, SelectMeshRandomIntegratesWithSubElements) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("RandomObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("random-selection");
    vp.SetSelectedObject(obj);

    // Object mode / invalid fraction reject without changing sub-elements.
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshRandomElements(0.5f, 1u));
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.ClearSelectedSubElement();
    ASSERT_TRUE(vp.SelectMeshRandomElements(1.0f, 3u));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 8u);
    const auto before = vp.GetSelectedSubElements();
    EXPECT_FALSE(vp.SelectMeshRandomElements(0.0f, 3u));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), before.size());

    ASSERT_TRUE(vp.SelectMeshRandomElements(0.5f, 9u));
    const size_t vertexCount = vp.GetSelectedSubElements().size();
    EXPECT_GT(vertexCount, 0u);
    EXPECT_LT(vertexCount, 8u);
    vp.ClearSelectedSubElement();
    vp.SetSelectionMode(SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectMeshRandomElements(1.0f, 3u));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 18u);
    vp.ClearSelectedSubElement();
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshRandomElements(1.0f, 3u));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
}

TEST(EditorMeshTopologyOps, ClipsMeshByPlaneAndCapsCut) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    const Mesh before = box;
    EXPECT_FALSE(ClipMeshByPlane(box, Vec3(0, 0, 0), Vec3(0, 0, 0)));
    EXPECT_FALSE(ClipMeshByPlane(
        box, Vec3(0, 0, 0), Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_EQ(box.GetIndexCount(), before.GetIndexCount());
    EXPECT_EQ(box.GetVertexCount(), before.GetVertexCount());

    ASSERT_TRUE(ClipMeshByPlane(box, Vec3(0.5f, 0.0f, 0.0f),
                                Vec3(1.0f, 0.0f, 0.0f), true, true));
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    for (const Vertex3D& v : box.GetVertices())
        EXPECT_GE(v.position.x, 0.5f - 1e-4f);
    bool hasCap = false;
    for (uint32 face = 0; face < box.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, normal));
        if (normal.x < -0.99f) hasCap = true;
    }
    EXPECT_TRUE(hasCap);

    Mesh lower = MakeWeldedBox();
    ASSERT_TRUE(ClipMeshByPlane(lower, Vec3(0.0f, 0.0f, 0.0f),
                                Vec3(0.0f, 0.0f, 1.0f), false, true));
    EXPECT_TRUE(FindMeshBoundaryLoops(lower).empty());
    for (const Vertex3D& v : lower.GetVertices())
        EXPECT_LE(v.position.z, 1e-4f);

    Mesh keepAll = MakeWeldedBox();
    EXPECT_FALSE(ClipMeshByPlane(keepAll, Vec3(-10.0f, 0.0f, 0.0f),
                                 Vec3(1.0f, 0.0f, 0.0f), true, true));
    EXPECT_EQ(keepAll.GetVertexCount(), 8u);
    Mesh removeAll = MakeWeldedBox();
    EXPECT_FALSE(ClipMeshByPlane(removeAll, Vec3(10.0f, 0.0f, 0.0f),
                                 Vec3(1.0f, 0.0f, 0.0f), true, true));
    EXPECT_EQ(removeAll.GetVertexCount(), 8u);
    EXPECT_EQ(removeAll.GetIndexCount(), 36u);

    // Without fillCap the cut boundary remains open.
    Mesh uncapped = MakeWeldedBox();
    ASSERT_TRUE(ClipMeshByPlane(uncapped, Vec3(0.5f, 0.0f, 0.0f),
                                Vec3(1.0f, 0.0f, 0.0f), true, false));
    EXPECT_FALSE(FindMeshBoundaryLoops(uncapped).empty());
}

TEST(EditorMeshTopologyOps, BisectsMeshByPlaneKeepingBothSides) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(BisectMeshByPlane(box, Vec3(0.5f, 0.0f, 0.0f),
                                  Vec3(1.0f, 0.0f, 0.0f)));
    ASSERT_TRUE(ValidateMeshIndices(box));
    EXPECT_GT(box.GetVertexCount(), 8u);
    EXPECT_GT(box.GetIndexCount() / 3u, 12u);
    EXPECT_TRUE(FindMeshBoundaryLoops(box).empty());
    bool hasCutVertex = false;
    float minX = 1e9f;
    float maxX = -1e9f;
    for (const Vertex3D& v : box.GetVertices()) {
        if (std::fabs(v.position.x - 0.5f) < 1e-4f) hasCutVertex = true;
        minX = (std::min)(minX, v.position.x);
        maxX = (std::max)(maxX, v.position.x);
    }
    EXPECT_TRUE(hasCutVertex);
    EXPECT_NEAR(minX, -1.0f, 1e-4f);
    EXPECT_NEAR(maxX, 1.0f, 1e-4f);
    for (uint32 face = 0; face < box.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, normal));
    }

    Mesh unchanged = MakeWeldedBox();
    EXPECT_FALSE(BisectMeshByPlane(unchanged, Vec3(10.0f, 0.0f, 0.0f),
                                   Vec3(1.0f, 0.0f, 0.0f)));
    EXPECT_EQ(unchanged.GetVertexCount(), 8u);
    EXPECT_EQ(unchanged.GetIndexCount(), 36u);
    EXPECT_FALSE(BisectMeshByPlane(unchanged, Vec3(0, 0, 0), Vec3(0, 0, 0)));
    EXPECT_FALSE(BisectMeshByPlane(
        unchanged, Vec3(0, 0, 0),
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));

    auto obj = std::make_shared<GameObject>("BisectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("bisect-plane");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.BisectSelectedMeshByPlane(Vec3(0.0f, 0.0f, 0.0f),
                                             Vec3(0.0f, 0.0f, 1.0f)));
    EXPECT_TRUE(ValidateMeshIndices(*mc->GetMesh()));
    EXPECT_TRUE(FindMeshBoundaryLoops(*mc->GetMesh()).empty());
    EXPECT_GT(mc->GetMesh()->GetIndexCount() / 3u, 12u);
}

TEST(EditorMeshProportional, ComputesWeightsAndAppliesSoftTransforms) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(2.0f, 0.0f, 0.0f);
    vertices[3].position = Vec3(0.0f, 1.0f, 0.0f);
    for (Vertex3D& v : vertices) v.normal = Vec3(0.0f, 0.0f, 1.0f);
    auto makeMesh = [&]() {
        return Mesh(vertices, {0, 1, 3, 1, 2, 3});
    };
    Mesh mesh = makeMesh();
    std::vector<float32> weights;
    ASSERT_TRUE(ComputeMeshProportionalWeights(mesh, {0}, 1.5f,
                                               ProportionalFalloff::Linear,
                                               weights));
    ASSERT_EQ(weights.size(), 4u);
    EXPECT_FLOAT_EQ(weights[0], 1.0f);
    EXPECT_NEAR(weights[1], 1.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(weights[2], 0.0f);
    EXPECT_NEAR(weights[3], 1.0f / 3.0f, 1e-5f);
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {0}, 0.0f, ProportionalFalloff::Linear, weights));
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {99u}, 1.0f, ProportionalFalloff::Linear, weights));
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        mesh, {}, 1.0f, ProportionalFalloff::Linear, weights));

    ASSERT_TRUE(ApplyMeshProportionalTranslation(
        mesh, {0}, Vec3(0.0f, 0.0f, 1.0f), 1.5f,
        ProportionalFalloff::Linear));
    EXPECT_FLOAT_EQ(mesh.GetVertices()[0].position.z, 1.0f);
    EXPECT_NEAR(mesh.GetVertices()[1].position.z, 1.0f / 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(mesh.GetVertices()[2].position.z, 0.0f);
    EXPECT_NEAR(mesh.GetVertices()[3].position.z, 1.0f / 3.0f, 1e-5f);
    Mesh reject = makeMesh();
    EXPECT_FALSE(ApplyMeshProportionalTranslation(
        reject, {0}, Vec3(0.0f, 0.0f, 0.0f), 1.5f,
        ProportionalFalloff::Linear));
    EXPECT_FALSE(ApplyMeshProportionalTranslation(
        reject, {0}, Vec3(0.0f, 0.0f, 1.0f), 0.0f,
        ProportionalFalloff::Linear));

    Mat4 translate;
    translate.data[14] = 2.0f;
    Mesh transformed = makeMesh();
    ASSERT_TRUE(ApplyMeshProportionalTransform(
        transformed, {0}, translate, 1.5f, ProportionalFalloff::Linear));
    EXPECT_FLOAT_EQ(transformed.GetVertices()[0].position.z, 2.0f);
    EXPECT_NEAR(transformed.GetVertices()[1].position.z, 2.0f / 3.0f,
                1e-5f);
    EXPECT_FLOAT_EQ(transformed.GetVertices()[2].position.z, 0.0f);
    EXPECT_TRUE(ValidateMeshIndices(transformed));
}

TEST(EditorMeshProportional, ConnectedOnlyUsesTopologyDistance) {
    using namespace Engine;
    // Triangle (0,1,2) plus vertex 3 connected through triangles (2,1,3):
    // vertex 3 sits close to vertex 0 in space but its shortest edge path
    // goes through the far-side vertices and exceeds the radius.
    std::vector<Vertex3D> vertices(4);
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(5.0f, 0.0f, 0.0f);
    vertices[2].position = Vec3(5.0f, 1.0f, 0.0f);
    vertices[3].position = Vec3(0.05f, 0.2f, 0.0f);
    for (Vertex3D& v : vertices) v.normal = Vec3(0.0f, 0.0f, 1.0f);
    const std::vector<uint32> indices = {0, 1, 2, 2, 1, 3};
    Mesh mesh(vertices, indices);
    std::vector<float32> euclidean;
    std::vector<float32> connected;
    ASSERT_TRUE(ComputeMeshProportionalWeights(
        mesh, {0}, 1.0f, ProportionalFalloff::Linear, euclidean, false));
    EXPECT_FLOAT_EQ(euclidean[0], 1.0f);
    EXPECT_FLOAT_EQ(euclidean[1], 0.0f);
    EXPECT_NEAR(euclidean[3], 1.0f - Vec3::Length(vertices[3].position -
                                                  vertices[0].position),
                1e-5f);
    ASSERT_TRUE(ComputeMeshProportionalWeights(
        mesh, {0}, 1.0f, ProportionalFalloff::Linear, connected, true));
    EXPECT_FLOAT_EQ(connected[0], 1.0f);
    EXPECT_FLOAT_EQ(connected[1], 0.0f);
    EXPECT_FLOAT_EQ(connected[2], 0.0f);
    EXPECT_FLOAT_EQ(connected[3], 0.0f);

    // Disconnected loose vertex receives zero weight in connected mode but a
    // positive Euclidean weight when spatially near the selection.
    std::vector<Vertex3D> looseVerts = vertices;
    looseVerts[3].position = Vec3(0.05f, 0.2f, 0.0f);
    Mesh loose(looseVerts, std::vector<uint32>{0, 1, 2});
    ASSERT_TRUE(ComputeMeshProportionalWeights(
        loose, {0}, 1.0f, ProportionalFalloff::Linear, euclidean, false));
    EXPECT_GT(euclidean[3], 0.0f);
    ASSERT_TRUE(ComputeMeshProportionalWeights(
        loose, {0}, 1.0f, ProportionalFalloff::Linear, connected, true));
    EXPECT_FLOAT_EQ(connected[3], 0.0f);

    // Connected translation/transform move only topology-reachable vertices.
    Mesh translated = mesh;
    ASSERT_TRUE(ApplyMeshProportionalTranslation(
        translated, {0}, Vec3(1.0f, 0.0f, 0.0f), 1.0f,
        ProportionalFalloff::Linear, true));
    EXPECT_FLOAT_EQ(translated.GetVertices()[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(translated.GetVertices()[3].position.x, 0.05f);
    Mat4 translate;
    translate.data[14] = 2.0f;
    Mesh transformed = mesh;
    ASSERT_TRUE(ApplyMeshProportionalTransform(
        transformed, {0}, translate, 1.0f, ProportionalFalloff::Linear, true));
    EXPECT_FLOAT_EQ(transformed.GetVertices()[0].position.z, 2.0f);
    EXPECT_FLOAT_EQ(transformed.GetVertices()[3].position.z, 0.0f);
    Mesh reject = mesh;
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        reject, {0}, 0.0f, ProportionalFalloff::Linear, connected, true));
    EXPECT_FALSE(ComputeMeshProportionalWeights(
        reject, {99u}, 1.0f, ProportionalFalloff::Linear, connected, true));
    // Near direct edge path: triangle 0-1-3 with v1 at x=0.1 gives weight 0.9.
    Mesh nearMesh(vertices, std::vector<uint32>{0, 1, 2});
    nearMesh.SetVertices([&]() {
        auto v = nearMesh.GetVertices();
        v[1].position = Vec3(0.1f, 0.0f, 0.0f);
        return v;
    }());
    std::vector<float32> nearWeights;
    ASSERT_TRUE(ComputeMeshProportionalWeights(
        nearMesh, {0}, 1.0f, ProportionalFalloff::Linear, nearWeights, true));
    EXPECT_NEAR(nearWeights[1], 0.9f, 1e-5f);

    // Viewport integration + config persistence of Connected Only.
    auto obj = std::make_shared<GameObject>("ConnectedProportionalObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(loose));
    ViewportPanel vp("connected-proportional");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.SetProportionalEditingEnabled(true);
    vp.SetProportionalRadius(1.0f);
    vp.SetProportionalFalloff(ProportionalFalloff::Linear);
    vp.SetProportionalConnectedOnly(true);
    EXPECT_TRUE(vp.IsProportionalConnectedOnly());
    ASSERT_TRUE(vp.MoveSelectedMeshElement(Vec3(1.0f, 0.0f, 0.0f)));
    const auto& moved = mc->GetMesh()->GetVertices();
    EXPECT_FLOAT_EQ(moved[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(moved[3].position.x, 0.05f);
    const ViewportConfig captured = vp.CaptureConfig();
    EXPECT_TRUE(captured.ProportionalConnectedOnly);
    ViewportPanel restored("connected-proportional-restored");
    ASSERT_TRUE(restored.ApplyConfig(captured));
    EXPECT_TRUE(restored.IsProportionalConnectedOnly());
    EXPECT_TRUE(restored.IsProportionalEditingEnabled());
}

TEST(ViewportPanelMeshEdit, MeshProportionalEditingAndPokeSolidifyWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("ProportionalObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() {
        mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    };
    reset();
    ViewportPanel vp("proportional-mesh-edit");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.SetProportionalEditingEnabled(true);
    vp.SetProportionalRadius(2.0f);
    vp.SetProportionalFalloff(ProportionalFalloff::Linear);
    ASSERT_TRUE(vp.MoveSelectedMeshElement(Vec3(0.0f, 0.0f, 1.0f)));
    const auto& moved = mc->GetMesh()->GetVertices();
    EXPECT_FLOAT_EQ(moved[0].position.z, 1.0f);
    EXPECT_NEAR(moved[1].position.z, 0.5f, 1e-4f);
    EXPECT_NEAR(moved[3].position.z, 0.5f, 1e-4f);
    EXPECT_NEAR(moved[2].position.z, 1.0f - 1.41421356f / 2.0f, 1e-4f);

    reset();
    vp.SetProportionalEditingEnabled(false);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.PokeSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 12u);

    reset();
    ASSERT_TRUE(vp.SolidifySelectedMesh(0.1f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);

    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ASSERT_TRUE(vp.ClipSelectedMeshByPlane(Vec3(0.5f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f), true,
                                           true));
    EXPECT_TRUE(FindMeshBoundaryLoops(*mc->GetMesh()).empty());
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        EXPECT_GE(v.position.x, 0.5f - 1e-4f);
}

TEST(EditorMeshTopologyOps, PivotTransformsAndToSphere) {
    using namespace Engine;
    auto transformPoint = [](const Mat4& m, const Vec3& p) {
        return Vec3(m.data[0] * p.x + m.data[4] * p.y + m.data[8] * p.z +
                        m.data[12],
                    m.data[1] * p.x + m.data[5] * p.y + m.data[9] * p.z +
                        m.data[13],
                    m.data[2] * p.x + m.data[6] * p.y + m.data[10] * p.z +
                        m.data[14]);
    };
    Mat4 rotation;
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0.5f, 0.0f, 0.0f), 2, 90.0f,
                                       rotation));
    const Vec3 rz = transformPoint(rotation, Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(rz.x, 0.5f, 1e-5f);
    EXPECT_NEAR(rz.y, 0.5f, 1e-5f);
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0, 0, 0), 0, 90.0f, rotation));
    const Vec3 rx = transformPoint(rotation, Vec3(0.0f, 1.0f, 0.0f));
    EXPECT_NEAR(rx.y, 0.0f, 1e-5f);
    EXPECT_NEAR(rx.z, 1.0f, 1e-5f);
    ASSERT_TRUE(MakeRotationAroundAxis(Vec3(0, 0, 0), 1, 90.0f, rotation));
    const Vec3 ry = transformPoint(rotation, Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(ry.x, 0.0f, 1e-5f);
    EXPECT_NEAR(ry.z, -1.0f, 1e-5f);
    EXPECT_FALSE(MakeRotationAroundAxis(Vec3(0, 0, 0), 3, 90.0f, rotation));

    Mat4 scale;
    ASSERT_TRUE(MakeScaleAboutAxis(Vec3(1.0f, 0.0f, 0.0f), 2.0f, 0, scale));
    const Vec3 sx = transformPoint(scale, Vec3(2.0f, 1.0f, 0.0f));
    EXPECT_NEAR(sx.x, 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(sx.y, 1.0f);
    EXPECT_FALSE(MakeScaleAboutAxis(Vec3(0, 0, 0), 0.0f, 0, scale));
    EXPECT_FALSE(MakeScaleAboutAxis(Vec3(0, 0, 0), 1.0f, 3, scale));

    Mesh sphere = MakeUnitOpenQuad();
    ASSERT_TRUE(ToSphereMeshVertices(sphere, {0, 1, 2, 3}, 1.0f));
    Vec3 center(0, 0, 0);
    for (const Vertex3D& v : sphere.GetVertices()) {
        center.x += v.position.x;
        center.y += v.position.y;
        center.z += v.position.z;
    }
    center.x *= 0.25f;
    center.y *= 0.25f;
    center.z *= 0.25f;
    float maxRadius = 0.0f;
    for (const Vertex3D& v : sphere.GetVertices())
        maxRadius = (std::max)(maxRadius, Vec3::Length(v.position - center));
    for (const Vertex3D& v : sphere.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - center), maxRadius, 1e-5f);
    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(ToSphereMeshVertices(unchanged, {0, 1, 2, 3}, 0.0f));
    EXPECT_FALSE(ToSphereMeshVertices(unchanged, {0, 1, 2, 3}, 1.5f));
    EXPECT_FLOAT_EQ(unchanged.GetVertices()[1].position.x, 1.0f);
}

TEST(ViewportPanelMeshEdit, PivotAwareMeshTransformsAndSnap) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("PivotObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() { mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad())); };
    reset();
    ViewportPanel vp("pivot-mesh-edit");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetPivotMode(ViewportPanel::PivotMode::Median);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    ASSERT_TRUE(vp.RotateSelectedMeshElement(90.0f, 2));
    const auto& rotated = mc->GetMesh()->GetVertices();
    EXPECT_NEAR(rotated[0].position.x, 1.0f, 1e-4f);
    EXPECT_NEAR(rotated[0].position.y, 0.0f, 1e-4f);
    EXPECT_NEAR(rotated[2].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(rotated[2].position.y, 1.0f, 1e-4f);
    EXPECT_FALSE(vp.RotateSelectedMeshElement(90.0f, 3));

    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.SetPivotMode(ViewportPanel::PivotMode::Cursor);
    vp.SetCursorPosition(Vec3(0.0f, 0.0f, 0.0f));
    ASSERT_TRUE(vp.RotateSelectedMeshElement(90.0f, 2));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.y, 1.0f, 1e-4f);
    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    ASSERT_TRUE(vp.ScaleSelectedMeshElement(2.0f, -1));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[1].position.x, 2.0f, 1e-4f);
    EXPECT_FALSE(vp.ScaleSelectedMeshElement(0.0f, -1));

    reset();
    vp.SetPivotMode(ViewportPanel::PivotMode::Median);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.SetCursorPosition(Vec3(0.0f, 0.0f, 3.0f));
    ASSERT_TRUE(vp.SnapSelectedMeshVerticesToCursor());
    const auto& snapped = mc->GetMesh()->GetVertices();
    EXPECT_NEAR((snapped[0].position.x + snapped[1].position.x) * 0.5f,
                0.0f, 1e-4f);
    EXPECT_NEAR((snapped[0].position.y + snapped[1].position.y) * 0.5f,
                0.0f, 1e-4f);
    EXPECT_NEAR((snapped[0].position.z + snapped[1].position.z) * 0.5f,
                3.0f, 1e-4f);

    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 3, 0, 0.0f});
    ASSERT_TRUE(vp.ToSphereSelectedMeshVertices(1.0f));
    Vec3 center(0.5f, 0.5f, 0.0f);
    float maxRadius = 0.0f;
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        maxRadius = (std::max)(maxRadius,
                               Vec3::Length(v.position - center));
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - center), maxRadius, 1e-4f);
}

TEST(EditorMeshModifierSerialization, EvaluatesRoundTripsAndRejectsInvalid) {
    using namespace Engine;
    const Mesh source = MakeUnitOpenQuad();
    std::vector<MeshModifier> stack;
    stack.push_back({MeshModifierType::Mirror, 0.001f, true, 1, 1u, 1u});
    stack.push_back({MeshModifierType::Array, 1.5f, true, 2, 4u, 1u});
    stack.push_back({MeshModifierType::Bevel, 0.1f, true, 0, 1u, 2u});
    stack.push_back({MeshModifierType::Smooth, 0.5f, true, 0, 1u, 2u});
    stack.push_back({MeshModifierType::Inflate, -0.05f, true});
    stack.push_back({MeshModifierType::FillHoles, 0.0f, true});
    stack.push_back({MeshModifierType::Poke, 0.0f, true});
    stack.push_back({MeshModifierType::Solidify, 0.2f, true});
    stack.push_back({MeshModifierType::Subdivide, 0.0f, true});
    stack.push_back({MeshModifierType::WeldByDistance, 0.01f, true});
    stack.push_back({MeshModifierType::FlipFaces, 0.0f, true});
    stack.push_back({MeshModifierType::BoxProjectUvs, 1.0f, true});
    ASSERT_TRUE(ValidateMeshModifierStack(stack));

    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(stack, json));
    EXPECT_EQ(json["version"].get<int>(), 1);
    ASSERT_EQ(json["modifiers"].size(), stack.size());
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Mirror");
    EXPECT_EQ(json["modifiers"][1]["count"].get<uint32>(), 4u);
    EXPECT_EQ(json["modifiers"][2]["segments"].get<uint32>(), 2u);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), stack.size());
    for (size_t i = 0; i < stack.size(); ++i) {
        EXPECT_EQ(loaded[i].type, stack[i].type);
        EXPECT_EQ(loaded[i].enabled, stack[i].enabled);
        EXPECT_FLOAT_EQ(loaded[i].amount, stack[i].amount);
        EXPECT_EQ(loaded[i].axis, stack[i].axis);
        EXPECT_EQ(loaded[i].count, stack[i].count);
        EXPECT_EQ(loaded[i].segments, stack[i].segments);
    }
    const std::string path = "mesh_modifiers_roundtrip.json";
    ASSERT_TRUE(SaveMeshModifierStackToFile(stack, path));
    std::vector<MeshModifier> fileLoaded;
    ASSERT_TRUE(LoadMeshModifierStackFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.size(), stack.size());
    std::filesystem::remove(path);

    const std::vector<MeshModifier> before = loaded;
    nlohmann::json badVersion = json;
    badVersion["version"] = 2;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badVersion, loaded));
    EXPECT_EQ(loaded.size(), before.size());
    nlohmann::json badType = json;
    badType["modifiers"][0]["type"] = "Unknown";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badType, loaded));
    nlohmann::json badAmount = json;
    badAmount["modifiers"][0]["amount"] = "nope";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badAmount, loaded));
    nlohmann::json badRange = json;
    badRange["modifiers"][2]["amount"] = 1.5f;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badRange, loaded));
    nlohmann::json badAxis = json;
    badAxis["modifiers"][0]["axis"] = 3;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badAxis, loaded));
    nlohmann::json badSegments = json;
    badSegments["modifiers"][2]["segments"] = 17;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badSegments, loaded));
    EXPECT_FALSE(SerializeMeshModifierStackToJson(
        std::vector<MeshModifier>{
            {MeshModifierType::Solidify, 0.0f, true}},
        badVersion));

    Mesh preview;
    std::vector<MeshModifier> pokeStack{
        {MeshModifierType::Poke, 0.0f, true}};
    ASSERT_TRUE(EvaluateMeshModifierStack(source, pokeStack, preview));
    EXPECT_EQ(source.GetIndexCount(), 6u);
    EXPECT_EQ(preview.GetIndexCount(), 18u);
    Mesh untouched;
    untouched.SetVertices(source.GetVertices());
    untouched.SetIndices(source.GetIndices());
    const Mesh sentinel = untouched;
    std::vector<MeshModifier> failing{
        {MeshModifierType::Poke, 0.0f, true},
        {MeshModifierType::Solidify, 0.0f, true}};
    EXPECT_FALSE(EvaluateMeshModifierStack(source, failing, untouched));
    EXPECT_EQ(untouched.GetIndexCount(), sentinel.GetIndexCount());
    EXPECT_EQ(untouched.GetVertexCount(), sentinel.GetVertexCount());

    MeshModifierStack editable;
    ASSERT_TRUE(editable.Add({MeshModifierType::Subdivide, 0.0f, true}));
    EXPECT_FALSE(editable.SetType(0, static_cast<MeshModifierType>(99)));
    EXPECT_TRUE(editable.SetType(0, MeshModifierType::Poke));
    EXPECT_EQ(editable.modifiers[0].type, MeshModifierType::Poke);
    editable.Clear();
    EXPECT_TRUE(editable.Empty());
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Solidify, 0.0f, true}));
}

TEST(ViewportPanelMeshEdit, ModifierStackSaveLoadAndFailurePreserve) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("StackObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("modifier-stack-save");
    vp.SetSelectedObject(obj);
    MeshModifierStack* stack = vp.SelectedModifierStack();
    ASSERT_NE(stack, nullptr);
    ASSERT_TRUE(stack->Add({MeshModifierType::Poke, 0.0f, true}));
    ASSERT_TRUE(stack->Add({MeshModifierType::Solidify, 0.1f, true}));
    const std::string path = "viewport_modifier_stack.json";
    ASSERT_TRUE(vp.SaveSelectedModifierStackToFile(path));
    stack->Clear();
    ASSERT_TRUE(vp.LoadSelectedModifierStackFromFile(path));
    ASSERT_EQ(stack->Size(), 2u);
    EXPECT_EQ(stack->modifiers[0].type, MeshModifierType::Poke);
    EXPECT_FLOAT_EQ(stack->modifiers[1].amount, 0.1f);
    const size_t before = stack->Size();
    EXPECT_FALSE(vp.LoadSelectedModifierStackFromFile("missing_stack.json"));
    EXPECT_EQ(stack->Size(), before);
    std::filesystem::remove(path);
}

TEST(EditorMeshBoxSelect, SelectsSubElementsInScreenRect) {
    using namespace Engine;
    const Mesh quad = MakeUnitOpenQuad();
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Vertex, ids));
    ASSERT_EQ(ids.size(), 1u);
    EXPECT_EQ(ids[0], 0u);
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 0.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Vertex, ids));
    EXPECT_EQ(ids.size(), 1u);

    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 70.0f, 45.0f, 80.0f,
        55.0f, SelectionMode::Edge, ids));
    ASSERT_FALSE(ids.empty());
    EXPECT_EQ(ids[0], 0u);
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f,
        60.0f, SelectionMode::Face, ids));
    EXPECT_EQ(ids.size(), 2u);

    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids.size(), 6u);
    ASSERT_TRUE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Face, ids, true));
    EXPECT_EQ(ids.size(), 2u);
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 0.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Face, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, nanMatrix, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenRect(
        quad, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f,
        100.0f, SelectionMode::Object, ids));
}

TEST(ViewportPanelMeshEdit, BoxSelectIntegratesWithSubElements) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("BoxSelectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("box-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    const Mat4 viewProjection;
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 40.0f, 40.0f, 60.0f, 60.0f));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 90.0f, 0.0f, 100.0f, 10.0f, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 0.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenRect(
        viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 100.0f, 100.0f, false,
        true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
}

TEST(EditorMeshCircleSelect, SelectsSubElementsInScreenCircle) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(0.4f, 0, 0);
    vertices[2].position = Vec3(0, 0.4f, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const Mesh mesh(vertices, {0, 1, 2});
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));

    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Face, ids, true));
    ASSERT_TRUE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f,
        SelectionMode::Face, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));

    ids = {99u};
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 0.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f,
        std::numeric_limits<float>::quiet_NaN(), SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f,
        std::numeric_limits<float>::quiet_NaN(), 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 0.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, nanMatrix, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 0.0f, 0.0f, 1.0f,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenCircle(
        mesh, world, viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f,
        SelectionMode::Object, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("CircleSelectObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("circle-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 21.0f, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 0.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenCircle(
        viewProjection, 100.0f, 100.0f, 50.0f, 50.0f, 10.0f, false, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
}

TEST(EditorMeshOrigin, BoundsShiftAndViewportOriginCommands) {
    using namespace Engine;
    Mesh mesh = MakeUnitOpenQuad();
    mesh.SetVertexFlags({1, 2, 3, 4});
    Vec3 center;
    ASSERT_TRUE(ComputeMeshBoundsCenter(mesh, center));
    EXPECT_NEAR(center.x, 0.5f, 1e-5f);
    EXPECT_NEAR(center.y, 0.5f, 1e-5f);
    EXPECT_NEAR(center.z, 0.0f, 1e-5f);
    Mesh shifted = mesh;
    ASSERT_TRUE(ShiftMeshToLocalOrigin(shifted, center));
    Vec3 shiftedCenter;
    ASSERT_TRUE(ComputeMeshBoundsCenter(shifted, shiftedCenter));
    EXPECT_NEAR(shiftedCenter.x, 0.0f, 1e-5f);
    EXPECT_NEAR(shiftedCenter.y, 0.0f, 1e-5f);
    EXPECT_NEAR(shifted.GetVertices()[0].position.x, -0.5f, 1e-5f);
    EXPECT_EQ(shifted.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3, 4}));
    EXPECT_TRUE(ValidateMeshIndices(shifted));

    Vec3 sentinel(9, 9, 9);
    Mesh empty;
    EXPECT_FALSE(ComputeMeshBoundsCenter(empty, sentinel));
    EXPECT_FLOAT_EQ(sentinel.x, 9.0f);
    Mesh invalid(mesh.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(ComputeMeshBoundsCenter(invalid, sentinel));
    EXPECT_FLOAT_EQ(sentinel.x, 9.0f);
    Mesh rejected = mesh;
    EXPECT_FALSE(ShiftMeshToLocalOrigin(
        rejected, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    Mesh invalidShift = invalid;
    EXPECT_FALSE(ShiftMeshToLocalOrigin(invalidShift, center));
    EXPECT_EQ(rejected.GetVertices()[0].position.x, 0.0f);

    Mat4 localWithTranslation;
    localWithTranslation.data[12] = 5.0f;
    Vec3 shift;
    ASSERT_TRUE(ComputeMeshOriginLocalShift(localWithTranslation,
                                            Vec3(1, 2, 3), shift));
    EXPECT_NEAR(shift.x, 1.0f, 1e-5f);
    EXPECT_NEAR(shift.y, 2.0f, 1e-5f);
    EXPECT_NEAR(shift.z, 3.0f, 1e-5f);
    Mat4 nanMatrix = localWithTranslation;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ComputeMeshOriginLocalShift(nanMatrix, Vec3(1, 2, 3), shift));
    EXPECT_NEAR(shift.x, 1.0f, 1e-5f);

    auto obj = std::make_shared<GameObject>("OriginObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(1, 2, 3);
    obj->GetTransform().SetScale(Vec3(2, 1, 1));
    const float sinHalf = std::sin(3.14159265358979323846f * 0.25f);
    const float cosHalf = std::cos(3.14159265358979323846f * 0.25f);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, sinHalf, cosHalf));
    auto captureWorld = [&]() {
        std::vector<Vec3> world;
        for (const Vertex3D& v : mc->GetMesh()->GetVertices())
            world.push_back(obj->GetTransform().LocalToWorld(v.position));
        return world;
    };
    const std::vector<Vec3> beforeGeometry = captureWorld();
    ViewportPanel vp("mesh-origin");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.CanSetSelectedMeshOrigin());
    ASSERT_TRUE(vp.SetSelectedMeshOriginToGeometry());
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    ASSERT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.x, -0.5f, 1e-5f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[0].position.y, -0.5f, 1e-5f);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3, 4}));
    const std::vector<Vec3> afterGeometry = captureWorld();
    for (size_t i = 0; i < beforeGeometry.size(); ++i) {
        EXPECT_NEAR(afterGeometry[i].x, beforeGeometry[i].x, 1e-4f);
        EXPECT_NEAR(afterGeometry[i].y, beforeGeometry[i].y, 1e-4f);
        EXPECT_NEAR(afterGeometry[i].z, beforeGeometry[i].z, 1e-4f);
    }

    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(1, 2, 3);
    const std::vector<Vec3> beforeCursor = captureWorld();
    vp.SetCursorPosition(Vec3(2, 2, 3));
    ASSERT_TRUE(vp.SetSelectedMeshOriginToCursor());
    const Vec3 originWorld =
        obj->GetTransform().LocalToWorld(Vec3(0, 0, 0));
    EXPECT_NEAR(originWorld.x, 2.0f, 1e-4f);
    EXPECT_NEAR(originWorld.y, 2.0f, 1e-4f);
    EXPECT_NEAR(originWorld.z, 3.0f, 1e-4f);
    const std::vector<Vec3> afterCursor = captureWorld();
    for (size_t i = 0; i < beforeCursor.size(); ++i) {
        EXPECT_NEAR(afterCursor[i].x, beforeCursor[i].x, 1e-4f);
        EXPECT_NEAR(afterCursor[i].y, beforeCursor[i].y, 1e-4f);
        EXPECT_NEAR(afterCursor[i].z, beforeCursor[i].z, 1e-4f);
    }

    ViewportPanel emptyVp("mesh-origin-empty");
    EXPECT_FALSE(emptyVp.CanSetSelectedMeshOrigin());
    EXPECT_FALSE(emptyVp.SetSelectedMeshOriginToGeometry());
    EXPECT_FALSE(emptyVp.SetSelectedMeshOriginToCursor());
    auto noMesh = std::make_shared<GameObject>("OriginNoMesh");
    emptyVp.SetSelectedObject(noMesh);
    EXPECT_FALSE(emptyVp.CanSetSelectedMeshOrigin());
}

TEST(EditorMeshOrigin, BakeTransformAndResetObjectTransform) {
    using namespace Engine;
    Mat4 identity;
    EXPECT_TRUE(IsIdentityMat4(identity));
    Mat4 translated;
    translated.data[12] = 2.0f;
    EXPECT_FALSE(IsIdentityMat4(translated));
    Mat4 nearly = identity;
    nearly.data[12] = 1e-9f;
    EXPECT_TRUE(IsIdentityMat4(nearly, 1e-6f));
    Mat4 nanMatrix = identity;
    nanMatrix.data[5] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsIdentityMat4(nanMatrix));

    Mesh quad = MakeUnitOpenQuad();
    quad.SetVertexFlags({1, 2, 3, 4});
    Mesh baked = quad;
    Mat4 scale;
    scale.data[0] = 2.0f;
    ASSERT_TRUE(BakeTransformIntoMesh(baked, scale));
    EXPECT_NEAR(baked.GetVertices()[1].position.x, 2.0f, 1e-5f);
    EXPECT_EQ(baked.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3, 4}));
    EXPECT_EQ(baked.GetIndexCount(), 6u);
    Mat4 singular;
    singular.data[0] = 0.0f;
    singular.data[5] = 0.0f;
    singular.data[10] = 0.0f;
    Mesh rejected = quad;
    EXPECT_FALSE(BakeTransformIntoMesh(rejected, singular));
    Mesh empty;
    EXPECT_FALSE(BakeTransformIntoMesh(empty, identity));
    EXPECT_EQ(rejected.GetVertices()[0].position.x, 0.0f);

    auto obj = std::make_shared<GameObject>("BakeObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    mc->SetMesh(std::make_shared<Mesh>(source));
    obj->GetTransform().SetPosition(2, 3, 4);
    obj->GetTransform().SetScale(Vec3(2, 1, 1));
    const float sinHalf = std::sin(3.14159265358979323846f * 0.25f);
    const float cosHalf = std::cos(3.14159265358979323846f * 0.25f);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, sinHalf, cosHalf));
    auto captureWorld = [&]() {
        std::vector<Vec3> world;
        for (const Vertex3D& v : mc->GetMesh()->GetVertices())
            world.push_back(obj->GetTransform().LocalToWorld(v.position));
        return world;
    };
    const std::vector<Vec3> beforeBake = captureWorld();
    ViewportPanel vp("bake-transform");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.CanApplySelectedMeshTransform());
    ASSERT_TRUE(vp.ApplySelectedMeshTransform());
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-6f);
    EXPECT_NEAR(obj->GetTransform().GetScale().x, 1.0f, 1e-6f);
    EXPECT_EQ(obj->GetTransform().GetRotationQuat(),
              Quat(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    ASSERT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3, 4}));
    const std::vector<Vec3> afterBake = captureWorld();
    for (size_t i = 0; i < beforeBake.size(); ++i) {
        EXPECT_NEAR(afterBake[i].x, beforeBake[i].x, 1e-4f);
        EXPECT_NEAR(afterBake[i].y, beforeBake[i].y, 1e-4f);
        EXPECT_NEAR(afterBake[i].z, beforeBake[i].z, 1e-4f);
    }
    EXPECT_FALSE(vp.CanApplySelectedMeshTransform());
    EXPECT_FALSE(vp.ApplySelectedMeshTransform());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);

    Mesh normalsSource = MakeUnitOpenQuad();
    {
        std::vector<Vertex3D> normalVerts = normalsSource.GetVertices();
        for (Vertex3D& v : normalVerts) v.normal = Vec3(0, 1, 0);
        normalsSource.SetVertices(normalVerts);
    }
    mc->SetMesh(std::make_shared<Mesh>(normalsSource));
    obj->GetTransform().SetPosition(0, 0, 0);
    obj->GetTransform().SetRotationQuat(Quat(0, 0, 0, 1));
    obj->GetTransform().SetScale(Vec3(2, 1, 2));
    ASSERT_TRUE(vp.ApplySelectedMeshTransform());
    const Vec3 bakedNormal = mc->GetMesh()->GetVertices()[0].normal;
    EXPECT_NEAR(Vec3::Length(bakedNormal), 1.0f, 1e-4f);
    // Y-normal is invariant under the X/Z scale: inverse-transpose of
    // diag(2,1,2) maps (0,1,0) to itself (normalized).
    EXPECT_NEAR(bakedNormal.x, 0.0f, 1e-4f);
    EXPECT_NEAR(bakedNormal.y, 1.0f, 1e-4f);
    EXPECT_NEAR(bakedNormal.z, 0.0f, 1e-4f);

    obj->GetTransform().SetPosition(1, 2, 3);
    ASSERT_TRUE(vp.ResetSelectedObjectTransform());
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-6f);
    EXPECT_EQ(obj->GetTransform().GetRotationQuat(),
              Quat(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_NEAR(obj->GetTransform().GetScale().x, 1.0f, 1e-6f);
    EXPECT_FALSE(vp.ResetSelectedObjectTransform());
    ViewportPanel emptyVp("bake-empty");
    EXPECT_FALSE(emptyVp.ApplySelectedMeshTransform());
    EXPECT_FALSE(emptyVp.ResetSelectedObjectTransform());
    auto noMesh = std::make_shared<GameObject>("BakeNoMesh");
    emptyVp.SetSelectedObject(noMesh);
    EXPECT_FALSE(emptyVp.CanApplySelectedMeshTransform());
    EXPECT_FALSE(emptyVp.ResetSelectedObjectTransform());
}

TEST(EditorMeshLassoSelect, SelectsSubElementsInScreenLasso) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(0.4f, 0, 0);
    vertices[2].position = Vec3(0, 0.4f, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const Mesh mesh(vertices, {0, 1, 2});
    const Mat4 world;
    const Mat4 viewProjection;
    std::vector<uint32> ids;
    // Left-half square lasso (screen coords: (10,10)-(60,10)-(60,90)-(10,90)).
    const std::vector<Vec2> leftLasso{
        Vec2(10, 10), Vec2(60, 10), Vec2(60, 90), Vec2(10, 90)};

    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Vertex, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, leftLasso,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));

    // Big lasso containing everything selects all vertices and edges
    // fully-inside.
    const std::vector<Vec2> bigLasso{
        Vec2(0, 0), Vec2(100, 0), Vec2(100, 100), Vec2(0, 100)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, bigLasso,
        SelectionMode::Edge, ids, true));
    EXPECT_EQ(ids, (std::vector<uint32>{0u, 1u, 2u}));
    // Tiny lasso crossing the bottom edge without containing endpoints.
    const std::vector<Vec2> crossLasso{
        Vec2(55, 46), Vec2(65, 46), Vec2(65, 54), Vec2(55, 54)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, crossLasso,
        SelectionMode::Edge, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    // Lasso inside the triangle still selects the touching face.
    const std::vector<Vec2> insideLasso{
        Vec2(50, 50), Vec2(55, 50), Vec2(52, 55)};
    ASSERT_TRUE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, insideLasso,
        SelectionMode::Face, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{0u}));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, insideLasso,
        SelectionMode::Face, ids, true));

    ids = {99u};
    const std::vector<Vec2> shortLasso{Vec2(0, 0), Vec2(10, 10)};
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, shortLasso,
        SelectionMode::Vertex, ids));
    std::vector<Vec2> nanLasso = bigLasso;
    nanLasso[1].y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, nanLasso,
        SelectionMode::Vertex, ids));
    Mat4 nanMatrix = viewProjection;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, nanMatrix, 100.0f, 100.0f, bigLasso,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 0.0f, 100.0f, bigLasso,
        SelectionMode::Vertex, ids));
    EXPECT_FALSE(SelectMeshSubElementsInScreenLasso(
        mesh, world, viewProjection, 100.0f, 100.0f, bigLasso,
        SelectionMode::Object, ids));
    EXPECT_EQ(ids, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("LassoObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("lasso-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, leftLasso));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 0u);
    EXPECT_EQ(vp.GetSelectedSubElements()[1].index, 2u);
    ASSERT_TRUE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso, true));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, shortLasso));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 3u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso));
    auto noMesh = std::make_shared<GameObject>("LassoNoMesh");
    vp.SetSelectedObject(noMesh);
    vp.SetSelectionMode(SelectionMode::Vertex);
    EXPECT_FALSE(vp.SelectMeshSubElementsInScreenLasso(
        viewProjection, 100.0f, 100.0f, bigLasso));
}

TEST(EditorMeshSnap, RaycastClosestPointAndVertexSnap) {
    using namespace Engine;
    const Mesh quad = MakeUnitOpenQuad();
    const Mat4 world;
    MeshSnapHit hit;
    ASSERT_TRUE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                            Vec3(0.0f, 0.0f, -2.0f), hit));
    EXPECT_TRUE(hit.valid);
    EXPECT_NEAR(hit.point.x, 0.75f, 1e-5f);
    EXPECT_NEAR(hit.point.y, 0.25f, 1e-5f);
    EXPECT_NEAR(hit.point.z, 0.0f, 1e-5f);
    EXPECT_NEAR(hit.normal.z, 1.0f, 1e-5f);
    EXPECT_EQ(hit.faceIndex, 0u);
    EXPECT_NEAR(hit.distance, 1.0f, 1e-5f);
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(2.0f, 0.5f, 1.0f),
                             Vec3(0, 0, -1), hit));
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                             Vec3(0, 0, -1), hit, 0.5f));
    EXPECT_FALSE(RaycastMesh(quad, world, Vec3(0.75f, 0.25f, 1.0f),
                             Vec3(0, 0, 0), hit));
    Mat4 translate;
    translate.data[12] = 10.0f;
    ASSERT_TRUE(RaycastMesh(quad, translate, Vec3(10.75f, 0.25f, 1.0f),
                            Vec3(0, 0, -1), hit));
    EXPECT_NEAR(hit.point.x, 10.75f, 1e-5f);

    ASSERT_TRUE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                   5.0f, hit));
    EXPECT_NEAR(hit.point.x, 0.25f, 1e-5f);
    EXPECT_NEAR(hit.point.y, 0.75f, 1e-5f);
    EXPECT_NEAR(hit.point.z, 0.0f, 1e-5f);
    EXPECT_NEAR(hit.distance, 2.0f, 1e-5f);
    EXPECT_NEAR(hit.normal.z, 1.0f, 1e-5f);
    EXPECT_FALSE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                    1.0f, hit));
    EXPECT_FALSE(ClosestPointOnMesh(quad, world, Vec3(0.25f, 0.75f, 2.0f),
                                    -1.0f, hit));

    Vec3 snapped(0, 0, 0);
    uint32 vertexIndex = 99;
    ASSERT_TRUE(SnapToNearestMeshVertex(quad, world, Vec3(0.02f, 0.03f, 0.0f),
                                        0.2f, snapped, vertexIndex));
    EXPECT_EQ(vertexIndex, 0u);
    EXPECT_NEAR(snapped.x, 0.0f, 1e-5f);
    ASSERT_TRUE(SnapToNearestMeshVertex(quad, world,
                                        Vec3(0.98f, 0.98f, 0.0f), 0.2f,
                                        snapped, vertexIndex));
    EXPECT_EQ(vertexIndex, 2u);
    EXPECT_NEAR(snapped.x, 1.0f, 1e-5f);
    EXPECT_FALSE(SnapToNearestMeshVertex(quad, world, Vec3(5.0f, 5.0f, 0.0f),
                                         0.2f, snapped, vertexIndex));
}

TEST(ViewportPanelMeshEdit, CursorSurfaceAndVertexSnapping) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("SnapObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("mesh-snap");
    vp.SetSelectedObject(obj);
    vp.SetCursorPosition(Vec3(0, 0, 5));
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshSurface(
        Vec3(0.75f, 0.25f, 1.0f), Vec3(0, 0, -1)));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.75f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.25f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-5f);
    const Vec3 before = vp.GetCursorPosition();
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshSurface(
        Vec3(2.0f, 0.5f, 1.0f), Vec3(0, 0, -1)));
    EXPECT_NEAR(vp.GetCursorPosition().x, before.x, 1e-5f);
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshClosestPoint(
        Vec3(0.25f, 0.75f, 2.0f), 5.0f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.25f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.75f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-5f);
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshVertex(Vec3(0.02f, 0.03f, 0.0f),
                                                  0.2f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.0f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.0f, 1e-5f);
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshVertex(Vec3(5.0f, 5.0f, 0.0f),
                                                   0.2f));
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshSurfaceAt(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
}

TEST(EditorMeshSnap, ClosestPointOnMeshEdgeAndViewportCursor) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    const Mat4 identity;
    Vec3 point(9.0f, 9.0f, 9.0f);
    uint32 face = 99u;
    uint32 edge = 99u;
    ASSERT_TRUE(ClosestPointOnMeshEdge(
        quad, identity, Vec3(0.25f, -0.2f, 0.0f), 1.0f, point, &face, &edge));
    EXPECT_NEAR(point.x, 0.25f, 1e-5f);
    EXPECT_NEAR(point.y, 0.0f, 1e-5f);
    EXPECT_NEAR(point.z, 0.0f, 1e-5f);
    EXPECT_EQ(face, 0u);
    EXPECT_EQ(edge, 0u);
    ASSERT_TRUE(ClosestPointOnMeshEdge(
        quad, identity, Vec3(1.2f, 0.5f, 0.0f), 1.0f, point, &face, &edge));
    EXPECT_NEAR(point.x, 1.0f, 1e-5f);
    EXPECT_NEAR(point.y, 0.5f, 1e-5f);
    EXPECT_EQ(face, 0u);
    EXPECT_EQ(edge, 1u);

    // World transform is applied before measuring (scale X2 + translate X5).
    Mat4 world;
    world.data[0] = 2.0f;
    world.data[12] = 5.0f;
    ASSERT_TRUE(ClosestPointOnMeshEdge(
        quad, world, Vec3(5.5f, -0.2f, 0.0f), 1.0f, point));
    EXPECT_NEAR(point.x, 5.5f, 1e-5f);
    EXPECT_NEAR(point.y, 0.0f, 1e-5f);
    EXPECT_NEAR(point.z, 0.0f, 1e-5f);

    // Miss/out-of-range and invalid inputs fail closed without outputs.
    point = Vec3(9.0f, 9.0f, 9.0f);
    face = 77u;
    edge = 88u;
    EXPECT_FALSE(ClosestPointOnMeshEdge(
        quad, identity, Vec3(0.5f, 0.5f, 5.0f), 0.5f, point, &face, &edge));
    EXPECT_EQ(point, Vec3(9.0f, 9.0f, 9.0f));
    EXPECT_EQ(face, 77u);
    EXPECT_EQ(edge, 88u);
    Mat4 nanMatrix = identity;
    nanMatrix.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ClosestPointOnMeshEdge(
        quad, nanMatrix, Vec3(0.0f, 0.0f, 0.0f), 1.0f, point));
    EXPECT_FALSE(ClosestPointOnMeshEdge(
        quad, identity, Vec3(std::numeric_limits<float>::infinity(), 0, 0),
        1.0f, point));
    EXPECT_FALSE(ClosestPointOnMeshEdge(
        quad, identity, Vec3(0.0f, 0.0f, 0.0f), -1.0f, point));
    Mesh invalid(quad.GetVertices(), std::vector<uint32>{0, 1, 9});
    EXPECT_FALSE(ClosestPointOnMeshEdge(
        invalid, identity, Vec3(0.0f, 0.0f, 0.0f), 1.0f, point));
    EXPECT_EQ(point, Vec3(9.0f, 9.0f, 9.0f));

    auto obj = std::make_shared<GameObject>("EdgeSnapObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("edge-snap");
    vp.SetSelectedObject(obj);
    vp.SetCursorPosition(Vec3(0.0f, 0.0f, 5.0f));
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshEdge(
        Vec3(0.25f, -0.2f, 0.0f), 1.0f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 0.25f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.0f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().z, 0.0f, 1e-5f);
    ASSERT_TRUE(vp.SnapCursorToSelectedMeshEdge(
        Vec3(1.2f, 0.5f, 0.0f), 1.0f));
    EXPECT_NEAR(vp.GetCursorPosition().x, 1.0f, 1e-5f);
    EXPECT_NEAR(vp.GetCursorPosition().y, 0.5f, 1e-5f);
    const Vec3 beforeMiss = vp.GetCursorPosition();
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshEdge(
        Vec3(0.5f, 0.5f, 5.0f), 0.5f));
    EXPECT_EQ(vp.GetCursorPosition(), beforeMiss);
    EXPECT_FALSE(vp.SnapCursorToSelectedMeshEdge(
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f), 1.0f));
}

TEST(EditorMeshCleanup, RemovesDegenerateDuplicateLooseAndWelds) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    vertices[3].position = Vec3(1, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    Mesh mesh(vertices, {0, 1, 2, 0, 1, 2, 0, 0, 1, 1, 2, 3});
    MeshCleanupOptions options;
    options.weldByDistance = false;
    MeshCleanupReport report;
    ASSERT_TRUE(CleanupMesh(mesh, options, &report));
    EXPECT_EQ(report.facesBefore, 4u);
    EXPECT_EQ(report.facesAfter, 2u);
    EXPECT_EQ(report.removedDegenerateFaces, 1u);
    EXPECT_EQ(report.removedDuplicateFaces, 1u);
    EXPECT_EQ(mesh.GetVertexCount(), 4u);
    EXPECT_EQ(mesh.GetIndexCount(), 6u);
    EXPECT_FALSE(RemoveDuplicateMeshFaces(mesh));
    EXPECT_FALSE(RemoveDegenerateMeshFaces(mesh));

    Mesh duplicate(mesh);
    duplicate.SetIndices({0, 1, 2, 0, 2, 1, 1, 2, 3});
    size_t removed = 0;
    ASSERT_TRUE(RemoveDuplicateMeshFaces(duplicate, &removed));
    EXPECT_EQ(removed, 1u);
    EXPECT_EQ(duplicate.GetIndexCount(), 6u);

    Mesh degenerate(mesh);
    degenerate.SetIndices({0, 1, 2, 0, 0, 2, 1, 2, 3});
    ASSERT_TRUE(RemoveDegenerateMeshFaces(degenerate, &removed));
    EXPECT_EQ(removed, 1u);
    EXPECT_EQ(degenerate.GetIndexCount(), 6u);

    Mesh cube = Mesh::CreateCube(1.0f);
    MeshCleanupOptions defaults;
    MeshCleanupReport cubeReport;
    ASSERT_TRUE(CleanupMesh(cube, defaults, &cubeReport));
    EXPECT_EQ(cubeReport.verticesBefore, 24u);
    EXPECT_EQ(cubeReport.verticesAfter, 8u);
    EXPECT_EQ(cubeReport.facesBefore, 12u);
    EXPECT_EQ(cubeReport.facesAfter, 12u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());

    Mesh invalid = mesh;
    MeshCleanupOptions badOptions;
    badOptions.weldThreshold = 0.0f;
    EXPECT_FALSE(CleanupMesh(invalid, badOptions));
    EXPECT_EQ(invalid.GetIndexCount(), mesh.GetIndexCount());
}

TEST(ViewportPanelMeshEdit, MeshCleanupWrappersUpdateSelectedObject) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("CleanupObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    vertices[3].position = Vec3(1, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    mc->SetMesh(std::make_shared<Mesh>(
        vertices, std::vector<uint32>{0, 1, 2, 0, 1, 2, 0, 0, 1, 1, 2, 3}));
    ViewportPanel vp("mesh-cleanup");
    vp.SetSelectedObject(obj);
    MeshCleanupOptions options;
    options.weldByDistance = false;
    ASSERT_TRUE(vp.CleanupSelectedMesh(options));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_FALSE(vp.RemoveSelectedMeshDuplicateFaces());
    EXPECT_FALSE(vp.RemoveSelectedMeshDegenerateFaces());
    MeshCleanupOptions invalid;
    invalid.weldThreshold = 0.0f;
    EXPECT_FALSE(vp.CleanupSelectedMesh(invalid));
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
}

TEST(EditorMeshTopologyOps, TwistAndTaperDeformers) {
    using namespace Engine;
    auto twoLayer = []() {
        std::vector<Vertex3D> vertices(6);
        vertices[0].position = Vec3(1, 0, 0);
        vertices[1].position = Vec3(0, 1, 0);
        vertices[2].position = Vec3(-1, 0, 0);
        vertices[3].position = Vec3(1, 0, 1);
        vertices[4].position = Vec3(0, 1, 1);
        vertices[5].position = Vec3(-1, 0, 1);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices, {0, 1, 2, 3, 4, 5});
    };
    Mesh twisted = twoLayer();
    ASSERT_TRUE(TwistMeshVertices(twisted, {0, 1, 2, 3, 4, 5}, 2, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_NEAR(twisted.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[0].position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[3].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[3].position.y, 1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[4].position.x, -1.0f, 1e-5f);
    EXPECT_NEAR(twisted.GetVertices()[4].position.y, 0.0f, 1e-5f);
    Mesh unrejected = twoLayer();
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1, 2, 3, 4, 5}, 2, 0.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1, 2, 3, 4, 5}, 3, 45.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TwistMeshVertices(unrejected, {0, 1}, 2, 45.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(unrejected.GetVertices()[3].position.x, 1.0f);

    Mesh tapered = twoLayer();
    ASSERT_TRUE(TaperMeshVertices(tapered, {0, 1, 2, 3, 4, 5}, 2, 0.5f,
                                  Vec3(0, 0, 0)));
    EXPECT_NEAR(tapered.GetVertices()[0].position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[3].position.x, 0.5f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[4].position.y, 0.5f, 1e-5f);
    EXPECT_NEAR(tapered.GetVertices()[5].position.x, -0.5f, 1e-5f);
    Mesh taperReject = twoLayer();
    EXPECT_FALSE(TaperMeshVertices(taperReject, {0, 1, 2, 3, 4, 5}, 2, 1.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FALSE(TaperMeshVertices(taperReject, {0, 1, 2, 3, 4, 5}, 2, 0.0f,
                                   Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(taperReject.GetVertices()[3].position.x, 1.0f);

    std::vector<MeshModifier> mods;
    mods.push_back({MeshModifierType::Twist, 45.0f, true, 2});
    Mesh modifierTwist = twoLayer();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierTwist, mods));
    EXPECT_TRUE(ValidateMeshIndices(modifierTwist));
    EXPECT_NEAR(modifierTwist.GetVertices()[3].position.x,
                1.06066017f, 1e-4f);
    EXPECT_NEAR(modifierTwist.GetVertices()[3].position.y,
                0.85355339f, 1e-4f);
    mods.clear();
    mods.push_back({MeshModifierType::Taper, 0.5f, true, 2});
    Mesh modifierTaper = twoLayer();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierTaper, mods));
    EXPECT_NEAR(modifierTaper.GetVertices()[3].position.x, 0.5f, 1e-5f);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Taper);
    EXPECT_FLOAT_EQ(loaded[0].amount, 0.5f);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Taper, 1.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Twist, 0.0f, true}));
}

TEST(ViewportPanelMeshEdit, TwistAndTaperWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("DeformObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto reset = [&]() {
        std::vector<Vertex3D> vertices(6);
        vertices[0].position = Vec3(1, 0, 0);
        vertices[1].position = Vec3(0, 1, 0);
        vertices[2].position = Vec3(-1, 0, 0);
        vertices[3].position = Vec3(1, 0, 1);
        vertices[4].position = Vec3(0, 1, 1);
        vertices[5].position = Vec3(-1, 0, 1);
        mc->SetMesh(std::make_shared<Mesh>(
            vertices, std::vector<uint32>{0, 1, 2, 3, 4, 5}));
    };
    reset();
    ViewportPanel vp("deform-wrappers");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 6u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.TwistSelectedMeshVertices(2, 90.0f));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.x,
                0.33333334f, 1e-4f);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.y,
                1.33333337f, 1e-4f);
    reset();
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 6u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.TaperSelectedMeshVertices(2, 0.5f));
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[3].position.x, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.TwistSelectedMeshVertices(3, 90.0f));
    EXPECT_FALSE(vp.TaperSelectedMeshVertices(2, 1.0f));
}

TEST(SelectionAlignment, DropToFloorAndSnapToGridPlans) {
    using namespace Engine;
    auto makeCubeObject = [](const char* name, float x, float y, float z) {
        auto obj = std::make_shared<GameObject>(name);
        auto* mc = obj->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
        obj->GetTransform().SetPosition(x, y, z);
        return obj;
    };
    auto a = makeCubeObject("A", 0, 2, 0);
    auto b = makeCubeObject("B", 0, 4, 0);
    const auto drop = PlanSelectionDropToFloor({a.get(), b.get()}, 0.0f);
    ASSERT_EQ(drop.size(), 2u);
    EXPECT_NEAR(drop[0].worldDelta.data[13], -1.5f, 1e-4f);
    EXPECT_NEAR(drop[1].worldDelta.data[13], -1.5f, 1e-4f);
    auto grounded = makeCubeObject("Grounded", 0, 0.5f, 0);
    EXPECT_TRUE(PlanSelectionDropToFloor({grounded.get()}, 0.0f).empty());
    EXPECT_TRUE(PlanSelectionDropToFloor(
                    {a.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());

    auto offGrid = makeCubeObject("OffGrid", 0.3f, 1.7f, -0.2f);
    const auto snap = PlanSelectionSnapToGrid({offGrid.get()}, 1.0f);
    ASSERT_EQ(snap.size(), 1u);
    EXPECT_NEAR(snap[0].worldDelta.data[12], -0.3f, 1e-4f);
    EXPECT_NEAR(snap[0].worldDelta.data[13], 0.3f, 1e-4f);
    EXPECT_NEAR(snap[0].worldDelta.data[14], 0.2f, 1e-4f);
    auto onGrid = makeCubeObject("OnGrid", 1, 2, 3);
    EXPECT_TRUE(PlanSelectionSnapToGrid({onGrid.get()}, 1.0f).empty());
    EXPECT_TRUE(PlanSelectionSnapToGrid({onGrid.get()}, 0.0f).empty());
    EXPECT_TRUE(PlanSelectionSnapToGrid(
                    {onGrid.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());
}

TEST(ViewportPanelMeshEdit, DropToFloorAndSnapToGridWrappers) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("PlacementObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    obj->GetTransform().SetPosition(0.0f, 2.0f, 0.0f);
    ViewportPanel vp("placement-wrapper");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.DropSelectedObjectsToFloor(0.0f));
    EXPECT_NEAR(obj->GetTransform().GetPosition().y, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.DropSelectedObjectsToFloor(0.0f));

    obj->GetTransform().SetPosition(0.3f, 1.7f, -0.2f);
    ASSERT_TRUE(vp.SnapSelectedObjectsToGrid(1.0f));
    EXPECT_NEAR(obj->GetTransform().GetPosition().x, 0.0f, 1e-4f);
    EXPECT_NEAR(obj->GetTransform().GetPosition().y, 2.0f, 1e-4f);
    EXPECT_NEAR(obj->GetTransform().GetPosition().z, 0.0f, 1e-4f);
    EXPECT_FALSE(vp.SnapSelectedObjectsToGrid(1.0f));
    EXPECT_FALSE(vp.SnapSelectedObjectsToGrid(0.0f));
}

TEST(EditorMeshTopologyOps, RadialArrayGeometryModifierAndWrapper) {
    using namespace Engine;
    Mesh radial = MakeUnitOpenQuad();
    ASSERT_TRUE(RadialArrayMeshGeometry(radial, 2, Vec3(0, 0, 0), 4u,
                                        90.0f));
    EXPECT_EQ(radial.GetVertexCount(), 16u);
    EXPECT_EQ(radial.GetIndexCount(), 24u);
    EXPECT_NEAR(radial.GetVertices()[5].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[5].position.y, 1.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[9].position.x, -1.0f, 1e-5f);
    EXPECT_NEAR(radial.GetVertices()[13].position.y, -1.0f, 1e-5f);
    EXPECT_TRUE(ValidateMeshIndices(radial));
    Mesh radialReject = MakeUnitOpenQuad();
    EXPECT_FALSE(RadialArrayMeshGeometry(radialReject, 3, Vec3(0, 0, 0), 4u,
                                         90.0f));
    EXPECT_FALSE(RadialArrayMeshGeometry(radialReject, 2, Vec3(0, 0, 0), 0u,
                                         90.0f));
    EXPECT_FALSE(RadialArrayMeshGeometry(
        radialReject, 2, Vec3(0, 0, 0), 4u,
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(radialReject.GetVertexCount(), 4u);
    EXPECT_TRUE(RadialArrayMeshGeometry(radialReject, 2, Vec3(0, 0, 0), 1u,
                                        90.0f));
    EXPECT_EQ(radialReject.GetVertexCount(), 4u);

    std::vector<MeshModifier> mods{
        {MeshModifierType::RadialArray, 60.0f, true, 2, 6u}};
    Mesh modifierRadial = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierRadial, mods));
    EXPECT_EQ(modifierRadial.GetVertexCount(), 24u);
    EXPECT_EQ(modifierRadial.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(modifierRadial));
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
              "RadialArray");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::RadialArray);
    EXPECT_FLOAT_EQ(loaded[0].amount, 60.0f);
    EXPECT_EQ(loaded[0].count, 6u);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::RadialArray, 0.0f, true, 2, 6u}));

    auto obj = std::make_shared<GameObject>("RadialObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("radial-array");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 4u,
                                                   90.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 16u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 24u);
    EXPECT_FALSE(vp.RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 0u,
                                                    90.0f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 16u);
}

TEST(EditorMeshTopologyOps, ExtrudeFaceRegionSharesVerticesAndWalls) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(ExtrudeMeshFaceRegion(quad, {0, 1}, Vec3(0, 0, 1)));
    EXPECT_EQ(quad.GetVertexCount(), 8u);
    EXPECT_EQ(quad.GetIndexCount(), 30u);
    ASSERT_TRUE(ValidateMeshIndices(quad));
    auto loops = FindMeshBoundaryLoops(quad);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    bool hasTopCap = false;
    for (uint32 face = 0; face < quad.GetIndexCount() / 3u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(quad, face, normal));
        const uint32 i0 = quad.GetIndices()[face * 3];
        const uint32 i1 = quad.GetIndices()[face * 3 + 1];
        const uint32 i2 = quad.GetIndices()[face * 3 + 2];
        if (normal.z > 0.99f &&
            std::fabs(quad.GetVertices()[i0].position.z - 1.0f) < 1e-5f &&
            std::fabs(quad.GetVertices()[i1].position.z - 1.0f) < 1e-5f &&
            std::fabs(quad.GetVertices()[i2].position.z - 1.0f) < 1e-5f)
            hasTopCap = true;
    }
    EXPECT_TRUE(hasTopCap);

    Mesh single = MakeUnitOpenQuad();
    ASSERT_TRUE(ExtrudeMeshFaceRegion(single, {0}, Vec3(0, 0, 1)));
    EXPECT_EQ(single.GetVertexCount(), 7u);
    EXPECT_EQ(single.GetIndexCount(), 24u);
    EXPECT_TRUE(ValidateMeshIndices(single));

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(ExtrudeMeshFaceRegion(reject, {0, 1}, Vec3(0, 0, 0)));
    EXPECT_FALSE(ExtrudeMeshFaceRegion(
        reject, {0, 1}, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_FALSE(ExtrudeMeshFaceRegion(reject, {99u}, Vec3(0, 0, 1)));
    EXPECT_EQ(reject.GetVertexCount(), 4u);
    EXPECT_EQ(reject.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("ExtrudeRegionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("extrude-region");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ExtrudeSelectedMeshFaceRegion(Vec3(0, 0, 1)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 30u);
    EXPECT_FALSE(vp.ExtrudeSelectedMeshFaceRegion(Vec3(0, 0, 1)));
}

TEST(EditorMeshTopologyOps, SpinFaceRegionSweepsBridgedSegments) {
    using namespace Engine;
    Mesh spun = MakeUnitOpenQuad();
    ASSERT_TRUE(SpinMeshFaceRegion(spun, {0, 1}, 2, Vec3(0.5f, 0.5f, 0.0f),
                                   90.0f, 4u));
    EXPECT_EQ(spun.GetVertexCount(), 20u);
    EXPECT_EQ(spun.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(spun));
    const auto loops = FindMeshBoundaryLoops(spun);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    EXPECT_NEAR(spun.GetVertices()[0].position.x, 0.0f, 1e-4f);

    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    0.0f, 4u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    90.0f, 0u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                    90.0f, 65u));
    EXPECT_FALSE(SpinMeshFaceRegion(unchanged, {0, 1}, 3, Vec3(0, 0, 0),
                                    90.0f, 4u));
    EXPECT_FALSE(SpinMeshFaceRegion(
        unchanged, {0, 1}, 2,
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 90.0f, 4u));
    EXPECT_EQ(unchanged.GetVertexCount(), 4u);
    EXPECT_EQ(unchanged.GetIndexCount(), 6u);

    Mat4 nanTransform;
    nanTransform.data[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ExtrudeMeshFaceRegionTransformed(unchanged, {0}, nanTransform));

    auto obj = std::make_shared<GameObject>("SpinObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("spin-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.SpinSelectedMeshFaces(90.0f, 2, 4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 20u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 102u);
    EXPECT_FALSE(vp.SpinSelectedMeshFaces(90.0f, 2, 4u));
}

TEST(EditorMeshTopologyOps, ScrewFaceRegionRevolveTranslateAndWrapper) {
    using namespace Engine;
    Mesh screwed = MakeUnitOpenQuad();
    ASSERT_TRUE(ScrewMeshFaceRegion(screwed, {0, 1}, 2,
                                    Vec3(0.5f, 0.5f, 0.0f), 360.0f, 4u,
                                    1.0f));
    EXPECT_EQ(screwed.GetVertexCount(), 20u);
    EXPECT_EQ(screwed.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(screwed));
    const auto loops = FindMeshBoundaryLoops(screwed);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    for (float level : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : screwed.GetVertices()) {
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        }
        EXPECT_EQ(count, 4) << "level " << level;
    }

    Mesh translated = MakeUnitOpenQuad();
    ASSERT_TRUE(ScrewMeshFaceRegion(translated, {0, 1}, 2, Vec3(0, 0, 0),
                                    0.0f, 2u, 1.0f));
    EXPECT_EQ(translated.GetVertexCount(), 12u);
    EXPECT_EQ(translated.GetIndexCount(), 54u);
    ASSERT_TRUE(ValidateMeshIndices(translated));
    for (float level : {0.0f, 0.5f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : translated.GetVertices()) {
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        }
        EXPECT_EQ(count, 4) << "translate level " << level;
    }

    Mesh unchanged = MakeUnitOpenQuad();
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     0.0f, 4u, 0.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2, Vec3(0, 0, 0),
        std::numeric_limits<float>::quiet_NaN(), 4u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2, Vec3(0, 0, 0), 90.0f, 4u,
        std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     90.0f, 0u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 2, Vec3(0, 0, 0),
                                     90.0f, 65u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {0, 1}, 3, Vec3(0, 0, 0),
                                     90.0f, 4u, 1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(
        unchanged, {0, 1}, 2,
        Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 90.0f, 4u,
        1.0f));
    EXPECT_FALSE(ScrewMeshFaceRegion(unchanged, {99u}, 2, Vec3(0, 0, 0),
                                     90.0f, 4u, 1.0f));
    EXPECT_EQ(unchanged.GetVertexCount(), 4u);
    EXPECT_EQ(unchanged.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("ScrewObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("screw-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ScrewSelectedMeshFaces(360.0f, 2, 1.0f, 4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 20u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 102u);
    EXPECT_FALSE(vp.ScrewSelectedMeshFaces(360.0f, 2, 1.0f, 4u));

    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.ScrewSelectedMeshFaces(0.0f, 2, 1.0f, 2u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 12u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 54u);
}

TEST(EditorMeshTopologyOps, BendDeformerModifierAndWrapper) {
    using namespace Engine;
    auto makeStrip = []() {
        std::vector<Vertex3D> vertices(3);
        vertices[0].position = Vec3(0, 0, 0);
        vertices[1].position = Vec3(2, 0, 0);
        vertices[2].position = Vec3(1, 1, 0);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices, std::vector<uint32>{0, 1, 2});
    };
    const float radius = 4.0f / 3.14159265f;
    Mesh bent = makeStrip();
    ASSERT_TRUE(BendMeshVertices(bent, {0, 1, 2}, 0, 1, 90.0f,
                                 Vec3(0, 0, 0)));
    EXPECT_NEAR(bent.GetVertices()[0].position.x, 0.0f, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[0].position.y, 0.0f, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[1].position.x, radius, 1e-4f);
    EXPECT_NEAR(bent.GetVertices()[1].position.y, radius, 1e-4f);
    EXPECT_TRUE(std::isfinite(bent.GetVertices()[2].position.x));
    EXPECT_TRUE(std::isfinite(bent.GetVertices()[2].position.y));
    Mesh unchanged = makeStrip();
    EXPECT_FALSE(BendMeshVertices(unchanged, {0, 1, 2}, 0, 0, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(unchanged, {0, 1, 2}, 0, 1, 0.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(
        unchanged, {0, 1, 2}, 0, 1,
        std::numeric_limits<float>::quiet_NaN(), Vec3(0, 0, 0)));
    EXPECT_FALSE(BendMeshVertices(unchanged, {1}, 0, 1, 90.0f,
                                  Vec3(0, 0, 0)));
    EXPECT_FLOAT_EQ(unchanged.GetVertices()[1].position.x, 2.0f);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Bend, 90.0f, true, 0}};
    Mesh modifierBend = makeStrip();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierBend, mods));
    EXPECT_TRUE(ValidateMeshIndices(modifierBend));
    EXPECT_NE(modifierBend.GetVertices()[1].position.x, 2.0f);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Bend");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Bend);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Bend, 0.0f, true, 0}));

    auto obj = std::make_shared<GameObject>("BendObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(makeStrip()));
    ViewportPanel vp("bend-wrapper");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    ASSERT_TRUE(vp.BendSelectedMeshVertices(0, 1, 90.0f));
    EXPECT_TRUE(std::isfinite(mc->GetMesh()->GetVertices()[1].position.x));
    EXPECT_NE(mc->GetMesh()->GetVertices()[1].position.x, 2.0f);
    EXPECT_FALSE(vp.BendSelectedMeshVertices(0, 0, 90.0f));
}

TEST(EditorMeshTopologyOps, DecimateMeshByClusteringModifierAndWrapper) {
    using namespace Engine;
    Mesh cube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(DecimateMeshByClustering(cube, 0.6f));
    EXPECT_EQ(cube.GetVertexCount(), 8u);
    EXPECT_EQ(cube.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());

    Mesh uniqueQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(DecimateMeshByClustering(uniqueQuad, 0.1f));
    EXPECT_EQ(uniqueQuad.GetVertexCount(), 4u);
    EXPECT_EQ(uniqueQuad.GetIndexCount(), 6u);

    Mesh collapse = MakeUnitOpenQuad();
    EXPECT_FALSE(DecimateMeshByClustering(collapse, 2.0f));
    EXPECT_EQ(collapse.GetVertexCount(), 4u);
    EXPECT_EQ(collapse.GetIndexCount(), 6u);
    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(DecimateMeshByClustering(reject, 0.0f));
    EXPECT_FALSE(DecimateMeshByClustering(
        reject, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(reject.GetVertexCount(), 4u);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Decimate, 0.6f, true}};
    Mesh modifierCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ApplyMeshModifierStack(modifierCube, mods));
    EXPECT_EQ(modifierCube.GetVertexCount(), 8u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Decimate");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Decimate);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Decimate, 0.0f, true}));

    auto obj = std::make_shared<GameObject>("DecimateObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    ViewportPanel vp("decimate");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.DecimateSelectedMesh(0.6f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_FALSE(vp.DecimateSelectedMesh(0.0f));
}

TEST(EditorMeshSelectionTools, SelectsSharpEdgesByDihedralAngle) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    MeshSelectionElements elements;
    ASSERT_TRUE(FindMeshSharpEdges(box, 60.0f, elements));
    EXPECT_EQ(elements.edges.size(), 12u);
    EXPECT_EQ(elements.vertices.size(), 8u);
    EXPECT_EQ(elements.faces.size(), 12u);
    EXPECT_FALSE(FindMeshSharpEdges(box, 90.1f, elements));
    EXPECT_FALSE(FindMeshSharpEdges(
        box, std::numeric_limits<float>::quiet_NaN(), elements));
    EXPECT_FALSE(FindMeshSharpEdges(box, -1.0f, elements));
    EXPECT_FALSE(FindMeshSharpEdges(box, 181.0f, elements));

    Mesh open = MakeUnitOpenQuad();
    ASSERT_TRUE(FindMeshSharpEdges(open, 30.0f, elements, true));
    EXPECT_EQ(elements.edges.size(), 4u);
    EXPECT_EQ(elements.vertices.size(), 4u);
    EXPECT_EQ(elements.faces.size(), 2u);
    EXPECT_FALSE(FindMeshSharpEdges(open, 30.0f, elements, false));

    auto obj = std::make_shared<GameObject>("SharpObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("sharp-select");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectMeshSharpEdges(60.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
    EXPECT_FALSE(vp.SelectMeshSharpEdges(120.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
}

TEST(EditorMeshSelectionTools, SelectsLinkedFlatFaceRegions) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    std::vector<uint32> faces;
    ASSERT_TRUE(FindMeshLinkedFlatFaces(box, 0, 5.0f, faces));
    ASSERT_EQ(faces.size(), 2u);
    EXPECT_EQ(faces[0], 0u);
    EXPECT_EQ(faces[1], 1u);
    ASSERT_TRUE(FindMeshLinkedFlatFaces(box, 0, 100.0f, faces));
    EXPECT_EQ(faces.size(), 12u);
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 99u, 5.0f, faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(
        box, 0, std::numeric_limits<float>::quiet_NaN(), faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 0, -1.0f, faces));
    EXPECT_FALSE(FindMeshLinkedFlatFaces(box, 0, 181.0f, faces));

    Mesh open = MakeUnitOpenQuad();
    ASSERT_TRUE(FindMeshLinkedFlatFaces(open, 0, 5.0f, faces));
    EXPECT_EQ(faces.size(), 2u);

    auto obj = std::make_shared<GameObject>("FlatObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("linked-flat");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshLinkedFlatFaces(5.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 2u);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshLinkedFlatFaces(100.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
    EXPECT_FALSE(vp.SelectMeshLinkedFlatFaces(181.0f));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 12u);
}

TEST(SelectionAlignment, SnapSelectionToActivePlansAndApplies) {
    using namespace Engine;
    auto makeObject = [](const char* name, const Vec3& pos) {
        auto obj = std::make_shared<GameObject>(name);
        obj->GetTransform().SetPosition(pos.x, pos.y, pos.z);
        return obj;
    };
    auto active = makeObject("Active", Vec3(1, 2, 3));
    auto other = makeObject("Other", Vec3(4, 6, 10));
    auto already = makeObject("Already", Vec3(1, 2, 3));
    const auto plan = PlanSelectionSnapToActive(
        {active.get(), other.get(), already.get()}, *active);
    // Only "Other" needs to move; the active and the already-snapped object
    // are omitted.
    ASSERT_EQ(plan.size(), 1u);
    EXPECT_EQ(plan[0].object, other.get());
    ViewportPanel::ApplyWorldDeltaToTransform(other->GetTransform(),
                                              plan[0].worldDelta);
    const Vec3 snapped = other->GetTransform().GetPosition();
    EXPECT_NEAR(snapped.x, 1.0f, 1e-5f);
    EXPECT_NEAR(snapped.y, 2.0f, 1e-5f);
    EXPECT_NEAR(snapped.z, 3.0f, 1e-5f);
    EXPECT_NEAR(already->GetTransform().GetPosition().x, 1.0f, 1e-5f);
    // A repeat call is a no-op (empty plan).
    EXPECT_TRUE(PlanSelectionSnapToActive(
                    {active.get(), other.get()}, *active)
                    .empty());
    // Missing reference rejects.
    auto outsider = makeObject("Outsider", Vec3(9, 9, 9));
    EXPECT_TRUE(PlanSelectionSnapToActive({other.get()}, *outsider)
                    .empty());

    ViewportPanel vp("snap-active");
    vp.SetSelectedObject(other);
    EXPECT_FALSE(vp.SnapSelectionToActive()); // single selection
    other->GetTransform().SetPosition(-2, 0, 5);
    // Add the reference last so it stays the primary (active) selection.
    vp.AddToSelection(active);
    ASSERT_TRUE(vp.SnapSelectionToActive());
    EXPECT_NEAR(other->GetTransform().GetPosition().x, 1.0f, 1e-4f);
    EXPECT_NEAR(other->GetTransform().GetPosition().y, 2.0f, 1e-4f);
    EXPECT_NEAR(other->GetTransform().GetPosition().z, 3.0f, 1e-4f);
    EXPECT_FALSE(vp.SnapSelectionToActive()); // already snapped
}

TEST(SelectionAlignment, PlanAndApplyScaleAlignToActive) {
    using namespace Engine;
    auto makeObject = [](const char* name, const Vec3& pos, const Vec3& scale) {
        auto obj = std::make_shared<GameObject>(name);
        obj->GetTransform().SetPosition(pos.x, pos.y, pos.z);
        obj->GetTransform().SetScale(scale);
        return obj;
    };
    auto reference = makeObject("Ref", Vec3(0, 0, 0), Vec3(2, 1, 0.5f));
    auto target = makeObject("Target", Vec3(3, 0, 0), Vec3(1, 1, 1));
    const auto plan = PlanSelectionScaleAlign(
        {reference.get(), target.get()}, *reference);
    ASSERT_EQ(plan.size(), 2u);
    ViewportPanel::ApplyWorldDeltaToTransform(
        target->GetTransform(), plan[1].worldDelta);
    EXPECT_NEAR(target->GetTransform().GetScale().x, 2.0f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetScale().y, 1.0f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetScale().z, 0.5f, 1e-4f);
    EXPECT_NEAR(target->GetTransform().GetPosition().x, 3.0f, 1e-4f);

    const auto missingRef = PlanSelectionScaleAlign({target.get()}, *reference);
    EXPECT_TRUE(missingRef.empty());
    auto zeroRef = makeObject("Zero", Vec3(0, 0, 0), Vec3(0, 1, 1));
    EXPECT_TRUE(PlanSelectionScaleAlign(
                    {zeroRef.get(), target.get()}, *zeroRef)
                    .empty());

    auto target2 = makeObject("Target2", Vec3(-2, 1, 0), Vec3(1, 1, 1));
    ViewportPanel vp("scale-align");
    vp.SetSelectedObject(target2);
    vp.AddToSelection(reference);
    ASSERT_TRUE(vp.AlignSelectionScaleToActive());
    EXPECT_NEAR(target2->GetTransform().GetScale().x, 2.0f, 1e-4f);
    EXPECT_NEAR(target2->GetTransform().GetScale().z, 0.5f, 1e-4f);
    EXPECT_NEAR(target2->GetTransform().GetPosition().x, -2.0f, 1e-4f);
    EXPECT_FALSE(vp.AlignSelectionScaleToActive());
}

TEST(SelectionAlignment, DropToSceneSurfaceAndViewportIntegration) {
    using namespace Engine;
    auto makeFloor = [](float y) {
        auto obj = std::make_shared<GameObject>("Floor");
        auto* mc = obj->AddComponent<MeshComponent>();
        std::vector<Vertex3D> vertices(4);
        vertices[0].position = Vec3(-5, 0, -5);
        vertices[1].position = Vec3(5, 0, -5);
        vertices[2].position = Vec3(5, 0, 5);
        vertices[3].position = Vec3(-5, 0, 5);
        mc->SetMesh(std::make_shared<Mesh>(
            vertices, std::vector<uint32>{0, 1, 2, 0, 2, 3}));
        obj->GetTransform().SetPosition(0, y, 0);
        return obj;
    };
    auto makeCube = [](const char* name, float x, float y, float z) {
        auto obj = std::make_shared<GameObject>(name);
        auto* mc = obj->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
        obj->GetTransform().SetPosition(x, y, z);
        return obj;
    };
    auto floorObj = makeFloor(0.0f);
    auto a = makeCube("A", 0, 2, 0);
    auto b = makeCube("B", 0, 4, 0);
    auto outside = makeCube("Outside", 10, 2, 0);
    const auto plan = PlanSelectionDropToSurface(
        {a.get(), b.get(), outside.get()}, {floorObj.get()}, 100.0f);
    ASSERT_EQ(plan.size(), 2u);
    EXPECT_NEAR(plan[0].worldDelta.data[13], -1.5f, 1e-4f);
    EXPECT_NEAR(plan[1].worldDelta.data[13], -3.5f, 1e-4f);
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {a.get()}, 100.0f)
                    .empty());
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {floorObj.get()}, 0.0f)
                    .empty());
    EXPECT_TRUE(PlanSelectionDropToSurface(
                    {a.get()}, {floorObj.get()},
                    std::numeric_limits<float>::quiet_NaN())
                    .empty());

    ViewportPanel vp("drop-surface");
    vp.SetSelectedObject(a);
    vp.SetSceneObjectsProvider([&]() {
        return std::vector<std::shared_ptr<GameObject>>{floorObj, a};
    });
    ASSERT_TRUE(vp.DropSelectedObjectsToSceneSurface(100.0f));
    EXPECT_NEAR(a->GetTransform().GetPosition().y, 0.5f, 1e-4f);
    EXPECT_FALSE(vp.DropSelectedObjectsToSceneSurface(100.0f));
    EXPECT_FALSE(vp.DropSelectedObjectsToSceneSurface(0.0f));
    ViewportPanel vpNoProvider("drop-surface-no-provider");
    vpNoProvider.SetSelectedObject(b);
    EXPECT_FALSE(vpNoProvider.DropSelectedObjectsToSceneSurface(100.0f));
}

TEST(EditorMeshTopologyOps, RipAndSplitVerticesPerFace) {
    using namespace Engine;
    Mesh rippled = MakeUnitOpenQuad();
    ASSERT_TRUE(RipMeshVertices(rippled, {0}, Vec3(0.2f, 0.0f, 0.0f)));
    EXPECT_EQ(rippled.GetVertexCount(), 5u);
    EXPECT_EQ(rippled.GetIndexCount(), 6u);
    EXPECT_NEAR(rippled.GetVertices()[0].position.x, 0.0f, 1e-5f);
    EXPECT_NEAR(rippled.GetVertices()[4].position.x, 0.2f, 1e-5f);
    EXPECT_EQ(rippled.GetIndices()[3], 4u);
    EXPECT_TRUE(ValidateMeshIndices(rippled));

    Mesh split = MakeUnitOpenQuad();
    ASSERT_TRUE(RipMeshVertices(split, {0}, Vec3(0, 0, 0)));
    EXPECT_EQ(split.GetVertexCount(), 5u);
    EXPECT_NEAR(split.GetVertices()[4].position.x, 0.0f, 1e-5f);
    Mesh singleFace = MakeUnitOpenQuad();
    EXPECT_FALSE(RipMeshVertices(singleFace, {1}));
    EXPECT_EQ(singleFace.GetVertexCount(), 4u);
    EXPECT_FALSE(RipMeshVertices(singleFace, {}));
    EXPECT_FALSE(RipMeshVertices(singleFace, {99u}));
    EXPECT_FALSE(RipMeshVertices(
        singleFace, {0}, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0)));
    EXPECT_EQ(singleFace.GetVertexCount(), 4u);

    Mesh box = MakeWeldedBox();
    ASSERT_TRUE(RipMeshVertices(box, {0}));
    EXPECT_EQ(box.GetVertexCount(), 13u);
    EXPECT_EQ(box.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(box));
    EXPECT_FALSE(FindMeshBoundaryLoops(box).empty());

    auto obj = std::make_shared<GameObject>("RipObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("rip-vertices");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.RipSelectedMeshVertices(Vec3(0.0f, 0.0f, 0.5f)));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_NEAR(mc->GetMesh()->GetVertices()[4].position.z, 0.5f, 1e-5f);
    EXPECT_FALSE(vp.RipSelectedMeshVertices(Vec3(0, 0, 0)));
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    EXPECT_FALSE(vp.RipSelectedMeshVertices(Vec3(0, 0, 0)));
}

TEST(EditorMeshTopologyOps, FlatAndSmoothShadingNormals) {
    using namespace Engine;
    Mesh smoothQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(ShadeMeshSmooth(smoothQuad));
    EXPECT_EQ(smoothQuad.GetVertexCount(), 4u);
    EXPECT_EQ(smoothQuad.GetIndexCount(), 6u);
    for (const Vertex3D& v : smoothQuad.GetVertices()) {
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-5f);
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f);
    }
    Mesh flatQuad = MakeUnitOpenQuad();
    ASSERT_TRUE(ShadeMeshFlat(flatQuad));
    EXPECT_EQ(flatQuad.GetVertexCount(), 6u);
    EXPECT_EQ(flatQuad.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(flatQuad));
    for (const Vertex3D& v : flatQuad.GetVertices())
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f);

    Mesh smoothCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ShadeMeshSmooth(smoothCube));
    EXPECT_EQ(smoothCube.GetVertexCount(), 24u);
    EXPECT_EQ(smoothCube.GetIndexCount(), 36u);
    for (const Vertex3D& v : smoothCube.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-5f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.x),
                0.57735026f, 1e-4f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.y),
                0.57735026f, 1e-4f);
    EXPECT_NEAR(std::fabs(smoothCube.GetVertices()[0].normal.z),
                0.57735026f, 1e-4f);

    Mesh flatCube = Mesh::CreateCube(1.0f);
    ASSERT_TRUE(ShadeMeshFlat(flatCube));
    EXPECT_EQ(flatCube.GetVertexCount(), 36u);
    EXPECT_EQ(flatCube.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(flatCube));
    Vec3 faceNormal;
    ASSERT_TRUE(ComputeMeshFaceNormal(flatCube, 0, faceNormal));
    for (uint32 i = 0; i < 3u; ++i)
        EXPECT_NEAR(Vec3::Dot(flatCube.GetVertices()[i].normal, faceNormal),
                    1.0f, 1e-5f);

    Mesh empty;
    EXPECT_FALSE(ShadeMeshFlat(empty));
    EXPECT_FALSE(ShadeMeshSmooth(empty));

    auto obj = std::make_shared<GameObject>("ShadingObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(Mesh::CreateCube(1.0f)));
    ViewportPanel vp("shading");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.ShadeSelectedMeshSmooth());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_NEAR(std::fabs(mc->GetMesh()->GetVertices()[0].normal.x),
                0.57735026f, 1e-4f);
    ASSERT_TRUE(vp.ShadeSelectedMeshFlat());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 36u);
}

TEST(EditorMeshTopologyOps, FlipMeshEdgeRotatesTriangulation) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(FlipMeshEdge(quad, 2u));
    ASSERT_EQ(quad.GetIndexCount(), 6u);
    EXPECT_EQ(quad.GetIndices()[0], 2u);
    EXPECT_EQ(quad.GetIndices()[1], 3u);
    EXPECT_EQ(quad.GetIndices()[2], 1u);
    EXPECT_EQ(quad.GetIndices()[3], 3u);
    EXPECT_EQ(quad.GetIndices()[4], 0u);
    EXPECT_EQ(quad.GetIndices()[5], 1u);
    EXPECT_TRUE(ValidateMeshIndices(quad));
    for (uint32 face = 0; face < 2u; ++face) {
        Vec3 normal;
        ASSERT_TRUE(ComputeMeshFaceNormal(quad, face, normal));
        EXPECT_NEAR(normal.z, 1.0f, 1e-5f);
    }

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(FlipMeshEdge(reject, 0u)); // boundary edge
    EXPECT_FALSE(FlipMeshEdge(reject, 99u));
    EXPECT_EQ(reject.GetIndexCount(), 6u);
    EXPECT_EQ(reject.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("FlipEdgeObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("flip-edge");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Edge);
    vp.SetSelectedSubElement({SelectionMode::Edge, 2, 0, 0.0f});
    ASSERT_TRUE(vp.FlipSelectedMeshEdge());
    EXPECT_EQ(mc->GetMesh()->GetIndices()[0], 2u);
    EXPECT_FALSE(vp.FlipSelectedMeshEdge());
}

TEST(EditorMeshTopologyOps, InsetFaceRegionTowardCentroid) {
    using namespace Engine;
    Mesh inset = MakeUnitOpenQuad();
    ASSERT_TRUE(InsetMeshFaceRegion(inset, {0, 1}, 0.25f));
    EXPECT_EQ(inset.GetVertexCount(), 8u);
    EXPECT_EQ(inset.GetIndexCount(), 30u);
    ASSERT_TRUE(ValidateMeshIndices(inset));
    bool hasInnerA = false;
    bool hasInnerB = false;
    for (const Vertex3D& v : inset.GetVertices()) {
        if (std::fabs(v.position.x - 0.125f) < 1e-4f &&
            std::fabs(v.position.y - 0.125f) < 1e-4f)
            hasInnerA = true;
        if (std::fabs(v.position.x - 0.875f) < 1e-4f &&
            std::fabs(v.position.y - 0.875f) < 1e-4f)
            hasInnerB = true;
    }
    EXPECT_TRUE(hasInnerA);
    EXPECT_TRUE(hasInnerB);

    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {0, 1}, 0.0f));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {0, 1}, 1.0f));
    EXPECT_FALSE(InsetMeshFaceRegion(
        reject, {0, 1}, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {}, 0.25f));
    EXPECT_FALSE(InsetMeshFaceRegion(reject, {99u}, 0.25f));
    EXPECT_EQ(reject.GetVertexCount(), 4u);
    EXPECT_EQ(reject.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("InsetRegionObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("inset-region");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Face, 1, 1, 0.0f});
    ASSERT_TRUE(vp.InsetSelectedMeshFaceRegion(0.25f));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 30u);
    EXPECT_FALSE(vp.InsetSelectedMeshFaceRegion(0.25f));
}

TEST(EditorMeshTopologyOps, LoopSubdivisionSmoothsAndQuadruplesFaces) {
    using namespace Engine;
    Mesh quad = MakeUnitOpenQuad();
    ASSERT_TRUE(LoopSubdivideMesh(quad));
    EXPECT_EQ(quad.GetVertexCount(), 9u);
    EXPECT_EQ(quad.GetIndexCount(), 24u);
    EXPECT_TRUE(ValidateMeshIndices(quad));
    EXPECT_NEAR(quad.GetVertices()[0].position.x, 0.125f, 1e-4f);
    EXPECT_NEAR(quad.GetVertices()[0].position.y, 0.125f, 1e-4f);
    const auto openLoops = FindMeshBoundaryLoops(quad);
    ASSERT_EQ(openLoops.size(), 1u);
    EXPECT_EQ(openLoops[0].vertices.size(), 8u);
    for (const Vertex3D& v : quad.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-4f);

    Mesh cube = MakeWeldedBox();
    ASSERT_TRUE(LoopSubdivideMesh(cube));
    EXPECT_EQ(cube.GetVertexCount(), 26u);
    EXPECT_EQ(cube.GetIndexCount(), 144u);
    EXPECT_TRUE(ValidateMeshIndices(cube));
    EXPECT_TRUE(FindMeshBoundaryLoops(cube).empty());
    for (const Vertex3D& v : cube.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.normal), 1.0f, 1e-4f);

    Mesh empty;
    EXPECT_FALSE(LoopSubdivideMesh(empty));
    Mesh invalid = MakeUnitOpenQuad();
    invalid.SetIndices({0, 1, 2, 0, 2, 99});
    EXPECT_FALSE(LoopSubdivideMesh(invalid));

    auto obj = std::make_shared<GameObject>("LoopSubdivObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("loop-subdivide");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.LoopSubdivideSelectedMesh());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 9u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 24u);
}

TEST(EditorMeshModifierSerialization, SubdivisionCastAndShearModifiers) {
    using namespace Engine;
    Mesh subdivided = MakeUnitOpenQuad();
    std::vector<MeshModifier> mods{
        {MeshModifierType::SubdivisionSurface, 0.0f, true, 0, 1u, 1u}};
    ASSERT_TRUE(ApplyMeshModifierStack(subdivided, mods));
    EXPECT_EQ(subdivided.GetVertexCount(), 9u);
    EXPECT_EQ(subdivided.GetIndexCount(), 24u);

    std::vector<Vertex3D> triVerts(3);
    triVerts[0].position = Vec3(0, 0, 0);
    triVerts[1].position = Vec3(2, 0, 0);
    triVerts[2].position = Vec3(0, 1, 0);
    Mesh casted(triVerts, std::vector<uint32>{0, 1, 2});
    mods.clear();
    mods.push_back({MeshModifierType::Cast, 1.0f, true});
    ASSERT_TRUE(ApplyMeshModifierStack(casted, mods));
    const Vec3 centroid(2.0f / 3.0f, 1.0f / 3.0f, 0.0f);
    const float expectedRadius = Vec3::Length(Vec3(2.0f, 0.0f, 0.0f) -
                                              centroid);
    for (const Vertex3D& v : casted.GetVertices())
        EXPECT_NEAR(Vec3::Length(v.position - centroid), expectedRadius,
                    1e-4f);

    Mesh sheared = MakeUnitOpenQuad();
    mods.clear();
    mods.push_back({MeshModifierType::Shear, 1.0f, true, 0});
    ASSERT_TRUE(ApplyMeshModifierStack(sheared, mods));
    EXPECT_NEAR(sheared.GetVertices()[1].position.x, 0.5f, 1e-4f);
    EXPECT_TRUE(ValidateMeshIndices(sheared));

    mods.clear();
    mods.push_back({MeshModifierType::SubdivisionSurface, 0.0f, true, 0,
                    1u, 1u});
    mods.push_back({MeshModifierType::Cast, 0.5f, true});
    mods.push_back({MeshModifierType::Shear, 0.5f, true, 0});
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    ASSERT_EQ(json["modifiers"].size(), 3u);
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
              "SubdivisionSurface");
    EXPECT_EQ(json["modifiers"][1]["type"].get<std::string>(), "Cast");
    EXPECT_EQ(json["modifiers"][2]["type"].get<std::string>(), "Shear");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 3u);
    EXPECT_EQ(loaded[0].segments, 1u);
    EXPECT_FLOAT_EQ(loaded[1].amount, 0.5f);
    EXPECT_EQ(loaded[2].axis, 0);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::SubdivisionSurface, 0.0f, true, 0, 1u, 5u}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Cast, 0.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Cast, 1.5f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Shear, 0.0f, true, 0}));
}

TEST(EditorMeshModifierSerialization, DisplaceNoiseModifierAndPersistence) {
    using namespace Engine;
    Mesh displaced = MakeUnitOpenQuad();
    ASSERT_TRUE(
        DisplaceMeshVertices(displaced, {0, 1, 2, 3}, 0.1f, 1.0f));
    bool anyMoved = false;
    for (const Vertex3D& v : displaced.GetVertices()) {
        EXPECT_LE(std::fabs(v.position.z), 0.1001f);
        if (std::fabs(v.position.z) > 1e-6f) anyMoved = true;
    }
    EXPECT_TRUE(anyMoved);
    Mesh repeated = MakeUnitOpenQuad();
    ASSERT_TRUE(DisplaceMeshVertices(repeated, {0, 1, 2, 3}, 0.1f, 1.0f));
    for (size_t i = 0; i < repeated.GetVertices().size(); ++i) {
        EXPECT_NEAR(repeated.GetVertices()[i].position.z,
                    displaced.GetVertices()[i].position.z, 1e-6f);
    }
    Mesh reject = MakeUnitOpenQuad();
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.0f, 1.0f));
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.1f, 0.0f));
    EXPECT_FALSE(DisplaceMeshVertices(reject, {0, 1}, 0.1f, -1.0f));
    EXPECT_FALSE(DisplaceMeshVertices(
        reject, {0, 1}, std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FLOAT_EQ(reject.GetVertices()[0].position.z, 0.0f);

    std::vector<MeshModifier> mods{
        {MeshModifierType::Displace, 0.1f, true, 0, 1u, 1u, 2.0f}};
    Mesh modifierMesh = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    bool modifierMoved = false;
    for (const Vertex3D& v : modifierMesh.GetVertices())
        if (std::fabs(v.position.z) > 1e-6f) modifierMoved = true;
    EXPECT_TRUE(modifierMoved);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Displace");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["frequency"].get<float>(), 2.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_FLOAT_EQ(loaded[0].frequency, 2.0f);
    nlohmann::json legacy = json;
    legacy["modifiers"][0].erase("frequency");
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(legacy, loaded));
    EXPECT_FLOAT_EQ(loaded[0].frequency, 1.0f);
    nlohmann::json badFreq = json;
    badFreq["modifiers"][0]["frequency"] = 0.0f;
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badFreq, loaded));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Displace, 0.0f, true}));

    auto obj = std::make_shared<GameObject>("DisplaceObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    ViewportPanel vp("displace");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    for (uint32 v = 1; v < 4u; ++v)
        vp.AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
    ASSERT_TRUE(vp.DisplaceSelectedMeshVertices(0.1f, 2.0f));
    bool viewportMoved = false;
    for (const Vertex3D& v : mc->GetMesh()->GetVertices())
        if (std::fabs(v.position.z) > 1e-6f) viewportMoved = true;
    EXPECT_TRUE(viewportMoved);
    EXPECT_FALSE(vp.DisplaceSelectedMeshVertices(0.1f, 0.0f));
}

TEST(EditorMeshModifierSerialization, ScrewModifierEvaluationAndPersistence) {
    using namespace Engine;
    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::Screw), "Screw");
    std::vector<MeshModifier> mods{
        {MeshModifierType::Screw, 360.0f, true, 2, 1u, 4u, 1.0f, 1.0f}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh screwed = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(screwed, mods));
    EXPECT_EQ(screwed.GetVertexCount(), 20u);
    EXPECT_EQ(screwed.GetIndexCount(), 102u);
    ASSERT_TRUE(ValidateMeshIndices(screwed));
    const auto loops = FindMeshBoundaryLoops(screwed);
    ASSERT_EQ(loops.size(), 1u);
    EXPECT_EQ(loops[0].vertices.size(), 4u);
    for (float level : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        int count = 0;
        for (const Vertex3D& v : screwed.GetVertices())
            if (std::fabs(v.position.z - level) < 1e-4f) ++count;
        EXPECT_EQ(count, 4) << "modifier level " << level;
    }

    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "Screw");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["screwOffset"].get<float>(), 1.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::Screw);
    EXPECT_FLOAT_EQ(loaded[0].amount, 360.0f);
    EXPECT_FLOAT_EQ(loaded[0].screwOffset, 1.0f);
    EXPECT_EQ(loaded[0].segments, 4u);

    nlohmann::json legacy = json;
    legacy["modifiers"][0].erase("screwOffset");
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(legacy, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_FLOAT_EQ(loaded[0].screwOffset, 0.0f);
    Mesh spun = MakeUnitOpenQuad();
    ASSERT_TRUE(ApplyMeshModifierStack(spun, loaded));
    EXPECT_EQ(spun.GetVertexCount(), 20u);
    EXPECT_EQ(spun.GetIndexCount(), 102u);
    for (const Vertex3D& v : spun.GetVertices())
        EXPECT_NEAR(v.position.z, 0.0f, 1e-4f);

    nlohmann::json badScrew = json;
    badScrew["modifiers"][0]["screwOffset"] = "nope";
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(badScrew, loaded));
    EXPECT_FALSE(ValidateMeshModifier({MeshModifierType::Screw, 0.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::Screw, 90.0f, true, 2, 1u, 4u, 1.0f,
         std::numeric_limits<float>::quiet_NaN()}));
    Mesh rejected = MakeUnitOpenQuad();
    EXPECT_FALSE(ApplyMeshModifierStack(
        rejected, {{MeshModifierType::Screw, 0.0f, true}}));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);
    EXPECT_EQ(rejected.GetIndexCount(), 6u);
    std::vector<MeshModifier> badStack{
        {MeshModifierType::Screw, 360.0f, true, 2, 1u, 4u, 1.0f, 1.0f}};
    badStack[0].screwOffset = 0.0f;
    badStack[0].amount = 0.0f;
    nlohmann::json untouched;
    EXPECT_FALSE(SerializeMeshModifierStackToJson(badStack, untouched));
}

TEST(EditorMeshModifierSerialization, EdgeSplitModifierAndViewport) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    box.SetVertexFlags({1, 2, 3, 4, 5, 6, 7, 8});
    ASSERT_TRUE(SplitMeshBySharpEdges(box, 45.0f));
    EXPECT_EQ(box.GetVertexCount(), 24u);
    EXPECT_EQ(box.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(box));
    EXPECT_EQ(box.GetVertexFlags().size(), 24u);
    for (uint32 flag : box.GetVertexFlags())
        EXPECT_GE(flag, 1u);
    Mesh unchanged = MakeWeldedBox();
    ASSERT_TRUE(SplitMeshBySharpEdges(unchanged, 100.0f));
    EXPECT_EQ(unchanged.GetVertexCount(), 8u);
    EXPECT_EQ(unchanged.GetIndexCount(), 36u);
    Mesh rejected = MakeWeldedBox();
    EXPECT_FALSE(SplitMeshBySharpEdges(
        rejected, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(SplitMeshBySharpEdges(rejected, -1.0f));
    EXPECT_FALSE(SplitMeshBySharpEdges(rejected, 181.0f));
    EXPECT_EQ(rejected.GetVertexCount(), 8u);
    std::vector<Vertex3D> flatVerts(3);
    flatVerts[0].position = Vec3(0, 0, 0);
    flatVerts[1].position = Vec3(0, 0, 0);
    flatVerts[2].position = Vec3(0, 0, 0);
    Mesh degenerate(flatVerts, {0, 1, 2});
    EXPECT_FALSE(SplitMeshBySharpEdges(degenerate, 45.0f));
    Mesh emptyFaces;
    EXPECT_FALSE(SplitMeshBySharpEdges(emptyFaces, 45.0f));

    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::EdgeSplit),
                 "EdgeSplit");
    std::vector<MeshModifier> mods{
        {MeshModifierType::EdgeSplit, 45.0f, true}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh modifierMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    EXPECT_EQ(modifierMesh.GetVertexCount(), 24u);
    EXPECT_EQ(modifierMesh.GetIndexCount(), 36u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(), "EdgeSplit");
    EXPECT_FLOAT_EQ(json["modifiers"][0]["amount"].get<float>(), 45.0f);
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::EdgeSplit);
    EXPECT_FLOAT_EQ(loaded[0].amount, 45.0f);
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::EdgeSplit, 200.0f, true}));
    EXPECT_FALSE(ValidateMeshModifier(
        {MeshModifierType::EdgeSplit, -1.0f, true}));
    Mesh noOpMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(
        noOpMesh, {{MeshModifierType::EdgeSplit, 100.0f, true}}));
    EXPECT_EQ(noOpMesh.GetVertexCount(), 8u);

    auto obj = std::make_shared<GameObject>("EdgeSplitObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("edge-split");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.EdgeSplitSelectedMesh(45.0f));
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.EdgeSplitSelectedMesh(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 24u);
}

TEST(EditorMeshModifierSerialization, ConvexHullOperationAndModifier) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    box.SetVertexFlags({1, 2, 3, 4, 5, 6, 7, 8});
    Mesh hull;
    ASSERT_TRUE(ComputeMeshConvexHull(box, hull));
    EXPECT_EQ(box.GetVertexCount(), 8u);
    EXPECT_EQ(hull.GetVertexCount(), 8u);
    EXPECT_EQ(hull.GetIndexCount(), 36u);
    EXPECT_TRUE(ValidateMeshIndices(hull));
    EXPECT_EQ(hull.GetVertexFlags().size(), 8u);
    MeshStatistics stats;
    ASSERT_TRUE(ComputeMeshStatistics(hull, stats));
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_EQ(stats.triangleCount, 12u);
    EXPECT_GT(stats.signedVolume, 7.0f);
    bool sawZero = false, sawOne = false;
    for (const Vertex3D& v : hull.GetVertices()) {
        if (v.position.x == -1.0f && v.position.y == -1.0f &&
            v.position.z == -1.0f)
            sawZero = true;
        if (v.position.x == 1.0f && v.position.y == 1.0f &&
            v.position.z == 1.0f)
            sawOne = true;
    }
    EXPECT_TRUE(sawZero);
    EXPECT_TRUE(sawOne);

    // Interior point is dropped; face-center coplanar point is excluded.
    std::vector<Vertex3D> cubeVerts(10);
    cubeVerts[0].position = Vec3(-1, -1, -1);
    cubeVerts[1].position = Vec3(1, -1, -1);
    cubeVerts[2].position = Vec3(1, 1, -1);
    cubeVerts[3].position = Vec3(-1, 1, -1);
    cubeVerts[4].position = Vec3(-1, -1, 1);
    cubeVerts[5].position = Vec3(1, -1, 1);
    cubeVerts[6].position = Vec3(1, 1, 1);
    cubeVerts[7].position = Vec3(-1, 1, 1);
    cubeVerts[8].position = Vec3(0, 0, 0);      // interior
    cubeVerts[9].position = Vec3(0, 0, 1);      // center of the +Z face
    for (Vertex3D& v : cubeVerts) v.normal = Vec3(0, 0, 1);
    Mesh cubeWithExtras(cubeVerts,
                        {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
                         0, 1, 5, 0, 5, 4, 3, 6, 2, 3, 7, 6,
                         0, 7, 3, 0, 4, 7, 1, 2, 6, 1, 6, 5});
    Mesh cubeHull;
    ASSERT_TRUE(ComputeMeshConvexHull(cubeWithExtras, cubeHull));
    EXPECT_EQ(cubeHull.GetVertexCount(), 8u);
    EXPECT_EQ(cubeHull.GetIndexCount(), 36u);
    ASSERT_TRUE(ComputeMeshStatistics(cubeHull, stats));
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_EQ(stats.triangleCount, 12u);

    Mesh sentinel = MakeUnitOpenQuad();
    EXPECT_FALSE(ComputeMeshConvexHull(MakeUnitOpenQuad(), sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);
    Mesh invalid(box.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(ComputeMeshConvexHull(invalid, sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);
    std::vector<Vertex3D> nanVerts = box.GetVertices();
    nanVerts[3].position.x = std::numeric_limits<float>::quiet_NaN();
    Mesh nanMesh(nanVerts, box.GetIndices());
    EXPECT_FALSE(ComputeMeshConvexHull(nanMesh, sentinel));
    EXPECT_EQ(sentinel.GetVertexCount(), 4u);

    EXPECT_STREQ(MeshModifierTypeName(MeshModifierType::ConvexHull),
                 "ConvexHull");
    std::vector<MeshModifier> mods{{MeshModifierType::ConvexHull, 0.0f, true}};
    ASSERT_TRUE(ValidateMeshModifier(mods[0]));
    Mesh modifierMesh = MakeWeldedBox();
    ASSERT_TRUE(ApplyMeshModifierStack(modifierMesh, mods));
    EXPECT_EQ(modifierMesh.GetVertexCount(), 8u);
    EXPECT_EQ(modifierMesh.GetIndexCount(), 36u);
    nlohmann::json json;
    ASSERT_TRUE(SerializeMeshModifierStackToJson(mods, json));
    EXPECT_EQ(json["modifiers"][0]["type"].get<std::string>(),
               "ConvexHull");
    std::vector<MeshModifier> loaded;
    ASSERT_TRUE(DeserializeMeshModifierStackFromJson(json, loaded));
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_EQ(loaded[0].type, MeshModifierType::ConvexHull);
    EXPECT_FALSE(DeserializeMeshModifierStackFromJson(
        [] {
            nlohmann::json bad;
            bad["version"] = 1;
            bad["modifiers"] = nlohmann::json::array();
            nlohmann::json entry;
            entry["type"] = "NotAHull";
            entry["enabled"] = true;
            entry["amount"] = 0.0f;
            entry["axis"] = 0;
            entry["count"] = 1;
            entry["segments"] = 1;
            bad["modifiers"].push_back(entry);
            return bad;
        }(),
        loaded));

    auto obj = std::make_shared<GameObject>("HullObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(MakeWeldedBox()));
    ViewportPanel vp("convex-hull");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    ASSERT_TRUE(vp.ConvexHullSelectedMesh());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 36u);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());

    mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
    EXPECT_FALSE(vp.ConvexHullSelectedMesh());
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
}

TEST(EditorMeshSort, SortsVerticesFacesAndMaterials) {
    using namespace Engine;
    // Two quad faces along X with reversed vertex order per face.
    std::vector<Vertex3D> vertices(6);
    vertices[0].position = Vec3(2, 0, 0); // far
    vertices[1].position = Vec3(3, 0, 0);
    vertices[2].position = Vec3(2, 1, 0);
    vertices[3].position = Vec3(0, 0, 0); // near
    vertices[4].position = Vec3(1, 0, 0);
    vertices[5].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    vertices[0].color = Vec4(9, 0, 0, 1);
    Mesh mesh(vertices, {0, 1, 2, 3, 4, 5});
    mesh.SetVertexFlags({10, 11, 12, 13, 14, 15});
    ASSERT_TRUE(SortMeshVerticesByAxis(mesh, Vec3(0, 0, 0), 0, false));
    // Stable ascending by x: v3,v5 (x=0), v4 (x=1), v0,v2 (x=2), v1 (x=3).
    EXPECT_EQ(mesh.GetVertices()[0].position.x, 0.0f);
    EXPECT_EQ(mesh.GetVertices()[1].position.x, 0.0f);
    EXPECT_EQ(mesh.GetVertices()[2].position.x, 1.0f);
    EXPECT_EQ(mesh.GetVertices()[3].position.x, 2.0f);
    EXPECT_EQ(mesh.GetVertices()[4].position.x, 2.0f);
    EXPECT_EQ(mesh.GetVertices()[5].position.x, 3.0f);
    EXPECT_EQ(mesh.GetVertexFlags(),
              (std::vector<uint8_t>{13, 15, 14, 10, 12, 11}));
    // Old triangles (0,1,2),(3,4,5) remap through order [3,5,4,0,2,1].
    EXPECT_EQ(mesh.GetIndices(),
              (std::vector<uint32>{3, 5, 4, 0, 2, 1}));
    EXPECT_TRUE(ValidateMeshIndices(mesh));
    EXPECT_FALSE(SortMeshVerticesByAxis(mesh, Vec3(0, 0, 0), 0, false));

    Mesh faceMesh = MakeUnitOpenQuad(0.0f, false);
    std::vector<Vertex3D> wide(6);
    wide[0].position = Vec3(5, 0, 0);
    wide[1].position = Vec3(6, 0, 0);
    wide[2].position = Vec3(5, 1, 0);
    wide[3].position = Vec3(0, 0, 0);
    wide[4].position = Vec3(1, 0, 0);
    wide[5].position = Vec3(0, 1, 0);
    for (Vertex3D& v : wide) v.normal = Vec3(0, 0, 1);
    Mesh faces(wide, {0, 1, 2, 3, 4, 5});
    ASSERT_TRUE(AssignMeshFaceMaterial(faces, {0}, 7u));
    ASSERT_TRUE(AssignMeshFaceMaterial(faces, {1}, 3u));
    ASSERT_TRUE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, false));
    ASSERT_EQ(faces.GetIndices(), (std::vector<uint32>{3, 4, 5, 0, 1, 2}));
    ASSERT_EQ(faces.GetSpans().size(), 2u);
    EXPECT_EQ(faces.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(faces.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(faces.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(faces.GetSpans()[1].materialIndex, 7u);
    EXPECT_EQ(faces.GetSpans()[1].firstIndex, 3u);
    EXPECT_FALSE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, false));
    ASSERT_TRUE(SortMeshFacesByAxis(faces, Vec3(0, 0, 0), 0, true));
    EXPECT_EQ(faces.GetSpans()[0].materialIndex, 7u);

    Mesh singleMat = MakeUnitOpenQuad(0.0f, false);
    ASSERT_TRUE(AssignMeshFaceMaterial(singleMat, {0, 1}, 4u));
    Mesh interleaved = MakeUnitOpenQuad(0.0f, false);
    std::vector<uint32> shuffled = {0, 1, 2, 0, 2, 3};
    interleaved.SetIndices(shuffled);
    ASSERT_TRUE(AssignMeshFaceMaterial(interleaved, {0}, 5u));
    ASSERT_TRUE(AssignMeshFaceMaterial(interleaved, {1}, 2u));
    ASSERT_TRUE(SortMeshFacesByMaterial(interleaved));
    ASSERT_EQ(interleaved.GetSpans().size(), 2u);
    EXPECT_EQ(interleaved.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(interleaved.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(interleaved.GetSpans()[1].materialIndex, 5u);
    EXPECT_EQ(interleaved.GetSpans()[1].firstIndex, 3u);
    EXPECT_TRUE(ValidateMeshIndices(interleaved));
    EXPECT_FALSE(SortMeshFacesByMaterial(singleMat)) // single material
        << "single material must reject as a no-op";

    Mesh rejected = MakeUnitOpenQuad();
    EXPECT_FALSE(SortMeshVerticesByAxis(
        rejected, Vec3(std::numeric_limits<float>::quiet_NaN(), 0, 0), 0,
        false));
    EXPECT_FALSE(SortMeshVerticesByAxis(rejected, Vec3(0, 0, 0), 3, false));
    EXPECT_FALSE(SortMeshFacesByAxis(rejected, Vec3(0, 0, 0), -1, false));
    Mesh invalid(rejected.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(SortMeshVerticesByAxis(invalid, Vec3(0, 0, 0), 0, false));
    EXPECT_FALSE(SortMeshFacesByAxis(invalid, Vec3(0, 0, 0), 0, false));
    EXPECT_FALSE(SortMeshFacesByMaterial(invalid));
    Mesh empty(rejected.GetVertices(), {});
    EXPECT_FALSE(SortMeshFacesByAxis(empty, Vec3(0, 0, 0), 0, false));
    EXPECT_EQ(rejected.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("SortObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("sort-elements");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    ASSERT_TRUE(vp.SortSelectedMeshVertices(0, true));
    EXPECT_EQ(mc->GetMesh()->GetVertices()[0].position.x, 3.0f);
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SortSelectedMeshVertices(0, true));
    mc->SetMesh(std::make_shared<Mesh>(faces));
    ASSERT_TRUE(vp.SortSelectedMeshFaces(0, false));
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 3u);
    EXPECT_FALSE(vp.SortSelectedMeshFacesByMaterial());
    // A fresh unsorted copy for the viewport material sort.
    Mesh freshInterleaved = MakeUnitOpenQuad(0.0f, false);
    freshInterleaved.SetIndices(shuffled);
    ASSERT_TRUE(AssignMeshFaceMaterial(freshInterleaved, {0}, 5u));
    ASSERT_TRUE(AssignMeshFaceMaterial(freshInterleaved, {1}, 2u));
    mc->SetMesh(std::make_shared<Mesh>(freshInterleaved));
    ASSERT_TRUE(vp.SortSelectedMeshFacesByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(mc->GetMesh()->GetSpans()[1].materialIndex, 5u);
}

TEST(EditorMeshComponents, SplitRemoveSmallAndKeepLargest) {
    using namespace Engine;
    auto makeTwoParts = []() {
        std::vector<Vertex3D> vertices(7);
        vertices[0].position = Vec3(0, 0, 0);
        vertices[1].position = Vec3(1, 0, 0);
        vertices[2].position = Vec3(1, 1, 0);
        vertices[3].position = Vec3(0, 1, 0);
        vertices[4].position = Vec3(5, 0, 0);
        vertices[5].position = Vec3(6, 0, 0);
        vertices[6].position = Vec3(5, 1, 0);
        for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
        return Mesh(vertices,
                    std::vector<uint32>{0, 1, 2, 0, 2, 3, 4, 5, 6});
    };
    Mesh mesh = makeTwoParts();
    std::vector<Mesh> parts;
    ASSERT_TRUE(SplitMeshIntoComponents(mesh, parts));
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0].GetVertexCount(), 4u);
    EXPECT_EQ(parts[0].GetIndexCount(), 6u);
    EXPECT_EQ(parts[1].GetVertexCount(), 3u);
    EXPECT_EQ(parts[1].GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    EXPECT_TRUE(ValidateMeshIndices(parts[1]));

    Mesh cleaned = makeTwoParts();
    ASSERT_TRUE(RemoveSmallMeshComponents(cleaned, 4u));
    EXPECT_EQ(cleaned.GetVertexCount(), 4u);
    EXPECT_EQ(cleaned.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(cleaned));
    for (const Vertex3D& v : cleaned.GetVertices())
        EXPECT_LE(v.position.x, 1.0f);
    Mesh noOp = makeTwoParts();
    EXPECT_FALSE(RemoveSmallMeshComponents(noOp, 1u));
    EXPECT_EQ(noOp.GetVertexCount(), 7u);
    EXPECT_FALSE(RemoveSmallMeshComponents(noOp, 0u));
    EXPECT_EQ(noOp.GetVertexCount(), 7u);

    Mesh largest = makeTwoParts();
    ASSERT_TRUE(KeepLargestMeshComponent(largest));
    EXPECT_EQ(largest.GetVertexCount(), 4u);
    EXPECT_EQ(largest.GetIndexCount(), 6u);
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(KeepLargestMeshComponent(single));
    EXPECT_FALSE(RemoveSmallMeshComponents(single, 4u));
    EXPECT_EQ(single.GetVertexCount(), 4u);

    auto obj = std::make_shared<GameObject>("ComponentsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(makeTwoParts()));
    ViewportPanel vp("components");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.RemoveSmallSelectedMeshComponents(4u));
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_FALSE(vp.RemoveSmallSelectedMeshComponents(4u));
    mc->SetMesh(std::make_shared<Mesh>(makeTwoParts()));
    ASSERT_TRUE(vp.KeepLargestSelectedMeshComponent());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
}

TEST(EditorMeshSeparation, SeparateFacesPreservesAttributesAndViewport) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(5);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    vertices[4].position = Vec3(9, 9, 9);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const std::vector<uint32> indices{0, 2, 1, 0, 3, 2};
    Mesh source(vertices, indices);
    source.SetVertexFlags({1, 2, 4, 8, 16});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 3u));
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {1}, 7u));

    Mesh separated;
    Mesh remaining;
    ASSERT_TRUE(SeparateMeshFaces(source, {0}, separated, remaining));
    EXPECT_EQ(source.GetVertexCount(), 5u);
    EXPECT_EQ(source.GetIndexCount(), 6u);
    ASSERT_EQ(separated.GetVertexCount(), 3u);
    ASSERT_EQ(separated.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(separated));
    EXPECT_EQ(separated.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 4}));
    ASSERT_EQ(separated.GetSpans().size(), 1u);
    EXPECT_EQ(separated.GetSpans()[0].materialIndex, 3u);
    EXPECT_EQ(separated.GetSpans()[0].indexCount, 3u);

    ASSERT_EQ(remaining.GetVertexCount(), 4u);
    ASSERT_EQ(remaining.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(remaining));
    EXPECT_EQ(remaining.GetVertexFlags(), (std::vector<uint8_t>{1, 4, 8, 16}));
    ASSERT_EQ(remaining.GetSpans().size(), 1u);
    EXPECT_EQ(remaining.GetSpans()[0].materialIndex, 7u);
    EXPECT_EQ(remaining.GetSpans()[0].indexCount, 3u);
    EXPECT_NEAR(remaining.GetVertices()[3].position.x, 9.0f, 1e-5f);
    for (int i = 0; i < 3; ++i)
        EXPECT_LT(remaining.GetVertices()[i].position.x, 2.0f);

    Mesh sentinelSeparated = MakeUnitOpenQuad();
    Mesh sentinelRemaining = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshFaces(source, {}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {2}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {0, 0, 1}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_FALSE(SeparateMeshFaces(source, {0, 1}, sentinelSeparated,
                                   sentinelRemaining));
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(SeparateMeshFaces(invalid, {0}, sentinelSeparated,
                                   sentinelRemaining));
    EXPECT_EQ(sentinelSeparated.GetVertexCount(), 4u);
    EXPECT_EQ(sentinelSeparated.GetIndexCount(), 6u);
    EXPECT_EQ(sentinelRemaining.GetVertexCount(), 4u);
    EXPECT_EQ(sentinelRemaining.GetIndexCount(), 6u);

    auto obj = std::make_shared<GameObject>("Body");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh viewportSource(vertices, indices);
    ASSERT_TRUE(AssignMeshFaceMaterial(viewportSource, {0}, 3u));
    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    ViewportPanel vp("separate");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    Mesh captured;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateMeshCallback(
        [&](const Mesh& mesh, const std::string& name) {
            captured = mesh;
            capturedName = name;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "Body Separated");
    EXPECT_EQ(captured.GetVertexCount(), 3u);
    EXPECT_EQ(captured.GetIndexCount(), 3u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(*mc->GetMesh()));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());

    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    vp.SetSelectedSubElement({SelectionMode::Face, 0, 0, 0.0f});
    vp.SetSeparateMeshCallback(
        [&](const Mesh&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);
    vp.SetSeparateMeshCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 5u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SeparateSelectedMeshFaces());
}

TEST(EditorMeshSeparation, SeparateByMaterialAndViewportCallback) {
    using namespace Engine;
    Mesh source = MakeUnitOpenQuad();
    source.SetVertexFlags({1, 2, 3, 4});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 2u));
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {1}, 5u));
    Mesh base;
    std::vector<Mesh> parts;
    ASSERT_TRUE(SeparateMeshByMaterial(source, base, parts));
    EXPECT_EQ(source.GetVertexCount(), 4u);
    EXPECT_EQ(source.GetIndexCount(), 6u);
    ASSERT_EQ(base.GetVertexCount(), 3u);
    ASSERT_EQ(base.GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(base));
    EXPECT_EQ(base.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 3}));
    ASSERT_EQ(base.GetSpans().size(), 1u);
    EXPECT_EQ(base.GetSpans()[0].materialIndex, 2u);
    EXPECT_EQ(base.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(base.GetSpans()[0].indexCount, 3u);
    ASSERT_EQ(parts.size(), 1u);
    ASSERT_EQ(parts[0].GetVertexCount(), 3u);
    ASSERT_EQ(parts[0].GetIndexCount(), 3u);
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    EXPECT_EQ(parts[0].GetVertexFlags(), (std::vector<uint8_t>{1, 3, 4}));
    ASSERT_EQ(parts[0].GetSpans().size(), 1u);
    EXPECT_EQ(parts[0].GetSpans()[0].materialIndex, 5u);
    EXPECT_EQ(parts[0].GetSpans()[0].indexCount, 3u);

    Mesh sentinelBase = MakeUnitOpenQuad();
    std::vector<Mesh> sentinelParts{MakeUnitOpenQuad()};
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshByMaterial(single, sentinelBase, sentinelParts));
    ASSERT_TRUE(AssignMeshFaceMaterial(single, {0, 1}, 3u));
    EXPECT_FALSE(SeparateMeshByMaterial(single, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);
    Mesh invalid(source.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(SeparateMeshByMaterial(invalid, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);

    auto obj = std::make_shared<GameObject>("MatObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(source));
    ViewportPanel vp("separate-by-material");
    vp.SetSelectedObject(obj);
    std::vector<Mesh> capturedParts;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>& separatedParts,
            const std::string& suggestedName) {
            capturedParts = separatedParts;
            capturedName = suggestedName;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "MatObject Mat");
    ASSERT_EQ(capturedParts.size(), 1u);
    EXPECT_EQ(capturedParts[0].GetVertexCount(), 3u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 3u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 3}));
    ASSERT_EQ(mc->GetMesh()->GetSpans().size(), 1u);
    EXPECT_EQ(mc->GetMesh()->GetSpans()[0].materialIndex, 2u);
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(calls, 1);

    mc->SetMesh(std::make_shared<Mesh>(source));
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    vp.SetSeparateLoosePartsCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshByMaterial());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
}

TEST(EditorMeshSelectionTools, SelectsFacesByMaterialSpans) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    MeshSpan slotA;
    slotA.firstIndex = 0;
    slotA.indexCount = 18;
    slotA.materialIndex = 2;
    MeshSpan slotB;
    slotB.firstIndex = 18;
    slotB.indexCount = 18;
    slotB.materialIndex = 5;
    box.SetSpans({slotA, slotB});
    std::vector<uint32> faces{99u};
    ASSERT_TRUE(FindMeshFacesByMaterial(box, 2, faces));
    EXPECT_EQ(faces, (std::vector<uint32>{0u, 1u, 2u, 3u, 4u, 5u}));
    ASSERT_TRUE(FindMeshFacesByMaterial(box, 5, faces));
    EXPECT_EQ(faces, (std::vector<uint32>{6u, 7u, 8u, 9u, 10u, 11u}));
    faces = {77u};
    EXPECT_FALSE(FindMeshFacesByMaterial(box, 9, faces));
    EXPECT_EQ(faces, std::vector<uint32>{77u});
    Mesh noSpans = MakeWeldedBox();
    EXPECT_FALSE(FindMeshFacesByMaterial(noSpans, 0, faces));
    EXPECT_EQ(faces, std::vector<uint32>{77u});
    Mesh invalid(box.GetVertices(), std::vector<uint32>{0, 1, 9});
    EXPECT_FALSE(FindMeshFacesByMaterial(invalid, 0, faces));
    EXPECT_EQ(faces, std::vector<uint32>{77u});
    Mesh clamped = MakeWeldedBox();
    MeshSpan tail;
    tail.firstIndex = 30;
    tail.indexCount = 100;
    tail.materialIndex = 3;
    clamped.SetSpans({tail});
    ASSERT_TRUE(FindMeshFacesByMaterial(clamped, 3, faces));
    EXPECT_EQ(faces, (std::vector<uint32>{10u, 11u}));

    auto obj = std::make_shared<GameObject>("MaterialFacesObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(box));
    ViewportPanel vp("material-face-selection");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshFacesByMaterial(5));
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 6u);
    EXPECT_EQ(vp.GetSelectedSubElements().front().triangle, 6u);
    EXPECT_EQ(vp.GetSelectedSubElements().back().triangle, 11u);
    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(9));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 6u);
    vp.SetSelectionMode(SelectionMode::Vertex);
    EXPECT_FALSE(vp.SelectMeshFacesByMaterial(2));
}

TEST(EditorMeshSelectionTools, InteriorFacesSelection) {
    using namespace Engine;
    // Plain welded box: no face has all edges with three or more users.
    Mesh box = MakeWeldedBox();
    MeshSelectionElements elements;
    EXPECT_FALSE(FindMeshInteriorFaces(box, elements));

    // Duplicate face 6 (3,6,2): its edges now have three users each, so
    // both the original and the duplicate count as interior.
    std::vector<uint32> doubled = box.GetIndices();
    doubled.push_back(3);
    doubled.push_back(6);
    doubled.push_back(2);
    Mesh doubledMesh(box.GetVertices(), doubled);
    ASSERT_TRUE(FindMeshInteriorFaces(doubledMesh, elements));
    EXPECT_EQ(elements.faces, (std::vector<uint32>{6u, 12u}));
    EXPECT_EQ(elements.vertices,
              (std::vector<uint32>{2u, 3u, 6u}));
    EXPECT_EQ(elements.edges, (std::vector<uint32>{18u, 19u, 20u, 36u, 37u, 38u}));

    // The output argument is untouched on failure.
    MeshSelectionElements sentinel;
    sentinel.faces = {99u};
    EXPECT_FALSE(FindMeshInteriorFaces(box, sentinel));
    EXPECT_EQ(sentinel.faces, (std::vector<uint32>{99u}));
    Mesh invalid(box.GetVertices(), {0, 1, 9});
    EXPECT_FALSE(FindMeshInteriorFaces(invalid, sentinel));
    Mesh empty(box.GetVertices(), {});
    EXPECT_FALSE(FindMeshInteriorFaces(empty, sentinel));

    // Viewport wrappers: face mode selects both faces, vertex mode the
    // three corners, and the plain box rejects.
    auto obj = std::make_shared<GameObject>("InteriorObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(doubledMesh));
    ViewportPanel vp("interior-faces");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Face);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 2u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].triangle, 6u);
    EXPECT_EQ(vp.GetSelectedSubElements()[1].triangle, 12u);
    vp.SetSelectionMode(SelectionMode::Vertex);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 3u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 2u);
    vp.SetSelectionMode(SelectionMode::Edge);
    ASSERT_TRUE(vp.SelectMeshInteriorFaces());
    ASSERT_EQ(vp.GetSelectedSubElements().size(), 6u);
    EXPECT_EQ(vp.GetSelectedSubElements()[0].index, 18u);
    mc->SetMesh(std::make_shared<Mesh>(box));
    EXPECT_FALSE(vp.SelectMeshInteriorFaces());
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshInteriorFaces());
}

TEST(EditorMeshSelectionTools, ShortestVertexPathAndViewportSelection) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(6);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(2, 0, 0);
    vertices[3].position = Vec3(3, 0, 0);
    vertices[4].position = Vec3(1.5f, 2, 0);
    vertices[5].position = Vec3(10, 10, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    Mesh mesh(vertices, {4, 0, 1, 4, 1, 2, 4, 2, 3});

    std::vector<uint32> path;
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 0, 3, path));
    EXPECT_EQ(path, (std::vector<uint32>{0, 1, 2, 3}));
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 0, 4, path));
    EXPECT_EQ(path, (std::vector<uint32>{0, 4}));
    ASSERT_TRUE(FindMeshShortestVertexPath(mesh, 2, 2, path));
    EXPECT_EQ(path, (std::vector<uint32>{2}));

    path = {99u};
    EXPECT_FALSE(FindMeshShortestVertexPath(mesh, 0, 5, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));
    EXPECT_FALSE(FindMeshShortestVertexPath(mesh, 0, 9, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(FindMeshShortestVertexPath(invalid, 0, 1, path));
    EXPECT_EQ(path, (std::vector<uint32>{99u}));

    auto obj = std::make_shared<GameObject>("PathObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(mesh));
    ViewportPanel vp("shortest-path");
    vp.SetSelectedObject(obj);
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    vp.AddSelectedSubElement({SelectionMode::Vertex, 3, 0, 0.0f});
    ASSERT_TRUE(vp.SelectMeshShortestPathBetweenSelected());
    auto selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 4u);
    for (size_t i = 0; i < selected.size(); ++i) {
        EXPECT_EQ(selected[i].mode, SelectionMode::Vertex);
        EXPECT_EQ(selected[i].index, static_cast<uint32>(i));
    }
    ASSERT_EQ(vp.GetSelectedSubElement().index, 3u);
    EXPECT_FALSE(vp.GetSelectedSubElements().empty());

    vp.SetSelectedSubElement({SelectionMode::Vertex, 1, 0, 0.0f});
    EXPECT_FALSE(vp.SelectMeshShortestPathBetweenSelected());
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 1u);

    ASSERT_TRUE(vp.SelectMeshShortestVertexPath(0, 4, false));
    selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected[0].index, 0u);
    EXPECT_EQ(selected[1].index, 4u);
    ASSERT_TRUE(vp.SelectMeshShortestVertexPath(0, 3, true));
    selected = vp.GetSelectedSubElements();
    ASSERT_EQ(selected.size(), 5u);
    bool hasLooseFour = false;
    for (const auto& hit : selected)
        if (hit.index == 4u) hasLooseFour = true;
    EXPECT_TRUE(hasLooseFour);
    EXPECT_FALSE(vp.SelectMeshShortestVertexPath(0, 5, false));
    EXPECT_EQ(vp.GetSelectedSubElements().size(), 5u);
    vp.SetSelectionMode(SelectionMode::Object);
    EXPECT_FALSE(vp.SelectMeshShortestVertexPath(0, 3, false));
    EXPECT_FALSE(vp.SelectMeshShortestPathBetweenSelected());
}

TEST(EditorMeshAnalysis, StatisticsManifoldOpenConflictsAndViewport) {
    using namespace Engine;
    std::vector<Vertex3D> tetraVerts(4);
    tetraVerts[0].position = Vec3(0, 0, 0);
    tetraVerts[1].position = Vec3(1, 0, 0);
    tetraVerts[2].position = Vec3(0, 1, 0);
    tetraVerts[3].position = Vec3(0, 0, 1);
    for (Vertex3D& v : tetraVerts) v.normal = Vec3(0, 0, 1);
    Mesh tetra(tetraVerts,
               {0, 2, 1, 0, 1, 3, 1, 2, 3, 0, 3, 2});
    MeshStatistics stats;
    ASSERT_TRUE(ComputeMeshStatistics(tetra, stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 4u);
    EXPECT_EQ(stats.edgeCount, 6u);
    EXPECT_EQ(stats.boundaryEdgeCount, 0u);
    EXPECT_EQ(stats.nonManifoldEdgeCount, 0u);
    EXPECT_EQ(stats.windingConflictEdgeCount, 0u);
    EXPECT_EQ(stats.looseVertexCount, 0u);
    EXPECT_EQ(stats.connectedComponentCount, 1u);
    EXPECT_EQ(stats.degenerateTriangleCount, 0u);
    EXPECT_EQ(stats.eulerCharacteristic, 2);
    EXPECT_TRUE(stats.isClosedManifold);
    EXPECT_NEAR(stats.surfaceArea, 1.5f + 0.8660254f, 1e-4f);
    EXPECT_NEAR(stats.signedVolume, 1.0f / 6.0f, 1e-4f);
    EXPECT_NEAR(stats.boundsMin.x, 0.0f, 1e-6f);
    EXPECT_NEAR(stats.boundsMax.x, 1.0f, 1e-6f);
    EXPECT_NEAR(stats.boundsSize.y, 1.0f, 1e-6f);

    std::vector<Vertex3D> openVerts(4);
    openVerts[0].position = Vec3(0, 0, 0);
    openVerts[1].position = Vec3(1, 0, 0);
    openVerts[2].position = Vec3(0, 1, 0);
    openVerts[3].position = Vec3(5, 5, 5);
    Mesh open(openVerts, {0, 1, 2});
    ASSERT_TRUE(ComputeMeshStatistics(open, stats));
    EXPECT_EQ(stats.vertexCount, 4u);
    EXPECT_EQ(stats.triangleCount, 1u);
    EXPECT_EQ(stats.edgeCount, 3u);
    EXPECT_EQ(stats.boundaryEdgeCount, 3u);
    EXPECT_EQ(stats.looseVertexCount, 1u);
    EXPECT_EQ(stats.connectedComponentCount, 2u);
    EXPECT_EQ(stats.eulerCharacteristic, 2);
    EXPECT_NEAR(stats.surfaceArea, 0.5f, 1e-5f);
    EXPECT_NEAR(stats.signedVolume, 0.0f, 1e-5f);
    EXPECT_FALSE(stats.isClosedManifold);
    EXPECT_NEAR(stats.boundsMax.x, 5.0f, 1e-5f);

    std::vector<Vertex3D> conflictVerts(4);
    conflictVerts[0].position = Vec3(0, 0, 0);
    conflictVerts[1].position = Vec3(1, 0, 0);
    conflictVerts[2].position = Vec3(0, 1, 0);
    conflictVerts[3].position = Vec3(0, -1, 0);
    Mesh conflict(conflictVerts, {0, 1, 2, 0, 1, 3});
    ASSERT_TRUE(ComputeMeshStatistics(conflict, stats));
    EXPECT_EQ(stats.edgeCount, 5u);
    EXPECT_EQ(stats.boundaryEdgeCount, 4u);
    EXPECT_EQ(stats.windingConflictEdgeCount, 1u);
    EXPECT_FALSE(stats.isClosedManifold);

    std::vector<Vertex3D> nonManifoldVerts(5);
    nonManifoldVerts[0].position = Vec3(0, 0, 0);
    nonManifoldVerts[1].position = Vec3(1, 0, 0);
    nonManifoldVerts[2].position = Vec3(0, 1, 0);
    nonManifoldVerts[3].position = Vec3(0, -1, 0);
    nonManifoldVerts[4].position = Vec3(0, 0, 1);
    Mesh nonManifold(nonManifoldVerts,
                     {0, 1, 2, 0, 1, 3, 0, 1, 4});
    ASSERT_TRUE(ComputeMeshStatistics(nonManifold, stats));
    EXPECT_EQ(stats.edgeCount, 7u);
    EXPECT_EQ(stats.nonManifoldEdgeCount, 1u);
    EXPECT_FALSE(stats.isClosedManifold);

    MeshStatistics sentinel;
    sentinel.vertexCount = 77u;
    Mesh empty;
    EXPECT_FALSE(ComputeMeshStatistics(empty, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
    Mesh invalid(tetraVerts, {0, 1, 9});
    EXPECT_FALSE(ComputeMeshStatistics(invalid, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
    std::vector<Vertex3D> bad = tetraVerts;
    bad[2].position.x = std::numeric_limits<float>::quiet_NaN();
    Mesh nonFinite(bad, {0, 1, 2});
    EXPECT_FALSE(ComputeMeshStatistics(nonFinite, sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);

    auto obj = std::make_shared<GameObject>("StatsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(tetra));
    ViewportPanel vp("mesh-stats");
    MeshStatistics viewportStats;
    EXPECT_FALSE(vp.ComputeSelectedMeshStatistics(viewportStats));
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.ComputeSelectedMeshStatistics(viewportStats));
    EXPECT_EQ(viewportStats.vertexCount, 4u);
    EXPECT_EQ(viewportStats.triangleCount, 4u);
    EXPECT_TRUE(viewportStats.isClosedManifold);
    EXPECT_NEAR(viewportStats.signedVolume, 1.0f / 6.0f, 1e-4f);
    auto noMesh = std::make_shared<GameObject>("NoMesh");
    vp.SetSelectedObject(noMesh);
    EXPECT_FALSE(vp.ComputeSelectedMeshStatistics(sentinel));
    EXPECT_EQ(sentinel.vertexCount, 77u);
}

TEST(EditorMeshComponents, SeparateLoosePartsAndViewportCallback) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(8);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(1, 1, 0);
    vertices[3].position = Vec3(0, 1, 0);
    vertices[4].position = Vec3(5, 0, 0);
    vertices[5].position = Vec3(6, 0, 0);
    vertices[6].position = Vec3(5, 1, 0);
    vertices[7].position = Vec3(9, 9, 9);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    const std::vector<uint32> indices{0, 1, 2, 0, 2, 3, 4, 5, 6};
    const std::vector<uint8_t> flags{1, 2, 4, 8, 16, 32, 64, 128};
    Mesh source(vertices, indices);
    source.SetVertexFlags(flags);

    Mesh base;
    std::vector<Mesh> parts;
    ASSERT_TRUE(SeparateMeshLooseParts(source, base, parts));
    EXPECT_EQ(source.GetVertexCount(), 8u);
    EXPECT_EQ(source.GetIndexCount(), 9u);
    ASSERT_EQ(base.GetVertexCount(), 4u);
    ASSERT_EQ(base.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(base));
    EXPECT_EQ(base.GetVertexFlags(), (std::vector<uint8_t>{1, 2, 4, 8}));
    ASSERT_EQ(parts.size(), 2u);
    ASSERT_EQ(parts[0].GetVertexCount(), 3u);
    ASSERT_EQ(parts[0].GetIndexCount(), 3u);
    EXPECT_EQ(parts[0].GetVertexFlags(), (std::vector<uint8_t>{16, 32, 64}));
    EXPECT_TRUE(ValidateMeshIndices(parts[0]));
    ASSERT_EQ(parts[1].GetVertexCount(), 1u);
    EXPECT_EQ(parts[1].GetIndexCount(), 0u);
    EXPECT_EQ(parts[1].GetVertexFlags(), (std::vector<uint8_t>{128}));
    EXPECT_NEAR(parts[1].GetVertices()[0].position.x, 9.0f, 1e-5f);
    EXPECT_TRUE(ValidateMeshIndices(parts[1]));

    Mesh sentinelBase = MakeUnitOpenQuad();
    std::vector<Mesh> sentinelParts{MakeUnitOpenQuad()};
    Mesh single = MakeUnitOpenQuad();
    EXPECT_FALSE(SeparateMeshLooseParts(single, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);
    Mesh invalid(vertices, {0, 1, 9});
    EXPECT_FALSE(SeparateMeshLooseParts(invalid, sentinelBase, sentinelParts));
    EXPECT_EQ(sentinelBase.GetVertexCount(), 4u);
    ASSERT_EQ(sentinelParts.size(), 1u);
    EXPECT_EQ(sentinelParts[0].GetIndexCount(), 6u);

    std::vector<Vertex3D> twoTriVerts(6);
    twoTriVerts[0].position = Vec3(0, 0, 0);
    twoTriVerts[1].position = Vec3(1, 0, 0);
    twoTriVerts[2].position = Vec3(0, 1, 0);
    twoTriVerts[3].position = Vec3(5, 0, 0);
    twoTriVerts[4].position = Vec3(6, 0, 0);
    twoTriVerts[5].position = Vec3(5, 1, 0);
    Mesh equal( twoTriVerts, {0, 1, 2, 3, 4, 5});
    ASSERT_TRUE(SeparateMeshLooseParts(equal, base, parts));
    ASSERT_EQ(parts.size(), 1u);
    for (const Vertex3D& v : base.GetVertices())
        EXPECT_LT(v.position.x, 2.0f);
    for (const Vertex3D& v : parts[0].GetVertices())
        EXPECT_GT(v.position.x, 4.0f);

    auto obj = std::make_shared<GameObject>("PartsObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    Mesh viewportSource = source;
    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    ViewportPanel vp("loose-parts");
    vp.SetSelectedObject(obj);
    std::vector<Mesh> capturedParts;
    std::string capturedName;
    int calls = 0;
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>& separatedParts,
            const std::string& suggestedName) {
            capturedParts = separatedParts;
            capturedName = suggestedName;
            ++calls;
            return true;
        });
    ASSERT_TRUE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(capturedName, "PartsObject Part");
    ASSERT_EQ(capturedParts.size(), 2u);
    EXPECT_EQ(capturedParts[0].GetVertexCount(), 3u);
    EXPECT_EQ(capturedParts[1].GetVertexCount(), 1u);
    ASSERT_NE(mc->GetMesh(), nullptr);
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 4u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 6u);
    EXPECT_EQ(mc->GetMesh()->GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 4, 8}));
    EXPECT_TRUE(vp.GetSelectedSubElements().empty());
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(calls, 1);

    mc->SetMesh(std::make_shared<Mesh>(viewportSource));
    vp.SetSeparateLoosePartsCallback(
        [&](const std::vector<Mesh>&, const std::string&) { return false; });
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 9u);
    vp.SetSeparateLoosePartsCallback(nullptr);
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
    EXPECT_EQ(mc->GetMesh()->GetVertexCount(), 8u);
    EXPECT_FALSE(vp.SeparateSelectedMeshLooseParts());
}

TEST(EditorMeshJoin, JoinTransformsSpansFlagsAndViewportCallback) {
    using namespace Engine;
    std::vector<Vertex3D> vertices(3);
    vertices[0].position = Vec3(0, 0, 0);
    vertices[1].position = Vec3(1, 0, 0);
    vertices[2].position = Vec3(0, 1, 0);
    for (Vertex3D& v : vertices) v.normal = Vec3(0, 0, 1);
    Mesh target(vertices, {0, 1, 2});
    target.SetVertexFlags({1, 2, 4});
    ASSERT_TRUE(AssignMeshFaceMaterial(target, {0}, 1u));
    std::vector<Vertex3D> sourceVerts = vertices;
    for (Vertex3D& v : sourceVerts) v.normal = Vec3(1, 1, 0);
    Mesh source(sourceVerts, {0, 1, 2});
    source.SetVertexFlags({8, 16, 32});
    ASSERT_TRUE(AssignMeshFaceMaterial(source, {0}, 5u));

    Mat4 translate;
    translate.data[12] = 10.0f;
    ASSERT_TRUE(JoinMeshInto(target, source, translate));
    EXPECT_EQ(target.GetVertexCount(), 6u);
    EXPECT_EQ(target.GetIndexCount(), 6u);
    EXPECT_TRUE(ValidateMeshIndices(target));
    EXPECT_EQ(target.GetIndices(), (std::vector<uint32>{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(target.GetVertexFlags(),
              (std::vector<uint8_t>{1, 2, 4, 8, 16, 32}));
    ASSERT_EQ(target.GetSpans().size(), 2u);
    EXPECT_EQ(target.GetSpans()[0].materialIndex, 1u);
    EXPECT_EQ(target.GetSpans()[0].firstIndex, 0u);
    EXPECT_EQ(target.GetSpans()[0].indexCount, 3u);
    EXPECT_EQ(target.GetSpans()[1].materialIndex, 5u);
    EXPECT_EQ(target.GetSpans()[1].firstIndex, 3u);
    EXPECT_EQ(target.GetSpans()[1].indexCount, 3u);
    EXPECT_NEAR(target.GetVertices()[3].position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(target.GetVertices()[4].position.x, 11.0f, 1e-5f);
    EXPECT_NEAR(target.GetVertices()[3].normal.x, 0.7071068f, 1e-4f);
    EXPECT_NEAR(target.GetVertices()[3].normal.y, 0.7071068f, 1e-4f);
    EXPECT_EQ(source.GetVertexCount(), 3u);
    EXPECT_EQ(source.GetIndexCount(), 3u);

    Mesh scaledTarget(vertices, {0, 1, 2});
    Mesh scaledSource(sourceVerts, {0, 1, 2});
    Mat4 scaleX;
    scaleX.data[0] = 2.0f;
    ASSERT_TRUE(JoinMeshInto(scaledTarget, scaledSource, scaleX));
    ASSERT_EQ(scaledTarget.GetVertexCount(), 6u);
    EXPECT_NEAR(scaledTarget.GetVertices()[4].position.x, 2.0f, 1e-5f);
    const Vec3 scaledNormal = scaledTarget.GetVertices()[3].normal;
    EXPECT_NEAR(scaledNormal.x, 0.4472136f, 1e-4f);
    EXPECT_NEAR(scaledNormal.y, 0.8944272f, 1e-4f);
    EXPECT_NEAR(Vec3::Length(scaledNormal), 1.0f, 1e-4f);

    Mesh failTarget(vertices, {0, 1, 2});
    Mesh emptySource;
    EXPECT_FALSE(JoinMeshInto(failTarget, emptySource, Mat4()));
    Mesh invalidSource(sourceVerts, {0, 1, 9});
    EXPECT_FALSE(JoinMeshInto(failTarget, invalidSource, translate));
    Mat4 singular;
    singular.data[0] = 0.0f;
    singular.data[5] = 0.0f;
    singular.data[10] = 0.0f;
    EXPECT_FALSE(JoinMeshInto(failTarget, source, singular));
    Mat4 nanTransform = translate;
    nanTransform.data[12] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(JoinMeshInto(failTarget, source, nanTransform));
    std::vector<Vertex3D> badSourceVerts = sourceVerts;
    badSourceVerts[0].normal.x = std::numeric_limits<float>::quiet_NaN();
    Mesh badSource(badSourceVerts, {0, 1, 2});
    EXPECT_FALSE(JoinMeshInto(failTarget, badSource, Mat4()));
    EXPECT_EQ(failTarget.GetVertexCount(), 3u);
    EXPECT_EQ(failTarget.GetIndexCount(), 3u);

    auto objA = std::make_shared<GameObject>("A");
    auto* mcA = objA->AddComponent<MeshComponent>();
    ASSERT_NE(mcA, nullptr);
    mcA->SetMesh(std::make_shared<Mesh>(vertices, std::vector<uint32>{0, 1, 2}));
    auto objB = std::make_shared<GameObject>("B");
    auto* mcB = objB->AddComponent<MeshComponent>();
    ASSERT_NE(mcB, nullptr);
    mcB->SetMesh(std::make_shared<Mesh>(vertices, std::vector<uint32>{0, 1, 2}));
    ViewportPanel vp("join");
    vp.SetSelectedObject(objA);
    vp.AddToSelection(objB);
    EXPECT_TRUE(vp.CanJoinSelectedMeshObjects());
    int calls = 0;
    vp.SetSceneJoinCallback([&]() {
        ++calls;
        return true;
    });
    EXPECT_TRUE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 1);
    vp.SetSceneJoinCallback([&]() {
        ++calls;
        return false;
    });
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 2);
    vp.SetSceneJoinCallback(nullptr);
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    EXPECT_EQ(calls, 2);
    vp.SetSelectedObject(objA);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
    EXPECT_FALSE(vp.JoinSelectedMeshObjects());
    auto objC = std::make_shared<GameObject>("C");
    vp.AddToSelection(objC);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
    auto child = std::make_shared<GameObject>("Child");
    objA->AddChild(child);
    vp.SetSelectedObject(objA);
    vp.AddToSelection(objB);
    EXPECT_FALSE(vp.CanJoinSelectedMeshObjects());
}

TEST(ViewportPanelMeshEdit, MainstreamMeshOperationsUpdateSelectedObject) {
    using namespace Engine;
    auto obj = std::make_shared<GameObject>("TopologyObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    auto mesh = std::make_shared<Mesh>(MakeUnitOpenQuad());
    mc->SetMesh(mesh);
    ViewportPanel vp("topology-edit");
    vp.SetSelectedObject(obj);

    EXPECT_TRUE(vp.FillSelectedMeshHoles());
    EXPECT_EQ(mesh->GetVertexCount(), 5u);
    EXPECT_FALSE(vp.FillSelectedMeshHoles());

    auto reset = [&]() {
        mc->SetMesh(std::make_shared<Mesh>(MakeUnitOpenQuad()));
        mesh = mc->GetMesh();
    };
    reset();
    EXPECT_TRUE(vp.MirrorSelectedMeshGeometry(0, 0.0f));
    EXPECT_EQ(mesh->GetVertexCount(), 8u);

    reset();
    EXPECT_TRUE(vp.ArraySelectedMeshGeometry(1, 2u, 0.5f));
    EXPECT_EQ(mesh->GetVertexCount(), 8u);

    reset();
    vp.SetSelectionMode(SelectionMode::Vertex);
    vp.SetSelectedSubElement({SelectionMode::Vertex, 0, 0, 0.0f});
    EXPECT_TRUE(vp.InflateSelectedMeshVertices(0.25f));
    EXPECT_FLOAT_EQ(mesh->GetVertices()[0].position.z, 0.25f);
    EXPECT_TRUE(vp.RandomizeSelectedMeshVertices(0.1f, 7u));
    EXPECT_NE(mesh->GetVertices()[0].position.x, 0.0f);
    vp.AddSelectedSubElement({SelectionMode::Vertex, 2, 0, 0.0f});
    const float xBeforeShear = mesh->GetVertices()[0].position.x;
    EXPECT_TRUE(vp.ShearSelectedMeshVertices(0, 1, 1.0f));
    EXPECT_NE(mesh->GetVertices()[0].position.x, xBeforeShear);
    EXPECT_TRUE(ValidateMeshIndices(*mesh));
}

TEST(EditorMeshEdit, RecalculatesFacesOutsideAndFailsClosed) {
    using namespace Engine;
    // Open quad with one flipped triangle becomes consistently wound.
    Mesh quad = MakeUnitOpenQuad();
    Mesh flippedQuad = quad;
    ASSERT_TRUE(FlipMeshFaces(flippedQuad, {1u}));
    size_t flipped = 99;
    ASSERT_TRUE(RecalculateMeshFacesOutside(flippedQuad, &flipped));
    EXPECT_EQ(flipped, 1u);
    for (uint32 face = 0; face < 2u; ++face) {
        Vec3 normal;
        Vec3 reference;
        ASSERT_TRUE(ComputeMeshFaceNormal(flippedQuad, face, normal));
        ASSERT_TRUE(ComputeMeshFaceNormal(quad, face, reference));
        EXPECT_GT(Vec3::Dot(normal, reference), 0.99f);
    }
    const uint64 hashAfterFix = flippedQuad.GetContentHash();
    flipped = 99;
    ASSERT_TRUE(RecalculateMeshFacesOutside(flippedQuad, &flipped));
    EXPECT_EQ(flipped, 0u);
    EXPECT_EQ(flippedQuad.GetContentHash(), hashAfterFix);

    // Closed box wound entirely inward is flipped outward.
    Mesh box = MakeWeldedBox();
    std::vector<uint32> allFaces(12u);
    for (uint32 face = 0; face < 12u; ++face) allFaces[face] = face;
    Mesh inward = box;
    ASSERT_TRUE(FlipMeshFaces(inward, allFaces));
    flipped = 0;
    ASSERT_TRUE(RecalculateMeshFacesOutside(inward, &flipped));
    EXPECT_EQ(flipped, 12u);
    for (uint32 face = 0; face < 12u; ++face) {
        Vec3 normal;
        Vec3 reference;
        ASSERT_TRUE(ComputeMeshFaceNormal(inward, face, normal));
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, reference));
        EXPECT_GT(Vec3::Dot(normal, reference), 0.99f);
    }
    // A single flipped face on an outward box only reverses that face.
    Mesh oneWrong = box;
    ASSERT_TRUE(FlipMeshFaces(oneWrong, {0u}));
    flipped = 0;
    ASSERT_TRUE(RecalculateMeshFacesOutside(oneWrong, &flipped));
    EXPECT_EQ(flipped, 1u);
    for (uint32 face = 0; face < 12u; ++face) {
        Vec3 normal;
        Vec3 reference;
        ASSERT_TRUE(ComputeMeshFaceNormal(oneWrong, face, normal));
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, reference));
        EXPECT_GT(Vec3::Dot(normal, reference), 0.99f);
    }
    // Vertex normals are recalculated consistently with the repaired winding.
    for (const Vertex3D& vertex : oneWrong.GetVertices()) {
        EXPECT_NEAR(Vec3::Length(vertex.normal), 1.0f, 1e-4f);
    }

    // Non-manifold edge (three incident faces) fails closed and untouched.
    std::vector<Vertex3D> nmVerts(5);
    nmVerts[0].position = Vec3(0, 0, 0);
    nmVerts[1].position = Vec3(1, 0, 0);
    nmVerts[2].position = Vec3(0, 1, 0);
    nmVerts[3].position = Vec3(0, -1, 0);
    nmVerts[4].position = Vec3(0, 0, 1);
    Mesh nonManifold(nmVerts, std::vector<uint32>{0, 1, 2, 0, 1, 3, 0, 1, 4});
    const auto nmIndices = nonManifold.GetIndices();
    flipped = 7;
    EXPECT_FALSE(RecalculateMeshFacesOutside(nonManifold, &flipped));
    EXPECT_EQ(flipped, 7u);
    EXPECT_EQ(nonManifold.GetIndices(), nmIndices);

    Mesh degenerate = box;
    auto degenerateIndices = degenerate.GetIndices();
    degenerateIndices[0] = degenerateIndices[1];
    degenerate.SetIndices(degenerateIndices);
    const auto degenerateBefore = degenerate.GetIndices();
    EXPECT_FALSE(RecalculateMeshFacesOutside(degenerate));
    EXPECT_EQ(degenerate.GetIndices(), degenerateBefore);
    Mesh empty;
    EXPECT_FALSE(RecalculateMeshFacesOutside(empty));
    Mesh badPosition = box;
    auto badVertices = badPosition.GetVertices();
    badVertices[0].position.x = std::numeric_limits<float>::quiet_NaN();
    badPosition.SetVertices(badVertices);
    const auto badBefore = badPosition.GetIndices();
    EXPECT_FALSE(RecalculateMeshFacesOutside(badPosition));
    EXPECT_EQ(badPosition.GetIndices(), badBefore);
    Mesh badIndices(box.GetVertices(), std::vector<uint32>{0, 1, 99});
    EXPECT_FALSE(RecalculateMeshFacesOutside(badIndices));
}

TEST(EditorMeshCleanup, RemovesInteriorFacesAndViewportIntegration) {
    using namespace Engine;
    Mesh box = MakeWeldedBox();
    size_t removed = 99;
    EXPECT_FALSE(RemoveMeshInteriorFaces(box, &removed));
    EXPECT_EQ(removed, 99u);
    EXPECT_EQ(box.GetIndexCount(), 36u);

    // Duplicating face 6 (3,6,2) makes both copies interior; removal drops
    // both, compacts nothing else and leaves a valid 11-face mesh.
    std::vector<uint32> doubled = box.GetIndices();
    doubled.push_back(3);
    doubled.push_back(6);
    doubled.push_back(2);
    Mesh doubledMesh(box.GetVertices(), doubled);
    removed = 0;
    ASSERT_TRUE(RemoveMeshInteriorFaces(doubledMesh, &removed));
    EXPECT_EQ(removed, 2u);
    EXPECT_EQ(doubledMesh.GetIndexCount(), 33u);
    EXPECT_TRUE(ValidateMeshIndices(doubledMesh));
    MeshSelectionElements remaining;
    EXPECT_FALSE(FindMeshInteriorFaces(doubledMesh, remaining));
    EXPECT_FALSE(RemoveMeshInteriorFaces(doubledMesh));
    Mesh invalid(box.GetVertices(), std::vector<uint32>{0, 1, 99});
    EXPECT_FALSE(RemoveMeshInteriorFaces(invalid));
    Mesh empty(box.GetVertices(), {});
    EXPECT_FALSE(RemoveMeshInteriorFaces(empty));

    // CleanupMesh: interior removal is opt-in per flag and no duplicate pass.
    Mesh cleanupMesh(box.GetVertices(), doubled);
    MeshCleanupOptions noInterior;
    noInterior.weldByDistance = false;
    noInterior.removeDegenerateFaces = false;
    noInterior.removeDuplicateFaces = false;
    noInterior.removeInteriorFaces = false;
    noInterior.removeLooseVertices = false;
    ASSERT_TRUE(CleanupMesh(cleanupMesh, noInterior));
    EXPECT_EQ(cleanupMesh.GetIndexCount(), 39u);
    MeshCleanupOptions interiorOnly = noInterior;
    interiorOnly.removeInteriorFaces = true;
    MeshCleanupReport report;
    ASSERT_TRUE(CleanupMesh(cleanupMesh, interiorOnly, &report));
    EXPECT_EQ(report.removedInteriorFaces, 2u);
    EXPECT_EQ(cleanupMesh.GetIndexCount(), 33u);
    EXPECT_EQ(report.facesAfter, 11u);

    // Viewport wrappers update the selected object and respect failure.
    auto obj = std::make_shared<GameObject>("InteriorCleanupObject");
    auto* mc = obj->AddComponent<MeshComponent>();
    ASSERT_NE(mc, nullptr);
    mc->SetMesh(std::make_shared<Mesh>(box.GetVertices(), doubled));
    ViewportPanel vp("interior-cleanup");
    vp.SetSelectedObject(obj);
    ASSERT_TRUE(vp.RemoveSelectedMeshInteriorFaces());
    EXPECT_EQ(mc->GetMesh()->GetIndexCount(), 33u);
    EXPECT_FALSE(vp.RemoveSelectedMeshInteriorFaces());

    // Recalculate Outside wrapper on a fully inverted box.
    Mesh inward = box;
    std::vector<uint32> allFaces(12u);
    for (uint32 face = 0; face < 12u; ++face) allFaces[face] = face;
    ASSERT_TRUE(FlipMeshFaces(inward, allFaces));
    mc->SetMesh(std::make_shared<Mesh>(inward));
    ASSERT_TRUE(vp.RecalculateSelectedMeshFacesOutside());
    for (uint32 face = 0; face < 12u; ++face) {
        Vec3 normal;
        Vec3 reference;
        ASSERT_TRUE(ComputeMeshFaceNormal(*mc->GetMesh(), face, normal));
        ASSERT_TRUE(ComputeMeshFaceNormal(box, face, reference));
        EXPECT_GT(Vec3::Dot(normal, reference), 0.99f);
    }
    const uint64 hashFixed = mc->GetMesh()->GetContentHash();
    ASSERT_TRUE(vp.RecalculateSelectedMeshFacesOutside());
    EXPECT_EQ(mc->GetMesh()->GetContentHash(), hashFixed);
}

} // namespace
