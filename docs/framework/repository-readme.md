# Framework

The framework is the optional layer of [Crux](https://github.com/wonny-labs/crux), a reusable embedded software platform, for building devices.

- **Framework:** common device services your application builds on: web management over HTTPS, serial command line, time synchronisation, health supervision.
- **Starter template:** the [application template](../../templates/product/README.md), the starting point of a product repository, copied once.

It is part of the Zephyr module `crux`.
It is for developers of device products.
It is not a finished product.
There is no release.
On a board, only boot log lines of the `base` image across resets are recorded ([Status and limits](#status-and-limits)).
To try it without a board, follow the [Quick start](#quick-start), which uses the [Tutorial](tutorial.md).

## What it provides

- **Startup:** one start function, `crux_framework_start()`, starts the services in a defined order, and a Kconfig switch leaves a service out.
- **Web management over HTTPS:** status and parameters, with a packaged web page.
- **Command line:** on serial, first-account setup, Crux [account commands](../cli-contract.md#account-commands), operator commands such as reboot, recovery and [factory reset](capabilities.md#factory-reset), with a Settings File selection the [network address commands](capabilities.md#network-address), and the [commands that a product's module adds](../../templates/product/README.md#add-a-command); also [SSH and SFTP](capabilities.md#ssh-and-sftp), on the Wolf profile in place of web management or, Experimental, beside Mbed TLS with web management ([ADR-0034](../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). As Experimental options, off by default, also the [update commands](capabilities.md#update-commands) for a signed image.
- **Time synchronisation:** sets the Crux Time clock over SNTP (Simple Network Time Protocol).
- **Health supervision:** watchdog, boot counter and safe mode.

[Services of the base image](capabilities.md) gives their policy, settings and limits, the build configurations and the code to read.

## Quick start

You do not need a board, and building the board image needs none either.
Supported: x86_64 Linux with Docker Engine, through the Dev Container;
[Set up without the Dev Container](native-setup.md) is the alternative on Ubuntu 24.04.

1. Clone the repository and open it in Crux's Dev Container, as [Getting started](getting-started.md#set-up-the-dev-container)
   describes.
2. The first start sets up the workspace, Zephyr and the Zephyr SDK by itself, which downloads several gibibytes (GiB).
   It is done when `scripts/bootstrap.sh status` prints `bootstrap: zephyr  ok`; any other state comes with the
   command that runs the step again.
3. Follow the [Tutorial](tutorial.md): the host tests, one run of the `native_sim` scenarios of the base image with Twister (Zephyr's test runner) and one build of the base image for the NXP RT1060 evaluation board (EVKB).

Look a failure up by its message in [troubleshooting](troubleshooting.md).

## Status and limits

- The GitHub Actions workflows in `.github/workflows` build the [build configurations](capabilities.md#build-configurations) `minimal` and `base` for the board, run the framework's `native_sim` scenarios and measure static size only, not stack use, heap use or timing. The results are the checks of each commit; this page claims none. The `Jenkinsfile` at the repository root has a stage for each framework job, and no run of them on a Jenkins server is recorded.
- The application interface is at the lowest stability tier.
- It is not evidence for any Crux security claim; that evidence is in Crux.

The [roadmap](roadmap.md) says what is built, what has run on a board and why each limit stands.

## Supported boards

| Board | Board target | Probe | Page |
|---|---|---|---|
| NXP RT1060-EVKB Rev B evaluation board (EVKB for short) | `mimxrt1060_evk@B/mimxrt1062/qspi` | SEGGER J-Link | [Board bring-up](board-bring-up.md) |

CI writes the same board target as `mimxrt1060_evk@B//qspi`, with the default SoC left out; Zephyr resolves both to the same target.
[Other boards](board-bring-up.md#other-boards) says what a second board needs.

## Build a product on Crux

A product is a firmware repository outside this one.
It imports `crux`, the one Zephyr module of this repository, and adds its own application.
Start it from the [application template](../../templates/product/README.md), a folder that a product team copies once.
[`tests/framework/product_integration/west.yml`](../../tests/framework/product_integration/west.yml) is the manifest of a fixture product that imports this repository in that way, and `run.sh` in the same folder builds and runs it on `native_sim`.
Read these Crux guides:

- [Choosing an API](../choosing-an-api.md)
- [Composition interfaces](../composition-interfaces.md)
- [Product Composition Guide](../product-composition.md), with its [application template](../../templates/product/README.md)
- [Component readiness](../component-readiness.md)

## Where to read next

| You want to | Read |
|---|---|
| Understand the source trees, the zones, the threads and how Crux is consumed | [Architecture](architecture.md), with the [glossary](glossary.md) |
| Know what is built and what has run on a board | [Roadmap](roadmap.md) |
| Start a product repository on the framework | [Application template](../../templates/product/README.md), with the [framework overview](design/framework.md) |
| Make a first change, from a branch to a pull request | [First change](first-change.md), then [CONTRIBUTING.md](../../CONTRIBUTING.md) and the [framework checks](contributing.md) |
| Add a capability | [Adding a capability](adding-a-capability.md) and [the composition zone](composition-zone.md) |
| Review a change | [Reviewing](reviewing.md) |
| Run an image on a board, with the authorisation that the board page requires | [Board bring-up](board-bring-up.md) |
| Find any other page by task | [Documentation map](README.md) |

## Contributing

Ask a question or report a problem as an issue at <https://github.com/wonny-labs/crux/issues>.
Changes come as pull requests, under the rules of [CONTRIBUTING.md](../../CONTRIBUTING.md); release notes per tag record what a release changes.

## Licence, support and ownership

- Licence: Apache-2.0. See [LICENSE](../../LICENSE).
- Ownership: the repository owner ([glossary](glossary.md#people-and-board-procedures)).
- Support and private security reports: [security.md](security.md).
- Releases: [release.md](release.md).
