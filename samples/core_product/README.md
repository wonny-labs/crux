# Core product

This sample is for a product team that builds on Crux Core without the framework. It shows a product shape: a plain C domain with one product-owned port, and a Zephyr shell that owns the threads. A product that uses the framework starts from the [application template](../../templates/product/README.md) instead. [Choose a starting point](../../templates/product/README.md#choose-a-starting-point) compares the two.

| Folder | Holds |
| --- | --- |
| `common/` | The domain, the product's own behaviour as plain C: `product_domain.c`, `product_domain.h` and the port header `product_port.h` |
| `zephyr/` | The shell: a Zephyr application that links `crux::time`, implements the port and is the only caller of the domain |

Build and run it on `native_sim` from the repository root:

```sh
west build -b native_sim/native/64 -d build/core_product samples/core_product/zephyr -t run
```

The log shows `core_product: ready`, then `core_product: filtered=<value> mK`. Stop the program with Ctrl+C. `west twister -T samples/core_product/zephyr -p native_sim/native/64` runs the same check. `scripts/test-product-template.sh` runs that check in CI and builds the sample for the board under test.

## Zones and the domain include check

The sample has two zones, after the three questions of [Choosing an API](../../docs/choosing-an-api.md).

| Zone | Where | May include | Owns |
| --- | --- | --- | --- |
| Domain | `common/` | ISO C headers, public `<crux/NAME.h>` headers of the contracts that are not frozen (Time, Logging, File and so on) and its own headers | The product's behaviour. No thread, no lock. Whatever else it needs from outside the domain, such as a sensor, comes through a port declared in `product_port.h` |
| Shell | `zephyr/src/` | Zephyr, public Crux headers and the domain's headers | Threads, queues, locks, the implementation of the port and the adapters that Crux services call |

Run the domain include check of the application template from the repository root after each change to the domain. It needs Python 3.9 or later and nothing else.

```sh
python3 templates/product/check_domain_includes.py samples/core_product/common
```

It fails on the frozen Crux headers, every `<zephyr/...>` header and the composition interfaces `<crux/NAME_zephyr.h>` and `<crux/NAME_linux.h>` in the domain, and on includes it cannot read; the script's header comment has the full rules. `<crux/file_reliance_edge_zephyr.h>`, which names the Reliance Edge file system type for a mount, is one of these composition interfaces: include it only in the platform composition, the code that also mounts the file system, and never in the domain.

The check is lexical and lists only these names. Other native headers (SoC, CMSIS, vendor HAL, POSIX under `CONFIG_POSIX_API`) are caught only by a Host build of the domain, because they do not exist there. The Linux Host build of this repository compiles `common/product_domain.c` as a portable consumer for that reason. A lexical check cannot see an include path that CMake adds, and the sample adds none, so review still matters. In a product repository, `check_domain_includes.py --product .` checks the domain and the adapters together; the [application template](../../templates/product/README.md#check-the-whole-product-repository) describes it.

## Shared-state example

`zephyr/src/main.c` shows how product state is shared with threads that Crux services start. A command handler runs on the thread of its console or SSH session, a web handler on the Zephyr HTTP server thread, the reboot busy check on the reboot worker, and a status read on the caller's thread.

1. One owner thread, `product_owner_entry`, is the only code that calls the domain.
2. A status read, `product_status_read`, loads a snapshot that the owner stores in a C11 atomic after each step. It takes no lock and never calls the domain.
3. A command, `product_command_set_limit`, posts a message to the owner's `k_msgq` without waiting. The owner applies it between two steps. The queue is four messages deep: a command that arrives when it is full is refused with `-ENOMSG` and is not applied, so the handler reports "busy" to its caller and does not wait.
4. A lock would live in the shell. This example needs none, because the snapshot is one value.

`main()` stands in for the callbacks of a service, so the example needs no extra Crux component. A real handler calls the same adapter and does nothing more. It is an example, not a framework: replace the stand-in port with a driver, and replace the one command with the product's own.
