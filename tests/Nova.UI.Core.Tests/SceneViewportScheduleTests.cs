using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

/// <summary>
/// Frame scheduling lifecycle: the viewport pumps only while it is running and
/// visible, presents only when the frame id advanced, and stops the moment the
/// panel is hidden or disposed (no residual 30 Hz poll).
/// </summary>
[TestClass]
public sealed class SceneViewportScheduleTests
{
    [TestMethod]
    public void A_new_frame_pumps_once_and_repeats_are_present_only()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();

        Assert.AreEqual(SceneViewportTick.Idle, schedule.Evaluate(visible: false, disposed: false, frameId: 0));
        schedule.Start();

        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 1));
        Assert.AreEqual(SceneViewportTick.PresentOnly, schedule.Evaluate(true, false, 1));
        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 2));

        Assert.AreEqual(2, schedule.Pumps);
        Assert.AreEqual(1, schedule.PresentOnlyTicks);
    }

    [TestMethod]
    public void The_first_tick_pumps_even_before_a_frame_id_arrives()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();

        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 0));
        Assert.AreEqual(SceneViewportTick.PresentOnly, schedule.Evaluate(true, false, 0));
    }

    [TestMethod]
    public void Viewport_becomes_live_after_attach_restarts_the_schedule()
    {
        var schedule = new SceneViewportSchedule();

        // The panel attaches before the native source is ready: the view cannot
        // Start the loop yet, so no tick pumps.
        Assert.AreEqual(
            SceneViewportTick.Idle,
            schedule.Evaluate(visible: true, disposed: false, frameId: 0));
        Assert.IsFalse(schedule.IsRunning);

        // The backend becomes available later; the availability callback must
        // Start the schedule again so the first tick pumps and presents. Before
        // this fix the missed Start left the live viewport frozen forever.
        schedule.Start();
        Assert.IsTrue(schedule.IsRunning);
        Assert.AreEqual(
            SceneViewportTick.PumpAndPresent,
            schedule.Evaluate(visible: true, disposed: false, frameId: 0));
        Assert.AreEqual(1, schedule.Pumps);
    }

    [TestMethod]
    public void Hiding_the_panel_stops_the_schedule_immediately()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();

        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 1));
        Assert.IsTrue(schedule.IsRunning);

        Assert.AreEqual(SceneViewportTick.Idle, schedule.Evaluate(visible: false, disposed: false, frameId: 2));
        Assert.IsFalse(schedule.IsRunning, "an invisible viewport must not keep polling");
        Assert.AreEqual(1, schedule.Stops);

        // Visibility alone does not resume: the view must Start again.
        Assert.AreEqual(SceneViewportTick.Idle, schedule.Evaluate(true, false, 3));
        schedule.Start();
        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 3));
    }

    [TestMethod]
    public void Disposal_stops_the_schedule()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();

        Assert.AreEqual(SceneViewportTick.Idle, schedule.Evaluate(visible: true, disposed: true, frameId: 1));
        Assert.IsFalse(schedule.IsRunning);
    }

    [TestMethod]
    public void Stop_is_idempotent()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();
        schedule.Stop();
        schedule.Stop();

        Assert.AreEqual(1, schedule.Stops);
        Assert.IsFalse(schedule.IsRunning);
    }

    [TestMethod]
    public void Hud_dirty_is_consumed_only_when_the_transport_reports_it()
    {
        var schedule = new SceneViewportSchedule();
        schedule.Start();

        schedule.ObserveHud(available: false, revision: 7);
        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 1));
        Assert.AreEqual(SceneViewportTick.PresentOnly, schedule.Evaluate(true, false, 1));

        schedule.ObserveHud(available: true, revision: 7);
        Assert.AreEqual(SceneViewportTick.PumpAndPresent, schedule.Evaluate(true, false, 1));
        Assert.AreEqual(SceneViewportTick.PresentOnly, schedule.Evaluate(true, false, 1),
            "a stable HUD revision must not force a repaint");
    }
}
