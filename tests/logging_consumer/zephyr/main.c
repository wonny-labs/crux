#include "consumer.h"
#include "runtime.h"
#include <crux/logging.h>
#include <crux/logging_zephyr.h>

/* The record that the linker script of a board has to place. */
CRUX_LOG_SOURCE_DEFINE(board_probe);

int main(void)
{
    if (logging_runtime_record(1, 0) != CRUX_OK)
        return 1;
    if (logging_cpp_record(2, -7) != CRUX_OK)
        return 2;
    if (logging_consumer_state(true) != CRUX_OK) {
        return 3;
    }
    if (crux_log_write(CRUX_LOG_INFO, "board_probe", "source") != CRUX_OK) {
        return 4;
    }
    /* These statuses acknowledge attempts, not completed UART transmission.
     * Native logging continues on its own worker; there is no public drain. */
    return 0;
}
