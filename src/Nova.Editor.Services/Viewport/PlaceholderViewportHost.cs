using Nova.UI;

namespace Nova.Editor.Services.Viewport;

/// <summary>v0.2 viewport boundary. It has no graphics dependency by design.</summary>
public sealed class PlaceholderViewportHost : IEngineViewportHost
{
    private bool _available;

    public PlaceholderViewportHost(UiId id)
    {
        if (id.IsEmpty) throw new ArgumentException("Viewport id is required.", nameof(id));
        Id = id;
    }

    public UiId Id { get; }

    public string BackendName => "placeholder";

    public bool IsAvailable => _available;

    public event EventHandler? AvailabilityChanged;

    /// <summary>
    /// Updates the availability state. The event fires only on a real transition
    /// so subscribers never see a redundant notification.
    /// </summary>
    public void SetAvailable(bool available)
    {
        if (_available == available)
            return;

        _available = available;
        AvailabilityChanged?.Invoke(this, EventArgs.Empty);
    }
}
