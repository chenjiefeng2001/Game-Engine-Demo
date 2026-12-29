using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform.Storage;
using Nova.Editor.Services.Projects;
using Nova.UI.Core.Localization;

namespace Nova.Editor.App;

public sealed record ProjectOpenRequest(
    string ProjectRoot,
    string SceneRelativePath,
    string? LayoutFile);

/// <summary>
/// Lightweight startup surface replacing the old hardcoded demo launch. It
/// lists recent projects with real filesystem validation, opens an existing
/// project folder, or creates a new project from one of the service templates.
/// </summary>
public sealed class ProjectHubWindow : Window
{
    private readonly RecentProjectStore _store;
    private readonly string? _layoutFile;
    private readonly StackPanel _recentList = new() { Spacing = 8 };
    private readonly TextBlock _statusText = new()
    {
        TextWrapping = TextWrapping.Wrap,
    };
    private readonly TextBlock _parentText = new();
    private readonly TextBox _nameBox = new();
    private readonly ComboBox _templateBox = new();
    private string? _parentDirectory;

    public Func<ProjectOpenRequest, bool>? OpenProjectHandler { get; set; }

    public ProjectHubWindow(
        RecentProjectStore? store = null, string? layoutFile = null)
    {
        _store = store ?? new RecentProjectStore();
        _layoutFile = layoutFile;
        AutomationProperties.SetAutomationId(this, "nova.project-hub.window");
        Title = NovaStrings.Get("hub.title");
        Width = 880;
        Height = 620;
        MinWidth = 720;
        MinHeight = 480;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;

        var openButton = new Button
        {
            Content = NovaStrings.Get("hub.open"),
            Name = "ProjectHubOpenButton",
        };
        AutomationProperties.SetAutomationId(
            openButton, "nova.project-hub.open");
        openButton.Click += async (_, _) => await BrowseExistingAsync();

        var browseParent = new Button
        {
            Content = NovaStrings.Get("hub.browse"),
            Name = "ProjectHubBrowseParentButton",
        };
        AutomationProperties.SetAutomationId(
            browseParent, "nova.project-hub.browse-parent");
        browseParent.Click += async (_, _) => await BrowseParentAsync();

        _nameBox.Watermark = NovaStrings.Get("hub.name");
        AutomationProperties.SetAutomationId(_nameBox, "nova.project-hub.name");
        _templateBox.ItemsSource = ProjectTemplateService.Templates
            .Select(template => new TemplateChoice(
                template.Kind,
                template.Name + " - " + template.Description))
            .ToArray();
        _templateBox.SelectedIndex = 0;
        AutomationProperties.SetAutomationId(
            _templateBox, "nova.project-hub.template");

        var createButton = new Button
        {
            Content = NovaStrings.Get("hub.create"),
            Name = "ProjectHubCreateButton",
        };
        AutomationProperties.SetAutomationId(
            createButton, "nova.project-hub.create");
        createButton.Click += (_, _) => CreateProject();

        var newGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto"),
        };
        AddToGrid(newGrid, new TextBlock
        {
            Text = NovaStrings.Get("hub.location"),
            VerticalAlignment = VerticalAlignment.Center,
        }, 0, 0);
        AddToGrid(newGrid, _parentText, 1, 0);
        AddToGrid(newGrid, browseParent, 2, 0);
        AddToGrid(newGrid, new TextBlock
        {
            Text = NovaStrings.Get("hub.name"),
            VerticalAlignment = VerticalAlignment.Center,
        }, 0, 1);
        AddToGrid(newGrid, _nameBox, 1, 1);
        AddToGrid(newGrid, new TextBlock
        {
            Text = NovaStrings.Get("hub.template"),
            VerticalAlignment = VerticalAlignment.Center,
        }, 0, 2);
        AddToGrid(newGrid, _templateBox, 1, 2);
        AddToGrid(newGrid, createButton, 2, 2);

