using System.Globalization;
using Nova.UI.Core.Localization;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The shipped English catalog is the contract every view reads through. A view
/// that asks for a key the catalog does not contain shows the key itself in the
/// UI, so this test is what keeps literals from creeping back into XAML.
/// </summary>
[TestClass]
public sealed class TextCatalogTests
{
    [TestMethod]
    public void English_catalog_is_immutable_and_identifies_itself()
    {
        var english = TextCatalogFactory.English;

        Assert.AreEqual(TextCatalogFactory.EnglishId, english.Id);
        Assert.IsTrue(english.Count > 60, $"catalog has only {english.Count} entries");
        Assert.AreEqual(
            english.Count,
            english.Entries.Keys.Distinct(StringComparer.Ordinal).Count(),
            "keys must be unique");
    }

    [TestMethod]
    public void Every_entry_has_a_key_and_a_surface_prefix()
    {
        foreach (var pair in TextCatalogFactory.English.Entries)
        {
            Assert.IsFalse(string.IsNullOrWhiteSpace(pair.Key), "empty key");
            Assert.IsTrue(
                pair.Key.Contains('.', StringComparison.Ordinal),
                $"key '{pair.Key}' is not namespaced (expected surface.key)");
        }
    }

    [TestMethod]
    public void Missing_keys_fall_back_to_the_key_instead_of_throwing()
    {
        var catalog = TextCatalogFactory.English;

        Assert.AreEqual("missing.key", catalog.Get("missing.key"));
        Assert.AreEqual(string.Empty, catalog.Get(string.Empty));
        Assert.IsFalse(catalog.Contains("missing.key"));
        Assert.IsFalse(catalog.TryGet("missing.key", out _));
    }

    [TestMethod]
    public void Formatting_is_culture_invariant_and_supports_placeholders()
    {
        var catalog = new TextCatalog(
            "test",
            [new KeyValuePair<string, string>("test.count", "{0} panel(s) unavailable in this build")]);

        Assert.AreEqual(
            "3 panel(s) unavailable in this build",
            catalog.Format("test.count", 3));
        Assert.AreEqual(
            "3 panel(s) unavailable in this build",
            catalog.Format("test.count", 3.0.ToString(CultureInfo.InvariantCulture)));

        // The catalog itself never applies a UI culture to numbers.
        Assert.AreEqual(
            "2.5 panel(s) unavailable in this build",
            catalog.Format("test.count", 2.5));
    }

    [TestMethod]
    public void Process_catalog_can_be_replaced_and_reset()
    {
        try
        {
            NovaStrings.Use(new TextCatalog(
                "pseudo",
                [new KeyValuePair<string, string>("shell.file", "[F]")]));

            Assert.AreEqual("[F]", NovaStrings.Get("shell.file"));
            Assert.AreEqual("shell.edit", NovaStrings.Get("shell.edit"));
        }
        finally
        {
            NovaStrings.Reset();
        }

        Assert.AreEqual(TextCatalogFactory.EnglishId, NovaStrings.Current.Id);
        Assert.AreEqual("_File", NovaStrings.Get("shell.file"));
    }

    [TestMethod]
    public void Archive_status_strings_the_real_process_gates_assert_on_are_stable()
    {
        // tests/Nova.Editor.IntegrationTests/EditorSaveStatusTests and
        // DockLayoutHistoryShellTests assert these exact texts across a real
        // process restart, so the catalog may not drift from them.
        Assert.AreEqual("Layout saved", NovaStrings.Get("status.layout.saved"));
        Assert.AreEqual(
            "Layout undone (panel content is not restored)",
            NovaStrings.Get("status.layout.undo"));
        Assert.AreEqual(
            "Layout redone (panel content is not restored)",
            NovaStrings.Get("status.layout.redo"));
    }

    [TestMethod]
    public void Dock_chrome_strings_the_interaction_tests_assert_on_are_stable()
    {
        Assert.AreEqual("Hierarchy", NovaStrings.Get("panel.hierarchy.title"));
        Assert.AreEqual("Scene", NovaStrings.Get("panel.scene.title"));
        Assert.AreEqual("Inspector", NovaStrings.Get("panel.inspector.title"));
        Assert.AreEqual("Console", NovaStrings.Get("panel.console.title"));
        Assert.AreEqual("Float Panel", NovaStrings.Get("dock.menu.float"));
        Assert.AreEqual("Hide Panel", NovaStrings.Get("dock.menu.hide"));
        Assert.AreEqual("Close Panel", NovaStrings.Get("dock.menu.close"));
    }

    [TestMethod]
    public void Catalog_rejects_duplicate_keys_rather_than_shadowing_them()
    {
        Assert.ThrowsException<ArgumentException>(() => new TextCatalog(
            "dup",
            [
                new KeyValuePair<string, string>("a", "one"),
                new KeyValuePair<string, string>("a", "two"),
            ]));
    }

    [TestMethod]
    public void Catalog_requires_an_identity()
    {
        Assert.ThrowsException<ArgumentException>(() => new TextCatalog(
            "  ",
            [new KeyValuePair<string, string>("a", "one")]));
    }
}
