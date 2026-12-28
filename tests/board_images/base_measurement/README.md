# Base image measurement build

For a developer who measures the base image (`tests/framework/fixture/image`) on the RT1060-EVK Rev B: how to build
the measurement build and read its report. The report gives the time from kernel start until the framework has
started, the stack peak of every thread and the peak of each system heap, up to eight
(`CONFIG_SYS_HEAP_ARRAY_SIZE=8`): heaps beyond the eighth are left out without a message. The normal base image is
unchanged: the measurement is this Zephyr module and the fragment `measurement.conf`, which only the command below
adds.

Nothing here programs, resets or talks to the board. Programming the image and reading its UART is a board
operation and needs its own approval.

## Build

From the repository root, in the framework's west workspace (the same workspace as the base image's CI build):

```sh
west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/base-measurement \
  tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
  -DZEPHYR_EXTRA_MODULES="$PWD/tests/board_images/base_measurement" \
  "-DEXTRA_CONF_FILE=conf/base.conf;$PWD/tests/board_images/base_measurement/measurement.conf" \
  "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay"
```

The image is `build/base-measurement/zephyr/zephyr.bin`. It is larger and slower than the base image: the thread
analyzer adds run-time statistics to the scheduler, and the log buffer is 16 KiB. Use it for measurement only.

## Read the report

The report is on the log UART of the base image. It starts when `main()` returns, which the base image's `main()`
does right after the framework's start function returns, and repeats every 60 seconds
(`CONFIG_CRUX_BASE_MEASUREMENT_PERIOD_S`). Peaks only grow, so take the figures after the load you want to measure.

| Line | Meaning |
| --- | --- |
| `MEASURE-START main_ended_ms=<ms>` | Time to "framework started": milliseconds from kernel start until the report thread ran after `main()` returned (a ready cooperative thread, such as the system work queue, runs first). Printed once. The time from reset to kernel start (boot ROM, clocks) is not in it. `MEASURE-START unavailable error=<errno>` means the thread named `main` was not found |
| `MEASURE-REPORT begin uptime_ms=<ms>` | Start of one report |
| `Thread analyze:` and one line per thread | Zephyr's thread analyzer: per thread the unused and used stack bytes, the stack size and the CPU share; `ISR0` is the interrupt stack |
| `MEASURE-HEAP index=<n> size=<bytes> in_use=<bytes> peak=<bytes>` | One system heap (`sys_heap`): its usable size, the bytes allocated now and the most ever allocated. Tell the heaps apart by size: the kernel heap of `CONFIG_HEAP_MEM_POOL_SIZE` and the C library's `malloc` arena |
| `MEASURE-REPORT end` | End of one report |

The Mbed TLS heap (`CONFIG_MBEDTLS_HEAP_SIZE`) uses Mbed TLS's own allocator, not `sys_heap`, so the report does not
show it.
