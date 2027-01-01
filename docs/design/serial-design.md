# Serial design

For contributors and existing users of Serial: why it is a four-function Crux contract over private
native providers. The [Serial contract](../serial-contract.md) holds what it does. Serial is frozen
for new product code.

## Need

Serial gives a portable periodic scenario and a separate runtime-shaped C17/C++17 consumer a
bounded, binary UART byte stream. The representative workload is a small request and response with
short-I/O handling and an application-owned transaction deadline. It is a test consumer, not
evidence of a completed third-party port.

## Alternatives

| Approach | Assessment |
| --- | --- |
| Qualified POSIX `open/read/write`, `termios`, `poll` | Good Linux native implementation. The pinned Zephyr composition has no qualified matching UART termios/device-file interface. Adopting it publicly would require an additional TTY/VFS integration and new standard exceptions in the consumer policy. Do not equate native `tty_read/write` with POSIX support. |
| Four-function Crux Serial contract | **Selected.** Express logical binding, partial progress, finite waits and exclusive lifetime without public native types; use native TTY/UART facilities privately. |

The pinned Zephyr `subsys/console/tty.c` resets relative
waits during multi-chunk operations and writes a `~` marker when RX overflows;
that is unsuitable unchanged for a binary stream with one functional deadline.
Serial reuses native drivers, ring buffers and kernel waits, not those console policies.
It adds no generic OSAL, device registry, protocol/framing or logging framework.

## Sources

- [Zephyr UART model](https://docs.zephyrproject.org/latest/hardware/peripherals/uart.html)
  and [IRQ calling rules](https://docs.zephyrproject.org/latest/doxygen/html/group__uart__interrupt.html).
- [Linux termios documentation](https://man7.org/linux/man-pages/man3/termios.3type.html)
  explains noncanonical and timeout differences.
