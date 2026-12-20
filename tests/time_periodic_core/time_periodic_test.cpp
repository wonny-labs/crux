#include "crux_time_host_test.h"
#include "crux_time_test.h"
#include "periodic.h"
#include <crux/time_authority.h>
#include <gtest/gtest.h>
#include <limits>

static crux_status_t set_manual(crux_realtime_t value)
{
    return crux_realtime_set(&value, CRUX_REALTIME_SOURCE_MANUAL, false);
}

class TimePeriodicTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        crux_time_test_reset();
        crux_time_host_test_reset();
    }
};

TEST_F(TimePeriodicTest, InitialisationFailureIsObservableAndRetryCanRecover)
{
    crux_time_host_test_fail_next_init();
    ASSERT_EQ(crux_realtime_init(), CRUX_ERR_IO);
    auto reading = periodic_observe(0);
    EXPECT_EQ(reading.status, CRUX_ERR_NOT_READY);
    EXPECT_EQ(reading.utc_seconds, 0);
    ASSERT_EQ(crux_realtime_init(), CRUX_OK);
    EXPECT_EQ(periodic_observe(1).status, CRUX_ERR_NO_DATA);
}

TEST_F(TimePeriodicTest, UnsetValidReadFailureAndRecoveryKeepCycleIdentity)
{
    ASSERT_EQ(crux_realtime_init(), CRUX_OK);
    EXPECT_EQ(periodic_observe(0).status, CRUX_ERR_NO_DATA);
    ASSERT_EQ(set_manual(crux_realtime_t{INT64_C(1792238400), 0}), CRUX_OK);
    auto reading = periodic_observe(1);
    EXPECT_EQ(reading.utc_seconds, INT64_C(1792238400));
    EXPECT_EQ(reading.status, CRUX_OK);
    crux_time_host_test_next_read_status(CRUX_ERR_IO);
    reading = periodic_observe(2);
    EXPECT_EQ(reading.cycle, 2U);
    EXPECT_EQ(reading.status, CRUX_ERR_IO);
    EXPECT_EQ(reading.utc_seconds, 0);
    EXPECT_EQ(periodic_observe(3).status, CRUX_OK);
}

TEST_F(TimePeriodicTest, UtcStepDoesNotChangeMonotonicSchedule)
{
    ASSERT_EQ(crux_realtime_init(), CRUX_OK);
    ASSERT_EQ(set_manual(crux_realtime_t{INT64_C(1792238400), 0}), CRUX_OK);
    periodic_schedule_t schedule = {100, 100, 99};
    ASSERT_EQ(periodic_schedule_advance(&schedule, 125), CRUX_OK);
    EXPECT_EQ(schedule.deadline_ms, 200);
    ASSERT_EQ(set_manual(crux_realtime_t{INT64_C(1792234800), 0}), CRUX_OK);
    EXPECT_EQ(periodic_observe(6).utc_seconds, INT64_C(1792234800));
    schedule.deadline_ms = 100;
    ASSERT_EQ(periodic_schedule_advance(&schedule, 125), CRUX_OK);
    EXPECT_EQ(schedule.deadline_ms, 200);
}

TEST(TimePeriodicSchedule, OverrunSkipsElapsedPhasesWithoutCatchUpBurst)
{
    periodic_schedule_t schedule = {100, 100, 0};
    ASSERT_EQ(periodic_schedule_advance(&schedule, 350), CRUX_OK);
    EXPECT_EQ(schedule.deadline_ms, 400);
    EXPECT_EQ(schedule.skipped, 2U);
    ASSERT_EQ(periodic_schedule_advance(&schedule, 400), CRUX_OK);
    EXPECT_EQ(schedule.deadline_ms, 500);
    EXPECT_EQ(schedule.skipped, 0U);
}

TEST(TimePeriodicSchedule, InvalidAndOverflowInputsDoNotProduceADeadline)
{
    periodic_schedule_t schedule = {100, 10, 88};
    EXPECT_EQ(periodic_schedule_advance(&schedule, 99), CRUX_ERR_INVALID_ARGUMENT);
    schedule.period_ms = 0;
    EXPECT_EQ(periodic_schedule_advance(&schedule, 100), CRUX_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(periodic_schedule_advance(nullptr, 100), CRUX_ERR_INVALID_ARGUMENT);
    schedule.period_ms = 10;
    EXPECT_EQ(periodic_schedule_advance(&schedule, std::numeric_limits<int64_t>::max()),
              CRUX_ERR_OUT_OF_RANGE);
    EXPECT_EQ(schedule.deadline_ms, 100);
    EXPECT_EQ(schedule.skipped, 88U);
}
