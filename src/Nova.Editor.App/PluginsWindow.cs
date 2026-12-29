using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using Nova.Editor.Services.Plugins;
using Nova.UI.Core.Localization;

namespace Nova.Editor.App;

/// <summary>
/// Window -> Plugins management panel. It projects declarative plugin.json
/// manifests, dependency ordering, declared permissions and (when native hosts
/// publish runtime-report.json) actual load state, timing and fault reasons.
/// </summary>
public sealed class PluginsWindow : Window
{
    private readonly string _pluginsRoot;
    private readonly StackPanel _list = new() { Spacing = 8 };
    private readonly TextBlock _statusText = new()
    {
        TextWrapping = TextWrapping.Wrap,
        Foreground = Brushes.Gray,
    };
    private readonly DispatcherTimer _refreshTimer;
    private string _renderedSignature = string.Empty;

    public PluginsWindow(string pluginsRoot)
    {
        _pluginsRoot = pluginsRoot ?? string.Empty;
        AutomationProperties.SetAutomationId(this, "nova.plugins.window");
        Title = NovaStrings.Get("plugins.title");
        Width = 820;
        Height = 580;
        MinWidth = 640;
        MinHeight = 420;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        var refreshButton = new Button
        {
            Name = "PluginsRefreshButton",
            Content = NovaStrings.Get("plugins.refresh"),
        };
        AutomationProperties.SetAutomationId(refreshButton, "nova.plugins.refresh");
        refreshButton.Click += (_, _) => Refresh(force: true);

        var closeButton = new Button
        {
            Name = "PluginsCloseButton",
            Content = NovaStrings.Get("plugins.close"),
            IsCancel = true,
        };
        AutomationProperties.SetAutomationId(closeButton, "nova.plugins.close");
        closeButton.Click += (_, _) => Close();

        var buttons = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"),
        };
        refreshButton.Margin = new Thickness(0, 0, 8, 0);
        Grid.SetColumn(refreshButton, 1);
        buttons.Children.Add(refreshButton);
        Grid.SetColumn(closeButton, 2);
        buttons.Children.Add(closeButton);

