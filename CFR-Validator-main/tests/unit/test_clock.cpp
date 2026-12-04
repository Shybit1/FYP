#include <gtest/gtest.h>
#include "cfr_validator/clock.hpp"

using namespace cfr_validator;

TEST(Clock, TestClockInitial) {
    auto clock = make_test_clock(1000);
    EXPECT_EQ(clock->now_ms(), 1000);
}

TEST(Clock, TestClockAdvance) {
    auto clock = make_test_clock(1000);
    auto test_clock = std::dynamic_pointer_cast<TestClock>(clock);
    ASSERT_NE(test_clock, nullptr);
    
    test_clock->advance(500);
    EXPECT_EQ(clock->now_ms(), 1500);
}

TEST(Clock, TestClockSetTime) {
    auto clock = make_test_clock(1000);
    auto test_clock = std::dynamic_pointer_cast<TestClock>(clock);
    ASSERT_NE(test_clock, nullptr);
    
    test_clock->set_time(5000);
    EXPECT_EQ(clock->now_ms(), 5000);
}

TEST(Clock, ClockNowSeconds) {
    auto clock = make_test_clock(5000);
    EXPECT_EQ(clock->now_s(), 5);
}
