using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportPointerGestureTests
{
    [TestMethod]
    public void Short_right_press_is_a_context_click()
    {
        Assert.IsTrue(ViewportPointerGesture.IsContextClick(3d, 2d));
        Assert.IsTrue(ViewportPointerGesture.IsContextClick(0d, 0d));
    }

    [TestMethod]
    public void Right_drag_beyond_the_threshold_is_a_fly_camera_gesture()
    {
        Assert.IsFalse(ViewportPointerGesture.IsContextClick(5d, 0d));
        Assert.IsFalse(ViewportPointerGesture.IsContextClick(4.1d, 0d));
        Assert.IsFalse(ViewportPointerGesture.IsContextClick(0d, -8d));
    }
}
