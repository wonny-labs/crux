#include "publisher.h"
#include <cmdline.h>
#include <posix_board_if.h>
#include <posix_native_task.h>
#include <stdint.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

/* Larger than what the host's socket buffers hold, so that sending it has to wait for the broker.
 */
static uint8_t large_message[32 * 1024 * 1024];
static uint32_t payload_size; /* UINT32_MAX when the option is not given */

static void add_options(void)
{
    static struct args_struct_t options[] = {
        {.option = "payload-size",
         .name = "bytes",
         .type = 'u',
         .dest = (void *)&payload_size,
         .descript = "Publish this many zero bytes in place of the text"},
        ARG_TABLE_ENDMARKER,
    };
    native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 10);

int main(void)
{
    static const char message[] = "Hello from Crux";
    int result =
        payload_size == UINT32_MAX
            ? mqtt_publisher_publish(message, sizeof(message) - 1)
            : mqtt_publisher_publish(large_message, MIN(payload_size, sizeof(large_message)));
    printk("MQTT publish=%d\n", result);
    posix_exit(result != 0);
    return 0;
}
