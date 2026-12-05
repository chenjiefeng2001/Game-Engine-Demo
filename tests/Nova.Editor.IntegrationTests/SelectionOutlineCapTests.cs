using Nova.Editor.Native;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The native outline pass accepts a fixed number of ids. The managed session
/// must truncate rather than overrun, and it must keep the ordering that puts
/// the primary selection first (the gizmo basis comes from index 0).
/// </summary>
[TestClass]
public sealed class SelectionOutlineCapTests
{
    [TestMethod]
    public void Selection_outline_caps_at_sixty_four_without_corrupting_the_selection()
    {
        Assert.AreEqual(64, NativeViewportSession.SelectionCapacity);

        var ids = Enumerable.Range(1, 70)
            .Select(index => (ulong)index)
            .ToArray();
        var trimmed = NativeViewportSession.TrimSelection(ids);

        Assert.AreEqual(64, trimmed.Length,
            "the payload must not grow past the native outline capacity");
        for (var i = 0; i < 64; i++)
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
