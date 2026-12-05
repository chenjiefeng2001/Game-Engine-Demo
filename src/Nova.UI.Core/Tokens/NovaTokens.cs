namespace Nova.UI.Core.Tokens;

/// <summary>Built-in token palettes. Additional themes should be data, not code branches in controls.</summary>
public static class NovaTokens
{
    public static DesignTokenSet Dark { get; } = Create("nova.dark", new Dictionary<string, string>
    {
        // Surface hierarchy: canvas (recessed workspace), panel (docked
        // surfaces), elevated (cards/popovers), input (well). Light mode keeps
        // the same ladder with a visible control border instead of relying on
        // dark fills to hide edges.
        [TokenKeys.BackgroundCanvas] = "#0F1115",
        [TokenKeys.BackgroundPanel] = "#161920",
        [TokenKeys.BackgroundElevated] = "#1E222B",
        [TokenKeys.BackgroundInput] = "#101318",
        [TokenKeys.BackgroundHover] = "#2A303B",
        [TokenKeys.BackgroundSelected] = "#314056",
        [TokenKeys.ForegroundPrimary] = "#E6EAF2",
        [TokenKeys.ForegroundSecondary] = "#B6BFCC",
        [TokenKeys.ForegroundMuted] = "#94A3B8",
        [TokenKeys.Accent] = "#60A5FA",
        [TokenKeys.AccentHover] = "#4C8DFF",
        [TokenKeys.AccentPressed] = "#3B82F6",
        [TokenKeys.Border] = "#262B36",
        [TokenKeys.BorderStrong] = "#343B4A",
        [TokenKeys.Danger] = "#E56E6C",
        [TokenKeys.Warning] = "#D7A648",
        [TokenKeys.Success] = "#52B788",
        [TokenKeys.Focus] = "#86B4FF",
        [TokenKeys.Overlay] = "#B3000000",
        [TokenKeys.OnAccent] = "#0E1014",
        [TokenKeys.OnDanger] = "#0E1014",
    });

    public static DesignTokenSet Light { get; } = Create("nova.light", new Dictionary<string, string>
    {
        [TokenKeys.BackgroundCanvas] = "#DFE3EA",
        [TokenKeys.BackgroundPanel] = "#F3F5F8",
        [TokenKeys.BackgroundElevated] = "#FFFFFF",
        [TokenKeys.BackgroundInput] = "#FFFFFF",
        [TokenKeys.BackgroundHover] = "#E8ECF2",
        [TokenKeys.BackgroundSelected] = "#D7E5FF",
        [TokenKeys.ForegroundPrimary] = "#0F172A",
        [TokenKeys.ForegroundSecondary] = "#475569",
        [TokenKeys.ForegroundMuted] = "#5A6370",
        [TokenKeys.Accent] = "#1D4ED8",
        [TokenKeys.AccentHover] = "#2563EB",
        [TokenKeys.AccentPressed] = "#1E40AF",
        [TokenKeys.Border] = "#CBD2DC",
        [TokenKeys.BorderStrong] = "#94A3B8",
        [TokenKeys.Danger] = "#B91C1C",
        [TokenKeys.Warning] = "#92400E",
        [TokenKeys.Success] = "#166534",
        [TokenKeys.Focus] = "#2563EB",
        [TokenKeys.Overlay] = "#66000000",
        [TokenKeys.OnAccent] = "#FFFFFF",
        [TokenKeys.OnDanger] = "#FFFFFF",
    });

    private static DesignTokenSet Create(string id, IReadOnlyDictionary<string, string> colors)
    {
        var tokens = new List<DesignToken>();

        foreach (var (key, value) in colors)
            tokens.Add(new DesignToken(key, TokenType.Color, value));

        Add(tokens, TokenType.FontFamily, TokenKeys.FontUi, "Segoe UI, Microsoft YaHei UI, Noto Sans CJK SC");
        Add(tokens, TokenType.FontFamily, TokenKeys.FontMono, "Cascadia Mono, Consolas, Noto Sans Mono");
        Add(tokens, TokenType.FontSize, TokenKeys.FontSizeXs, "11");
        Add(tokens, TokenType.FontSize, TokenKeys.FontSizeSm, "12");
        Add(tokens, TokenType.FontSize, TokenKeys.FontSizeMd, "13");
        Add(tokens, TokenType.FontSize, TokenKeys.FontSizeLg, "16");
        Add(tokens, TokenType.FontSize, TokenKeys.FontSizeXl, "20");
        Add(tokens, TokenType.FontWeight, TokenKeys.FontWeightRegular, "Normal");
        Add(tokens, TokenType.FontWeight, TokenKeys.FontWeightSemiBold, "SemiBold");

        Add(tokens, TokenType.Dimension, TokenKeys.SpacingXxs, "2");
        Add(tokens, TokenType.Dimension, TokenKeys.SpacingXs, "4");
        Add(tokens, TokenType.Dimension, TokenKeys.SpacingSm, "8");
        Add(tokens, TokenType.Dimension, TokenKeys.SpacingMd, "12");
        Add(tokens, TokenType.Dimension, TokenKeys.SpacingLg, "16");
        Add(tokens, TokenType.Dimension, TokenKeys.SpacingXl, "24");

        Add(tokens, TokenType.Dimension, TokenKeys.RadiusSm, "4");
        Add(tokens, TokenType.Dimension, TokenKeys.RadiusMd, "6");
        Add(tokens, TokenType.Dimension, TokenKeys.RadiusLg, "8");

        Add(tokens, TokenType.Dimension, TokenKeys.ControlHeightSm, "22");
        Add(tokens, TokenType.Dimension, TokenKeys.ControlHeight, "24");
        Add(tokens, TokenType.Dimension, TokenKeys.ControlHeightLg, "28");
        Add(tokens, TokenType.Dimension, TokenKeys.IconSize, "16");
        Add(tokens, TokenType.Dimension, TokenKeys.PanelHeaderHeight, "30");
        Add(tokens, TokenType.Dimension, TokenKeys.SplitterSize, "6");
        Add(tokens, TokenType.Dimension, TokenKeys.PanelMinWidth, "160");
        Add(tokens, TokenType.Dimension, TokenKeys.PanelMinHeight, "120");
        Add(tokens, TokenType.Dimension, TokenKeys.FocusRingThickness, "2");
        Add(tokens, TokenType.Dimension, TokenKeys.OutlinerRowHeight, "24");

        Add(tokens, TokenType.Duration, TokenKeys.DurationFast, "120");
        Add(tokens, TokenType.Duration, TokenKeys.DurationNormal, "180");

        return new DesignTokenSet(id, tokens);
    }

    private static void Add(
        ICollection<DesignToken> tokens,
        TokenType type,
        string key,
        string value)
        => tokens.Add(new DesignToken(key, type, value));
}
