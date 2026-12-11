namespace Nova.Editor.Views.ViewModels;

/// <summary>One line of Lua editor script output in the Script Log panel.</summary>
public sealed class ScriptLogEntryViewModel(string message, string timeText)
{
    public string Message { get; } = message;

    public string TimeText { get; } = timeText;
}
