# Maintain the Dev Container

This guide is for a developer whose Dev Container already works.
It rebuilds the container, fetches the full Git history of the west projects, sets up a second workspace from the local cache, and uses or publishes a prebuilt image.
For the first set-up, follow [Getting started](getting-started.md).

## Rebuild the container

Run these commands from the VS Code Command Palette:

| When | Command |
| --- | --- |
| VS Code asks to rebuild the container | Choose **Rebuild** in the message |
| You took a new version of Crux, or deleted and recreated the folder | **Dev Containers: Rebuild Container**. It reuses Docker's cached image steps whose inputs did not change |
| A cached image step holds a download that has to be repeated, such as a failed J-Link download | **Dev Containers: Rebuild Container Without Cache**. It builds every image step again, downloads included |

After a rebuild, the set-up skips each finished step whose results are still there: the tools and the SDK in the cache volume, the west workspace in the parent folder, and the Linux build folder in the clone.
Deleting the folder keeps the container and the cache volume, so after you recreate it only the steps whose results were in the folder run again.

The result: `scripts/bootstrap.sh status` shows `ok` for every step, as in [Getting started](getting-started.md#the-normal-path).

## Fetch the full history of the west projects

The first `west update` fetches only the pinned commit of each project (`git fetch --depth=1`).
Builds, `west crux-pins` and later `west update` runs work in such a shallow workspace.
The set-up also fetches Zephyr's release tag of the pin, because Zephyr's build version and its SBOM read the version from `git describe`.

For `git log` or `git bisect` across the history of the projects, fetch the full history once, from `/workspace/crux`:

~~~sh
CRUX_WEST_FULL_HISTORY=1 scripts/bootstrap-zephyr.sh
~~~

It completes every shallow project of the workspace, and later updates keep the full history.
If a project in the workspace already has its full history, an update never makes it shallow.
The download is large: GitHub reports about 1.4 GB for `zephyr` and `hal_nxp` alone.

## Set up a second workspace from the local cache

A second workspace on the same computer copies the west projects from a local cache instead of downloading them again.
You do nothing for it:

- The `zephyr` set-up step keeps the pinned commit of each west project, with its tags, in `/opt/crux-cache/west-cache`.
  This folder is in the cache volume `crux-host-cache`, which every Crux Dev Container on the computer mounts and which a rebuild keeps.
- In a new workspace, `west update` clones each project from that cache (`west update --path-cache`; `west update --help` describes the caches), then points its remote to GitHub again.
  Only a pin that the cache does not hold is fetched from GitHub.

To fill the cache from a workspace that was set up before the cache existed, run this once from `/workspace/crux`.
It fetches no west project that the workspace already has:

~~~sh
scripts/bootstrap-zephyr.sh
~~~

Limits and settings:

- The cache holds one pin per project, the one of the workspace that ran the step last, at depth 1.
  Delete the folder to free its space; the next set-up fills it again.
- The set-up replaces only cache entries that it made.
  It never replaces another folder at an entry's path, such as a workspace checkout; it prints a warning instead.
- To use another folder in the container, set `CRUX_WEST_CACHE` in the shell that starts VS Code.
  It must be an absolute path.

## Use a prebuilt image

Optional.
When your organisation publishes the Dev Container image to its registry, your build takes the image steps from there instead of building them.
Without it, the container builds on your computer.

**Use only a registry that your organisation controls**, because the reused steps come from it.

In the shell that starts VS Code, before you build or rebuild the container:

~~~sh
docker login registry.example.com                       # your organisation's registry
export CRUX_DEVCONTAINER_IMAGE=registry.example.com/team/crux-dev:main
~~~

If the build stops at the registry, unset `CRUX_DEVCONTAINER_IMAGE` and build again.

`devcontainer.json` passes the image as `build.cacheFrom`, so the build still runs from the Dockerfile of your clone:

- Docker reuses the steps of the published image up to the first step whose inputs differ.
  That step and every later one build on your computer, so a published image that is older than your clone only saves less time.
- The J-Link step always runs on your computer, because the published image holds no SEGGER software.
- If your `.devcontainer/certs/` differs from the publisher's, the steps from the organisation CA step on can run on your computer as well.

## Publish a prebuilt image

You need Docker with BuildKit and a registry account that may push.
The registry, its address and its accounts are your organisation's; the repository holds none of them.

Run `docker login`, then, from the clone at the revision to publish:

~~~sh
CRUX_DEVCONTAINER_IMAGE=registry.example.com/team/crux-dev:main scripts/devcontainer-image.sh publish
~~~

It builds the `dev` stage for `linux/amd64` without the layer cache, so the image gets the current Ubuntu packages.
It stores the build cache data in the image (`BUILDKIT_INLINE_CACHE=1`) and pushes it.
`scripts/devcontainer-image.sh build` builds the same image without the push and with the layer cache.

Rules for the image:

- **It must not carry SEGGER software.**
  The script builds with `CRUX_JLINK=0` and stops if `.devcontainer/jlink/` holds any file other than those the repository keeps there, such as a J-Link package, even one staged or committed with `git add -f`.
- An organisation CA in `.devcontainer/certs/` is installed in the image.
- Publish again after a change under `.devcontainer/` reaches the branch your team uses, and at least once a month for security updates.
