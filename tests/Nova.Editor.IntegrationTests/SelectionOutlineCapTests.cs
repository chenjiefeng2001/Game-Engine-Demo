using Nova.Editor.Native;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The bridge accepts a bounded selection payload. The managed session must
/// truncate rather than overrun, and it must keep the ordering that puts the
/// primary selection first (the gizmo basis comes from index 0). The native
/// outline itself is no longer capped at 64: it binary-searches a sorted SSBO.
/// </summary>
[TestClass]
public sealed class SelectionOutlineCapTests
{
    [TestMethod]
    public void Selection_payload_caps_at_the_bridge_bound_without_corrupting_the_selection()
    {
        Assert.AreEqual(65536, NativeViewportSession.SelectionCapacity);

        var ids = Enumerable.Range(1, 65540)
            .Select(index => (ulong)index)
            .ToArray();
        var trimmed = NativeViewportSession.TrimSelection(ids);

        Assert.AreEqual(65536, trimmed.Length,
            "the payload must not grow past the bridge's accepted bound");
        for (var i = 0; i < 65536; i++)
        {
            Assert.AreEqual(ids[i], trimmed[i],
                $"selection slot {i} must keep the original id and order");
        }
    }

    [TestMethod]
    public void A_selection_below_the_cap_is_copied_verbatim()
    {
        var ids = new[] { 9UL, 4UL, 7UL };
        var trimmed = NativeViewportSession.TrimSelection(ids);

        Assert.AreEqual(ids.Length, trimmed.Length);
        CollectionAssert.AreEqual(ids, trimmed);
    }
}
