using System.Numerics;
using Nova.Editor.Native;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Locks the frozen op-31 arg1 layout: bit 3 is the extension marker, bit 0
/// local, bits 1..2 tool, and bit 4 view orientation. A future flag must not
/// silently collide with the tool or the extension marker.
/// </summary>
[TestClass]
public sealed class GizmoFlagEncodingTests
{
    [TestMethod]
    public void View_orientation_rides_in_the_existing_op31_arg1_bits()
    {
        Assert.AreEqual(
            0x8 | (1 << 1),
            NativeViewportSession.EncodeGizmoFlags(
                1, localAxes: false, viewAxes: false),
            "the legacy move-gizmo payload must stay byte-identical");

        Assert.AreEqual(
            0x8 | 0x1 | (2 << 1),
            NativeViewportSession.EncodeGizmoFlags(
                2, localAxes: true, viewAxes: false));

        var view = NativeViewportSession.EncodeGizmoFlags(
            2, localAxes: false, viewAxes: true);
        Assert.AreEqual(0x8 | (2 << 1) | 0x10, view);
        Assert.AreEqual(0, view & 0x1, "View is not Local");
        Assert.AreEqual(0x10, view & 0x10, "View owns bit 4");
        Assert.AreEqual(0x8, view & 0x8, "bit 3 stays the extension marker");
    }

    [TestMethod]
    public void The_tool_field_never_spills_into_the_view_or_local_bits()
    {
        var flags = NativeViewportSession.EncodeGizmoFlags(
            99, localAxes: false, viewAxes: false);
        Assert.AreEqual(3, (flags >> 1) & 0x3, "tool clamps to Scale");
        Assert.AreEqual(0, flags & 0x1);
        Assert.AreEqual(0, flags & 0x10);
    }

    [TestMethod]
    public void Primary_pivot_rides_in_bit_five()
    {
        var median = NativeViewportSession.EncodeGizmoFlags(
            2, localAxes: false, viewAxes: false);
        Assert.AreEqual(0, median & 0x20);

        var individual = NativeViewportSession.EncodeGizmoFlags(
            2, localAxes: false, viewAxes: false, primaryPivot: true);
        Assert.AreEqual(0x8 | (2 << 1) | 0x20, individual);
        Assert.AreEqual(0x20, individual & 0x20);
        Assert.AreEqual(0, individual & 0x10, "pivot and view bits must not alias");
    }

    [TestMethod]
    public void Cursor_pivot_rides_in_bit_six()
    {
        var cursor = NativeViewportSession.EncodeGizmoFlags(
            2, localAxes: false, viewAxes: false, primaryPivot: false,
            cursorPivot: true);
        Assert.AreEqual(0x8 | (2 << 1) | 0x40, cursor);
        Assert.AreEqual(0x40, cursor & 0x40);
        Assert.AreEqual(0, cursor & 0x20,
            "cursor and primary pivot are distinct modes");
    }

    [TestMethod]
    public void Cursor_suffix_extends_the_existing_selection_text_grammar()
    {
        var ids = new ulong[] { 7, 9 };
        Assert.AreEqual("7,9",
            NativeViewportSession.EncodeSelectionText(ids, cursor: null));
        Assert.AreEqual(
            "7,9;c=1.5,-2,3.25",
            NativeViewportSession.EncodeSelectionText(
                ids, new Vector3(1.5f, -2f, 3.25f)));
    }

    [TestMethod]
    public void Gimbal_basis_round_trips_through_the_op31_payload()
    {
        var basis = new GizmoBasis(
            new Vector3(0f, 0f, -1f),
            new Vector3(0f, 1f, 0f),
            new Vector3(1f, 0f, 0f));
        Assert.AreEqual(
            "7;g=0,0,-1,0,1,0,1,0,0",
            NativeViewportSession.EncodeSelectionText(
                new ulong[] { 7 }, cursor: null, basis));
    }
}
