using System.Runtime.CompilerServices;
using Avalonia;
using Avalonia.Animation;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Data;
using Avalonia.Data.Converters;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Styling;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Tokens;
using Nova.UI.Theme;

namespace Nova.UI.Avalonia;

public sealed class NovaThemeApplication
{
    public NovaThemeApplication(
        ThemeDefinition theme,
        ResourceDictionary resources,
        Styles styles,
        IReadOnlyList<string> resourceKeys)
    {
        Theme = theme;
        Resources = resources;
        Styles = styles;
        ResourceKeys = resourceKeys;
    }

    public ThemeDefinition Theme { get; }
    public ResourceDictionary Resources { get; }
    public Styles Styles { get; }
    public IReadOnlyList<string> ResourceKeys { get; }
}

/// <summary>
/// Maps framework-neutral design tokens to Avalonia resources and global styles.
///
/// This is deliberately the only place that knows about Avalonia types for the
/// theme system. Controls consume classes (nova-button, nova-text-field, ...) and
/// styles; they never hard-code colors or sizes.
/// </summary>
public static class NovaThemeAdapter
{
    private static readonly ConditionalWeakTable<Application, NovaThemeApplication> Applied = new();

    public static NovaThemeApplication Apply(Application application, ThemeDefinition theme)
    {
        ArgumentNullException.ThrowIfNull(application);
        ArgumentNullException.ThrowIfNull(theme);

        var errors = theme.Validate();
        if (errors.Count > 0)
            throw new InvalidOperationException(
                $"Theme '{theme.Id}' is invalid: {string.Join("; ", errors)}");

        if (Applied.TryGetValue(application, out var previous))
        {
            if (previous.Resources is not null)
                application.Resources.MergedDictionaries.Remove(previous.Resources);
            application.Styles.Remove(previous.Styles);
        }

        // Let Fluent's own control themes follow the Nova theme variant; otherwise
        // light Nova tokens would sit on dark Fluent template chrome (or vice versa).
        application.RequestedThemeVariant = theme.IsDark ? ThemeVariant.Dark : ThemeVariant.Light;

        var (resources, keys) = BuildResources(theme.Tokens);
        var styles = BuildStyles(theme.Tokens);

        application.Resources.MergedDictionaries.Add(resources);
        application.Styles.Add(styles);

        var result = new NovaThemeApplication(theme, resources, styles, keys);
        Applied.Remove(application);
        Applied.Add(application, result);
        return result;
    }

    public static bool IsApplied(Application application) => Applied.TryGetValue(application, out _);

    private static (ResourceDictionary, IReadOnlyList<string>) BuildResources(DesignTokenSet tokens)
    {
        var dictionary = new ResourceDictionary();
        var keys = new List<string>(tokens.Tokens.Count * 2);

        foreach (var token in tokens.Tokens.Values)
        {
            switch (token.Type)
            {
                case TokenType.Color:
                    {
                        var color = ParseColor(token);
                        var colorKey = NovaResourceKeys.Color(token.Key);
                        var brushKey = NovaResourceKeys.Brush(token.Key);
                        dictionary.Add(colorKey, color);
                        dictionary.Add(brushKey, new SolidColorBrush(color));
                        keys.Add(colorKey);
                        keys.Add(brushKey);
                        break;
                    }
                case TokenType.Dimension:
                case TokenType.FontSize:
                case TokenType.Number:
                    {
                        var key = NovaResourceKeys.Number(token.Key);
                        dictionary.Add(key, tokens.GetNumber(token.Key));
                        keys.Add(key);
                        break;
                    }
                case TokenType.FontFamily:
                    {
                        var key = NovaResourceKeys.FontFamily(token.Key);
                        dictionary.Add(key, new FontFamily(token.Value));
                        keys.Add(key);
                        break;
                    }
                case TokenType.FontWeight:
                    {
                        var key = NovaResourceKeys.FontWeight(token.Key);
                        dictionary.Add(key, ToFontWeight(tokens.GetFontWeight(token.Key)));
                        keys.Add(key);
                        break;
                    }
                case TokenType.Duration:
                    {
                        var key = NovaResourceKeys.Duration(token.Key);
                        dictionary.Add(key, tokens.GetDuration(token.Key));
                        keys.Add(key);
                        break;
                    }
                default:
                    {
                        var key = $"{NovaResourceKeys.Prefix}.String.{token.Key}";
                        dictionary.Add(key, token.Value);
                        keys.Add(key);
                        break;
                    }
            }
        }

        return (dictionary, keys);
    }

