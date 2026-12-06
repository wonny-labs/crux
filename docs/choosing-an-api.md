# Choosing an API for product code

This page tells an application developer where each kind of product code goes. It adds no public interface. [ADR-0002](decisions/0002-platform-direction-zephyr-execution-crux-services.md) decides the rule and the shared-state pattern below; the [platform direction review](research/platform-direction-review.md) holds the reasoning and the alternatives. The application template carries the domain include check and the shared-state example. The three layers that the rule builds on are in [Three layers for a product](architecture.md#three-layers-for-a-product-adr-0001).

## The rule: three questions

Ask them in order for each piece of code.

1. **Is it an OS or hardware facility?** Threads, priorities, locks, queues, timers, interrupts, devices, buses, pins, network stack set-up. Use the **environment's own facility** directly, in the product's environment code: adapters, composition and the execution shell. [Common needs](#common-needs-in-each-environment) names the facility in Zephyr and in Linux.
2. **Is it a platform service that Crux provides?** Management over web, command line, SSH and SFTP; accounts; configuration with validation; file storage with Crux's rules; time authority and calendar; health and watchdog; log records. Use **Crux**, from any zone, with its provider bound in composition.
3. **Is it the product's own behaviour?** Control laws, state machines, protocol logic, limits and alarms. Write **plain C in the domain**, behind ports that the product owns. The domain may call Crux public contracts and service APIs (for example Time, Logging, File, Configuration, System, the Sockets profile and the management services), never Zephyr or Linux interfaces. It owns no thread: the product's execution shell calls it. It is tested on Linux with fakes of its ports.

Product code meant to run on both Zephyr and Linux may use a POSIX subset; that is the product's choice and not a Crux API. On Zephyr it needs a C library for Zephyr's POSIX layer that the Crux workspace does not have today ([Thread and Sync contract](thread-sync.md#design-decisions-and-alternatives)). The rule above still holds: environment calls stay in adapters and the domain stays plain C, with the POSIX subset taking the place of Question 1's Zephyr calls.

## Common needs in each environment

Each environment documents its own facility; this table only names it. On Linux, Crux's providers serve development and tests today; a Linux product environment is not yet implemented.

| Need | Zephyr | Linux | Crux contract |
| --- | --- | --- | --- |
| Threads | `k_thread`: [Threads](https://docs.zephyrproject.org/latest/kernel/services/threads/index.html) | POSIX threads: [pthreads(7)](https://man7.org/linux/man-pages/man7/pthreads.7.html) | None for new product code ([Thread and Sync contract](thread-sync.md#freeze-for-new-product-code)) |
| Locks | `k_mutex`: [Mutexes](https://docs.zephyrproject.org/latest/kernel/services/synchronization/mutexes.html) | `pthread_mutex_t`: [pthread_mutex_lock(3p)](https://man7.org/linux/man-pages/man3/pthread_mutex_lock.3p.html) | None for new product code ([Thread and Sync contract](thread-sync.md#freeze-for-new-product-code)) |
| Message queues | `k_msgq`: [Message Queues](https://docs.zephyrproject.org/latest/kernel/services/data_passing/message_queues.html) | POSIX message queues: [mq_overview(7)](https://man7.org/linux/man-pages/man7/mq_overview.7.html) | None ([messaging contract](messaging-contract.md)) |
| Timers | `k_timer`: [Timers](https://docs.zephyrproject.org/latest/kernel/services/timing/timers.html) | `timerfd`: [timerfd_create(2)](https://man7.org/linux/man-pages/man2/timerfd_create.2.html) | None for timers; Time for monotonic timestamps and deadlines ([Time contract](time-contract.md#typed-monotonic-observation-and-deadlines)) |
| Networking | [BSD Sockets](https://docs.zephyrproject.org/latest/services/connectivity/networking/api/sockets.html) | [socket(7)](https://man7.org/linux/man-pages/man7/socket.7.html) | The Sockets profile and `<crux/netif.h>` ([networking contract](networking-contract.md)) |
| Serial ports | [UART](https://docs.zephyrproject.org/latest/hardware/peripherals/uart.html) | [termios(3)](https://man7.org/linux/man-pages/man3/termios.3.html) | None for new product code ([serial contract](serial-contract.md)) |

## Examples

| Case | Question 1: Zephyr | Question 2: Crux | Question 3: domain |
| --- | --- | --- | --- |
| Cyclic task timers of a ported real-time runtime | One `k_thread` per timer at mapped priorities; `k_sem` or `k_timer` for a wakeable wait; recursive `k_mutex` | Monotonic timestamps, Logging, File for retained data, System watchdog | The runtime's scheduling logic, above its port layer |
| A controller workload | Producer, consumer and queue as `k_thread` and `k_msgq` | Logging; File for its configuration record | The workload stays plain C with tests on Linux. |
| A temperature sensor | A Zephyr driver or `i2c_dt_spec` code behind a product port such as `temperature_read(&millikelvin)`; an emulator on `native_sim` | The status service for a remote reading; Configuration or File for limits | Filtering, limits and hysteresis, tested with a fake of the port |
| An SSH service | The product's priority map places Crux's SSH listener and workers with `CONFIG_CRUX_SSH_LISTENER_PRIORITY` and `CONFIG_CRUX_SSH_WORKER_PRIORITY` ([Priority map of Crux threads](thread-sync.md#priority-map-of-crux-threads)) | The `CONFIG_CRUX_SSH`, `CONFIG_CRUX_SSH_CLI` and `CONFIG_CRUX_SSH_SFTP` options; Access; the credential store | Which commands exist and who may run them |

## Frozen for new product code: Thread, Sync and Serial

Do not use `<crux/thread.h>`, `<crux/sync.h>` or `<crux/serial.h>` in new product code: they are frozen, as the [Thread and Sync contract](thread-sync.md#freeze-for-new-product-code) and the [serial contract](serial-contract.md) explain. Use the environment's facilities in [Common needs](#common-needs-in-each-environment) instead. Two checks find the headers in a product:

- **A script:** `templates/product/check_domain_includes.py` rejects these three headers and the removed `<crux/queue.h>`, every `<zephyr/...>` header and the Crux composition interfaces in a product's domain, and the template's tests run it. With `--product ROOT` it also rejects those four headers in every source file of a product repository, adapters included, and `--exclude PATH` lists legacy files that have not moved yet. See [the template README](../templates/product/README.md#check-the-whole-product-repository).
- **The compiler, if the product asks:** define `CRUX_WARN_FROZEN_HEADERS` for the product's own targets and each of the six frozen headers (these three and the GPIO, I2C and SPI headers below) emits a `#warning` that names it and points here. The default is off, so no existing build changes, including a `-Werror` build. The targets that Crux's own CMake creates define `CRUX_INTERNAL_BUILD` as a private directory definition, so the warning stays silent in them and the definition reaches no consumer. Crux sources that a composition compiles into the product's own target, such as the service sources that a Zephyr image adds to `app`, are not covered and do warn, so define the macro only for targets that compile no Crux source, or accept the warnings there. A product that adds `-Werror` turns the warning into an error, and GCC with `-Wpedantic` in C17 mode adds its own note that `#warning` is an extension.

A product that runs neither check is not stopped. The [Thread and Sync contract](thread-sync.md#freeze-for-new-product-code) lists who is exempt.

## Frozen, then removed: GPIO, I2C and SPI

`<crux/gpio.h>`, `<crux/i2c.h>` and `<crux/spi.h>` are Experimental and are to be removed; the [GPIO](gpio-contract.md), [I2C](i2c-contract.md) and [SPI](spi-contract.md) contracts give the plan, and [component readiness](component-readiness.md) records the status. They carry the same opt-in warning as the three headers above. New product code, including bus I/O, uses `gpio_dt_spec`, `i2c_dt_spec` and `spi_dt_spec` in an adapter (Question 1).

## Coexistence in one image

When Zephyr code and Crux run together:

1. **One priority map per product, declared once.** It lists the product's own real-time threads, Zephyr's own threads (network, logging, work queues, the HTTP server under the web adapter), Crux's service workers, and SSH's native threads. Crux workers sit below real-time threads unless the product decides otherwise. Each Crux thread has its own priority setting, listed with its default in [Priority map of Crux threads](thread-sync.md#priority-map-of-crux-threads).
2. **The product sets Crux's resource budgets:** thread and mutex pools, and one stack size for every worker. Product callbacks that run on a Crux worker use those stacks. The options are in [Build selection and provider limits](thread-sync.md#build-selection-and-provider-limits).
3. **One lock kind per piece of state.** Do not guard the same state with both a Crux lock and a Zephyr lock. Do not hold a lock across a Crux call that can call back into code that takes it.
4. **No unbounded scheduler or interrupt lock in Crux.** Any such section must state a bound measured on the target. Rule 4 is a target: no review has checked the existing scheduler and interrupt locks in Crux against it.
5. **Real-time code calls only Crux APIs that take no lock,** such as the monotonic clock read. Realtime Time, File, System and Serial take global locks.

## State shared with Crux service callbacks

Crux services call product code on other threads: a command handler on the thread of its console or SSH session, a web handler on the single Zephyr HTTP server thread, the reboot busy check on the reboot worker (a Crux thread), and a status read on the caller's thread, which need not be a Crux thread and may run concurrently. The domain owns no lock, so use this pattern:

1. **One owner.** Each piece of domain state has one owning thread in the execution shell. Domain functions run only there.
2. **Reads by snapshot.** The owner publishes a snapshot after each step, with C11 atomics (`<stdatomic.h>`) for single values, or a double buffer whose swap an adapter protects with its own `k_mutex`. Status reads, on the caller's thread, and the reboot busy check, on the reboot worker, read the snapshot only.
3. **Writes by message.** Command and web handlers post a request to the owner's `k_msgq` through an adapter. The owner applies it between steps. A handler that needs a result waits for a reply with a timeout.
4. **Locks live in adapters.** The domain's tests on Linux stay single-threaded and deterministic.

The Core product sample shows the pattern in `samples/core_product/zephyr/src/main.c`: one owner thread, a status read by a C11 atomic, and a command by a `k_msgq` message. See its [README](../samples/core_product/README.md#shared-state-example).

## See also

- [Architecture overview](architecture.md), with the three layers and the capability inventory
- [Native-free consumer policy](native-interface-policy.md)
- [Component readiness](component-readiness.md)
- The optional [framework](framework/README.md), which starts the Crux services and hosts one application through `<crux/app.h>` ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md))
- [Thread and Sync contract](thread-sync.md), [serial contract](serial-contract.md) and [messaging contract](messaging-contract.md)
- [GPIO](gpio-contract.md), [I2C](i2c-contract.md) and [SPI](spi-contract.md) contracts
- [Glossary](glossary.md), for terms and decision codes
