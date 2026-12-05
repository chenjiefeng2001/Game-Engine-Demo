using System.Text.RegularExpressions;
using Nova.UI.Core.Localization;

namespace Nova.UI.Core.Tests;

/// <summary>
/// Keeps the catalog honest against the views that read it. A missing key does
/// not throw at runtime — it renders the key itself — so nothing else would catch
/// a typo or a literal creeping back into XAML. This scans the shell sources and
/// asserts every key it asks for exists in the shipped catalog.
/// </summary>
[TestClass]
public sealed class TextCatalogCoverageTests
{
    // loc:Text key  /  NovaStrings.Get("key")  /  NovaAutomation.SetName(control, "key")
    private static readonly Regex KeyProbe = new(
        @"(?:loc:Text\s+(?<k1>[A-Za-z0-9._-]+)"
        + @"|NovaStrings\.(?:Get|Format|TryGet)\(\s*""(?<k2>[^""]+)"""
        + @"|NovaAutomation\.Set(?:Name|HelpText)\([^,]+,\s*""(?<k3>[^""]+)"")",
        RegexOptions.Compiled | RegexOptions.CultureInvariant);

    private static readonly Regex LiteralProbe = new(
        @"(?:Text|Content|Header|Watermark)=""(?<v>[^""{][^""]*)""",
        RegexOptions.Compiled | RegexOptions.CultureInvariant);

    [TestMethod]
    public void Every_key_the_shell_asks_for_exists_in_the_catalog()
    {
        var root = FindRepositoryRoot();
        if (root is null)
        {
            Assert.Inconclusive("The repository sources are not reachable from this test output.");
            return;
        }

        var missing = new List<string>();
        foreach (var file in EnumerateSources(root))
        {
            var text = File.ReadAllText(file);
            foreach (Match match in KeyProbe.Matches(text))
            {
                var key = match.Groups["k1"].Success
                    ? match.Groups["k1"].Value
                    : match.Groups["k2"].Success
                        ? match.Groups["k2"].Value
                        : match.Groups["k3"].Value;

                if (!NovaStrings.Current.Contains(key))
                    missing.Add($"{Path.GetFileName(file)}: {key}");
            }
        }

        var ordered = missing.Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
        Assert.AreEqual(
            0,
            ordered.Length,
            "views ask for keys the catalog does not carry: " + string.Join(", ", ordered));
    }

    [TestMethod]
    public void Shell_xaml_has_no_untranslated_text_literals()
    {
        var root = FindRepositoryRoot();
        if (root is null)
        {
            Assert.Inconclusive("The repository sources are not reachable from this test output.");
            return;
        }

        var literals = new List<string>();
        foreach (var file in EnumerateSources(root).Where(f => f.EndsWith(".axaml", StringComparison.Ordinal)))
        {
            var text = File.ReadAllText(file);
            foreach (Match match in LiteralProbe.Matches(text))
            {
                var value = match.Groups["v"].Value;
                // Bindings and resources are not literals; empty values are allowed
                // for slots that are filled at runtime.
                if (value.StartsWith("{Binding", StringComparison.Ordinal)
                    || value.StartsWith("{DynamicResource", StringComparison.Ordinal)
                    || value.StartsWith("{StaticResource", StringComparison.Ordinal)
                    || value.StartsWith("{loc:Text", StringComparison.Ordinal)
                    || string.IsNullOrWhiteSpace(value))
                {
                    continue;
                }

                literals.Add($"{Path.GetFileName(file)}: \"{value}\"");
            }
        }

        Assert.AreEqual(
            0,
            literals.Count,
            "user-visible XAML literals bypass the catalog: " + string.Join(", ", literals));
    }

    [TestMethod]
    public void The_catalog_carries_no_dead_keys()
    {
        var root = FindRepositoryRoot();
        if (root is null)
        {
            Assert.Inconclusive("The repository sources are not reachable from this test output.");
            return;
        }

        var used = new HashSet<string>(StringComparer.Ordinal);
        foreach (var file in EnumerateSources(root).Concat(EnumerateAdditionalConsumers(root)))
        {
            var text = File.ReadAllText(file);
            foreach (Match match in KeyProbe.Matches(text))
            {
                var key = match.Groups["k1"].Success
                    ? match.Groups["k1"].Value
                    : match.Groups["k2"].Success
                        ? match.Groups["k2"].Value
                        : match.Groups["k3"].Value;
                used.Add(key);
            }
        }

        var dead = NovaStrings.Current.Entries
            .Where(pair => !used.Contains(pair.Key))
            .Select(pair => pair.Key)
            .Order(StringComparer.Ordinal)
            .ToArray();

        Assert.AreEqual(
            0,
            dead.Length,
            "dead catalog entries drift away from the views: " + string.Join(", ", dead));
    }

    private static IEnumerable<string> EnumerateAdditionalConsumers(string root)
    {
        var samples = Path.Combine(root, "samples", "Nova.UI.Playground");
        if (!Directory.Exists(samples))
            yield break;

        foreach (var file in Directory.EnumerateFiles(samples, "*.axaml", SearchOption.AllDirectories))
        {
            if (file.Contains($"{Path.DirectorySeparatorChar}bin{Path.DirectorySeparatorChar}", StringComparison.Ordinal)
                || file.Contains($"{Path.DirectorySeparatorChar}obj{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
            {
                continue;
            }

            yield return file;
        }
    }

    private static IEnumerable<string> EnumerateSources(string root)
    {
        foreach (var directory in new[]
                 {
                     Path.Combine(root, "src", "Nova.Editor.Views"),
                     Path.Combine(root, "src", "Nova.Editor.App"),
                     Path.Combine(root, "src", "Nova.UI.Avalonia"),
                     Path.Combine(root, "src", "Nova.Editor.Services"),
                     Path.Combine(root, "src", "Nova.UI.Controls"),
                 })
        {
            if (!Directory.Exists(directory))
                continue;

            foreach (var file in Directory.EnumerateFiles(directory, "*.*", SearchOption.AllDirectories))
            {
                if (file.Contains($"{Path.DirectorySeparatorChar}bin{Path.DirectorySeparatorChar}", StringComparison.Ordinal)
                    || file.Contains($"{Path.DirectorySeparatorChar}obj{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
                {
                    continue;
                }

                if (file.EndsWith(".cs", StringComparison.Ordinal)
                    || file.EndsWith(".axaml", StringComparison.Ordinal))
                {
                    yield return file;
                }
            }
        }
    }

    private static string? FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                return directory.FullName;

            directory = directory.Parent;
        }

        return null;
    }
}
