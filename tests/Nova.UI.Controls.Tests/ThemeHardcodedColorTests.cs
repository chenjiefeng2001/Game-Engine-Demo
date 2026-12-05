using System.Text.RegularExpressions;

namespace Nova.UI.Controls.Tests;

/// <summary>
/// XAML surfaces must consume Nova semantic resources. A literal color is how
/// half-dark/half-light panels creep back into the light theme.
/// </summary>
[TestClass]
public sealed class ThemeHardcodedColorTests
{
    private static readonly Regex ColorLiteral = new(
        @"#[0-9A-Fa-f]{6,8}",
        RegexOptions.Compiled | RegexOptions.CultureInvariant);

    [TestMethod]
    public void Editor_view_xaml_has_no_literal_surface_colors()
    {
        var root = FindRepositoryRoot();
        if (root is null)
        {
            Assert.Inconclusive("The repository sources are not reachable from this test output.");
            return;
        }

        var offenders = new List<string>();
        foreach (var file in Directory.EnumerateFiles(
                     Path.Combine(root, "src", "Nova.Editor.Views"),
                     "*.axaml",
                     SearchOption.AllDirectories))
        {
            var text = File.ReadAllText(file);
            foreach (Match match in ColorLiteral.Matches(text))
                offenders.Add($"{Path.GetFileName(file)}: {match.Value}");
        }

        Assert.AreEqual(
            0,
            offenders.Count,
            "XAML colors must use DynamicResource tokens: " + string.Join(", ", offenders));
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
