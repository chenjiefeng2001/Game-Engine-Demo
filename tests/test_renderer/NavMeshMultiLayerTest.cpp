#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/NavMesh.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Scene/Scene.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::MeshComponent;
using Engine::NavMeshGrid;
using Engine::Scene;
using Engine::Vec3;
using Engine::Vertex3D;

std::shared_ptr<Engine::Mesh> BoxMesh(float minX, float minY, float minZ,
                                      float maxX, float maxY, float maxZ) {
    std::vector<Vertex3D> vertices;
    for (float y : {minY, maxY})
        for (float z : {minZ, maxZ})
            for (float x : {minX, maxX}) {
                Vertex3D v;
                v.position = {x, y, z};
                vertices.push_back(v);
            }
    std::vector<uint32_t> indices = {0, 1, 2, 2, 1, 3};
    return std::make_shared<Engine::Mesh>(vertices, indices);
}

void AddBox(Scene& scene, const char* name, float minX, float minY,
            float minZ, float maxX, float maxY, float maxZ) {
    auto go = std::make_shared<GameObject>(name);
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(BoxMesh(minX, minY, minZ, maxX, maxY, maxZ));
    scene.AddObject(go);
}

// Ground slab (top y=0), a deck floating at y[2.0, 2.4] over the center
// (headroom for a 1.8 agent underneath, so center cells carry both levels
// 0 and 2.4), and three overlapping steps on the east side climbing 0.8
// per tread (overlap keeps the lower tread's surviving level adjacent to
// the taller tread's; a taller neighbor blocks the lower top inside the
// agent-radius expansion).
Scene MakeLayeredScene() {
    Scene scene;
    AddBox(scene, "Ground", -4, -1, -4, 4, 0, 4);
    AddBox(scene, "Deck", -1, 2.0f, -1, 1, 2.4f, 1);
    AddBox(scene, "Step1", 2.6f, -1, -0.5f, 3.8f, 0.8f, 0.5f);
    AddBox(scene, "Step2", 1.8f, -1, -0.5f, 3.0f, 1.6f, 0.5f);
    AddBox(scene, "Step3", 1.0f, -1, -0.5f, 2.0f, 2.4f, 0.5f);
    return scene;
}

bool HasLevelNear(const NavMeshGrid& grid, float x, float z, float y) {
    const int32_t cx = static_cast<int32_t>(std::floor(
        (x - grid.originX) / grid.cellSize));
    const int32_t cz = static_cast<int32_t>(std::floor(
        (z - grid.originZ) / grid.cellSize));
    if (cx < 0 || cz < 0 || cx >= grid.cellsX || cz >= grid.cellsZ)
        return false;
    const size_t index = static_cast<size_t>(cz) *
                             static_cast<size_t>(grid.cellsX) +
                         static_cast<size_t>(cx);
    for (float level : grid.cellLevels[index])
        if (std::abs(level - y) < 1e-4f) return true;
    return false;
}

TEST(NavMeshMultiLayerTest, DeckCellsCarryBothLevels) {
    Scene scene = MakeLayeredScene();
    NavMeshGrid grid;
    ASSERT_TRUE(grid.Bake(scene, 0.5f, 0.1f, 1.8f));
    EXPECT_TRUE(grid.built);
    EXPECT_GT(grid.walkableCells, 0u);
    // Under-deck center: ground 0 (headroom OK) and deck top 2.4.
    EXPECT_TRUE(HasLevelNear(grid, 0.0f, 0.0f, 0.0f));
    EXPECT_TRUE(HasLevelNear(grid, 0.0f, 0.0f, 2.4f));
    // Open ground has only the 0 level.
    EXPECT_TRUE(HasLevelNear(grid, -3.0f, -3.0f, 0.0f));
    EXPECT_FALSE(HasLevelNear(grid, -3.0f, -3.0f, 2.4f));
}

TEST(NavMeshMultiLayerTest, PathClimbsStepsOntoDeck) {
    Scene scene = MakeLayeredScene();
    NavMeshGrid grid;
    ASSERT_TRUE(grid.Bake(scene, 0.5f, 0.1f, 1.8f));

    std::vector<Vec3> path;
    ASSERT_TRUE(grid.FindPath({3.9f, 0.0f, 0.0f}, {0.0f, 2.4f, 0.0f}, path));
    ASSERT_GE(path.size(), 2u);
    EXPECT_FLOAT_EQ(path.front().y, 0.0f);
    EXPECT_FLOAT_EQ(path.back().y, 2.4f);
    // The climb is gradual: no edge jumps more than the step allowance.
    for (size_t i = 1; i < path.size(); ++i)
        EXPECT_LE(std::abs(path[i].y - path[i - 1].y), 1.8f * 0.6f + 1e-4f);
}

TEST(NavMeshMultiLayerTest, SameXZDifferentHeightRoutesAround) {
    Scene scene = MakeLayeredScene();
    NavMeshGrid grid;
    ASSERT_TRUE(grid.Bake(scene, 0.5f, 0.1f, 1.8f));

    // Same XZ, but start picks the ground level and goal the deck level:
    // the path must leave, climb the steps and come back on top.
    std::vector<Vec3> path;
    ASSERT_TRUE(grid.FindPath({0.0f, 0.0f, 0.0f}, {0.0f, 2.4f, 0.0f}, path));
    ASSERT_GE(path.size(), 2u);
    EXPECT_FLOAT_EQ(path.front().y, 0.0f);
    EXPECT_FLOAT_EQ(path.back().y, 2.4f);
    EXPECT_GT(path.size(), 2u);
}

TEST(NavMeshMultiLayerTest, GroundPathUnchanged) {
    Scene scene = MakeLayeredScene();
    NavMeshGrid grid;
    ASSERT_TRUE(grid.Bake(scene, 0.5f, 0.1f, 1.8f));

    // Along the open south strip (steps live at z in [-0.5, 0.5]): the
    // shortest ground route never leaves level 0.
    std::vector<Vec3> path;
    ASSERT_TRUE(
        grid.FindPath({-3.5f, 0.0f, -3.5f}, {3.5f, 0.0f, -3.5f}, path));
    ASSERT_GE(path.size(), 2u);
    for (const Vec3& p : path) EXPECT_FLOAT_EQ(p.y, 0.0f);

    // Same-level query inside one cell still succeeds as a single point.
    std::vector<Vec3> self;
    ASSERT_TRUE(grid.FindPath({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, self));
    ASSERT_EQ(self.size(), 1u);
    EXPECT_FLOAT_EQ(self[0].y, 0.0f);

    // Far outside the grid: no snap within radius.
    std::vector<Vec3> none;
    EXPECT_FALSE(
        grid.FindPath({100.0f, 0.0f, 100.0f}, {101.0f, 0.0f, 101.0f}, none));
    EXPECT_TRUE(none.empty());
}

TEST(NavMeshMultiLayerTest, InvalidParamsAndEmptySceneFail) {
    Scene scene = MakeLayeredScene();
    NavMeshGrid grid;
    EXPECT_FALSE(grid.Bake(scene, 0.0f, 0.1f, 1.8f));
    EXPECT_FALSE(grid.Bake(scene, 0.5f, -1.0f, 1.8f));
    EXPECT_FALSE(grid.Bake(scene, 0.5f, 0.35f, 0.0f));
    EXPECT_FALSE(grid.built);

    Scene empty;
    EXPECT_FALSE(grid.Bake(empty, 0.5f, 0.1f, 1.8f));
    EXPECT_FALSE(grid.built);
}

} // namespace
