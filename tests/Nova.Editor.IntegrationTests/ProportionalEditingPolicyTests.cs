using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;
using System.Numerics;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Object-mode proportional editing: the falloff curve, the neighbor inclusion
/// rules, and the view-model tool options. These are pure contract tests; the
/// gizmo drag itself is exercised by the shell.
/// </summary>
[TestClass]
public sealed class ProportionalEditingPolicyTests
{
    [TestMethod]
    public void Weight_is_full_at_the_pivot_and_zero_at_the_radius()
    {
        foreach (var falloff in Enum.GetValues<SceneViewportFalloff>())
        {
            Assert.AreEqual(1f,
                ProportionalEditingPolicy.Weight(0f, 2f, falloff),
                1e-5f, $"{falloff} at the pivot");
            Assert.AreEqual(0f,
                ProportionalEditingPolicy.Weight(2f, 2f, falloff),
                1e-5f, $"{falloff} at the radius");
            Assert.AreEqual(0f,
                ProportionalEditingPolicy.Weight(3f, 2f, falloff),
                1e-5f, $"{falloff} beyond the radius");
        }
    }

    [TestMethod]
    public void Falloff_curves_are_monotonic_and_smooth_has_the_expected_midpoint()
    {
        foreach (var falloff in new[]
                 {
                     SceneViewportFalloff.Linear,
                     SceneViewportFalloff.Smooth,
                     SceneViewportFalloff.Sharp,
                     SceneViewportFalloff.Sphere,
                     SceneViewportFalloff.Root,
                 })
        {
            var previous = 1f;
            for (var step = 1; step <= 10; step++)
            {
                var weight = ProportionalEditingPolicy.Weight(
                    step / 10f, 1f, falloff);
                Assert.IsTrue(weight <= previous + 1e-5f,
                    $"{falloff} must not increase with distance");
                Assert.IsTrue(weight >= 0f, $"{falloff} must stay non-negative");
                previous = weight;
            }
        }

        Assert.AreEqual(0.5f,
            ProportionalEditingPolicy.Weight(0.5f, 1f,
                SceneViewportFalloff.Smooth),
            1e-5f);
        Assert.AreEqual(1f,
            ProportionalEditingPolicy.Weight(0.9f, 1f,
                SceneViewportFalloff.Constant),
            1e-5f);
    }

    [TestMethod]
    public void A_non_finite_or_non_positive_radius_contributes_nothing()
    {
        Assert.AreEqual(0f,
            ProportionalEditingPolicy.Weight(0.5f, 0f,
                SceneViewportFalloff.Smooth));
        Assert.AreEqual(0f,
            ProportionalEditingPolicy.Weight(0.5f, -1f,
                SceneViewportFalloff.Linear));
        Assert.AreEqual(0f,
            ProportionalEditingPolicy.Weight(0.5f, float.NaN,
                SceneViewportFalloff.Sphere));
        Assert.AreEqual(0f,
            ProportionalEditingPolicy.Weight(float.PositiveInfinity, 1f,
                SceneViewportFalloff.Root));
    }

    [TestMethod]
    public void Neighbors_exclude_selection_descendants_and_ancestors()
    {
        var root = new SceneNode(new UiId("root"), "Root", "Scene");
        var document = new SceneDocument(root);
        var arena = Node("entity.arena", 0d);
        var selected = Node("entity.selected", 0.25d);
        var child = Node("entity.child", 0.5d);
        var near = Node("entity.near", 0.75d);
        var far = Node("entity.far", 10d);
        document.AddNode(root, arena);
        document.AddNode(arena, selected);
        document.AddNode(selected, child);
        document.AddNode(root, near);
        document.AddNode(root, far);

        var targets = ProportionalEditingPolicy.CollectNeighbors(
            root, [selected], Vector3.Zero, 2f,
            SceneViewportFalloff.Constant);

        CollectionAssert.AreEqual(
            new[] { "entity.near" },
            targets.Select(target => target.Node.Id.Value).ToArray(),
            "only the unrelated node inside the radius may join the drag");
        Assert.AreEqual(1f, targets[0].Weight, 1e-5f);
    }

    [TestMethod]
    public void Neighbor_weights_follow_the_curve_and_skip_inactive_subtrees()
    {
        var root = new SceneNode(new UiId("root"), "Root", "Scene");
        var document = new SceneDocument(root);
        var selected = Node("entity.selected", 0d);
        var mid = Node("entity.mid", 1d);
        var hidden = Node("entity.hidden", 0.25d);
        hidden.ActiveSelf = false;
        var hiddenParent = Node("entity.hidden-parent", 0.5d);
        var visibleChild = Node("entity.visible-child", 0.5d);
        hiddenParent.ActiveSelf = false;
        document.AddNode(root, selected);
        document.AddNode(root, mid);
        document.AddNode(root, hidden);
        document.AddNode(root, hiddenParent);
        document.AddNode(hiddenParent, visibleChild);

        var targets = ProportionalEditingPolicy.CollectNeighbors(
            root, [selected], Vector3.Zero, 2f,
            SceneViewportFalloff.Smooth);

        Assert.AreEqual(1, targets.Count);
        Assert.AreEqual("entity.mid", targets[0].Node.Id.Value);
        Assert.AreEqual(0.5f, targets[0].Weight, 1e-5f,
            "smooth falloff at half the radius is 0.5");

        // The drag applies the same delta scaled by the weight: a half-weight
        // neighbor moves half as far as the selection.
        var neighbor = targets[0].Node;
        TransformGizmoMath.WritePreview(neighbor,
            TransformGizmoMath.TranslateWorld(neighbor,
                new Vector3(2f, 0f, 0f) * targets[0].Weight));
        Assert.AreEqual(2d, neighbor.GetProperty("position.x"));
    }

    [TestMethod]
    public void View_model_toggle_clamps_the_radius_and_names_the_curve()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(
            Path.GetTempPath(), $"nova-prop-{Guid.NewGuid():N}.json"));
        using var scene = new SceneViewportViewModel(workspace);

        Assert.IsFalse(scene.ProportionalEditing);
        scene.ToggleProportionalEditing();
        Assert.IsTrue(scene.ProportionalEditing);
        Assert.AreEqual(
            NovaStrings.Format("viewport.proportional.label", 1f),
            scene.ProportionalLabel);

        scene.ProportionalRadius = 0f;
        Assert.AreEqual(ProportionalEditingPolicy.MinimumRadius,
            scene.ProportionalRadius, 1e-5f);
        scene.ProportionalRadius = 1e9f;
        Assert.AreEqual(ProportionalEditingPolicy.MaximumRadius,
            scene.ProportionalRadius, 1e-5f);

        scene.ProportionalFalloff = SceneViewportFalloff.Sphere;
        Assert.AreEqual(NovaStrings.Get("viewport.falloff.sphere"),
            scene.ProportionalFalloffLabel);
        CollectionAssert.Contains(
            scene.ProportionalFalloffs.ToArray(),
            SceneViewportFalloff.Constant);
    }

    private static SceneNode Node(string id, double x)
    {
        var node = new SceneNode(new UiId(id), id, "Entity");
        node.SetProperty("position.x", x);
        return node;
    }
}
