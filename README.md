# Crux

**Crux** is a reusable embedded software platform for firmware products, such as controllers.
It provides portable C components and platform services with written contracts, and the tooling to build them.
Portable code stays apart from environment-specific implementations, which the build selects for the target.
Zephyr and Linux are its two environments.

It is for application developers who compose a product on Crux, and for platform contributors who extend Crux itself.

Crux is in development, not production-qualified and has no release; [Component readiness](docs/component-readiness.md) gives the state of each component in each environment.

## Features

- **Platform services with written contracts:** typed time and clocks, file storage, configuration, logging, system health and reset, and network status and sockets.
- **Remote management with access control:** accounts, roles and sessions, security events, HTTPS web management, a command line over serial and SSH, and services for files, configuration, network settings, certificates and reboot.
- **Boot and update building blocks:** an MCUboot build composition and an image-state interface.
- **A product starting point:** an application template, samples, and board and driver guides.
- **Development without hardware:** tests and samples run on Linux and on Zephyr's simulated board, `native_sim`.

For threads, queues, devices and buses, a product uses the operating system's own APIs, such as Zephyr's ([Choosing an API](docs/choosing-an-api.md)).

## Quick start

Crux is developed in a Dev Container, on Linux or on Windows with WSL2.

1. Check the [prerequisites](docs/getting-started.md#prerequisites).
2. Follow [the normal path](docs/getting-started.md#the-normal-path) of Getting started, including its warning about the container's USB access.
   If a proxy on your network re-signs TLS, add your organisation's root CA ([`.devcontainer/certs/`](.devcontainer/certs/README.md)) before you open the Dev Container.
3. Choose a path below and run your first sample.

## Choose a path

Take one path, or both; they share the Dev Container.

| | Zephyr path | Linux path |
| --- | --- | --- |
| What you build | Product firmware: samples on `native_sim` first, then on your board | Crux and its samples with CMake, for development and tests. A Linux product environment is not yet implemented |
| First success | [Run Hello Crux on `native_sim`](docs/tutorial.md#7-run-hello-crux-on-native_sim), without a board | [Run Hello Crux on Linux](docs/tutorial.md#2-run-hello-crux-on-linux) |
| Then | [Boards](docs/boards/README.md) and the [Zephyr build](docs/build.md#zephyr-build-and-module-integration) | The [Linux build](docs/build.md#linux-host-build) |
| You should know | Zephyr basics, from the [Zephyr documentation](https://docs.zephyrproject.org/latest/) | C and CMake |

## Documentation

The [documentation map](docs/README.md) lists every page by role and task. The most used ones:

| You want to | Read |
| --- | --- |
| Run your first builds and samples | [Tutorial](docs/tutorial.md) and [Samples](samples/README.md) |
| Understand the layers and find your way around the repository | [Architecture overview](docs/architecture.md) |
| Build Crux, or consume it from another CMake project | [Build and Integration Guide](docs/build.md) |
| Start a product with the optional [framework](docs/README.md#framework) | [Application template](templates/product/README.md) |
| Start a product on Crux Core, without the framework | [Core product sample](samples/core_product/README.md) |
| Maintain, version and release a product | [Product Composition Guide](docs/product-composition.md) |
| Add a board or a driver | [Porting to a new board](docs/porting-to-a-new-board.md) and [Writing a product driver](docs/writing-a-product-driver.md) |
| Add remote management or secure boot | [Secure management in a product](docs/management-in-a-product.md) and the [boot overview](docs/boot-overview.md) |
| Run the tests before a pull request | [Test guide](tests/README.md) |

## Contributing

Ask a question or report a gap as an [issue](https://github.com/wonny-labs/crux/issues). Read [CONTRIBUTING.md](CONTRIBUTING.md) for ownership, public interfaces and review rules, and [AGENTS.md](AGENTS.md) for the rules that AI agents follow in this repository.

## License

Crux is licensed under the Apache License, Version 2.0. See [LICENSE](LICENSE).
