using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Localization;

namespace Nova.Editor.App;

/// <summary>Three-way confirmation shown before leaving a dirty scene.</summary>
public sealed class UnsavedSceneWindow : Window
{
    public UnsavedSceneWindow()
    {
        AutomationProperties.SetAutomationId(this, "nova.unsaved.dialog");
        Title = NovaStrings.Get("unsaved.title");
        Width = 420;
        SizeToContent = SizeToContent.WidthAndHeight;
        CanResize = false;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        ShowInTaskbar = false;

        var saveButton = new Button
        {
            Name = "UnsavedSaveButton",
            Content = NovaStrings.Get("unsaved.save"),
        };
        AutomationProperties.SetAutomationId(saveButton, "nova.unsaved.save");
        saveButton.Click += (_, _) => Close(UnsavedSceneDecision.Save);

        var discardButton = new Button
        {
            Name = "UnsavedDiscardButton",
            Content = NovaStrings.Get("unsaved.discard"),
        };
        AutomationProperties.SetAutomationId(discardButton, "nova.unsaved.discard");
        discardButton.Click += (_, _) => Close(UnsavedSceneDecision.Discard);

        var cancelButton = new Button
        {
            Name = "UnsavedCancelButton",
            Content = NovaStrings.Get("unsaved.cancel"),
            IsDefault = true,
            IsCancel = true,
        };
        AutomationProperties.SetAutomationId(cancelButton, "nova.unsaved.cancel");
        cancelButton.Click += (_, _) => Close(UnsavedSceneDecision.Cancel);

        var buttons = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            HorizontalAlignment = HorizontalAlignment.Right,
            Spacing = 8,
            Children = { saveButton, discardButton, cancelButton },
        };

        Content = new StackPanel
        {
            Margin = new Thickness(20),
            Spacing = 16,
            Children =
            {
                new TextBlock
                {
                    Text = NovaStrings.Get("unsaved.message"),
                    TextWrapping = TextWrapping.Wrap,
                },
                buttons,
            },
        };
    }
}
