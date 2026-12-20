using Avalonia.Input;
using Nova.Editor.Services;
using Nova.Editor.Views.ViewModels;
using Nova.Editor.Views.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The viewport tool registry is the source of truth for the toolbar, the
/// keyboard shortcuts and programmatic activation. These tests pin the built-in
/// order, extension registration/unregistration, shortcut dispatch and the
/// capability gate that still applies to transform tools.
/// </summary>
[TestClass]
public sealed class ViewportToolRegistryTests
{
    [TestMethod]
    public void Default_registry_registers_the_four_transform_tools_in_order()
    {
        var registry = ViewportToolRegistry.CreateDefault();

        CollectionAssert.AreEqual(
            new[]
            {
                "viewport.tool.select",
                "viewport.tool.move",
                "viewport.tool.rotate",
                "viewport.tool.scale",
            },
            registry.Tools.Select(tool => tool.Id).ToArray());
        CollectionAssert.AreEqual(
            new[]
            {
                SceneViewportTool.Select,
                SceneViewportTool.Move,
                SceneViewportTool.Rotate,
                SceneViewportTool.Scale,
            },
            registry.Tools.Select(tool => tool.Transform!.Value).ToArray());
        CollectionAssert.AreEqual(
            new[] { Key.Q, Key.W, Key.E, Key.R },
            registry.Tools.Select(tool => tool.Shortcut).ToArray());
        Assert.IsTrue(registry.Tools.All(tool => tool.IsBuiltIn));
        Assert.IsFalse(string.IsNullOrWhiteSpace(registry.Tools[0].Label));
        Assert.IsFalse(string.IsNullOrWhiteSpace(registry.Tools[0].Tooltip));
    }

    [TestMethod]
    public void Duplicate_ids_are_rejected_without_mutating_the_registry()
    {
        var registry = ViewportToolRegistry.CreateDefault();
        var changed = 0;
        registry.Changed += (_, _) => changed++;

        var duplicate = new ViewportToolDescriptor(
            "viewport.tool.move", "Impostor",
            transform: SceneViewportTool.Move);

        Assert.IsFalse(registry.Register(duplicate));
        Assert.AreEqual(4, registry.Tools.Count);
        Assert.AreEqual(0, changed, "a rejected registration must not notify");
        Assert.AreSame(
            registry.Tools.Single(tool => tool.Id == "viewport.tool.move"),
            registry.Find("viewport.tool.move"));
    }

    [TestMethod]
    public void Extension_tools_register_by_shortcut_and_unregister_cleanly()
    {
        var registry = ViewportToolRegistry.CreateDefault();
        var changed = 0;
        registry.Changed += (_, _) => changed++;

        var ping = new ViewportToolDescriptor(
            "acme.ping", "Ping", "Ping the selection",
            Key.F5, KeyModifiers.None, activate: _ => { });

        Assert.IsTrue(registry.Register(ping));
        Assert.AreEqual(1, changed);
        Assert.AreEqual(5, registry.Tools.Count);

        var byShortcut = registry.FindByShortcut(Key.F5, KeyModifiers.None);
        Assert.AreSame(ping, byShortcut);
        Assert.IsNull(registry.FindByShortcut(Key.F5, KeyModifiers.Control),
            "the modifier must match exactly");
        Assert.IsNull(registry.FindByShortcut(Key.None, KeyModifiers.None));

        Assert.IsTrue(registry.Unregister("acme.ping"));
        Assert.AreEqual(2, changed);
        Assert.IsNull(registry.Find("acme.ping"));
        Assert.IsNull(registry.FindByShortcut(Key.F5, KeyModifiers.None));
        Assert.IsFalse(registry.Unregister("acme.ping"));
    }

    [TestMethod]
    public void A_tool_must_map_to_a_transform_or_a_callback()
    {
        Assert.ThrowsException<ArgumentException>(() =>
            new ViewportToolDescriptor("acme.empty", "Empty"));
        Assert.ThrowsException<ArgumentException>(() =>
            new ViewportToolDescriptor("   ", "Blank"));

        // Extensions may combine a native gizmo transform with an activation
        // callback; the combination is not marked built-in.
        var combined = new ViewportToolDescriptor(
            "acme.both", "Both",
            transform: SceneViewportTool.Move,
            activate: _ => { });
        Assert.AreEqual(SceneViewportTool.Move, combined.Transform);
        Assert.IsNotNull(combined.Activate);
        Assert.IsFalse(combined.IsBuiltIn);

        var transformOnly = new ViewportToolDescriptor(
            "acme.alias", "Alias", transform: SceneViewportTool.Rotate);
        Assert.AreEqual(SceneViewportTool.Rotate, transformOnly.Transform);
        Assert.IsNull(transformOnly.Activate);
        Assert.IsFalse(transformOnly.IsBuiltIn);

        // v1.65: custom native gizmo shape / pointer handlers are valid tool
        // bindings even without a built-in transform or activation callback.
        var gizmoOnly = new ViewportToolDescriptor(
            "acme.gizmo", "Gizmo", gizmo: _ => null);
        Assert.IsNotNull(gizmoOnly.Gizmo);
        Assert.IsFalse(gizmoOnly.IsBuiltIn);
        var pointerOnly = new ViewportToolDescriptor(
            "acme.pointer", "Pointer", pointer: (_, _) => { });
        Assert.IsNotNull(pointerOnly.Pointer);
        Assert.IsFalse(pointerOnly.IsBuiltIn);
    }

