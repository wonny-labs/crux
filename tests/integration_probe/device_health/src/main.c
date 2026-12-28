#include "device_input.h"
#include "fault_gpio.h"
#include "periodic_health.h"

#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/ztest.h>

BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_ALIAS(sw0), okay) == !CT_EXPECT_MISSING,
             "GPIO fixture does not match the requested scenario");
BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_NODELABEL(probe_fault_gpio), okay) == CT_EXPECT_READ_ERROR,
             "Read-error fixture does not match the requested scenario");

ZTEST(integration_probe, test_device_contract)
{
    int value = 42;
    zassert_equal(probe_device_read(NULL), -EINVAL);
#if DT_NODE_HAS_STATUS(DT_ALIAS(sw0), okay)
#if DT_NODE_HAS_STATUS(DT_NODELABEL(probe_fault_gpio), okay)
    probe_test_gpio_fail_read(false);
#endif
    zassert_equal(probe_device_init(), 0);
    zassert_equal(probe_device_read(&value), 0);
    zassert_true(value == 0 || value == 1);
#else
    zassert_equal(probe_device_init(), -ENODEV);
    zassert_equal(probe_device_read(&value), -ENODEV);
    zassert_equal(value, 42, "failed read modified caller output");
#endif
}

ZTEST(integration_probe, test_active_low_transitions_or_unavailable)
{
    int value = 42;
#if DT_NODE_HAS_STATUS(DT_ALIAS(sw0), okay)
#if DT_NODE_HAS_STATUS(DT_NODELABEL(probe_fault_gpio), okay)
    probe_test_gpio_fail_read(false);
#else
    const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
#endif
    zassert_equal(probe_device_init(), 0);
    for (int i = 0; i < 20; ++i) {
        int raw = i % 2;
#if DT_NODE_HAS_STATUS(DT_NODELABEL(probe_fault_gpio), okay)
        probe_test_gpio_value(raw);
#else
        zassert_equal(gpio_emul_input_set_dt(&button, raw), 0);
#endif
        zassert_equal(probe_device_read(&value), 0);
        zassert_equal(value, 1 - raw, "active-low conversion is wrong");
    }
#else
    zassert_equal(probe_device_init(), -ENODEV);
    zassert_equal(probe_device_read(&value), -ENODEV);
    zassert_equal(value, 42);
#endif
}

#if DT_NODE_HAS_STATUS(DT_NODELABEL(probe_fault_gpio), okay)
ZTEST(integration_probe, test_native_read_error_preserves_output_then_recovers)
{
    int value = 42;
    zassert_equal(probe_device_init(), 0);
    probe_test_gpio_fail_read(true);
    zassert_equal(probe_device_read(&value), -EIO);
    zassert_equal(value, 42, "underlying driver error corrupted caller output");
    probe_test_gpio_fail_read(false);
    probe_test_gpio_value(0);
    zassert_equal(probe_device_read(&value), 0);
    zassert_equal(value, 1);
}
#endif

ZTEST(integration_probe, test_progress_stall_delayed_observer_and_recovery)
{
    periodic_health_t health;
    zassert_true(periodic_health_init(&health, 500));
    zassert_false(periodic_health_observe(&health, 0, (periodic_progress_t){-1, 0, false}));
    zassert_true(periodic_health_observe(&health, 100, (periodic_progress_t){100, 1, true}));
    zassert_false(periodic_health_observe(&health, 601, (periodic_progress_t){100, 1, true}));
    zassert_false(periodic_health_observe(&health, 2000, (periodic_progress_t){200, 2, true}));
    zassert_false(periodic_health_observe(&health, 2100, (periodic_progress_t){2100, 3, false}));
    zassert_false(periodic_health_observe(&health, 2200, (periodic_progress_t){2100, 3, true}));
    zassert_true(periodic_health_observe(&health, 2300, (periodic_progress_t){2300, 4, true}));
}

ZTEST(integration_probe, test_required_service_failure_is_not_ready)
{
    zassert_equal(periodic_readiness(true, false, true, true), PERIODIC_NOT_READY);
    zassert_equal(periodic_readiness(true, true, false, true), PERIODIC_NOT_READY);
    zassert_equal(periodic_readiness(true, true, true, false), PERIODIC_DEGRADED);
    zassert_equal(periodic_readiness(true, true, true, true), PERIODIC_READY);
}

ZTEST_SUITE(integration_probe, NULL, NULL, NULL, NULL, NULL);