        var rootGrid = new Grid
        {
            Margin = new Thickness(24),
            RowDefinitions = new RowDefinitions("Auto,Auto,*,Auto,Auto,Auto"),
        };
        AddToGrid(rootGrid, new TextBlock
        {
            Text = NovaStrings.Get("hub.heading"),
            FontSize = 26,
            FontWeight = FontWeight.SemiBold,
        }, 0, 0);
        AddToGrid(rootGrid, new TextBlock
        {
            Text = NovaStrings.Get("hub.subtitle"),
            Foreground = Brushes.Gray,
            TextWrapping = TextWrapping.Wrap,
        }, 0, 1);
        AddToGrid(rootGrid, new ScrollViewer
        {
            Content = new StackPanel
            {
                Spacing = 12,
                Children =
                {
                    new TextBlock
                    {
                        Text = NovaStrings.Get("hub.recent"),
                        FontWeight = FontWeight.SemiBold,
                    },
                    _recentList,
                },
            },
        }, 0, 2);
        AddToGrid(rootGrid, openButton, 0, 3);
        AddToGrid(rootGrid, new Border
        {
            BorderBrush = Brushes.DimGray,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(4),
            Padding = new Thickness(12),
            Child = newGrid,
        }, 0, 4);
        AddToGrid(rootGrid, _statusText, 0, 5);
        Content = rootGrid;
        RefreshRecent();
    }

    private static void AddToGrid(
        Grid grid, Control child, int column, int row)
    {
        Grid.SetColumn(child, column);
        Grid.SetRow(child, row);
        grid.Children.Add(child);
    }

    private void RefreshRecent()
    {
        _recentList.Children.Clear();
        var snapshots = _store.Snapshot();
        if (snapshots.Count == 0)
        {
            _recentList.Children.Add(new TextBlock
            {
                Text = NovaStrings.Get("hub.empty"),
                Foreground = Brushes.Gray,
            });
            return;
        }
        foreach (var snapshot in snapshots)
            _recentList.Children.Add(BuildRecentRow(snapshot));
    }

    private Control BuildRecentRow(RecentProjectSnapshot snapshot)
    {
        var grid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("112,*,Auto,Auto"),
        };
        var previewBorder = new Border
        {
            Width = 112,
            Height = 72,
            Background = Brushes.Black,
            CornerRadius = new CornerRadius(4),
            ClipToBounds = true,
            Child = new TextBlock
            {
                Text = NovaStrings.Get("hub.no-preview"),
                Foreground = Brushes.Gray,
                FontSize = 11,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
            },
        };
        if (snapshot.ThumbnailPath is not null)
        {
            try
            {
                previewBorder.Child = new Image
                {
                    Source = new Bitmap(snapshot.ThumbnailPath),
                    Stretch = Stretch.UniformToFill,
                };
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                           or ArgumentException)
            {
                // Keep the honest text placeholder if the image cannot load.
            }
        }
        AddToGrid(grid, previewBorder, 0, 0);

        var info = new StackPanel
        {
            Spacing = 3,
            Children =
            {
                new TextBlock
                {
                    Text = snapshot.Name,
                    FontWeight = FontWeight.SemiBold,
                },
                new TextBlock
                {
                    Text = snapshot.Entry.Path,
                    Foreground = Brushes.Gray,
                    TextTrimming = TextTrimming.CharacterEllipsis,
                },
                new TextBlock
                {
                    Text = NovaStrings.Format(
                        "hub.modified", snapshot.LastModifiedUtc.ToLocalTime()),
                    Foreground = Brushes.Gray,
                    FontSize = 11,
                },
            },
        };
        if (!snapshot.IsValid)
        {
            info.Children.Add(new TextBlock
            {
                Text = NovaStrings.Format(
                    "hub.invalid", snapshot.ValidationError ?? string.Empty),
                Foreground = Brushes.IndianRed,
                TextWrapping = TextWrapping.Wrap,
            });
        }
        AddToGrid(grid, info, 1, 0);

        var open = new Button
        {
            Content = NovaStrings.Get("hub.open"),
            IsEnabled = snapshot.IsValid,
            VerticalAlignment = VerticalAlignment.Center,
        };
        open.Click += (_, _) => OpenResolved(snapshot.Entry.Path,
            snapshot.Entry.SceneRelativePath);
        AddToGrid(grid, open, 2, 0);

        var remove = new Button
        {
            Content = NovaStrings.Get("hub.remove"),
            VerticalAlignment = VerticalAlignment.Center,
        };
        remove.Click += (_, _) =>
        {
            _store.Remove(snapshot.Entry.Path);
            RefreshRecent();
        };
        AddToGrid(grid, remove, 3, 0);
        return new Border
        {
            BorderBrush = Brushes.DimGray,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(4),
            Padding = new Thickness(8),
            Child = grid,
        };
    }

    private async Task BrowseExistingAsync()
    {
        var storage = StorageProvider;
        if (storage is null)
            return;
        var folders = await storage.OpenFolderPickerAsync(
            new FolderPickerOpenOptions
            {
                Title = NovaStrings.Get("hub.open"),
                AllowMultiple = false,
            });
        if (folders.Count == 0)
            return;
        if (folders[0].TryGetLocalPath() is not { } path)
        {
            _statusText.Text = NovaStrings.Get("hub.error.folder");
            return;
        }
        if (ProjectLocator.TryResolveScene(
                path, null, out var info, out var error) &&
            info is not null)
        {
            OpenResolved(info.ProjectRoot, info.SceneRelativePath);
        }
        else
        {
            _statusText.Text = error ?? NovaStrings.Get("hub.error.folder");
        }
    }

    private async Task BrowseParentAsync()
    {
        var storage = StorageProvider;
        if (storage is null)
            return;
        var folders = await storage.OpenFolderPickerAsync(
            new FolderPickerOpenOptions
            {
                Title = NovaStrings.Get("hub.browse"),
                AllowMultiple = false,
            });
        if (folders.Count == 0)
            return;
        if (folders[0].TryGetLocalPath() is not { } path)
        {
            _statusText.Text = NovaStrings.Get("hub.error.parent");
            return;
        }
        _parentDirectory = path;
        _parentText.Text = path;
        _statusText.Text = string.Empty;
    }

    private void CreateProject()
    {
        if (string.IsNullOrWhiteSpace(_parentDirectory))
        {
            _statusText.Text = NovaStrings.Get("hub.error.parent");
            return;
        }
        if (string.IsNullOrWhiteSpace(_nameBox.Text))
        {
            _statusText.Text = NovaStrings.Get("hub.error.name");
            return;
        }
        var name = _nameBox.Text.Trim();
        if (name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            name is "." or "..")
        {
            _statusText.Text = NovaStrings.Get("hub.error.name");
            return;
        }
        var root = Path.Combine(_parentDirectory, name);
        var kind = _templateBox.SelectedItem is TemplateChoice choice
            ? choice.Kind
            : ProjectTemplateKind.Empty;
        if (!ProjectTemplateService.CreateProject(root, kind, out var error))
        {
            _statusText.Text = NovaStrings.Format(
                "hub.error.create", error ?? NovaStrings.Get("hub.error.unknown"));
            return;
        }
        if (ProjectLocator.TryResolveScene(
                root, null, out var info, out var resolveError) &&
            info is not null)
        {
            OpenResolved(root, info.SceneRelativePath);
        }
        else
        {
            _statusText.Text = resolveError ?? NovaStrings.Get("hub.error.folder");
        }
    }

    private void OpenResolved(string root, string sceneRelativePath)
    {
        var request = new ProjectOpenRequest(
            root, sceneRelativePath, _layoutFile);
        if (OpenProjectHandler?.Invoke(request) == true)
            Close();
        else
            _statusText.Text = NovaStrings.Get("hub.error.folder");
    }

    private sealed record TemplateChoice(
        ProjectTemplateKind Kind, string Label)
    {
        public override string ToString() => Label;
    }
}
