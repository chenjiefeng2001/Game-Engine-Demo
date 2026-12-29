using System.Globalization;
using System.Text;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.Editor.Services.Collaboration;
using Nova.UI.Core.Localization;

namespace Nova.Editor.App;

/// <summary>
/// Window -> Agent Trace read-only timeline. It projects the frozen EngineAgent
/// JSONL trace format, verifies deterministic replay through the native SDK and
/// exposes the workspace's real trailing-agent rollback entry. Fields absent
/// from the trace format (for example execution time or branch diff) are not
/// fabricated; only recorded sequence/action/status/frame/seed/fixed_dt/hash/
/// actor/detail are shown.
/// </summary>
public sealed class AgentTraceWindow : Window
{
    private readonly Func<int>? _rollbackAction;
    private readonly TextBox _pathBox = new() { Name = "AgentTracePathBox" };
    private readonly ListBox _timelineList = new() { Name = "AgentTraceTimelineList" };
    private readonly StackPanel _detailPanel = new() { Spacing = 6 };
    private readonly TextBlock _statusText = new()
    {
        Name = "AgentTraceStatusText",
        TextWrapping = TextWrapping.Wrap,
        Foreground = Brushes.Gray,
        VerticalAlignment = VerticalAlignment.Center,
    };
    private readonly Button _verifyButton;
    private readonly Button _rollbackButton;
    private IReadOnlyList<AgentTraceRecord> _records = Array.Empty<AgentTraceRecord>();
    private string _loadedJsonl = string.Empty;

    public AgentTraceWindow(string tracePath = "", Func<int>? rollbackAction = null)
    {
        _rollbackAction = rollbackAction;
        AutomationProperties.SetAutomationId(this, "nova.agenttrace.window");
        Title = NovaStrings.Get("agenttrace.title");
        Width = 920;
        Height = 640;
        MinWidth = 720;
        MinHeight = 480;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        var heading = new TextBlock
        {
            Text = NovaStrings.Get("agenttrace.heading"),
            FontSize = 22,
            FontWeight = FontWeight.SemiBold,
        };
        var description = new TextBlock
        {
            Text = NovaStrings.Get("agenttrace.summary"),
            TextWrapping = TextWrapping.Wrap,
            Foreground = Brushes.Gray,
            Margin = new Thickness(0, 6, 0, 8),
        };

        var pathLabel = new TextBlock
        {
            Text = NovaStrings.Get("agenttrace.path"),
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 0, 8, 0),
        };
        _pathBox.Text = tracePath ?? string.Empty;
        _pathBox.Margin = new Thickness(0, 0, 8, 0);
        AutomationProperties.SetAutomationId(_pathBox, "nova.agenttrace.path");
        var loadButton = new Button
        {
            Name = "AgentTraceLoadButton",
            Content = NovaStrings.Get("agenttrace.load"),
        };
        AutomationProperties.SetAutomationId(loadButton, "nova.agenttrace.load");
        loadButton.Click += (_, _) => LoadTrace();

