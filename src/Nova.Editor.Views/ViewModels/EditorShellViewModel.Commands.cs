using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.Text;
using Avalonia.Threading;
using Nova.Editor.Native;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Layout;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Projects;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Capabilities;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.ViewModels;

public sealed partial class EditorShellViewModel
{
    private void RegisterShellCommands()
    {
        var router = _workspace.Router;
        router.Register(new CommandDescriptor(
            NovaCommandIds.OpenMainScene, NovaStrings.Get("shell.scene.main"),
            () => true,
            () => OpenMainSceneCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.OpenArenaScene, NovaStrings.Get("shell.scene.arena"),
            () => true,
            () => OpenArenaSceneCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.CloseProject, NovaStrings.Get("shell.file.close-project"),
            () => CloseProjectCommand.CanExecute(null),
            () => CloseProjectCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Play, NovaStrings.Get("shell.toolbar.play"),
            () => PlayCommand.CanExecute(null),
            () => PlayCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Pause, NovaStrings.Get("shell.toolbar.pause"),
            () => PauseCommand.CanExecute(null),
            () => PauseCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Step, NovaStrings.Get("shell.toolbar.step"),
            () => StepCommand.CanExecute(null),
            () => StepCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Stop, NovaStrings.Get("shell.toolbar.stop"),
            () => StopCommand.CanExecute(null),
            () => StopCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleGameView, NovaStrings.Get("shell.view.game-view-pip"),
            () => ToggleGameViewCommand.CanExecute(null),
            () => ToggleGameViewCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.AddComponent, NovaStrings.Get("inspector.add-component"),
            () => AddComponentCommand.CanExecute(null),
            () => AddComponentCommand.Execute(null)));

        // Viewport tools and view operations are exposed through the same router
        // as authoring commands, so the palette, menus and future automation
        // share one descriptor instead of duplicating gesture switch cases.
        var viewportCategory = NovaStrings.Get("viewport.command.category");
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectTool, NovaStrings.Get("viewport.tool.select"),
            () => true,
            () => Scene.SetTool(SceneViewportTool.Select),
            "Q", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportMoveTool, NovaStrings.Get("viewport.tool.move"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Move),
            "W", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportRotateTool, NovaStrings.Get("viewport.tool.rotate"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Rotate),
            "E", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportScaleTool, NovaStrings.Get("viewport.tool.scale"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Scale),
            "R", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportFrameSelected, NovaStrings.Get("viewport.context.focus"),
            () => Scene.SupportsCameraState && _workspace.Selection.SelectedId is not null,
            () => Scene.FocusSelected(),
            "F", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportFrameAll, NovaStrings.Get("viewport.context.frame-all"),
            () => Scene.SupportsCameraState,
            () => Scene.FrameAll(),
            "Home", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleProjection,
            NovaStrings.Get("viewport.command.toggle-projection"),
            () => Scene.SupportsCameraState,
            () => Scene.ToggleProjection(),
            "NumPad5", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCycleSpace, NovaStrings.Get("viewport.command.cycle-space"),
            () => Scene.SupportsGizmoState,
            () => Scene.CycleSpace(),
            "X", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleMeasure, NovaStrings.Get("viewport.command.toggle-measure"),
            () => true,
            () => Scene.ToggleMeasure(),
            "M", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportIsolateSelection,
            NovaStrings.Get("viewport.command.isolate"),
            () => _workspace.Selection.SelectedId is not null,
            () => Scene.ToggleLocalView(),
            null, null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectSimilar,
            NovaStrings.Get("viewport.command.select-similar"),
            () => _workspace.Selection.SelectedId is not null,
            () => _workspace.SelectSimilar(),
            null, null, viewportCategory));

        // Selection set operations were only reachable from the viewport key
        // handler; registering them exposes the palette/automation surfaces and
        // keeps Select All / Invert / Deselect on one descriptor.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectAll,
            NovaStrings.Get("viewport.command.select-all"),
            () => true,
            () => Hierarchy.SelectAll(),
            "A", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportInvertSelection,
            NovaStrings.Get("viewport.command.invert-selection"),
            () => true,
            () => Hierarchy.InvertSelection(),
            "Ctrl+I", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectNone,
            NovaStrings.Get("viewport.command.select-none"),
            () => _workspace.Selection.SelectedId is not null,
            () => _workspace.Selection.Clear(),
            "Alt+A", null, viewportCategory));
        // Ctrl+NumPad0 matches the existing viewport key handler. The scene
        // camera is selected for entry; CameraViewActive keeps exit available.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleCameraView,
            NovaStrings.Get("viewport.command.camera-view"),
            () => Scene.SupportsCameraState
                  && (Scene.CameraViewActive || _selectedNode?.Node.Type == "Camera"),
            () => Scene.ToggleCameraView(),
            "Ctrl+NumPad0", null, viewportCategory));
        // Standard axis views and the quad-view toggle are the last view
        // operations exposed only by the viewport chrome. Registering them
        // keeps the View menu, palette and keyboard on one descriptor.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownX, NovaStrings.Get("viewport.axis.x"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(0),
            "NumPad3", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownY, NovaStrings.Get("viewport.axis.y"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(1),
            "NumPad7", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownZ, NovaStrings.Get("viewport.axis.z"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(2),
            "NumPad1", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleQuadView,
            NovaStrings.Get("viewport.command.quad-view"),
            () => Scene.SupportsViewportLayout,
            () => Scene.QuadView = !Scene.QuadView,
            null, null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCycleShading,
            NovaStrings.Get("viewport.command.cycle-shading"),
            () => Scene.SupportsViewMode,
            () => Scene.CycleShading(),
            "Shift+Z", null, viewportCategory));

        // Alignment is a managed scene edit, so it goes through the same router
        // as authoring commands. Each axis/mode pair is addressable by id and
        // shares one localized label with the context submenu.
        var alignCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionAlignMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportAlignXMin, SelectionAlignAxis.X,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.x-min")),
            (NovaCommandIds.ViewportAlignXCenter, SelectionAlignAxis.X,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.x-center")),
            (NovaCommandIds.ViewportAlignXMax, SelectionAlignAxis.X,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.x-max")),
            (NovaCommandIds.ViewportAlignYMin, SelectionAlignAxis.Y,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.y-min")),
            (NovaCommandIds.ViewportAlignYCenter, SelectionAlignAxis.Y,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.y-center")),
            (NovaCommandIds.ViewportAlignYMax, SelectionAlignAxis.Y,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.y-max")),
            (NovaCommandIds.ViewportAlignZMin, SelectionAlignAxis.Z,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.z-min")),
            (NovaCommandIds.ViewportAlignZCenter, SelectionAlignAxis.Z,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.z-center")),
            (NovaCommandIds.ViewportAlignZMax, SelectionAlignAxis.Z,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.z-max")),
        };
        foreach (var align in alignCommands)
        {
            router.Register(new CommandDescriptor(
                align.Id, align.Label,
                () => _workspace.CanEditScene
                      && _workspace.SelectedSubtreeRootCount >= 2,
                () => _workspace.AlignSelection(align.Axis, align.Mode, align.Label),
                null, null, viewportCategory));
        }

        // "Align to Active" is the reference-object variant used by Blender
        // and Unity: the last selected object stays fixed and every other root
        // snaps to its bounds instead of to the combined selection box.
        var alignActiveCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionAlignMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportAlignActiveXMin, SelectionAlignAxis.X,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.x-min")),
            (NovaCommandIds.ViewportAlignActiveXCenter, SelectionAlignAxis.X,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.x-center")),
            (NovaCommandIds.ViewportAlignActiveXMax, SelectionAlignAxis.X,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.x-max")),
            (NovaCommandIds.ViewportAlignActiveYMin, SelectionAlignAxis.Y,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.y-min")),
            (NovaCommandIds.ViewportAlignActiveYCenter, SelectionAlignAxis.Y,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.y-center")),
            (NovaCommandIds.ViewportAlignActiveYMax, SelectionAlignAxis.Y,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.y-max")),
            (NovaCommandIds.ViewportAlignActiveZMin, SelectionAlignAxis.Z,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.z-min")),
            (NovaCommandIds.ViewportAlignActiveZCenter, SelectionAlignAxis.Z,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.z-center")),
            (NovaCommandIds.ViewportAlignActiveZMax, SelectionAlignAxis.Z,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.z-max")),
        };
        foreach (var align in alignActiveCommands)
        {
            router.Register(new CommandDescriptor(
                align.Id, align.Label,
                () => _workspace.CanEditScene && _workspace.CanAlignToActive,
                () => _workspace.AlignSelectionToActive(
                    align.Axis, align.Mode, align.Label),
                null, null, viewportCategory));
        }

        // Rotation alignment reuses the active reference but copies only the
        // world rotation, keeping each root's position and scale intact.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportAlignActiveRotation,
            NovaStrings.Get("viewport.align-active.rotation"),
            () => _workspace.CanEditScene && _workspace.CanAlignToActive,
            () => _workspace.AlignSelectionRotationToActive(
                NovaStrings.Get("viewport.align-active.rotation")),
            null, null, viewportCategory));

        // Snap the whole selection to the editable 3D cursor. This is a group
        // translation, so relative layout is preserved and one undo restores it.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportAlignToCursor,
            NovaStrings.Get("viewport.align.cursor"),
            () => _workspace.CanEditScene
                  && _workspace.SelectedSubtreeRootCount >= 1,
            () => _workspace.AlignSelectionToCursor(
                Scene.CursorPosition,
                NovaStrings.Get("viewport.align.cursor")),
            null, null, viewportCategory));

        // The inverse cursor workflow: move the authoring cursor to the
        // selection's AABB center. It does not touch the scene or history.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToSelected,
            NovaStrings.Get("viewport.cursor.to-selected"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToSelection(),
            null, null, viewportCategory));

        // Blender's "Cursor to Active": use the primary entity's pivot instead
        // of the selection bounds center so offset-pivot meshes align exactly.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToActive,
            NovaStrings.Get("viewport.cursor.to-active"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToActive(),
            null, null, viewportCategory));

        // The median-of-origins origin: the bounds-independent center of the
        // selection pivots, distinct from the AABB center above.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToMedian,
            NovaStrings.Get("viewport.cursor.to-median"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToMedianOrigins(),
            null, null, viewportCategory));

        // Blender's "Cursor to Grid": snap the authored cursor to the visible
        // grid base cell without touching the scene or history.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToGrid,
            NovaStrings.Get("viewport.cursor.to-grid"),
            () => true,
            () => Scene.SnapCursorToGrid(),
            null, null, viewportCategory));

        // Completes the cursor workflow with the Blender snap-pie entry. The
        // cursor is authoring state, so resetting it has no undo entry.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToWorldOrigin,
            NovaStrings.Get("viewport.cursor.to-origin"),
            () => true,
            () => Scene.ResetCursor(),
            null, null, viewportCategory));

        // Distribute matches the second half of the Align/Distribute toolset
        // in Blender/Unity: three or more objects, extremes fixed, intermediate
        // centres or gaps made even.
        var distributeCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionDistributeMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportDistributeXCenters, SelectionAlignAxis.X,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.x-centers")),
            (NovaCommandIds.ViewportDistributeXGaps, SelectionAlignAxis.X,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.x-gaps")),
            (NovaCommandIds.ViewportDistributeYCenters, SelectionAlignAxis.Y,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.y-centers")),
            (NovaCommandIds.ViewportDistributeYGaps, SelectionAlignAxis.Y,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.y-gaps")),
            (NovaCommandIds.ViewportDistributeZCenters, SelectionAlignAxis.Z,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.z-centers")),
            (NovaCommandIds.ViewportDistributeZGaps, SelectionAlignAxis.Z,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.z-gaps")),
        };
        foreach (var distribute in distributeCommands)
        {
            router.Register(new CommandDescriptor(
                distribute.Id, distribute.Label,
                () => _workspace.CanEditScene
                      && _workspace.SelectedSubtreeRootCount >= 3,
                () => _workspace.DistributeSelection(
                    distribute.Axis, distribute.Mode, distribute.Label),
                null, null, viewportCategory));
        }
    }
}