    private static Styles BuildStyles(DesignTokenSet tokens)
    {
        var canvas = Brush(tokens, TokenKeys.BackgroundCanvas);
        var panel = Brush(tokens, TokenKeys.BackgroundPanel);
        var elevated = Brush(tokens, TokenKeys.BackgroundElevated);
        var input = Brush(tokens, TokenKeys.BackgroundInput);
        var hover = Brush(tokens, TokenKeys.BackgroundHover);
        var selected = Brush(tokens, TokenKeys.BackgroundSelected);
        var fg = Brush(tokens, TokenKeys.ForegroundPrimary);
        var fgSecondary = Brush(tokens, TokenKeys.ForegroundSecondary);
        var fgMuted = Brush(tokens, TokenKeys.ForegroundMuted);
        var accent = Brush(tokens, TokenKeys.Accent);
        var accentHover = Brush(tokens, TokenKeys.AccentHover);
        var accentPressed = Brush(tokens, TokenKeys.AccentPressed);
        var border = Brush(tokens, TokenKeys.Border);
        var borderStrong = Brush(tokens, TokenKeys.BorderStrong);
        var danger = Brush(tokens, TokenKeys.Danger);
        var focus = Brush(tokens, TokenKeys.Focus);
        var onAccent = Brush(tokens, TokenKeys.OnAccent);
        var onDanger = Brush(tokens, TokenKeys.OnDanger);
        var transparent = Brushes.Transparent;

        var plan = NovaMotionAdapter.PlanFor(tokens);
        var stateTransitions = NovaMotionAdapter.StateBrushTransitions(plan);
        var surfaceTransitions = NovaMotionAdapter.SurfaceTransitions(plan);
        var focusThickness = new Thickness(tokens.GetNumber(TokenKeys.FocusRingThickness));

        var font = new FontFamily(tokens.GetString(TokenKeys.FontUi));
        var mono = new FontFamily(tokens.GetString(TokenKeys.FontMono));
        var sizeSm = tokens.GetNumber(TokenKeys.FontSizeSm);
        var sizeMd = tokens.GetNumber(TokenKeys.FontSizeMd);
        var sizeLg = tokens.GetNumber(TokenKeys.FontSizeLg);
        var height = tokens.GetNumber(TokenKeys.ControlHeight);
        var heightSm = tokens.GetNumber(TokenKeys.ControlHeightSm);
        var heightLg = tokens.GetNumber(TokenKeys.ControlHeightLg);
        var paddingSm = new Thickness(tokens.GetNumber(TokenKeys.SpacingSm));
        var paddingMd = new Thickness(tokens.GetNumber(TokenKeys.SpacingMd));
        var splitterSize = tokens.GetNumber(TokenKeys.SplitterSize);
        var radiusSm = new CornerRadius(tokens.GetNumber(TokenKeys.RadiusSm));
        var radiusMd = new CornerRadius(tokens.GetNumber(TokenKeys.RadiusMd));

        var styles = new Styles
        {
            new Style(x => x.OfType<Window>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, canvas),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontFamilyProperty, font),
                    new Setter(TemplatedControl.FontSizeProperty, sizeMd),
                },
            },
            new Style(x => x.OfType<TextBlock>())
            {
                Setters =
                {
                    new Setter(TextBlock.ForegroundProperty, fg),
                    new Setter(TextBlock.FontFamilyProperty, font),
                    new Setter(TextBlock.FontSizeProperty, sizeMd),
                },
            },
            new Style(x => x.OfType<Button>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, elevated),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Center),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusMd),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-button"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, elevated),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Center),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusMd),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<Button>().Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, hover),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                },
            },
            new Style(x => x.OfType<Button>().Class(":pressed"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, selected) },
            },
            new Style(x => x.OfType<Button>().Class(":disabled"))
            {
                Setters = { new Setter(TemplatedControl.OpacityProperty, 0.45) },
            },
            // Keyboard focus must be visible on every surface: the ring is a 3:1
            // non-text indicator (see ContrastAudit focus-ring pairs). Using
            // :focus-visible keeps the ring off pointer clicks, which is the
            // platform convention for keyboard-only affordances.
            new Style(x => x.OfType<Button>().Class(":focus-visible"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BorderBrushProperty, focus),
                    new Setter(TemplatedControl.BorderThicknessProperty, focusThickness),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-subtle").Class(":focus-visible"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BorderBrushProperty, focus),
                    new Setter(TemplatedControl.BorderThicknessProperty, focusThickness),
                    new Setter(TemplatedControl.BackgroundProperty, transparent),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-primary"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, accent),
                    new Setter(TemplatedControl.BorderBrushProperty, accent),
                    new Setter(TemplatedControl.ForegroundProperty, onAccent),
                    new Setter(TemplatedControl.MinHeightProperty, heightLg),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-primary").Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, accentHover),
                    new Setter(TemplatedControl.BorderBrushProperty, accentHover),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-primary").Class(":pressed"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, accentPressed),
                    new Setter(TemplatedControl.BorderBrushProperty, accentPressed),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-danger"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, danger),
                    new Setter(TemplatedControl.BorderBrushProperty, danger),
                    new Setter(TemplatedControl.ForegroundProperty, onDanger),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-subtle"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, transparent),
                    new Setter(TemplatedControl.BorderBrushProperty, transparent),
                    new Setter(TemplatedControl.ForegroundProperty, fgSecondary),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-subtle").Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, hover),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                },
            },
            // A field-shaped button shares the well frame used by text inputs and
            // selects, so a popover-opening field does not read as a second button.
            new Style(x => x.OfType<Button>().Class("nova-field"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.CornerRadiusProperty, new CornerRadius(4)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-field").Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, hover),
                    new Setter(TemplatedControl.BorderBrushProperty, accent),
                },
            },
            new Style(x => x.OfType<Button>().Class("nova-field").Class(":focus-visible"))
            {
                Setters = { new Setter(TemplatedControl.BorderBrushProperty, focus) },
            },

            new Style(x => x.OfType<TextBox>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TextBox.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusMd),
                    new Setter(TextBox.SelectionBrushProperty, selected),
                    new Setter(TextBox.CaretBrushProperty, fg),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<TextBox>().Class(":focus"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BorderBrushProperty, focus),
                    new Setter(TemplatedControl.BorderThicknessProperty, focusThickness),
                },
            },
            new Style(x => x.OfType<TextBox>().Class("nova-invalid"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BorderBrushProperty, danger),
                },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-invalid"))
            {
                Setters = { new Setter(TextBlock.ForegroundProperty, danger) },
            },
            new Style(x => x.OfType<PathIcon>().Class("nova-invalid"))
            {
                Setters = { new Setter(PathIcon.ForegroundProperty, danger) },
            },
            new Style(x => x.OfType<TextBox>().Class("nova-mono"))
            {
                Setters = { new Setter(TemplatedControl.FontFamilyProperty, mono) },
            },
            // Single-line Nova inputs use the shared 24 DIP control height. The
            // text presenter is centered by the template; vertical padding stays
            // zero so glyph ascent/descent cannot push the value upwards.
            new Style(x => x.OfType<TextBox>().Class("nova-text-field"))
            {
                Setters =
                {
                    new Setter(Layoutable.HeightProperty, height),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TextBox.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                },
            },
            new Style(x => x.OfType<TextBox>().Class("nova-number-field"))
            {
                Setters =
                {
                    new Setter(Layoutable.HeightProperty, height),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.FontFamilyProperty, mono),
                    new Setter(TextBox.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                },
            },

            new Style(x => x.OfType<ComboBox>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(Layoutable.HeightProperty, height),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusMd),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<ComboBox>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BorderBrushProperty, borderStrong) },
            },
            // Compact well select: 24 DIP frame, 12 DIP chevron, no Fluent 32 DIP
            // minimum or embedded chrome.
            new Style(x => x.OfType<ComboBox>().Class("nova-combo-box"))
            {
                Setters =
                {
                    new Setter(
                        TemplatedControl.TemplateProperty,
                        BuildComboBoxTemplate(fgMuted, elevated, border, hover)),
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.CornerRadiusProperty, new CornerRadius(4)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 0)),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TemplatedControl.HeightProperty, height),
                    new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                },
            },
            new Style(x => x.OfType<ComboBox>().Class("nova-combo-box").Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, hover),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                },
            },
            new Style(x => x.OfType<ComboBox>().Class("nova-combo-box").Class(":focus-visible"))
            {
                Setters = { new Setter(TemplatedControl.BorderBrushProperty, focus) },
            },
            new Style(x => x.OfType<ComboBox>().Class("nova-combo-box").Class(":disabled"))
            {
                Setters = { new Setter(TemplatedControl.OpacityProperty, 0.45) },
            },

            // Compact slider: 24 DIP row, 4 DIP track, 12 DIP thumb (14 on hover).
            new Style(x => x.OfType<Slider>().Class("nova-slider"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.TemplateProperty, BuildSliderTemplate(accent, borderStrong)),
                    new Setter(Layoutable.HeightProperty, height),
                    new Setter(TemplatedControl.MinHeightProperty, height),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(0)),
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.ForegroundProperty, accent),
                },
            },
            new Style(
                x => x.OfType<Slider>()
                    .Class("nova-slider")
                    .Class(":pointerover")
                    .Template()
                    .Name("thumb"))
            {
                Setters =
                {
                    new Setter(Layoutable.WidthProperty, 14d),
                    new Setter(Layoutable.HeightProperty, 14d),
                    new Setter(TemplatedControl.BackgroundProperty, accentHover),
                },
            },

            new Style(x => x.OfType<CheckBox>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.MinHeightProperty, heightSm),
                },
            },
            // Nova check boxes paint only a 14 DIP box. The Fluent template's
            // full-row Border was the source of the blue/white bars behind labels.
            new Style(x => x.OfType<CheckBox>().Class("nova-checkbox"))
            {
                Setters =
                {
                    new Setter(
                        TemplatedControl.TemplateProperty,
                        BuildCheckBoxTemplate(onAccent)),
                    new Setter(TemplatedControl.MinWidthProperty, 22d),
                    new Setter(TemplatedControl.MinHeightProperty, 22d),
                    new Setter(TemplatedControl.HeightProperty, 22d),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(0)),
                    new Setter(TemplatedControl.BackgroundProperty, input),
                    new Setter(TemplatedControl.BorderBrushProperty, borderStrong),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.CornerRadiusProperty, new CornerRadius(3)),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<CheckBox>().Class("nova-checkbox").Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BorderBrushProperty, accent) },
            },
            new Style(x => x.OfType<CheckBox>().Class("nova-checkbox").Class(":checked"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, accent),
                    new Setter(TemplatedControl.BorderBrushProperty, accent),
                },
            },
            new Style(
                x => x.OfType<CheckBox>()
                    .Class("nova-checkbox")
                    .Class(":checked")
                    .Class(":pointerover"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, accentHover),
                    new Setter(TemplatedControl.BorderBrushProperty, accentHover),
                },
            },
            new Style(x => x.OfType<CheckBox>().Class("nova-checkbox").Class(":disabled"))
            {
                Setters = { new Setter(TemplatedControl.OpacityProperty, 0.45) },
            },

            new Style(x => x.OfType<ToggleButton>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.TemplateProperty, BuildToggleButtonTemplate()),
                    new Setter(TemplatedControl.BackgroundProperty, elevated),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, border),
                    new Setter(TemplatedControl.BorderThicknessProperty, new Thickness(1)),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(8, 2)),
                    new Setter(TemplatedControl.MinHeightProperty, heightSm),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusSm),
                    new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Center),
                    new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Center),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<ToggleButton>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, hover) },
            },
            new Style(x => x.OfType<ToggleButton>().Class(":checked"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, selected),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, accent),
                },
            },

            new Style(x => x.OfType<TreeView>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, transparent),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                },
            },
            new Style(x => x.OfType<TreeViewItem>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.MinHeightProperty, heightSm),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(4, 1)),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusSm),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<TreeViewItem>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, hover) },
            },
            new Style(x => x.OfType<TreeViewItem>().Class(":selected"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, selected),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                },
            },

            new Style(x => x.OfType<ListBox>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, transparent),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                },
            },
            new Style(x => x.OfType<ListBoxItem>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.MinHeightProperty, heightSm),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(6, 2)),
                    new Setter(TemplatedControl.CornerRadiusProperty, radiusSm),
                    new Setter(Animatable.TransitionsProperty, stateTransitions),
                },
            },
            new Style(x => x.OfType<ListBoxItem>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, hover) },
            },
            new Style(x => x.OfType<ListBoxItem>().Class(":selected"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, selected) },
            },

            new Style(x => x.OfType<GridSplitter>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, border),
                    new Setter(TemplatedControl.MinWidthProperty, splitterSize),
                    new Setter(TemplatedControl.MinHeightProperty, splitterSize),
                },
            },
            new Style(x => x.OfType<GridSplitter>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, accent) },
            },

            // Dock tab strip: a 2px accent underline marks the active tab, while
            // inactive tabs stay on the panel surface with secondary text.
            new Style(x => x.OfType<TabItem>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fgSecondary),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(10, 5)),
                },
            },
            new Style(x => x.OfType<TabItem>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.ForegroundProperty, fg) },
            },
            new Style(x => x.OfType<TabItem>().Class(":selected"))
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, accent),
                    new Setter(
                        Border.BorderThicknessProperty,
                        new Thickness(0, 0, 0, 2)),
                },
            },

            new Style(x => x.OfType<Thumb>().Class(NovaDockClasses.Splitter))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, border) },
            },
            new Style(
                x => x.OfType<Thumb>()
                    .Class(NovaDockClasses.Splitter)
                    .Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, accent) },
            },
            new Style(
                x => x.OfType<Thumb>()
                    .Class(NovaDockClasses.Splitter)
                    .Class(":dragging"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, accentHover) },
            },

            new Style(x => x.OfType<Menu>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, panel),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                },
            },
            new Style(x => x.OfType<MenuItem>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                },
            },
            new Style(x => x.OfType<MenuItem>().Class(":pointerover"))
            {
                Setters = { new Setter(TemplatedControl.BackgroundProperty, hover) },
            },

            new Style(x => x.OfType<Expander>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.FontSizeProperty, sizeSm),
                    new Setter(TemplatedControl.PaddingProperty, new Thickness(0)),
                },
            },
            new Style(x => x.OfType<ScrollViewer>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, transparent),
                },
            },
            new Style(x => x.OfType<ToolTip>())
            {
                Setters =
                {
                    new Setter(TemplatedControl.BackgroundProperty, elevated),
                    new Setter(TemplatedControl.ForegroundProperty, fg),
                    new Setter(TemplatedControl.BorderBrushProperty, border),
                    new Setter(TemplatedControl.PaddingProperty, paddingSm),
                },
            },

            new Style(x => x.OfType<Border>().Class("nova-panel"))
            {
                Setters =
                {
                    new Setter(Border.BackgroundProperty, panel),
                    new Setter(Border.BorderBrushProperty, border),
                    new Setter(Border.BorderThicknessProperty, new Thickness(1)),
                    new Setter(Border.CornerRadiusProperty, radiusSm),
                    new Setter(Animatable.TransitionsProperty, surfaceTransitions),
                },
            },
            new Style(x => x.OfType<Border>().Class("nova-elevated"))
            {
                Setters =
                {
                    new Setter(Border.BackgroundProperty, elevated),
                    new Setter(Border.BorderBrushProperty, border),
                    new Setter(Border.BorderThicknessProperty, new Thickness(1)),
                    new Setter(Border.CornerRadiusProperty, radiusMd),
                },
            },
            new Style(x => x.OfType<Border>().Class("nova-toolbar"))
            {
                Setters =
                {
                    new Setter(Border.BackgroundProperty, panel),
                    new Setter(Border.BorderBrushProperty, border),
                    new Setter(Border.BorderThicknessProperty, new Thickness(0, 0, 0, 1)),
                    new Setter(Border.PaddingProperty, paddingSm),
                },
            },
            new Style(x => x.OfType<Border>().Class("nova-status"))
            {
                Setters =
                {
                    new Setter(Border.BackgroundProperty, panel),
                    new Setter(Border.BorderBrushProperty, border),
                    new Setter(Border.BorderThicknessProperty, new Thickness(0, 1, 0, 0)),
                    new Setter(Border.PaddingProperty, paddingSm),
                    new Setter(Animatable.TransitionsProperty, surfaceTransitions),
                },
            },
            new Style(x => x.OfType<Border>().Class("nova-divider"))
            {
                Setters =
                {
                    new Setter(Border.BackgroundProperty, border),
                    new Setter(Border.HeightProperty, 1.0),
                },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-muted"))
            {
                Setters = { new Setter(TextBlock.ForegroundProperty, fgMuted) },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-secondary"))
            {
                Setters = { new Setter(TextBlock.ForegroundProperty, fgSecondary) },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-title"))
            {
                Setters =
                {
                    new Setter(TextBlock.FontSizeProperty, sizeLg),
                    new Setter(TextBlock.FontWeightProperty, FontWeight.SemiBold),
                },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-section-title"))
            {
                Setters =
                {
                    new Setter(TextBlock.FontSizeProperty, sizeSm),
                    new Setter(TextBlock.FontWeightProperty, FontWeight.SemiBold),
                    new Setter(TextBlock.ForegroundProperty, fgSecondary),
                },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-property-label"))
            {
                Setters =
                {
                    new Setter(TextBlock.ForegroundProperty, fgSecondary),
                    new Setter(TextBlock.FontSizeProperty, sizeSm),
                    new Setter(TextBlock.VerticalAlignmentProperty, VerticalAlignment.Center),
                },
            },
            new Style(x => x.OfType<TextBlock>().Class("nova-mono"))
            {
                Setters =
                {
                    new Setter(TextBlock.FontFamilyProperty, mono),
                    new Setter(TextBlock.FontSizeProperty, sizeSm),
                },
            },
        };

        _ = paddingMd;
        _ = radiusMd;
        return styles;
    }

    private static FuncControlTemplate BuildCheckBoxTemplate(IBrush glyphBrush)
        => new((control, scope) =>
        {
            var root = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("Auto,*"),
                Background = Brushes.Transparent,
            };

            var box = new Border
            {
                Name = "NovaCheckBoxBox",
                Width = 14,
                Height = 14,
                CornerRadius = new CornerRadius(3),
                BorderThickness = new Thickness(1),
                VerticalAlignment = VerticalAlignment.Center,
            };
            Bind(box, Border.BackgroundProperty, nameof(TemplatedControl.Background), control);
            Bind(box, Border.BorderBrushProperty, nameof(TemplatedControl.BorderBrush), control);

            var glyph = new global::Avalonia.Controls.Shapes.Path
            {
                Name = "NovaCheckCheckGlyph",
                Data = Geometry.Parse("M 1,5 L 4,8 L 9,2"),
                Stroke = glyphBrush,
                StrokeThickness = 1.5,
                StrokeLineCap = PenLineCap.Round,
                StrokeJoin = PenLineJoin.Round,
                Width = 10,
                Height = 10,
                Stretch = Stretch.Uniform,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
            };
            glyph.Bind(
                Visual.IsVisibleProperty,
                new Binding(nameof(CheckBox.IsChecked))
                {
                    Source = control,
                    Converter = BoolTrue,
                });
            box.Child = glyph;
            root.Children.Add(box);

            var presenter = new ContentPresenter
            {
                Name = "PART_ContentPresenter",
                VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(6, 0, 0, 0),
            };
            Bind(presenter, ContentPresenter.ContentProperty, nameof(ContentControl.Content), control);
            Bind(presenter, ContentPresenter.ContentTemplateProperty, nameof(ContentControl.ContentTemplate), control);
            scope.Register("PART_ContentPresenter", presenter);
            Grid.SetColumn(presenter, 1);
            root.Children.Add(presenter);

            return root;
        });

    private static FuncControlTemplate BuildComboBoxTemplate(
        IBrush arrowBrush,
        IBrush popupBackground,
        IBrush popupBorder,
        IBrush hoverBackground)
        => new((control, scope) =>
        {
            var root = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("*,Auto"),
                Background = Brushes.Transparent,
            };

            var frame = new Border
            {
                Name = "NovaComboBoxFrame",
                CornerRadius = new CornerRadius(4),
                BorderThickness = new Thickness(1),
            };
            Bind(frame, Border.BackgroundProperty, nameof(TemplatedControl.Background), control);
            Bind(frame, Border.BorderBrushProperty, nameof(TemplatedControl.BorderBrush), control);
            Bind(frame, Border.BorderThicknessProperty, nameof(TemplatedControl.BorderThickness), control);
            Bind(frame, Border.CornerRadiusProperty, nameof(TemplatedControl.CornerRadius), control);
            Grid.SetColumnSpan(frame, 2);
            root.Children.Add(frame);

            var placeholder = new TextBlock
            {
                VerticalAlignment = VerticalAlignment.Center,
                HorizontalAlignment = HorizontalAlignment.Left,
                IsHitTestVisible = false,
            };
            Bind(placeholder, TextBlock.TextProperty, nameof(ComboBox.PlaceholderText), control);
            Bind(placeholder, Layoutable.MarginProperty, nameof(TemplatedControl.Padding), control);
            Bind(placeholder, TemplatedControl.ForegroundProperty, nameof(ComboBox.PlaceholderForeground), control);
            placeholder.Bind(
                Visual.IsVisibleProperty,
                new Binding(nameof(ComboBox.SelectionBoxItem))
                {
                    Source = control,
                    Converter = ObjectConverters.IsNull,
                });
            root.Children.Add(placeholder);

            var presenter = new ContentPresenter
            {
                Name = "PART_ContentPresenter",
                VerticalAlignment = VerticalAlignment.Center,
                HorizontalAlignment = HorizontalAlignment.Stretch,
            };
            Bind(presenter, ContentPresenter.ContentProperty, nameof(ComboBox.SelectionBoxItem), control);
            Bind(
                presenter,
                ContentPresenter.ContentTemplateProperty,
                nameof(ComboBox.SelectionBoxItemTemplate),
                control);
            Bind(presenter, Layoutable.MarginProperty, nameof(TemplatedControl.Padding), control);
            scope.Register("PART_ContentPresenter", presenter);
            root.Children.Add(presenter);

            var arrow = new PathIcon
            {
                Data = Geometry.Parse(
                    "M1939 486L2029 576L1024 1581L19 576L109 486L1024 1401L1939 486Z"),
                Width = 12,
                Height = 12,
                Foreground = arrowBrush,
                HorizontalAlignment = HorizontalAlignment.Right,
                VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(0, 0, 8, 0),
                IsHitTestVisible = false,
            };
            Grid.SetColumn(arrow, 1);
            root.Children.Add(arrow);

            var items = new ItemsPresenter
            {
                Name = "PART_ItemsPresenter",
            };
            Bind(items, ItemsPresenter.ItemsPanelProperty, nameof(ItemsControl.ItemsPanel), control);
            scope.Register("PART_ItemsPresenter", items);
            var scroll = new ScrollViewer
            {
                HorizontalScrollBarVisibility = global::Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
                VerticalScrollBarVisibility = global::Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
                Content = items,
            };
            var popupContent = new Border
            {
                Background = popupBackground,
                BorderBrush = popupBorder,
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(4),
                Padding = new Thickness(4),
                MaxHeight = 320,
                Child = scroll,
            };
            var popup = new Popup
            {
                Name = "PART_Popup",
                Placement = PlacementMode.BottomEdgeAlignedLeft,
                PlacementTarget = frame,
                IsLightDismissEnabled = true,
                Child = popupContent,
            };
            popup.Bind(
                Popup.IsOpenProperty,
                new Binding(nameof(ComboBox.IsDropDownOpen))
                {
                    Source = control,
                    Mode = BindingMode.TwoWay,
                });
            popup.Bind(
                Popup.MinWidthProperty,
                new Binding("Bounds.Width")
                {
                    Source = root,
                });
            scope.Register("PART_Popup", popup);
            root.Children.Add(popup);

            return root;
        });

    /// <summary>
    /// Fluent's toggle template paints its own checked/hover fills and text
    /// colour on the template content presenter, which leaks light-theme chrome
    /// into the Nova pills. A single content presenter bound to the control's
    /// own state keeps the token styles as the only source of truth.
    /// </summary>
    private static FuncControlTemplate BuildToggleButtonTemplate()
        => new((control, scope) =>
        {
            var presenter = new ContentPresenter
            {
                Name = "PART_ContentPresenter",
                HorizontalAlignment = HorizontalAlignment.Stretch,
                VerticalAlignment = VerticalAlignment.Stretch,
            };
            Bind(presenter, ContentPresenter.BackgroundProperty, nameof(ToggleButton.Background), control);
            Bind(presenter, ContentPresenter.BorderBrushProperty, nameof(ToggleButton.BorderBrush), control);
            Bind(
                presenter,
                ContentPresenter.BorderThicknessProperty,
                nameof(ToggleButton.BorderThickness),
                control);
            Bind(presenter, ContentPresenter.CornerRadiusProperty, nameof(ToggleButton.CornerRadius), control);
            Bind(presenter, ContentPresenter.PaddingProperty, nameof(ToggleButton.Padding), control);
            Bind(presenter, ContentPresenter.ContentProperty, nameof(ContentControl.Content), control);
            Bind(
                presenter,
                ContentPresenter.ContentTemplateProperty,
                nameof(ContentControl.ContentTemplate),
                control);
            Bind(
                presenter,
                ContentPresenter.HorizontalContentAlignmentProperty,
                nameof(ContentControl.HorizontalContentAlignment),
                control);
            Bind(
                presenter,
                ContentPresenter.VerticalContentAlignmentProperty,
                nameof(ContentControl.VerticalContentAlignment),
                control);
            Bind(presenter, ContentPresenter.ForegroundProperty, nameof(TemplatedControl.Foreground), control);
            scope.Register("PART_ContentPresenter", presenter);
            return presenter;
        });

    private static FuncControlTemplate BuildSliderTemplate(IBrush accent, IBrush track)
        => new((control, scope) =>
        {
            var root = new Grid
            {
                Height = 24,
                VerticalAlignment = VerticalAlignment.Center,
                Background = Brushes.Transparent,
            };

            var decrease = new RepeatButton
            {
                Name = "PART_DecreaseButton",
                Focusable = false,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                VerticalAlignment = VerticalAlignment.Stretch,
                Background = accent,
                Template = BuildTrackBarTemplate(),
            };
            var increase = new RepeatButton
            {
                Name = "PART_IncreaseButton",
                Focusable = false,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                VerticalAlignment = VerticalAlignment.Stretch,
                Background = track,
                Template = BuildTrackBarTemplate(),
            };
            var thumb = new Thumb
            {
                Name = "thumb",
                Width = 12,
                Height = 12,
                Background = accent,
                Template = BuildThumbTemplate(),
            };
            var trackControl = new Track
            {
                Name = "PART_Track",
                Orientation = Orientation.Horizontal,
                Height = 24,
                VerticalAlignment = VerticalAlignment.Center,
                DecreaseButton = decrease,
                IncreaseButton = increase,
                Thumb = thumb,
            };
            scope.Register("PART_Track", trackControl);
            scope.Register("PART_DecreaseButton", decrease);
            scope.Register("PART_IncreaseButton", increase);
            scope.Register("PART_Thumb", thumb);
            Bind(trackControl, Track.MinimumProperty, nameof(Slider.Minimum), control);
            Bind(trackControl, Track.MaximumProperty, nameof(Slider.Maximum), control);
            Bind(trackControl, Track.ValueProperty, nameof(Slider.Value), control, BindingMode.TwoWay);
            Bind(
                trackControl,
                Track.IsDirectionReversedProperty,
                nameof(Slider.IsDirectionReversed),
                control);

            root.Children.Add(trackControl);
            return root;
        });

    private static FuncControlTemplate BuildTrackBarTemplate()
        => new((control, _) =>
        {
            var bar = new Border
            {
                Height = 4,
                CornerRadius = new CornerRadius(2),
                VerticalAlignment = VerticalAlignment.Center,
            };
            Bind(bar, Border.BackgroundProperty, nameof(TemplatedControl.Background), control);
            return bar;
        });

    private static FuncControlTemplate BuildThumbTemplate()
        => new((control, _) =>
        {
            var thumb = new Border
            {
                CornerRadius = new CornerRadius(6),
            };
            Bind(thumb, Border.BackgroundProperty, nameof(TemplatedControl.Background), control);
            return thumb;
        });

    private static void Bind(
        AvaloniaObject target,
        AvaloniaProperty property,
        string path,
        AvaloniaObject source,
        BindingMode mode = BindingMode.OneWay)
        => target.Bind(property, new Binding(path) { Source = source, Mode = mode });

    private static readonly FuncValueConverter<bool?, bool> BoolTrue =
        new(value => value == true);

    private static SolidColorBrush Brush(DesignTokenSet tokens, string key)
        => new(ParseColor(tokens.Get(key)));

    private static Color ParseColor(DesignToken token)
    {
        if (!RgbaColor.TryParse(token.Value, out var rgba))
            throw new FormatException($"Token '{token.Key}' is not a color: '{token.Value}'.");
        return Color.FromArgb(rgba.A, rgba.R, rgba.G, rgba.B);
    }

    private static FontWeight ToFontWeight(FontWeightValue weight) => weight switch
    {
        FontWeightValue.Thin => FontWeight.Thin,
        FontWeightValue.ExtraLight => FontWeight.ExtraLight,
        FontWeightValue.Light => FontWeight.Light,
        FontWeightValue.Normal => FontWeight.Normal,
        FontWeightValue.Medium => FontWeight.Medium,
        FontWeightValue.SemiBold => FontWeight.SemiBold,
        FontWeightValue.Bold => FontWeight.Bold,
        FontWeightValue.ExtraBold => FontWeight.ExtraBold,
        FontWeightValue.Black => FontWeight.Black,
        _ => FontWeight.Normal,
    };
}
