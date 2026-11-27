namespace Nova.UI.Core.Viewport;

/// <summary>Result of polling a native viewport pick.</summary>
public enum ViewportPickOutcome
{
    Pending,
    Hit,
    Miss,
    OutsideViewport,
    InvalidCoordinate,
    NotReady,
    Fault,
}