        var root = new Grid
        {
            Margin = new Thickness(20),
            RowDefinitions = new RowDefinitions("Auto,Auto,*,Auto,Auto"),
        };
        var heading = new TextBlock
        {
            Text = NovaStrings.Get("plugins.heading"),
            FontSize = 22,
            FontWeight = FontWeight.SemiBold,
        };
        root.Children.Add(heading);
        var summary = new TextBlock
        {
            Text = NovaStrings.Get("plugins.summary"),
            TextWrapping = TextWrapping.Wrap,
            Foreground = Brushes.Gray,
            Margin = new Thickness(0, 6, 0, 8),
        };
        Grid.SetRow(summary, 1);
        root.Children.Add(summary);
        var scroll = new ScrollViewer
        {
            Content = _list,
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
        };
        Grid.SetRow(scroll, 2);
        root.Children.Add(scroll);
        buttons.Margin = new Thickness(0, 8, 0, 8);
        Grid.SetRow(buttons, 3);
        root.Children.Add(buttons);
        Grid.SetRow(_statusText, 4);
        root.Children.Add(_statusText);
        Content = root;
        _refreshTimer = new DispatcherTimer(
            TimeSpan.FromSeconds(1),
            DispatcherPriority.Background,
            (_, _) => Refresh(force: false));
        Closed += (_, _) => _refreshTimer.Stop();
        Refresh(force: true);
        _refreshTimer.Start();
    }

    private void Refresh(bool force)
    {
        var snapshot = PluginCatalogService.Scan(_pluginsRoot);
        var signature = PluginCatalogService.ComputeSignature(snapshot);
        if (!force && string.Equals(signature, _renderedSignature,
                StringComparison.Ordinal))
        {
            return;
        }
        _renderedSignature = signature;
        _list.Children.Clear();
        _statusText.Text = snapshot.Error ?? snapshot.PluginsRoot;
        if (snapshot.Entries.Count == 0)
        {
            _list.Children.Add(new TextBlock
            {
                Text = NovaStrings.Get("plugins.empty"),
                TextWrapping = TextWrapping.Wrap,
                Foreground = Brushes.Gray,
            });
            return;
        }
        foreach (var entry in snapshot.Entries)
            _list.Children.Add(BuildRow(entry));
    }

    private static Control BuildRow(PluginCatalogEntry entry)
    {
        var stateText = entry.State switch
        {
            PluginCatalogState.Loaded => NovaStrings.Get("plugins.state.loaded"),
            PluginCatalogState.Validated => NovaStrings.Get("plugins.state.validated"),
            PluginCatalogState.LoadFailed => NovaStrings.Get("plugins.state.failed"),
            _ => NovaStrings.Get("plugins.state.rejected"),
        };
        var details = new StackPanel { Spacing = 4 };
        details.Children.Add(new TextBlock
        {
            Text = NovaStrings.Format(
                "plugins.entry.header", entry.Name, entry.Version, stateText),
            FontWeight = FontWeight.SemiBold,
        });
        if (!string.IsNullOrWhiteSpace(entry.Description))
        {
            details.Children.Add(new TextBlock
            {
                Text = entry.Description,
                TextWrapping = TextWrapping.Wrap,
                Foreground = Brushes.Gray,
            });
        }
        details.Children.Add(new TextBlock
        {
            Text = NovaStrings.Format(
                "plugins.entry.kind", KindLabel(entry.Kind)),
            Foreground = Brushes.Gray,
        });
        details.Children.Add(new TextBlock
        {
            Text = NovaStrings.Format(
                "plugins.entry.permissions",
                entry.Permissions.Count == 0
                    ? NovaStrings.Get("plugins.none")
                    : string.Join(", ", entry.Permissions)),
            TextWrapping = TextWrapping.Wrap,
        });
        details.Children.Add(new TextBlock
        {
            Text = NovaStrings.Format(
                "plugins.entry.dependencies",
                entry.Dependencies.Count == 0
                    ? NovaStrings.Get("plugins.none")
                    : string.Join(", ", entry.Dependencies.Select(dependency =>
                        dependency.VersionConstraint.Length == 0
                            ? dependency.Name
                            : dependency.Name + " " + dependency.VersionConstraint))),
            TextWrapping = TextWrapping.Wrap,
        });
        if (entry.State == PluginCatalogState.Loaded ||
            entry.LoadOrder >= 0 || entry.LoadMicros > 0)
        {
            details.Children.Add(new TextBlock
            {
                Text = NovaStrings.Format(
                    "plugins.entry.load", entry.LoadOrder, entry.LoadMicros),
                Foreground = Brushes.Gray,
            });
        }
        if (entry.HasRuntimeState)
        {
            var enabledText = entry.Enabled
                ? NovaStrings.Get("plugins.boolean.yes")
                : NovaStrings.Get("plugins.boolean.no");
            var runningText = entry.Running
                ? NovaStrings.Get("plugins.boolean.yes")
                : NovaStrings.Get("plugins.boolean.no");
            details.Children.Add(new TextBlock
            {
                Text = NovaStrings.Format(
                    "plugins.entry.runtime", enabledText, runningText,
                    entry.UpdateCalls, entry.ReloadCount),
                Foreground = Brushes.Gray,
            });
        }
        if (entry.State == PluginCatalogState.Validated &&
            string.IsNullOrWhiteSpace(entry.Diagnostic))
        {
            details.Children.Add(new TextBlock
            {
                Text = NovaStrings.Get("plugins.entry.validated-note"),
                Foreground = Brushes.Gray,
            });
        }
        if (!string.IsNullOrWhiteSpace(entry.Diagnostic))
        {
            details.Children.Add(new TextBlock
            {
                Text = NovaStrings.Format(
                    "plugins.entry.fault", entry.Diagnostic),
                Foreground = Brushes.IndianRed,
                TextWrapping = TextWrapping.Wrap,
            });
        }
        return new Border
        {
            BorderBrush = Brushes.DimGray,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(4),
            Padding = new Thickness(10),
            Child = details,
        };
    }

    private static string KindLabel(string kind) =>
        string.Equals(kind, "script", StringComparison.Ordinal)
            ? NovaStrings.Get("plugins.kind.script")
            : string.Equals(kind, "wasm", StringComparison.Ordinal)
                ? NovaStrings.Get("plugins.kind.wasm")
                : NovaStrings.Get("plugins.kind.native");
}
