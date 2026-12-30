#include "publisher.h"
#include <posix_board_if.h>
#include <zephyr/sys/printk.h>
int main(void)
{
    static const char message[] = "Hello from Crux";
    int result = mqtt_publisher_publish(message, sizeof(message) - 1);
    printk("MQTT publish=%d\n", result);
    posix_exit(result != 0);
    return 0;
}
