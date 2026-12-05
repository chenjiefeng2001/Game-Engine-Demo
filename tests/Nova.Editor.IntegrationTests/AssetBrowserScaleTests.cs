using System.Diagnostics;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Coarse asset-browser scale gate: a 10k-file project must scan and project
/// into cards without pathological cost. The tile grid keeps the UI cost
/// independent of this count once the card list exists; this test pins the
/// catalog/projection half of that budget.
/// </summary>
[TestClass]
[TestCategory("Performance")]
public sealed class AssetBrowserScaleTests
{
    private const int FolderCount = 100;
    private const int FilesPerFolder = 100;
    private const int TotalFiles = FolderCount * FilesPerFolder;

    [TestMethod]
    public void Ten_thousand_assets_scan_and_project_within_the_smoke_budget()
    {
        var root = Path.Combine(
            Path.GetTempPath(), "nova-assets-scale", Guid.NewGuid().ToString("N"));
        try
        {
            for (var folder = 0; folder < FolderCount; folder++)
            {
                var directory = Path.Combine(root, $"pack{folder:D3}");
                Directory.CreateDirectory(directory);
                for (var file = 0; file < FilesPerFolder; file++)
                {
                    File.WriteAllText(
                        Path.Combine(directory, $"asset{file:D3}.txt"), "x");
                }
            }

            var stopwatch = Stopwatch.StartNew();
            var viewModel = new AssetBrowserViewModel(root);
            Assert.AreEqual(TotalFiles, viewModel.Catalog.Assets.Count,
                "the initial scan must index every file");
            Assert.AreEqual(FolderCount, viewModel.Cards.Count,
                "the root folder projects only its direct children");

            // Search recurses through the whole tree, so this is the real
            // 10k-card projection path.
            viewModel.SearchText = "asset";
            stopwatch.Stop();

            Assert.AreEqual(TotalFiles, viewModel.Cards.Count,
                "the recursive projection must card every indexed file");
            Assert.IsTrue(stopwatch.ElapsedMilliseconds < 8_000,
                $"10k asset scan+projection took {stopwatch.ElapsedMilliseconds} ms");
        }
        finally
        {
            try { Directory.Delete(root, recursive: true); }
            catch { /* best effort */ }
        }
    }
}