    [TestMethod]
    public void Transform_backed_extension_tools_register_beside_builtins()
    {
        var registry = ViewportToolRegistry.CreateDefault();
        var alias = new ViewportToolDescriptor(
            "acme.alias", "Alias", transform: SceneViewportTool.Move);
        var combined = new ViewportToolDescriptor(
            "acme.rotate", "Custom Rotate",
            shortcut: Key.F6, shortcutModifiers: KeyModifiers.None,
            transform: SceneViewportTool.Rotate, activate: _ => { });

        Assert.IsTrue(registry.Register(alias));
        Assert.IsTrue(registry.Register(combined));
        Assert.AreEqual(6, registry.Tools.Count);
        Assert.IsFalse(alias.IsBuiltIn);
        Assert.IsFalse(combined.IsBuiltIn);
        Assert.AreSame(combined, registry.FindByShortcut(Key.F6, KeyModifiers.None));
    }

    [TestMethod]
    public void View_model_exposes_extension_tools_and_activates_them()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(
            Path.GetTempPath(), $"nova-tools-{Guid.NewGuid():N}.json"));
        using var scene = new SceneViewportViewModel(workspace);

        SceneViewportViewModel? received = null;
        var activations = 0;
        var ping = new ViewportToolDescriptor(
            "acme.ping", "Ping", "Ping the selection",
            Key.F5, KeyModifiers.None,
            activate: viewModel =>
            {
                received = viewModel;
                activations++;
            });

        Assert.IsTrue(scene.RegisterTool(ping));
        Assert.IsTrue(scene.HasExtensionTools);
        CollectionAssert.AreEqual(
            new[] { "acme.ping" },
            scene.ExtensionTools.Select(tool => tool.Id).ToArray());

        Assert.IsTrue(scene.ActivateTool("acme.ping"));
        Assert.AreSame(scene, received);
        Assert.AreEqual(1, activations);

        Assert.IsTrue(scene.TryActivateToolByShortcut(Key.F5, KeyModifiers.None));
        Assert.AreEqual(2, activations);
        Assert.IsFalse(scene.TryActivateToolByShortcut(Key.F9, KeyModifiers.None));
        Assert.IsFalse(scene.ActivateTool("acme.missing"));

        Assert.IsTrue(scene.UnregisterTool("acme.ping"));
        Assert.IsFalse(scene.HasExtensionTools);
        Assert.AreEqual(0, scene.ExtensionTools.Count);
    }

    [TestMethod]
    public void Built_in_activation_reuses_the_capability_gate()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(
            Path.GetTempPath(), $"nova-tools-{Guid.NewGuid():N}.json"));
        using var scene = new SceneViewportViewModel(workspace);

        Assert.IsFalse(scene.Capabilities.SupportsGizmoState,
            "the sample workspace has no engine host");

        Assert.IsTrue(scene.ActivateTool("viewport.tool.select"));
        Assert.AreEqual(SceneViewportTool.Select, scene.Tool);

        // The registry still routes through SetTool, so a transform tool the
        // native host cannot render is not silently claimed.
        Assert.IsTrue(scene.ActivateTool("viewport.tool.move"));
        Assert.AreEqual(SceneViewportTool.Select, scene.Tool);

        Assert.IsTrue(scene.TryActivateToolByShortcut(Key.W, KeyModifiers.None));
        Assert.AreEqual(SceneViewportTool.Select, scene.Tool);

        // Extension transform tools reuse the same capability gate while
        // still invoking their optional host callback.
        var callbacks = 0;
        Assert.IsTrue(scene.RegisterTool(new ViewportToolDescriptor(
            "acme.gated", "Gated", transform: SceneViewportTool.Move,
            activate: _ => callbacks++)));
        Assert.IsTrue(scene.ActivateTool("acme.gated"));
        Assert.AreEqual(SceneViewportTool.Select, scene.Tool);
        Assert.AreEqual(1, callbacks);

        Assert.IsFalse(scene.ActivateTool("viewport.tool.unknown"));
    }
}
