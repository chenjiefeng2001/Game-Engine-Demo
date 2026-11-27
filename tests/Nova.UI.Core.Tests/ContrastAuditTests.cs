using Nova.UI.Core.Accessibility;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The contrast gate is a hard contract: a token edit that makes text unreadable
/// must fail here, not be discovered on a screenshot.
/// </summary>
[TestClass]
public sealed class ContrastAuditTests
{
    [TestMethod]
    public void Both_shipped_palettes_satisfy_the_contrast_contract()
    {
        foreach (var tokens in new[] { NovaTokens.Dark, NovaTokens.Light })
        {
            var violations = ContrastAudit.Run(tokens);
            Assert.AreEqual(
                0,
                violations.Count,
                $"{tokens.Id}: {ContrastAudit.Describe(violations)}");
        }
    }

    [TestMethod]
    public void State_rows_keep_text_at_large_text_contrast_instead_of_body_text()
    {
        var statePairs = NovaContrastContract.Pairs
            .Where(pair => pair.Requirement == ContrastRequirement.StateText)
            .ToList();

        Assert.IsTrue(statePairs.Count > 0, "the contract must cover hover/selection rows");

        // A transient row highlight is allowed to relax body-text contrast, but
        // only down to the large-text floor: 3:1, never below.
        foreach (var pair in statePairs)
            Assert.AreEqual(ContrastRatio.LargeTextMinimum, pair.Minimum, 1e-9);

        Assert.IsTrue(
            statePairs.Any(pair =>
                pair.Foreground == TokenKeys.ForegroundMuted
                && pair.Background == TokenKeys.BackgroundSelected));
        Assert.IsTrue(
            statePairs.Any(pair =>
                pair.Foreground == TokenKeys.Accent
                && pair.Background == TokenKeys.BackgroundSelected));
    }

    [TestMethod]
    public void Filled_controls_use_an_explicit_on_fill_foreground()
    {
        foreach (var tokens in new[] { NovaTokens.Dark, NovaTokens.Light })
        {
            var onAccent = tokens.GetColor(TokenKeys.OnAccent);
            var onDanger = tokens.GetColor(TokenKeys.OnDanger);

            foreach (var fillKey in new[]
                     {
                         TokenKeys.Accent,
                         TokenKeys.AccentHover,
                         TokenKeys.AccentPressed,
                     })
            {
                var ratio = ContrastRatio.Of(onAccent, tokens.GetColor(fillKey));
                Assert.IsTrue(
                    ratio >= ContrastRatio.TextMinimum,
                    $"{tokens.Id}: {TokenKeys.OnAccent} on {fillKey} = {ratio:F2} < {ContrastRatio.TextMinimum}");
            }

            var danger = ContrastRatio.Of(onDanger, tokens.GetColor(TokenKeys.Danger));
            Assert.IsTrue(
                danger >= ContrastRatio.TextMinimum,
                $"{tokens.Id}: {TokenKeys.OnDanger} on {TokenKeys.Danger} = {danger:F2} < {ContrastRatio.TextMinimum}");
        }
    }

    [TestMethod]
    public void A_low_contrast_palette_is_rejected_with_a_readable_description()
    {
        var broken = new DesignTokenSet(
            "nova.broken",
            NovaTokens.Dark.Tokens.Values.Select(token =>
                token.Key == TokenKeys.ForegroundMuted
                    ? new DesignToken(token.Key, TokenType.Color, "#202020")
                    : token));

        var violations = ContrastAudit.Run(broken);

        Assert.IsTrue(violations.Count > 0, "muted #202020 on dark surfaces must fail");
        Assert.IsTrue(
            violations.Any(v => v.Foreground == TokenKeys.ForegroundMuted),
            ContrastAudit.Describe(violations));
        StringAssert.Contains(
            ContrastAudit.Describe(violations),
            TokenKeys.ForegroundMuted);
    }

    [TestMethod]
    public void Missing_tokens_are_reported_rather_than_treated_as_passing()
    {
        var sparse = new DesignTokenSet(
            "nova.sparse",
            [new DesignToken(TokenKeys.BackgroundCanvas, TokenType.Color, "#000000")]);

        var violations = ContrastAudit.Run(sparse);
        Assert.AreEqual(NovaContrastContract.Pairs.Count, violations.Count);
    }

    [TestMethod]
    public void Contrast_math_matches_the_wcag_reference_pairs()
    {
        // Reference values from the WCAG 2.1 definition of relative luminance.
        Assert.AreEqual(
            21d,
            ContrastRatio.Of(Parse("#FFFFFF"), Parse("#000000")),
            1e-6);
        Assert.AreEqual(
            1d,
            ContrastRatio.Of(Parse("#FFFFFF"), Parse("#FFFFFF")),
            1e-6);
        Assert.AreEqual(
            4.54d,
            ContrastRatio.Of(Parse("#767676"), Parse("#FFFFFF")),
            0.01);
    }

    [TestMethod]
    public void Translucent_foregrounds_are_composited_before_measuring()
    {
        var half = Parse("#80FFFFFF");
        var black = Parse("#000000");

        Assert.IsTrue(
            ContrastRatio.Of(half, black, composite: true)
            < ContrastRatio.Of(Parse("#FFFFFF"), black),
            "a translucent white can never be as readable as opaque white");
        Assert.AreEqual(
            ContrastRatio.Of(Parse("#808080"), black),
            ContrastRatio.Of(half, black, composite: true),
            0.05);
    }

    private static RgbaColor Parse(string hex)
    {
        Assert.IsTrue(RgbaColor.TryParse(hex, out var color));
        return color;
    }
}
