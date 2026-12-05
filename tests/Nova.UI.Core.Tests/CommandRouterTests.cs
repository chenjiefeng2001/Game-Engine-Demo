using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class CommandRouterTests
{
    private static CommandDescriptor Descriptor(
        string id, bool canExecute = true, Action? execute = null, string? gesture = null)
        => new(new UiId(id), id, () => canExecute, execute ?? (() => { }), gesture);

    [TestMethod]
    public void Register_validates_descriptors_and_rejects_duplicate_ids()
    {
        var router = new CommandRouter();

        Assert.ThrowsException<ArgumentNullException>(() => router.Register(null!));
        Assert.ThrowsException<ArgumentException>(
            () => router.Register(new CommandDescriptor(UiId.Empty, "x", () => true, () => { })));
        Assert.ThrowsException<ArgumentException>(
            () => router.Register(new CommandDescriptor(new UiId("x"), " ", () => true, () => { })));
        Assert.ThrowsException<ArgumentNullException>(
            () => router.Register(new CommandDescriptor(new UiId("x"), "x", null!, () => { })));

        Assert.IsTrue(router.Register(Descriptor("cmd.one")));
        Assert.IsFalse(router.Register(Descriptor("cmd.one")));
        Assert.AreEqual(1, router.Commands.Count);
    }

    [TestMethod]
    public void Execute_reports_unknown_and_unavailable_without_throwing()
    {
        var router = new CommandRouter();

        var unknown = router.Execute(new UiId("missing"));
        Assert.IsFalse(unknown.Success);
        StringAssert.Contains(unknown.Message!, "unknown command");

        router.Register(Descriptor("cmd.disabled", canExecute: false));
        var unavailable = router.Execute(new UiId("cmd.disabled"));
        Assert.IsFalse(unavailable.Success);
        StringAssert.Contains(unavailable.Message!, "unavailable");
    }

    [TestMethod]
    public void Execute_catches_handler_exceptions_and_publishes_both_outcomes()
    {
        var router = new CommandRouter();
        var observed = new List<CommandResult>();
        router.Executed += (_, args) => observed.Add(args.Result);
        router.Register(Descriptor("cmd.ok", execute: () => { }));
        router.Register(Descriptor("cmd.throws", execute: () => throw new InvalidOperationException("boom")));

        Assert.IsTrue(router.Execute(new UiId("cmd.ok")).Success);
        var failed = router.Execute(new UiId("cmd.throws"));
        Assert.IsFalse(failed.Success);
        StringAssert.Contains(failed.Message!, "boom");
        Assert.AreEqual(2, observed.Count);
        Assert.IsTrue(observed[0].Success);
        Assert.IsFalse(observed[1].Success);
    }

    [TestMethod]
    public void CanExecute_is_false_for_unknown_and_for_a_throwing_predicate()
    {
        var router = new CommandRouter();
        Assert.IsFalse(router.CanExecute(new UiId("missing")));

        router.Register(new CommandDescriptor(
            new UiId("cmd.bad"), "bad",
            () => throw new InvalidOperationException("predicate"),
            () => { }));
        Assert.IsFalse(router.CanExecute(new UiId("cmd.bad")));
    }

    [TestMethod]
    public void Executed_observers_are_isolated_from_the_result()
    {
        var router = new CommandRouter();
        var reached = false;
        router.Executed += (_, _) => throw new InvalidOperationException("observer");
        router.Executed += (_, _) => reached = true;
        router.Register(Descriptor("cmd.ok"));

        var result = router.Execute(new UiId("cmd.ok"));

        Assert.IsTrue(result.Success);
        Assert.IsTrue(reached);
    }

    [TestMethod]
    public void Register_rejects_a_second_descriptor_with_the_same_gesture()
    {
        var router = new CommandRouter();
        Assert.IsTrue(router.Register(Descriptor("cmd.first", gesture: "Ctrl+K")));
        Assert.IsFalse(router.Register(Descriptor("cmd.second", gesture: "ctrl+k")));
        Assert.AreEqual(1, router.Commands.Count);
    }

    [TestMethod]
    public void Failure_results_carry_structured_codes()
    {
        var router = new CommandRouter();
        Assert.AreEqual("command.unknown", router.Execute(new UiId("missing")).Code);
        router.Register(Descriptor("cmd.disabled", canExecute: false));
        Assert.AreEqual(
            "command.unavailable", router.Execute(new UiId("cmd.disabled")).Code);
        router.Register(Descriptor("cmd.throws", execute: () => throw new InvalidOperationException()));
        Assert.AreEqual("command.exception", router.Execute(new UiId("cmd.throws")).Code);
    }

    [TestMethod]
    public void Gesture_is_metadata_only_and_preserved_on_the_descriptor()
    {
        var router = new CommandRouter();
        router.Register(Descriptor("cmd.gesture", gesture: "Ctrl+D"));
        var descriptor = router.Commands.Single(command => command.Id.Value == "cmd.gesture");
        Assert.AreEqual("Ctrl+D", descriptor.Gesture);
    }
}
