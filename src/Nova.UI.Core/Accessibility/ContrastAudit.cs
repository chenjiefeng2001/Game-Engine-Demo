using System.Globalization;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Core.Accessibility;

public enum ContrastRequirement
{
    /// <summary>Body-size text: 4.5:1.</summary>
    Text,

    /// <summary>Transient emphasis state (hover/selected row): 3:1.</summary>
    StateText,

    /// <summary>Focus rings and selection indicators: 3:1.</summary>
    NonText,
}

/// <summary>
/// One contractual foreground/background pair. The pair list is explicit rather
/// than "every token against every token": a palette may legitimately use a low
/// emphasis color on a state surface, but only where the contract says so.
/// </summary>
public readonly record struct ContrastPair(
    string Foreground,
    string Background,
    ContrastRequirement Requirement,
    string Group)
{
    public double Minimum => Requirement switch
    {
        ContrastRequirement.Text => ContrastRatio.TextMinimum,
        ContrastRequirement.StateText => ContrastRatio.LargeTextMinimum,
        _ => ContrastRatio.NonTextMinimum,
    };
}

public readonly record struct ContrastViolation(
    string Foreground,
    string Background,
    string Group,
    double Actual,
    double Required);

/// <summary>
/// The Nova UI readability contract. Token edits that break a listed pair fail
/// the palette gate, so accessibility cannot regress silently.
///
/// Rules encoded here:
/// - primary/secondary/muted text is readable on every surface (canvas/panel/elevated/input);
/// - semantic colors are readable as text on surface backgrounds;
/// - filled controls carry an explicit on-fill foreground instead of hard-coded white;
/// - hover/selected rows promote their text to primary/secondary and must stay at 3:1;
/// - the focus ring is a 3:1 non-text indicator.
/// </summary>
public static class NovaContrastContract
{
    private const string Canvas = TokenKeys.BackgroundCanvas;
    private const string Panel = TokenKeys.BackgroundPanel;
    private const string Elevated = TokenKeys.BackgroundElevated;
    private const string Input = TokenKeys.BackgroundInput;
    private const string Hover = TokenKeys.BackgroundHover;
    private const string Selected = TokenKeys.BackgroundSelected;

    private static readonly string[] Surfaces = [Canvas, Panel, Elevated, Input];

    private static readonly string[] SurfaceText =
    [
        TokenKeys.ForegroundPrimary,
        TokenKeys.ForegroundSecondary,
        TokenKeys.ForegroundMuted,
    ];

    private static readonly string[] SemanticText =
    [
        TokenKeys.Accent,
        TokenKeys.Danger,
        TokenKeys.Warning,
        TokenKeys.Success,
    ];

    private static readonly string[] StateText =
    [
        TokenKeys.ForegroundPrimary,
        TokenKeys.ForegroundSecondary,
        TokenKeys.Accent,
        TokenKeys.Danger,
        TokenKeys.Warning,
        TokenKeys.Success,
    ];

    public static IReadOnlyList<ContrastPair> Pairs { get; } = Build();

    private static List<ContrastPair> Build()
    {
        var pairs = new List<ContrastPair>(64);

        foreach (var surface in Surfaces)
        {
            foreach (var foreground in SurfaceText)
                pairs.Add(new ContrastPair(foreground, surface, ContrastRequirement.Text, "surface-text"));

            foreach (var foreground in SemanticText)
                pairs.Add(new ContrastPair(foreground, surface, ContrastRequirement.Text, "semantic-text"));
        }

        pairs.Add(new ContrastPair(
            TokenKeys.OnAccent, TokenKeys.Accent, ContrastRequirement.Text, "filled-accent"));
        pairs.Add(new ContrastPair(
            TokenKeys.OnAccent, TokenKeys.AccentHover, ContrastRequirement.Text, "filled-accent"));
        pairs.Add(new ContrastPair(
            TokenKeys.OnAccent, TokenKeys.AccentPressed, ContrastRequirement.Text, "filled-accent"));
        pairs.Add(new ContrastPair(
            TokenKeys.OnDanger, TokenKeys.Danger, ContrastRequirement.Text, "filled-danger"));

        foreach (var state in new[] { Hover, Selected })
        {
            foreach (var foreground in StateText)
                pairs.Add(new ContrastPair(foreground, state, ContrastRequirement.StateText, "state-text"));

            pairs.Add(new ContrastPair(
                TokenKeys.ForegroundMuted, state, ContrastRequirement.StateText, "state-text"));
        }

        foreach (var surface in Surfaces)
            pairs.Add(new ContrastPair(TokenKeys.Focus, surface, ContrastRequirement.NonText, "focus-ring"));

        pairs.Add(new ContrastPair(TokenKeys.Accent, Panel, ContrastRequirement.NonText, "selection"));

        return pairs;
    }
}

public static class ContrastAudit
{
    /// <summary>
    /// Evaluates the contract against a token set. Returns one entry per failing
    /// pair; an empty list means the palette is accessible as far as the
    /// contract defines it.
    /// </summary>
    public static IReadOnlyList<ContrastViolation> Run(DesignTokenSet tokens)
    {
        ArgumentNullException.ThrowIfNull(tokens);

        var violations = new List<ContrastViolation>();

        foreach (var pair in NovaContrastContract.Pairs)
        {
            if (!tokens.TryGet(pair.Foreground, out var foreground)
                || !tokens.TryGet(pair.Background, out var background)
                || foreground.Type != TokenType.Color
                || background.Type != TokenType.Color)
            {
                violations.Add(new ContrastViolation(
                    pair.Foreground,
                    pair.Background,
                    pair.Group,
                    double.NaN,
                    pair.Minimum));
                continue;
            }

            if (!RgbaColor.TryParse(foreground.Value, out var fg)
                || !RgbaColor.TryParse(background.Value, out var bg))
            {
                violations.Add(new ContrastViolation(
                    pair.Foreground,
                    pair.Background,
                    pair.Group,
                    double.NaN,
                    pair.Minimum));
                continue;
            }

            var actual = ContrastRatio.Of(fg, bg, composite: true);
            if (actual < pair.Minimum)
            {
                violations.Add(new ContrastViolation(
                    pair.Foreground,
                    pair.Background,
                    pair.Group,
                    actual,
                    pair.Minimum));
            }
        }

        return violations;
    }

    public static string Describe(IEnumerable<ContrastViolation> violations)
        => string.Join(
            "; ",
            violations.Select(v => string.Format(
                CultureInfo.InvariantCulture,
                "{0} on {1} ({2}) = {3} < {4}",
                v.Foreground,
                v.Background,
                v.Group,
                double.IsNaN(v.Actual) ? "n/a" : v.Actual.ToString("0.00", CultureInfo.InvariantCulture),
                v.Required.ToString("0.0", CultureInfo.InvariantCulture))));
}
