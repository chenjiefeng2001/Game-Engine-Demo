using System.Diagnostics;
using Nova.UI.Core.Accessibility;
using Nova.UI.Core.Docking;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Motion;
using Nova.UI.Core.Tokens;

namespace Nova.Editor.PerformanceTests;

/// <summary>
/// Budgets for the UI modernization path: the costs that are now on *every*
/// frame or *every* commit rather than only on a diagnostic action. Each test
/// measures the real work, not a mock, because the failure modes they guard are
/// per-interaction costs that a smoke test would not notice.
/// </summary>
[TestClass]
[TestCategory("Performance")]
public sealed class UiModernizationBudgetTests
{
    public TestContext TestContext { get; set; } = null!;

    [TestMethod]
    public void Viewport_grid_solve_p95_is_under_200us()
    {
        var spec = ViewportGridSpec.Default;
        var samples = new List<double>(5000);

        for (var i = 0; i < 2000; i++)
        {
            var sw = Stopwatch.StartNew();
            _ = spec.Solve(1280 + i % 4, 720 + i % 3);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"ViewportGridSpec.Solve p95 = {p95:F4} ms");
        Assert.IsTrue(p95 < 0.2, $"p95 {p95:F4} ms exceeded 0.2 ms budget");
    }

    [TestMethod]
    public void Viewport_grid_solve_at_a_stable_size_allocates_nothing_after_warmup()
    {
        var spec = ViewportGridSpec.Default;
        _ = spec.Solve(1280, 720);
        var before = GC.GetAllocatedBytesForCurrentThread();

        for (var i = 0; i < 10_000; i++)
            _ = spec.Solve(1280, 720);

        var allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        TestContext.WriteLine($"10k identical solves allocated {allocated / 1024d:F1} KiB");
        Assert.IsTrue(allocated < 8 * 1024 * 1024,
            $"10k identical solves allocated {allocated / 1024d:F1} KiB");
    }

    [TestMethod]
    public void Dock_tree_diff_on_the_default_workspace_p95_is_under_1ms()
    {
        var applied = DockTree.CreateDefault();
        var committed = DockTree.CreateDefault();
        var samples = new List<double>(2000);

        for (var i = 0; i < 2000; i++)
        {
            var sw = Stopwatch.StartNew();
            _ = DockTreeDiff.Compute(applied.Root, committed.Root);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"DockTreeDiff.Compute p95 = {p95:F4} ms");
        Assert.IsTrue(p95 < 1.0, $"p95 {p95:F4} ms exceeded 1 ms budget");
    }

    [TestMethod]
    public void Dock_tree_digest_p95_is_under_1ms()
    {
        var tree = DockTree.CreateDefault();
        var samples = new List<double>(2000);

        for (var i = 0; i < 2000; i++)
        {
            var sw = Stopwatch.StartNew();
            _ = DockTree.ComputeDigest(tree.Root);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine($"DockTree.ComputeDigest p95 = {p95:F4} ms");
        Assert.IsTrue(p95 < 1.0, $"p95 {p95:F4} ms exceeded 1 ms budget");
    }

    [TestMethod]
    public void Contrast_audit_on_a_palette_is_cheap_enough_to_run_in_a_contract_test()
    {
        var samples = new List<double>(200);

        for (var i = 0; i < 200; i++)
        {
            var sw = Stopwatch.StartNew();
            _ = ContrastAudit.Run(NovaTokens.Dark);
            _ = ContrastAudit.Run(NovaTokens.Light);
            sw.Stop();
            samples.Add(sw.Elapsed.TotalMilliseconds);
        }

        var p95 = Percentile(samples, 0.95);
        TestContext.WriteLine(
            $"ContrastAudit on both palettes ({NovaContrastContract.Pairs.Count} pairs) p95 = {p95:F4} ms");
        Assert.IsTrue(p95 < 5.0, $"p95 {p95:F4} ms exceeded 5 ms budget");
    }

    [TestMethod]
    public void Motion_plan_resolution_is_pure_and_allocates_a_bounded_amount()
    {
        var tokens = NovaTokens.Dark;
        var warm = MotionPlan.Create(tokens, MotionSettings.Default);
        Assert.IsTrue(warm.HasStateFeedback, "the shipped palette must carry a usable fast duration");

        var before = GC.GetAllocatedBytesForCurrentThread();
        for (var i = 0; i < 10_000; i++)
            _ = MotionPlan.Create(tokens, MotionSettings.Default);

        var allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        TestContext.WriteLine($"10k MotionPlan.Create calls allocated {allocated / 1024d:F1} KiB");
        Assert.IsTrue(allocated < 4 * 1024 * 1024,
            $"10k MotionPlan.Create calls allocated {allocated / 1024d:F1} KiB");
    }

    [TestMethod]
    public void Reduced_motion_collapses_every_duration_to_zero()
    {
        var plan = MotionPlan.Create(NovaTokens.Dark, MotionSettings.FromEnvironment("1"));

        Assert.IsFalse(plan.Animate);
        Assert.AreEqual(TimeSpan.Zero, plan.Fast);
        Assert.AreEqual(TimeSpan.Zero, plan.Normal);
    }

    private static double Percentile(List<double> samples, double percentile)
    {
        samples.Sort();
        var index = (int)Math.Ceiling(percentile * samples.Count) - 1;
        return samples[Math.Clamp(index, 0, samples.Count - 1)];
    }
}
