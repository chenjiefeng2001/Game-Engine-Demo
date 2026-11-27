namespace Nova.Editor.IntegrationTests;

/// <summary>
/// M1 run-mode switch for the real-process suite.
///
/// <para><b>FastSmoke</b> (<c>NOVA_REAL_PROCESS_MODE=fast</c>, or
/// <c>dotnet test --filter TestCategory=FastSmoke</c>) runs only the anchor
/// gates that prove the real transport still works: async readback, gizmo drag,
/// async Game View and the Game View toggle. It targets under two minutes.</para>
///
/// <para><b>Full</b> (the default, no variable) runs every real-process gate:
/// restart, layout, hidden panels, restore, undo, F4 and the anchors.</para>
/// </summary>
internal static class RealProcessGate
{
    internal const string ModeVariable = "NOVA_REAL_PROCESS_MODE";

    internal const string FastSmokeCategory = "FastSmoke";

    internal static bool IsFastSmoke =>
        string.Equals(
            Environment.GetEnvironmentVariable(ModeVariable),
            "fast",
            StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Called by non-anchor gates. In FastSmoke mode they report inconclusive
    /// instead of spending a process launch, so the filter result stays honest
    /// (skipped, never silently passed).
    /// </summary>
    internal static void RequireFullSuite(string testName)
    {
        if (!IsFastSmoke)
            return;

        Assert.Inconclusive(
            $"FastSmoke mode ({ModeVariable}=fast) runs only the anchor real-process "
            + $"gates; unset {ModeVariable} to run '{testName}' in the full suite.");
    }
}