        var pathBar = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"),
            Margin = new Thickness(0, 0, 0, 8),
        };
        pathBar.Children.Add(pathLabel);
        Grid.SetColumn(_pathBox, 1);
        pathBar.Children.Add(_pathBox);
        Grid.SetColumn(loadButton, 2);
        pathBar.Children.Add(loadButton);

        var timelineTitle = new TextBlock
        {
            Text = NovaStrings.Get("agenttrace.timeline"),
            FontWeight = FontWeight.SemiBold,
            Margin = new Thickness(0, 0, 0, 6),
        };
        AutomationProperties.SetAutomationId(_timelineList, "nova.agenttrace.timeline");
        _timelineList.SelectionChanged += OnTimelineSelectionChanged;
        _timelineList.HorizontalAlignment = HorizontalAlignment.Stretch;
        _timelineList.VerticalAlignment = VerticalAlignment.Stretch;
        var timelineGrid = new Grid
        {
            RowDefinitions = new RowDefinitions("Auto,*"),
            Margin = new Thickness(0, 0, 10, 0),
        };
        timelineGrid.Children.Add(timelineTitle);
        Grid.SetRow(_timelineList, 1);
        timelineGrid.Children.Add(_timelineList);

        var detailTitle = new TextBlock
        {
            Text = NovaStrings.Get("agenttrace.detail"),
            FontWeight = FontWeight.SemiBold,
            Margin = new Thickness(0, 0, 0, 6),
        };
        var detailScroll = new ScrollViewer
        {
            Content = _detailPanel,
            VerticalScrollBarVisibility =
                Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility =
                Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
        };
        AutomationProperties.SetAutomationId(detailScroll, "nova.agenttrace.detail");
        var detailGrid = new Grid { RowDefinitions = new RowDefinitions("Auto,*") };
        detailGrid.Children.Add(detailTitle);
        Grid.SetRow(detailScroll, 1);
        detailGrid.Children.Add(detailScroll);

        var content = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("2*,3*"),
            Margin = new Thickness(0, 0, 0, 8),
        };
        content.Children.Add(timelineGrid);
        Grid.SetColumn(detailGrid, 1);
        content.Children.Add(detailGrid);

        _verifyButton = new Button
        {
            Name = "AgentTraceVerifyButton",
            Content = NovaStrings.Get("agenttrace.verify"),
            IsEnabled = false,
            Margin = new Thickness(0, 0, 8, 0),
        };
        AutomationProperties.SetAutomationId(_verifyButton, "nova.agenttrace.verify");
        _verifyButton.Click += (_, _) => VerifyReplay();
        _rollbackButton = new Button
        {
            Name = "AgentTraceRollbackButton",
            Content = NovaStrings.Get("agenttrace.rollback"),
            IsEnabled = _rollbackAction is not null,
            Margin = new Thickness(0, 0, 8, 0),
        };
        AutomationProperties.SetAutomationId(_rollbackButton, "nova.agenttrace.rollback");
        _rollbackButton.Click += (_, _) => RollbackTrailingAgentCommands();
        var closeButton = new Button
        {
            Name = "AgentTraceCloseButton",
            Content = NovaStrings.Get("agenttrace.close"),
            IsCancel = true,
        };
        AutomationProperties.SetAutomationId(closeButton, "nova.agenttrace.close");
        closeButton.Click += (_, _) => Close();
        AutomationProperties.SetAutomationId(_statusText, "nova.agenttrace.status");
        var actions = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("Auto,Auto,*,Auto"),
        };
        actions.Children.Add(_verifyButton);
        Grid.SetColumn(_rollbackButton, 1);
        actions.Children.Add(_rollbackButton);
        Grid.SetColumn(_statusText, 2);
        actions.Children.Add(_statusText);
        Grid.SetColumn(closeButton, 3);
        actions.Children.Add(closeButton);

        var root = new Grid
        {
            Margin = new Thickness(20),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto,*,Auto"),
        };
        root.Children.Add(heading);
        Grid.SetRow(description, 1);
        root.Children.Add(description);
        Grid.SetRow(pathBar, 2);
        root.Children.Add(pathBar);
        Grid.SetRow(content, 3);
        root.Children.Add(content);
        Grid.SetRow(actions, 4);
        root.Children.Add(actions);
        Content = root;

        _statusText.Text = NovaStrings.Get("agenttrace.status.idle");
        ShowNoSelection();
        if (!string.IsNullOrWhiteSpace(tracePath))
            LoadTrace();
    }

    public IReadOnlyList<AgentTraceRecord> Records => _records;

    private void LoadTrace()
    {
        var snapshot = AgentTraceService.LoadFile(_pathBox.Text);
        if (snapshot.Error is not null)
        {
            ApplySnapshot(Array.Empty<AgentTraceRecord>(), string.Empty);
            _statusText.Text = NovaStrings.Format(
                "agenttrace.error", snapshot.Error);
            ShowNoSelection();
            return;
        }

        string jsonl = string.Empty;
        if (!string.IsNullOrEmpty(snapshot.SourcePath) &&
            File.Exists(snapshot.SourcePath))
        {
            try
            {
                jsonl = File.ReadAllText(snapshot.SourcePath, Encoding.UTF8);
            }
            catch (Exception exception) when (exception is IOException
                                                 or UnauthorizedAccessException
                                                 or ArgumentException)
            {
                ApplySnapshot(Array.Empty<AgentTraceRecord>(), string.Empty);
                _statusText.Text = NovaStrings.Format(
                    "agenttrace.error", exception.Message);
                ShowNoSelection();
                return;
            }
        }

        ApplySnapshot(snapshot.Records, jsonl);
        _statusText.Text = NovaStrings.Format(
            "agenttrace.loaded", snapshot.Records.Count, snapshot.SourcePath);
        if (snapshot.Records.Count > 0)
            _timelineList.SelectedIndex = snapshot.Records.Count - 1;
        else
            ShowNoSelection();
    }

    private void ApplySnapshot(
        IReadOnlyList<AgentTraceRecord> records, string jsonl)
    {
        _records = records;
        _loadedJsonl = jsonl;
        _timelineList.ItemsSource = records
            .Select(record => NovaStrings.Format(
                "agenttrace.row", record.Sequence, record.Action,
                record.Status, record.FrameIndex))
            .ToArray();
        _timelineList.SelectedIndex = -1;
        _verifyButton.IsEnabled = records.Count > 0 && jsonl.Length > 0;
    }

    private void VerifyReplay()
    {
        var result = AgentTraceService.VerifyReplay(_loadedJsonl);
        _statusText.Text = result.Status switch
        {
            AgentTraceReplayStatus.Verified => NovaStrings.Format(
                "agenttrace.status.ok", HashText(result.FinalHash)),
            _ => NovaStrings.Format(
                "agenttrace.status.rejected",
                string.IsNullOrWhiteSpace(result.Diagnostic)
                    ? NovaStrings.Get("agenttrace.none")
                    : result.Diagnostic),
        };
    }

    private void RollbackTrailingAgentCommands()
    {
        if (_rollbackAction is null)
            return;
        try
        {
            var count = _rollbackAction();
            _statusText.Text = count > 0
                ? NovaStrings.Format("agenttrace.rollback.done", count)
                : NovaStrings.Get("agenttrace.rollback.none");
        }
        catch (Exception exception)
        {
            _statusText.Text = NovaStrings.Format(
                "agenttrace.status.rejected", exception.Message);
        }
    }

    private void OnTimelineSelectionChanged(
        object? sender, SelectionChangedEventArgs e)
    {
        var index = _timelineList.SelectedIndex;
        if (index < 0 || index >= _records.Count)
        {
            ShowNoSelection();
            return;
        }

        var record = _records[index];
        AgentTraceRecord? previous = index > 0 ? _records[index - 1] : null;
        var previousHash = previous is null
            ? NovaStrings.Get("agenttrace.none")
            : HashText(previous.StateHash);
        var change = previous is null
            ? NovaStrings.Get("agenttrace.detail.initial")
            : previous.StateHash != record.StateHash
                ? NovaStrings.Get("agenttrace.detail.changed")
                : NovaStrings.Get("agenttrace.detail.unchanged");

        _detailPanel.Children.Clear();
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.summary", record.Sequence, record.Action,
            record.Status)));
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.context", OrNone(record.ActorTag),
            record.FrameIndex, record.Seed,
            record.FixedDt.ToString("0.######", CultureInfo.InvariantCulture))));
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.elapsed", record.ElapsedSeconds)));
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.hash", HashText(record.StateHash),
            previousHash)));
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.change", change)));
        _detailPanel.Children.Add(DetailText(NovaStrings.Format(
            "agenttrace.detail.detail", OrNone(record.Detail))));
    }

    private void ShowNoSelection()
    {
        _detailPanel.Children.Clear();
        _detailPanel.Children.Add(DetailText(
            NovaStrings.Get("agenttrace.no-selection")));
    }

    private static TextBlock DetailText(string text) => new()
    {
        Text = text,
        TextWrapping = TextWrapping.Wrap,
    };

    private static string HashText(ulong hash)
        => "0x" + hash.ToString("X16", CultureInfo.InvariantCulture);

    private static string OrNone(string value) => string.IsNullOrWhiteSpace(value)
        ? NovaStrings.Get("agenttrace.none")
        : value;
}
