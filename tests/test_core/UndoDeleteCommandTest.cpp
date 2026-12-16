// DeleteGameObjectCommand lossless undo (9.277): undo restores the
// object's contract components (via ComponentRegistryGo), its parent
// and sibling index; redo removes the restored entity (ID tracking)
// so undo/redo cycles stay consistent.
//
// The viewport delete callback now pushes these commands, so this is
// the executable half of "deleting from the viewport is undoable";
// the ImGui interaction itself is not headlessly drivable.

#include <gtest/gtest.h>

#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Editor/UndoSystem.h"

using namespace Engine;

namespace {

GameObject* FindOnlyByName(Scene& scene, const std::string& name) {
    for (const auto& root : scene.GetObjects()) {
        if (root && root->GetName() == name) return root.get();
        for (const auto& child : root->GetChildren()) {
            if (child && child->GetName() == name) return child.get();
        }
    }
    return nullptr;
}

} // namespace

TEST(UndoDeleteCommand, UndoRestoresComponentsAndRedoRemovesAgain) {
    Scene scene;
    auto object = std::make_shared<GameObject>("Deletable");
    scene.AddObject(object);
    auto* collider = static_cast<ColliderComponent*>(
        object->AddComponentByName("Collider"));
    ASSERT_NE(collider, nullptr);
    collider->SetHalfExtents(2.5f, 1.5f);

    UndoStack stack;
    auto command = std::make_unique<DeleteGameObjectCommand>(&scene, object.get());
    command->Execute();
    stack.PushCommand(std::move(command));
    EXPECT_EQ(FindOnlyByName(scene, "Deletable"), nullptr);

    ASSERT_TRUE(stack.Undo());
    GameObject* restored = FindOnlyByName(scene, "Deletable");
    ASSERT_NE(restored, nullptr) << "undo must re-add the object";
    auto* restoredCollider = restored->GetComponent<ColliderComponent>();
    ASSERT_NE(restoredCollider, nullptr)
        << "undo must restore contract components, not a bare object";
    EXPECT_NEAR(restoredCollider->GetHalfExtentsX(), 2.5f, 1e-5f);
    EXPECT_NEAR(restoredCollider->GetHalfExtentsY(), 1.5f, 1e-5f);
    EXPECT_NE(restored, object.get()) << "restore builds a new entity";

    // Redo removes the RESTORED entity (the original ID is gone).
    ASSERT_TRUE(stack.Redo());
    EXPECT_EQ(FindOnlyByName(scene, "Deletable"), nullptr);

    // Undo again restores from the same snapshot.
    ASSERT_TRUE(stack.Undo());
    EXPECT_NE(FindOnlyByName(scene, "Deletable"), nullptr);
    // Let the scene die before the restored object (scene owns it).
    stack.Clear();
}

TEST(UndoDeleteCommand, UndoRestoresParentAndSiblingIndex) {
    Scene scene;
    auto parent = std::make_shared<GameObject>("Parent");
    scene.AddObject(parent);
    auto first = std::make_shared<GameObject>("First");
    auto second = std::make_shared<GameObject>("Second");
    scene.AddObject(first);
    scene.AddObject(second);
    ASSERT_TRUE(scene.SetEntityParent(first->GetSceneEntityId(),
                                      parent->GetSceneEntityId(),
                                      ReparentMode::KeepLocal));
    ASSERT_TRUE(scene.SetEntityParent(second->GetSceneEntityId(),
                                      parent->GetSceneEntityId(),
                                      ReparentMode::KeepLocal));

    UndoStack stack;
    auto command =
        std::make_unique<DeleteGameObjectCommand>(&scene, first.get());
    command->Execute();
    stack.PushCommand(std::move(command));

    ASSERT_TRUE(stack.Undo());
    GameObject* restored = FindOnlyByName(scene, "First");
    ASSERT_NE(restored, nullptr);
    ASSERT_NE(restored->GetParent(), nullptr) << "parent must be restored";
    EXPECT_EQ(restored->GetParent()->GetName(), "Parent");
    // Original child order: First at 0, Second at 1; the restore keeps 0.
    const auto& siblings = restored->GetParent()->GetChildren();
    ASSERT_GE(siblings.size(), 2u);
    EXPECT_EQ(siblings[0]->GetName(), "First");
    EXPECT_EQ(siblings[1]->GetName(), "Second");
    stack.Clear();
}
