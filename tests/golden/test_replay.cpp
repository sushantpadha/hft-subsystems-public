#include <gtest/gtest.h>

// TODO(group5): Implement the ScenarioRunner deterministic replay harness and
// wire it into the test below.
// The test must exist with this exact name; it may GTEST_SKIP() until the
// harness is in place.

// Two runs of the same scenario with the same random seed must produce
// byte-identical event logs.
TEST(Golden, SameSeedProducesSameEvents) {
    GTEST_SKIP() << "TODO(group5): implement ScenarioRunner deterministic replay and "
                    "assert run1_log == run2_log for a fixed seed";
}
