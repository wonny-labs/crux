# Getting started

This page takes a developer of the framework to a working environment, on x86_64 Linux without a board.
The Dev Container is the route: Crux's Dev Container (`.devcontainer/`), the one development environment of this
repository. The framework adds no container, image or set-up script of its own. The [Tutorial](tutorial.md)
continues from here and builds the base image ([build configurations](glossary.md#framework-and-build-configurations)).

The words west, workspace, Twister, `native_sim`, pin and Dev Container are defined in the
[glossary](glossary.md).

## Prerequisites

An x86_64 Linux machine with Docker Engine. This is the supported route: the `framework-devcontainer.yml` workflow
builds the image and runs the framework's checks in it. The other prerequisites are Crux's: Git, VS Code with the Dev
Containers extension, free disk and network access, as Crux's [Getting started](../getting-started.md#prerequisites)
lists them. If your network's proxy re-signs TLS,
downloads in the image build or in the container fail with a certificate error such as
`curl: (60) SSL certificate problem: unable to get local issuer certificate`, or the same from pip, Git or west; the
root CA goes in `.devcontainer/certs/` as the [folder README](../../.devcontainer/certs/README.md) says.

CI is the reference: a local result does not replace the CI result that a pull request cites
([why](architecture.md#why-the-evidence-comes-from-ci)). See the
[setup checks record](history/setup-checks.md).

## Dev Container

### Set up the Dev Container

1. Set up the Dev Container with Crux's [Getting started](../getting-started.md): the clone, its
   [folder layout](../getting-started.md#2-folder-layout) and **Dev Containers: Reopen in Container**. The framework
   needs the `zephyr` step of the container's set-up, so leave `CRUX_BOOTSTRAP` at its default, `all`, or set it to
   `zephyr`.
2. In a terminal of the container, from the repository root, check the set-up:

   ```bash
   scripts/bootstrap.sh status
   ```

   It is ready when it prints this line among the others:

   ```text
   bootstrap: zephyr  ok
   ```

   Any other state comes with the command that runs the step again
   ([Crux's Getting started, section 6](../getting-started.md#6-the-dev-container-sets-itself-up)).

3. Follow the [Tutorial](tutorial.md). Its step 3 switches the west workspace to the framework's manifest once.

## Without the Dev Container

An alternative to the Dev Container, on Ubuntu 24.04 on x86_64: install the tools of the CI image on the host, with no
Docker.
CI and this route use Python 3.12, which Ubuntu 22.04 does not have.
[Set up without the Dev Container](native-setup.md) gives every
command, and the commands of the tests on that route. It is done when `west --version` answers in the virtual
environment:

```text
West version: v1.4.0
```

On macOS only part of this runs natively: the Python tooling tests, the boundary check, the SPDX check, the format
check (clang-format 18.1.8 from pip) and the host tests, in a Git clone. The Zephyr builds and the Twister runs need
Linux or the Dev Container.

## If you use a board

Nothing here needs a board. For the probe, the J-Link software, flash and debug on the RT1060-EVKB, follow
[Board bring-up](board-bring-up.md), which links the Crux board page and adds this repository's own image, tasks,
debug profiles and the network and console values of the base image. Its [Connect the probe](board-bring-up.md#2-connect-the-probe) step comes before
the first J-Link check.

## If something fails

Look the message up in [troubleshooting.md](troubleshooting.md). After a fix, run the same command again: the set-up
skips what is done.
