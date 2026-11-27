#include <gtest/gtest.h>
#include "ViewportResourceRetirement.h"
using namespace editor_bridge;
TEST(ViewportResourceRetirement, WaitsForAllReferences) {
    ViewportResourceRetirementQueue queue;
    auto id = queue.Retire(7, 3, 1, 1, 1);
    EXPECT_FALSE(queue.IsEligible(id));
    queue.ReleaseCpu(id);
    queue.ReleaseGpu(id);
    EXPECT_FALSE(queue.IsEligible(id));
    queue.ReleaseReadback(id);
    EXPECT_TRUE(queue.IsEligible(id));
    auto released = queue.TakeEligible();
    ASSERT_EQ(released.size(), 1u);
    EXPECT_EQ(released[0], id);
    EXPECT_TRUE(queue.At(id).released);
}
TEST(ViewportResourceRetirement, TakeEligibleIsIdempotent) {
    ViewportResourceRetirementQueue queue;
    auto first = queue.Retire(1, 1, 0, 0, 0);
    auto second = queue.Retire(1, 2, 0, 0, 1);
    auto ids = queue.TakeEligible();
    ASSERT_EQ(ids.size(), 1u);
    EXPECT_EQ(ids[0], first);
    EXPECT_TRUE(queue.TakeEligible().empty());
    queue.ReleaseReadback(second);
    EXPECT_EQ(queue.TakeEligible().size(), 1u);
}