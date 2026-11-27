using System.Diagnostics;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.UI.Core.Hierarchy;
using Nova.UI.Core.Layout;
using Nova.UI.Core.State;
using Nova.UI;

namespace Nova.Editor.PerformanceTests;

/// <summary>
/// Coarse CI smoke budgets. They are not a substitute for the documented
/// benchmark on target hardware; they catch catastrophic regressions only.
/// </summary>
[TestClass]
[TestCategory("Performance")]
public sealed class InteractionBudgetTests
{
    public TestContext TestContext { get; set; } = null!;

    [TestMethod]
    public void Local_state_update_p95_is_under_50ms()
    {
        var store = new InMemoryUiStateStore();
        var id = new UiId("perf.node");
        var samples = new List<double>(2000);

        for (var i = 0; i < 2000; i++)
        {
            var sw = Stopwatch.StartNew();
            store.Set(id, "value", i);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"UiStateStore.Set p95 = {p95:F3} ms, revision={store.Revision}");
        Assert.IsTrue(p95 < 50, $"p95 {p95:F3} ms exceeded 50 ms budget");
    }

    [TestMethod]
    public void Edit_command_on_10k_nodes_p95_is_under_50ms()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Root", "Scene");
        var document = new SceneDocument(root);
        SceneNode? target = null;

        for (var i = 0; i < 10_000; i++)
        {
            var node = SceneNodeSchema.CreateNode(new UiId($"entity.{i}"), $"Entity {i}", "Entity");
            document.AddNode(root, node);
            if (i == 9_999) target = node;
        }

        Assert.IsNotNull(target);
        var samples = new List<double>(500);

        for (var i = 0; i < 500; i++)
        {
            var sw = Stopwatch.StartNew();
            var command = new EditPropertyCommand(
                document, target, "position.x", (double)i);
            command.Execute();
            command.Undo();
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"EditPropertyCommand p95 = {p95:F3} ms over 10k nodes");
        Assert.IsTrue(p95 < 50, $"p95 {p95:F3} ms exceeded 50 ms budget");
    }

    [TestMethod]
    public void State_updates_allocate_a_bounded_amount_for_10k_writes()
    {
        var store = new InMemoryUiStateStore();
        var id = new UiId("perf.alloc");
        var before = GC.GetAllocatedBytesForCurrentThread();

        for (var i = 0; i < 10_000; i++)
            store.Set(id, "value", i);

        var allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        TestContext.WriteLine($"10k UiStateStore writes allocated {allocated / 1024d:F1} KiB");
        Assert.IsTrue(allocated < 10 * 1024 * 1024,
            $"10k writes allocated {allocated / 1024d:F1} KiB");
    }

    [TestMethod]
    public void Layout_serialization_p95_is_under_50ms()
    {
        var layout = WorkspaceLayout.Default with { HierarchyWidth = 280, ConsoleHeight = 210 };
        var samples = new List<double>(200);

        for (var i = 0; i < 200; i++)
        {
            var sw = Stopwatch.StartNew();
            var json = WorkspaceLayoutSerializer.Serialize(layout);
            _ = WorkspaceLayoutSerializer.Deserialize(json);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"Layout serialize+parse p95 = {p95:F3} ms");
        Assert.IsTrue(p95 < 50, $"p95 {p95:F3} ms exceeded 50 ms budget");
    }

    [TestMethod]
    public void Scene_lookup_is_indexed_not_linear()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Root", "Scene");
        var document = new SceneDocument(root);
        for (var i = 0; i < 10_000; i++)
            document.AddNode(root, SceneNodeSchema.CreateNode(new UiId($"entity.{i}"), $"E{i}", "Entity"));

        var sw = Stopwatch.StartNew();
        for (var i = 0; i < 10_000; i++)
            Assert.IsNotNull(document.Find(new UiId($"entity.{i}")));
        sw.Stop();

        var total = sw.Elapsed.TotalMilliseconds;
        TestContext.WriteLine($"10k indexed lookups = {total:F3} ms");
        Assert.IsTrue(total < 500, $"indexed lookup budget exceeded: {total:F3} ms");
    }

    [TestMethod]
    public void Hierarchy_flatten_of_10k_nodes_p95_is_under_16ms()
    {
        var model = BuildHierarchy(10_000);
        var samples = new List<double>(200);

        for (var i = 0; i < 200; i++)
        {
            var sw = Stopwatch.StartNew();
            var rows = model.Flatten();
            sw.Stop();
            Assert.AreEqual(10_001, rows.Count);
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"10k hierarchy flatten p95 = {p95:F3} ms");
        Assert.IsTrue(p95 < 16, $"p95 {p95:F3} ms exceeded the 16 ms frame budget");
    }

    [TestMethod]
    public void Hierarchy_search_filter_over_10k_nodes_p95_is_under_16ms()
    {
        var model = BuildHierarchy(10_000);
        var query = HierarchySearchQuery.Parse("entity 42");
        var samples = new List<double>(200);

        for (var i = 0; i < 200; i++)
        {
            var sw = Stopwatch.StartNew();
            var rows = model.Flatten(query);
            sw.Stop();
            Assert.IsTrue(rows.Count > 0);
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"10k hierarchy search p95 = {p95:F3} ms");
        Assert.IsTrue(p95 < 16, $"p95 {p95:F3} ms exceeded the 16 ms frame budget");
    }

    [TestMethod]
    public void Hierarchy_incremental_add_and_remove_p95_is_under_16ms()
    {
        var model = BuildHierarchy(10_000);
        var samples = new List<double>(400);

        for (var i = 0; i < 200; i++)
        {
            var id = $"perf.added.{i}";
            var sw = Stopwatch.StartNew();
            model.Upsert(new HierarchyNodeRecord(id, $"Added {i}", "Entity", "scene.root", 10_000 + i));
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);

            sw.Restart();
            model.Remove(id);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"10k hierarchy incremental p95 = {p95:F3} ms");
        Assert.IsTrue(p95 < 16, $"p95 {p95:F3} ms exceeded the 16 ms frame budget");
    }

    private static HierarchyProjection BuildHierarchy(int count)
    {
        var model = new HierarchyProjection();
        model.Upsert(new HierarchyNodeRecord("scene.root", "Root", "Scene", null, 0));
        for (var i = 0; i < count; i++)
        {
            model.Upsert(new HierarchyNodeRecord(
                $"entity.{i}",
                $"Entity {i}",
                i % 7 == 0 ? "Light" : "Entity",
                "scene.root",
                i));
        }

        return model;
    }

    private static double Percentile(List<double> samples, double percentile)
    {
        samples.Sort();
        var index = (int)Math.Ceiling(percentile * samples.Count) - 1;
        return samples[Math.Clamp(index, 0, samples.Count - 1)];
    }
}
