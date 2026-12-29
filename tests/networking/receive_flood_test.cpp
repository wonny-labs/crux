/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>
extern "C" {
#include "receive_flood.h"
}
#include <cstdint>

namespace
{
constexpr uint32_t limit = 1000;

/* What an interface receives before the next sample. */
struct Received {
    uint32_t frames;
    uint32_t dropped = 0;
    uint32_t elapsed_ms = 1000;
};

/* An interface that receives at a given rate, sampled as the port does. */
class ReceiveFlood : public ::testing::Test
{
  protected:
    receive_flood_t state{};
    receive_count_t count{};
    uint64_t now = 5000;
    unsigned started = 0;
    unsigned ended = 0;

    receive_flood_event_t sample()
    {
        const auto event = crux_netif_receive_flood_update(&state, now, count, limit);
        started += event == RECEIVE_FLOOD_STARTED;
        ended += event == RECEIVE_FLOOD_ENDED;
        return event;
    }
    receive_flood_event_t step(Received received)
    {
        now += received.elapsed_ms;
        count.frames += received.frames;
        count.dropped += received.dropped;
        return sample();
    }
    void seconds(unsigned number, Received each)
    {
        for (unsigned second = 0; second < number; ++second) {
            step(each);
        }
    }
    void SetUp() override
    {
        sample();
    }
};

TEST_F(ReceiveFlood, FirstSampleIsOnlyAStart)
{
    receive_flood_t fresh{};
    EXPECT_EQ(crux_netif_receive_flood_update(&fresh, 1, {4000000000u, 7}, limit),
              RECEIVE_FLOOD_NONE);
    EXPECT_FALSE(fresh.active);
}

TEST_F(ReceiveFlood, NormalTrafficIsNoFlood)
{
    seconds(600, {limit - 1});
    EXPECT_EQ(started, 0u);
    EXPECT_EQ(state.floods, 0u);
}

TEST_F(ReceiveFlood, StartsAtTheLimitAndReportsOnce)
{
    EXPECT_EQ(step({limit}), RECEIVE_FLOOD_STARTED);
    EXPECT_EQ(state.rate, limit);
    seconds(3600, {limit});
    EXPECT_EQ(started, 1u);
    EXPECT_EQ(ended, 0u);
    EXPECT_TRUE(state.active);
}

TEST_F(ReceiveFlood, RateBetweenHalfAndTheLimitKeepsAFlood)
{
    step({limit});
    seconds(60, {limit / 2});
    EXPECT_TRUE(state.active);
    EXPECT_EQ(ended, 0u);
}

TEST_F(ReceiveFlood, RateJustBelowHalfTheLimitEndsAFlood)
{
    step({limit});
    seconds(9, {limit / 2 - 1});
    EXPECT_TRUE(state.active);
    EXPECT_EQ(step({limit / 2 - 1}), RECEIVE_FLOOD_ENDED);
    EXPECT_EQ(state.duration_ms, 1000u);
    EXPECT_EQ(state.frames, limit);
}

TEST_F(ReceiveFlood, EndsAfterTheQuietTimeAndLeavesItOut)
{
    for (int second = 0; second < 5; ++second) {
        step({2000, 300});
    }
    seconds(9, {100});
    EXPECT_EQ(ended, 0u);
    EXPECT_EQ(step({100}), RECEIVE_FLOOD_ENDED);
    EXPECT_FALSE(state.active);
    EXPECT_EQ(state.duration_ms, 5000u);
    EXPECT_EQ(state.frames, 10000u);
    EXPECT_EQ(state.dropped, 1500u);
    EXPECT_EQ(state.total_ms, 5000u);
}

TEST_F(ReceiveFlood, ShortPausesJoinFloods)
{
    for (int burst = 0; burst < 20; ++burst) {
        step({5000});
        seconds(9, {10});
    }
    seconds(1, {10});
    EXPECT_EQ(started, 1u);
    EXPECT_EQ(ended, 1u);
    EXPECT_EQ(state.floods, 1u);
    EXPECT_EQ(state.duration_ms, 191000u);
    EXPECT_EQ(state.frames, 20u * 5000u + 19u * 90u);
}

TEST_F(ReceiveFlood, CountsFloodsAndTheirTime)
{
    for (int flood = 0; flood < 3; ++flood) {
        seconds(2, {5000});
        seconds(10, {0});
    }
    EXPECT_EQ(started, 3u);
    EXPECT_EQ(ended, 3u);
    EXPECT_EQ(state.floods, 3u);
    EXPECT_EQ(state.duration_ms, 2000u);
    EXPECT_EQ(state.frames, 10000u);
    EXPECT_EQ(state.total_ms, 6000u);
}

/* A flood that takes the processor delays the sample itself. */
TEST_F(ReceiveFlood, LateSampleUsesTheTimeThatPassed)
{
    EXPECT_EQ(step({9999, 0, 10000}), RECEIVE_FLOOD_NONE);
    EXPECT_EQ(step({100000, 0, 10000}), RECEIVE_FLOOD_STARTED);
    EXPECT_EQ(state.rate, 10000u);
    EXPECT_EQ(step({0, 0, 10000}), RECEIVE_FLOOD_ENDED);
    EXPECT_EQ(state.duration_ms, 10000u);
}

TEST_F(ReceiveFlood, SecondSampleAtTheSameTimeLosesNoFrame)
{
    EXPECT_EQ(step({limit, 0, 0}), RECEIVE_FLOOD_NONE);
    EXPECT_EQ(step({0}), RECEIVE_FLOOD_STARTED);
}

TEST_F(ReceiveFlood, CounterWrapIsCounted)
{
    count = {UINT32_MAX - 99, UINT32_MAX};
    state.last = count;
    EXPECT_EQ(step({2000, 5}), RECEIVE_FLOOD_STARTED);
    EXPECT_EQ(state.frames, 2000u);
    EXPECT_EQ(state.dropped, 5u);
}

TEST_F(ReceiveFlood, CounterResetIsNoFlood)
{
    seconds(5, {900});
    count = {0, 0};
    now += 1000;
    EXPECT_EQ(sample(), RECEIVE_FLOOD_NONE);
    EXPECT_EQ(step({900}), RECEIVE_FLOOD_NONE);
    EXPECT_EQ(step({limit}), RECEIVE_FLOOD_STARTED);
}

TEST_F(ReceiveFlood, FullLineRateForADayDoesNotOverflow)
{
    /* 148,810 frames per second: 100 Mbit/s with the smallest frames. */
    seconds(86400, {148810});
    EXPECT_EQ(started, 1u);
    EXPECT_EQ(state.frames, 86400ull * 148810ull);
}
} // namespace
