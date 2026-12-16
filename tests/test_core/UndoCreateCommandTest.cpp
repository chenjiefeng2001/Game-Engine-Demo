// CreateGameObjectCommand ID stability (9.280): redo restores the SAME
// scene entity ID (preferred-id restore), so commands referencing that
// entity (children, later undo entries) stay valid across cycles.
// The editor's Ctrl+D pushes one command per duplicated entity, parents
// first; this test mirrors that flow through Scene::DuplicateEntity.

#include <gtest/gtest.h>

#include <memory>
#include <unordered_map>

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Editor/UndoSystem.h"

using namespace Engine;

namespace {

std::shared_ptr<GameObject> FindShared(Scene& scene, GameObject* target) {
    if (!target) return nullptr;
    for (const auto& root : scene.GetObjects()) {
        if (root.get() == target) return root;
        for (const auto& child : root->GetChildren()) {
            if (child.get() == target) return child;
        }
    }
    return nullptr;
}

} // namespace

TEST(UndoCreateCommand, UndoRedoPreservesEntityIdAndParent) {
    Scene scene;
    auto parent = std::make_shared<GameObject>("Parent");
    scene.AddObject(parent);
    auto child = std::make_shared<GameObject>("Child");
    scene.AddObject(child);
    ASSERT_TRUE(scene.SetEntityParent(child->GetSceneEntityId(),
                                      parent->GetSceneEntityId(),
                                      ReparentMode::KeepLocal));
    const uint64 childId = child->GetSceneEntityId();

    UndoStack stack;
    stack.PushCommand(std::make_unique<CreateGameObjectCommand>(&scene, child));
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.FindByEntityId(childId), nullptr);

    ASSERT_TRUE(stack.Redo());
    GameObject* restored = scene.FindByEntityId(childId);
    ASSERT_NE(restored, nullptr) << "redo must preserve the entity id";
    EXPECT_EQ(restored->GetName(), "Child");
    ASSERT_NE(restored->GetParent(), nullptr);
    EXPECT_EQ(restored->GetParent()->GetName(), "Parent");
    stack.Clear();
}

TEST(UndoCreateCommand, DuplicateSubtreeUndoRedoKeepsIdsAndHierarchy) {
    Scene scene;
    auto root = std::make_shared<GameObject>("Root");
    scene.AddObject(root);
    auto child = std::make_shared<GameObject>("Child");
    scene.AddObject(child);
    ASSERT_TRUE(scene.SetEntityParent(child->GetSceneEntityId(),
                                      root->GetSceneEntityId(),
                                      ReparentMode::KeepLocal));

    uint64 newRootId = 0;
    std::unordered_map<uint64, uint64> idMap;
    ASSERT_TRUE(scene.DuplicateEntity(root->GetSceneEntityId(), true,
                                      &newRootId, &idMap));
    ASSERT_EQ(idMap.size(), 2u);
    const uint64 cloneChildId = idMap.at(child->GetSceneEntityId());
    ASSERT_NE(scene.FindByEntityId(newRootId), nullptr);
    ASSERT_NE(scene.FindByEntityId(cloneChildId), nullptr);

    // Editor flow: capture parents before children, push only.
    UndoStack stack;
    stack.PushCommand(std::make_unique<CreateGameObjectCommand>(
        &scene, FindShared(scene, scene.FindByEntityId(newRootId))));
    stack.PushCommand(std::make_unique<CreateGameObjectCommand>(
        &scene, FindShared(scene, scene.FindByEntityId(cloneChildId))));

    ASSERT_TRUE(stack.Undo()); // child clone first (LIFO)
    EXPECT_EQ(scene.FindByEntityId(cloneChildId), nullptr);
    ASSERT_TRUE(stack.Undo());
    EXPECT_EQ(scene.FindByEntityId(newRootId), nullptr);
    // The originals are untouched.
    EXPECT_NE(scene.FindByEntityId(root->GetSceneEntityId()), nullptr);

    ASSERT_TRUE(stack.Redo()); // root clone first
    EXPECT_NE(scene.FindByEntityId(newRootId), nullptr);
    ASSERT_TRUE(stack.Redo()); // child clone reparents to the restored root
    GameObject* childClone = scene.FindByEntityId(cloneChildId);
    ASSERT_NE(childClone, nullptr);
    ASSERT_NE(childClone->GetParent(), nullptr)
        << "child redo must reparent to the restored root id";
    EXPECT_EQ(childClone->GetParent()->GetSceneEntityId(), newRootId);
    stack.Clear();
}
