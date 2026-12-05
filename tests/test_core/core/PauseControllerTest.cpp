// Pause authority is a set of independent reasons. Simulation must stay frozen
// until the last reason clears, regardless of the order reasons are released.
#include <gtest/gtest.h>

#include "Engine/Core/PauseController.h"

using namespace Engine;

TEST(PauseControllerTest, SimulationStaysPausedUntilEveryReasonClears) {
    PauseController pause;
    EXPECT_FALSE(pause.IsPaused());

    pause.SetReason(PauseReason::Menu, true);
    pause.SetReason(PauseReason::Console, true);
    EXPECT_TRUE(pause.IsPaused());
    EXPECT_TRUE(pause.HasReason(PauseReason::Menu));
    EXPECT_TRUE(pause.HasReason(PauseReason::Console));

    pause.Clear(PauseReason::Menu);
    EXPECT_TRUE(pause.IsPaused());
    EXPECT_FALSE(pause.HasReason(PauseReason::Menu));
    EXPECT_TRUE(pause.HasReason(PauseReason::Console));

    pause.Clear(PauseReason::Console);
    EXPECT_FALSE(pause.IsPaused());
}

TEST(PauseControllerTest, TimeScaleReasonTracksAZeroScale) {
    PauseController pause;
    pause.SetReason(PauseReason::TimeScale, true);
    EXPECT_TRUE(pause.IsPaused());
    pause.SetReason(PauseReason::TimeScale, false);
    EXPECT_FALSE(pause.IsPaused());
}

TEST(PauseControllerTest, NoneReasonCannotPauseOrClearOtherReasons) {
    PauseController pause;
    pause.SetReason(PauseReason::Menu, true);
    pause.SetReason(PauseReason::None, true);
    EXPECT_TRUE(pause.HasReason(PauseReason::Menu));
    EXPECT_TRUE(pause.IsPaused());

    pause.Clear(PauseReason::None);
    EXPECT_TRUE(pause.HasReason(PauseReason::Menu));
    pause.ClearAll();
    EXPECT_FALSE(pause.IsPaused());
}
