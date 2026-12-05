# Crux

**Crux** is a reusable embedded software platform for firmware products, such as controllers.
It provides portable C components and platform services with written contracts, and build tooling.
Portable code stays apart from environment-specific implementations, which the build selects for the target.
Zephyr and Linux are its two environments.

It is for application developers who compose a product on Crux, and for platform contributors who extend Crux itself.

Crux is in development, not production-qualified and has no release; [Component readiness](docs/component-readiness.md) gives the state of each component in each environment.

## What it provides

- **A clear rule for where code goes.** OS and hardware facilities, such as threads, queues and buses, use the operating system's own APIs, such as Zephyr's. Platform services use Crux. Product behaviour is plain C in the product's own domain ([Choosing an API](docs/choosing-an-api.md)).
- **Platform services with written contracts:** typed time and clocks, file storage, configuration, logging, system health and reset, and network status and sockets.
- **Secure remote management:** accounts, roles and sessions, security events, HTTPS web management, a command line over serial and SSH, and services for files, configuration, network settings, certificates and reboot.
- **Boot and update building blocks:** an MCUboot build composition and an image-state interface.
- **A product starting point:** a product template, board and driver guides, samples, and tests that run on Linux and on Zephyr `native_sim` without hardware.

The [architecture overview](docs/architecture.md) describes the public capabilities.

## Quick start

You need Git, Docker, VS Code with the Dev Containers extension, and 30 to 40 GiB of free disk. [Getting started](docs/getting-started.md) covers native Linux and Windows with WSL2.

1. Create a parent folder and clone the repository into it ([folder layout](docs/getting-started.md#2-folder-layout)).
2. Open the clone in VS Code and choose **Dev Containers: Reopen in Container**.
3. Wait for the automatic set-up to finish; you do not run it. It builds and tests Crux on Linux with the `host-debug` preset and installs the Zephyr workspace and SDK; the terminal prints `bootstrap: <step> ok` (`already done` on a rerun) for each step, or `FAILED` and the command that reruns it ([details](docs/getting-started.md#6-the-dev-container-sets-itself-up)).
4. After you take a new version or recreate the folder, run **Dev Containers: Rebuild Container** ([when to rebuild](docs/getting-started.md#open-and-rebuild-the-container)).

Next: choose a path.

## Choose a path

Both paths start in the same Dev Container: set it up on [the normal path](docs/getting-started.md#the-normal-path). Take one path, or both.

| | Zephyr path | Linux path |
| --- | --- | --- |
| What you build | Product firmware on Zephyr: samples on `native_sim` without hardware, then on your board | Crux and its samples with CMake on Linux. Today the Linux providers serve development and tests; a Linux product environment is not yet implemented |
| First success | [Run Hello Crux on `native_sim`](docs/tutorial.md#7-run-hello-crux-on-native_sim): no board is needed; the board is optional and comes later | [Run Hello Crux on Linux](docs/tutorial.md#2-run-hello-crux-on-linux) |
| Then | [Boards](docs/boards/README.md) and the [Zephyr build](docs/build.md#zephyr-build-and-module-integration) of the build guide | The [Linux build](docs/build.md#linux-host-build) and external CMake applications in the build guide |

The Zephyr path assumes Zephyr basics; the [Zephyr documentation](https://docs.zephyrproject.org/latest/) teaches them.
[Component readiness](docs/component-readiness.md) says which components each environment has.

## Where to read next

| You want to | Read |
| --- | --- |
| Run your first builds and samples | [Tutorial: your first build and sample](docs/tutorial.md) and [Samples](samples/README.md) |
| Find your way around the repository | [Repository layout](docs/architecture.md#repository-layout) |
| Understand the layers and ownership | [Architecture overview](docs/architecture.md) and [Choosing an API](docs/choosing-an-api.md) |
| Build Crux or consume it from another CMake project | [Build and Integration Guide](docs/build.md) |
| Start, version and release a product | [Product Composition Guide](docs/product-composition.md) and the [product template](templates/product/README.md) |
| Add a board or a driver | [Porting to a new board](docs/porting-to-a-new-board.md) and [Writing a product driver](docs/writing-a-product-driver.md) |
| Add remote management or secure boot | [Secure management in a product](docs/management-in-a-product.md) and the [boot overview](docs/boot-overview.md) |
| Use the optional framework | [Framework](docs/README.md#framework) |
| Run the tests before a pull request | [Test guide](tests/README.md) |
| Find what to read and what to skip for your role | [Documentation map](docs/README.md) |

## Contributing

Ask a question or report a gap as an [issue](https://github.com/wonny-labs/crux/issues). Read [CONTRIBUTING.md](CONTRIBUTING.md) for ownership, public interfaces and review rules, and [AGENTS.md](AGENTS.md) for the rules that AI agents follow in this repository.

## License

Crux is licensed under the Apache License, Version 2.0. See [LICENSE](LICENSE).
