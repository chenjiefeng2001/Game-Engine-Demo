// TransformChangeCommand (9.276): the multi-object undo entry pushed
// when a gizmo drag ends. Execute/Undo apply the captured snapshots
// through UndoManager's object resolver (the same GP1-DX S4b seam
// PropertyChangeCommand uses). The ImGui gizmo interaction itself is
// not headlessly drivable; this locks the command semantics.

#include <gtest/gtest.h>

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Editor/UndoSystem.h"

using namespace Engine;

namespace {

struct ResolverGuard {
    ResolverGuard() = default;
    ~ResolverGuard() { UndoManager::Get().SetObjectResolver(nullptr); }
};

} // namespace

TEST(UndoTransformCommand, CaptureUndoExecuteRoundTrip) {
    ResolverGuard guard;
    GameObject object("Obj");
    object.GetTransform().SetPosition(1.0f, 2.0f, 3.0f);
    object.GetTransform().SetScale(Vec3(1.0f, 1.0f, 1.0f));
    TransformChangeCommand::Entry entry =
        TransformChangeCommand::Capture(object);
    EXPECT_EQ(entry.oldValue, entry.newValue) << "Capture starts with equal sides";

    object.GetTransform().SetPosition(4.0f, 5.0f, 6.0f);
    object.GetTransform().SetScale(Vec3(2.0f, 2.0f, 2.0f));
    entry.newValue = TransformChangeCommand::Capture(object).newValue;

    UndoManager::Get().SetObjectResolver(
        [&object](uint64 id) -> GameObject* {
            return id == static_cast<uint64>(object.GetID()) ? &object : nullptr;
        });

    TransformChangeCommand command({entry});
    EXPECT_NE(std::string(command.GetDescription()).find("object"),
              std::string::npos);

    command.Undo();
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 1.0f, 1e-6f);
    EXPECT_NEAR(object.GetTransform().GetScale().x, 1.0f, 1e-6f);

    command.Execute();
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 4.0f, 1e-6f);
    EXPECT_NEAR(object.GetTransform().GetScale().x, 2.0f, 1e-6f);
}

TEST(UndoTransformCommand, MultiObjectEntryAppliesToEveryObject) {
    ResolverGuard guard;
    GameObject a("A");
    GameObject b("B");
    a.GetTransform().SetPosition(1.0f, 0.0f, 0.0f);
    b.GetTransform().SetPosition(2.0f, 0.0f, 0.0f);

    TransformChangeCommand::Entry ea = TransformChangeCommand::Capture(a);
    TransformChangeCommand::Entry eb = TransformChangeCommand::Capture(b);
    a.GetTransform().SetPosition(10.0f, 0.0f, 0.0f);
    b.GetTransform().SetPosition(20.0f, 0.0f, 0.0f);
    ea.newValue = TransformChangeCommand::Capture(a).newValue;
    eb.newValue = TransformChangeCommand::Capture(b).newValue;

    // Resolver that resolves nothing: the command logs and changes nothing.
    UndoManager::Get().SetObjectResolver(
        [](uint64) -> GameObject* { return nullptr; });
    TransformChangeCommand noResolver({ea, eb});
    noResolver.Undo();
    EXPECT_NEAR(a.GetTransform().GetPosition().x, 10.0f, 1e-6f);
    EXPECT_NEAR(b.GetTransform().GetPosition().x, 20.0f, 1e-6f);

    UndoManager::Get().SetObjectResolver(
        [&a, &b](uint64 id) -> GameObject* {
            if (id == static_cast<uint64>(a.GetID())) return &a;
            if (id == static_cast<uint64>(b.GetID())) return &b;
            return nullptr;
        });
    EXPECT_EQ(noResolver.GetAffectedObjectIDs().size(), 2u);
    noResolver.Undo();
    EXPECT_NEAR(a.GetTransform().GetPosition().x, 1.0f, 1e-6f);
    EXPECT_NEAR(b.GetTransform().GetPosition().x, 2.0f, 1e-6f);
}

TEST(UndoTransformCommand, StackUndoRedoDrivesTheCommand) {
    ResolverGuard guard;
    GameObject object("Obj");
    object.GetTransform().SetPosition(0.0f, 0.0f, 0.0f);
    TransformChangeCommand::Entry entry =
        TransformChangeCommand::Capture(object);
    object.GetTransform().SetPosition(7.0f, 0.0f, 0.0f);
    entry.newValue = TransformChangeCommand::Capture(object).newValue;

    UndoManager::Get().SetObjectResolver(
        [&object](uint64 id) -> GameObject* {
            return id == static_cast<uint64>(object.GetID()) ? &object : nullptr;
        });

    UndoStack stack;
    stack.PushCommand(std::make_unique<TransformChangeCommand>(
        std::vector<TransformChangeCommand::Entry>{entry}));
    EXPECT_EQ(stack.GetUndoCount(), 1u);

    ASSERT_TRUE(stack.Undo());
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 0.0f, 1e-6f);
    ASSERT_TRUE(stack.Redo());
    EXPECT_NEAR(object.GetTransform().GetPosition().x, 7.0f, 1e-6f);
}
