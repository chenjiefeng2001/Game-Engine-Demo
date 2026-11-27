using System;
using AvaloniaEditor.Viewport;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportStateTests
{
    [TestMethod]
    public void DefaultsAndTransientStateAreSeparated()
    {
        var state = new ViewportState();
        var interaction = new ViewportInteractionState();
        Assert.AreEqual(ViewportPivotMode.Center, state.PivotMode);
        Assert.AreEqual(ViewportViewMode.Lit, state.Display.ViewMode);
        interaction.MouseCaptured = true;
        interaction.GizmoDragActive = true;
        interaction.PendingPickToken = 42;
        interaction.ClearTransient();
        Assert.IsFalse(interaction.MouseCaptured);
        Assert.IsFalse(interaction.GizmoDragActive);
        Assert.AreEqual(0u, interaction.PendingPickToken);
        Assert.AreEqual(ViewportViewMode.Lit, state.Display.ViewMode);
    }

    [TestMethod]
    public void ValidatorRejectsInvalidCameraAndGrid()
    {
        var state = new ViewportState();
        Assert.AreEqual(0, ViewportStateValidator.Validate(state).Count);
        state.Camera = state.Camera with { NearPlane = 10, FarPlane = 1 };
        state.GridSnap = state.GridSnap with { GridOpacity = 2 };
        Assert.IsTrue(ViewportStateValidator.Validate(state).Count >= 2);
    }

    [TestMethod]
    public void InputPriorityIsExplicit()
    {
        Assert.AreEqual(ViewportInputPriority.UiControl,
            ViewportInputRouter.Route(true, true, true, true));
        Assert.AreEqual(ViewportInputPriority.Gizmo,
            ViewportInputRouter.Route(false, true, true, true));
        Assert.AreEqual(ViewportInputPriority.ScenePicking,
            ViewportInputRouter.Route(false, false, true, true));
        Assert.AreEqual(ViewportInputPriority.CameraNavigation,
            ViewportInputRouter.Route(false, false, false, true));
    }
}