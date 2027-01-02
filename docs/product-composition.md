# Product Composition Guide

This page is the reference for a product on Crux: who owns what, the checks, the version forms, the pin bot's scripts, the firmware identity and the SBOM.
It describes adopted practice; the vendor ref names are an owner decision recorded in [Vendor branch](third-party-code.md#vendor-branch).

Limits that apply to the whole page:

- The routes on the how-to pages are provisional until the first products have tried them.
- No Crux release tag exists: the first tag waits for that trial.
- The [release bundle](product-release.md#release-bundle) has a provisional schema and checker in this repository; they are not frozen, and no product release has used them.
- The baseline gate warns by default until consumers reach the baseline.
- [Limits](#limits) lists what was run.

The tasks have their own how-to pages:

- [Managing a product's dependencies](product-dependencies.md): compose the west workspace, keep the Crux pin current, and take upgrades and security fixes.
- [Modifying third-party code in a product](third-party-code.md): choose a route for a change to code that the product does not own.
- [Releasing a product](product-release.md): freeze, build, record and assemble a release.

To start a product, use the [application template](../templates/product/README.md), a small directory you copy to start a product repository. For other ways to consume Crux, see the [Build and Integration Guide](build.md).

A product composes the Crux services itself, as this guide and its how-to pages describe, or uses the optional [framework](framework/README.md), which starts them in a fixed order, supervises their health and hosts one application ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md), M5).

## Who owns what

Dependencies run one way: product to Crux to Zephyr. Crux knows nothing about any product.

| Concern | Crux provides | The product owns |
| --- | --- | --- |
| Composition | An importable [`west.yml`](../west.yml): the Zephyr pin, the module allowlist and optional groups | Its own `west.yml`: the Crux revision, extra modules and overrides |
| Environment | The [Dev Container](../.devcontainer/devcontainer.json) definition at the Crux revision that the product pins. A product may build on it, for local builds and CI. The definition can change with any Crux revision. An optional [prebuilt image](getting-started.md#prebuilt-dev-container-image): `scripts/devcontainer-image.sh` publishes it to a registry that the organisation runs, and the definition uses it as a build cache. Crux publishes no image itself | Its local builds and CI, on Crux's definition or its own |
| Documentation | [Getting started](getting-started.md), the integration guide ([Build and Integration Guide](build.md)), capability status ([Component readiness](component-readiness.md)), board requirements ([Porting Crux to a new board](porting-to-a-new-board.md) and [Boards](boards/README.md)) and the verified Zephyr baseline ([Zephyr baseline gate](#zephyr-baseline-gate)). Zephyr usage is linked, not repeated. The public headers are the API reference. No generated API or Kconfig site | Its own product documentation |
| Scripts | `scripts/` holds Crux's own checks. The exceptions are the scripts that the product guides name for products, such as those in [Checks](#checks), [Pin bot](#pin-bot) and [SBOM](#sbom). No developer command-line tool beyond `west crux-pins` | Its own scripts |
| Code | Public `crux::` usage targets and `<crux/...>` headers | Application code, Kconfig, Devicetree and board choices |
| Checks | `west crux-pins`, the Zephyr baseline gate and `scripts/record-build-provenance.py` | Running them in its own CI and keeping the results |
| Third-party changes | Only what Crux itself needs | The route it takes and the pin in its manifest. The organisation, not a product, owns each fork and vendor repository, its tags, its `-acmeN` counter and its carried-changes list |
| Versions | Its own tags, once they exist | The product version and its security counter. Rollback protection is not enabled. The update agent's experimental security counter check (gate G8, off by default) refuses an image whose counter is below the stored minimum ([update agent contract](update-agent-contract.md#security-counter-check-g8)) |
| Release | A provisional [bundle schema and checker](release-bundle-checker.md), not frozen, and the template's [signed build](product-release.md#signed-release-with-sysbuild-and-mcuboot) with sysbuild and MCUboot. No generic product assembler, no signing key and no SBOM reduction tool | The release branch, the lock file, signing and what goes outward. A public product repository publishes hashes only, see [Release bundle](product-release.md#release-bundle) |
| Commercial modules | Nothing. Crux's manifest names only public modules | Their names, URLs and licences, in product or organisation manifests |
| Vulnerability handling | For the framework: a private reporting channel, response targets and coordinated disclosure in its [security policy](framework/security.md). For the rest of Crux, that page is the only recorded way to report a vulnerability ([documentation map](README.md#security-releases-and-cra-work)); whether its response targets apply is open. For Crux's pinned dependencies: the [dependency review procedure](dependency-review.md). For the framework base image: known-vulnerability matching, nightly and report only, and OpenVEX triage in the [release dry run](framework/release.md#triage-of-known-vulnerabilities) | Vulnerability handling for the whole product, Crux included: its named owner decides on each advisory and the product issues the fix ([Upgrades and security fixes](product-dependencies.md#upgrades-and-security-fixes)) |
| Support period | None. Crux promises no support period, and no Crux release exists yet ([security policy](framework/security.md#support)) | Its own support period, and the security support of everything it ships for that whole period. The product team maintains the Crux revision pinned in its own west manifest |
| SBOM | The steps and limits in [SBOM](#sbom): `west spdx` in both SPDX forms, the structural check `scripts/check-spdx-output.py`, and CI that writes and checks the SBOM of the Core product sample. For the framework base image, `scripts/framework/release/check_sbom.py` lists each package that lacks a name, version, supplier, identifier or relationship; it runs in the `framework-base` job and does not fail it yet (check `base-sbom` in `scripts/ci/checks.toml`) | The SBOM of each product image at each release, its reduction and private-string scan before it goes outward, and keeping it |

**Environment, documentation and scripts (owner decision of 1 December 2026).** The three rows record that decision, including what each excludes for now. They make no further commitment. A later owner decision added to the environment row an optional prebuilt image that the organisation publishes.

| Point | Label | Source |
| --- | --- | --- |
| A product builds on Crux's Dev Container definition at its pinned revision | Project-specific | Zephyr v4.4.0 has no `.devcontainer`, and its Getting Started Guide (`doc/develop/getting_started/index.rst`) installs the tools on the host and does not mention containers; both read in the local checkout. The Dev Container specification was not read |
| Prebuild the Dev Container image and push it to a registry | Standard | Dev Containers, [Prebuilding](https://containers.dev/guide/prebuild) |
| Use the prebuilt image as `build.cacheFrom`, not as `image`, so the Dockerfile stays the definition and an unset reference gives the local build | Documented but optional | [devcontainer.json reference](https://containers.dev/implementors/json_reference/) (`build.cacheFrom`, `${localEnv:...}` in any property). The prebuild guide shows only `image`, which would need the reference in the repository and leave no local build. The Dev Containers CLI skips an empty string value (`buildAndExtendImage` in `src/spec-node/singleContainer.ts` of devcontainers/cli, read on its main branch) |
| Cache data inside the image (`BUILDKIT_INLINE_CACHE=1`) | Documented but optional | Docker, [Inline cache](https://docs.docker.com/build/cache/backends/inline/); a plain reference in `--cache-from` is a registry source ([docker buildx build](https://docs.docker.com/reference/cli/docker/buildx/build/)) |
| The published image is built with `CRUX_JLINK=0` and refuses a J-Link package in the build folder | Project-specific | Automated image builds never download SEGGER software ([CI and automated image builds](board-jlink-usbipd.md#ci-and-automated-image-builds)) |
| No generated reference site or developer command-line tool yet | Not verified | None read |
| Zephyr usage is linked, not repeated | Project-specific | [One home per fact](documentation-guidelines.md#3-one-home-per-fact) |
| The public headers are the API reference | Project-specific | [CONTRIBUTING.md](../CONTRIBUTING.md) asks for Doxygen-compatible comments on public declarations and does not require a generated reference website |

**Cyber Resilience Act.** Regulation (EU) 2024/2847, the Cyber Resilience Act, is named in full in the [eMMC boot path](boot-emmc-boot-path.md#labels-and-cra-mapping), which records that its text was read in the Official Journal; this page did not read it again. In the repository's reading, which [framework specification section 6.6](framework/design/framework-spec.md#66-organisational-duties) takes from unofficial text and which is not verified here, the duties of the Regulation fall on the manufacturer, the organisation that places the end product on the market, and that section lists who holds each duty, including the support period and vulnerability reporting. That specification documents the framework as a component that products integrate, and says that its own obligations need legal confirmation (D18); no role is recorded for the rest of Crux. Nothing in these rows claims conformity with the Regulation or that Annex I is met.

## Structure

The optional organisation manifest is a shared layer. Add it only when two or more products share a composition.

Where boards and drivers live, and how products share them through this layer, is in [Shared boards and drivers across products](shared-hardware-modules.md). How vendor kits with several maintained lines fit across repositories, how a build proves which delivery it compiled and what a release records about each kit is in [Vendor kits across repositories](vendor-kits.md), a recommended convention that is not adopted.

```mermaid
flowchart TB
    P["Product repository: product-x<br/>west.yml, app/, locks/"]
    O["Organisation manifest (optional)<br/>Only when two or more products share a composition"]
    C["crux<br/>Zephyr pin, module allowlist, optional groups"]
    Z["Zephyr<br/>Module revisions in its own west.yml"]
    M["Allowlisted public modules"]
    V["Product-only modules, and the organisation's forks and vendor repositories<br/>vendor-runtime on git.example"]
    P -->|"import: true, recommended"| C
    P -.->|"import: true, instead of Crux directly"| O
    O -.->|"import: true"| C
    C -->|"import with name-allowlist"| Z
    Z --> M
    P -->|"plain project entry"| V
    O -.->|"plain project entry"| V
```

## Checks

West itself does not reject a mismatched Zephyr. It accepts a manifest that picks another release without a warning. Two Crux checks make that visible.

### `west crux-pins`

This compares the workspace with the contract: the `west.yml` of the Crux repository that holds the command, plus the `west.yml` of Zephyr at the revision Crux pins. It reads Crux at the pinned revision when Crux is a project, under any name, and from the working tree when Crux is the manifest repository. A lock passed with `--mf` is never the contract.

It compares commits resolved by git, so a tag and its commit are equal. The workspace side is each project's `HEAD`, which must be what `west update` fetched (`manifest-rev`). Inactive projects are not reported.

| Output | Meaning | Exit |
| --- | --- | --- |
| `CONTRACT name sha` | The Crux project: where the contract came from. `(working tree)` follows when Crux is the manifest repository | 0 |
| `OK name sha` | Same commit as the contract | 0 |
| `OVERRIDE name sha (contract sha): reason` | Differs, with a declared `crux-override` reason | 0 |
| `PRODUCT name sha` | Not part of the contract | 0 |
| `MISMATCH name sha (contract sha)` | Differs, with no declared reason | Non-zero |
| `MISMATCH name sha: why` | The checkout is not what the manifest pins: `HEAD` left `manifest-rev`, or a SHA or tag in the manifest is not what west fetched. Run `west update`. No `crux-override` excuses this | Non-zero |

A contract revision that cannot be resolved is an error, never `OK`, and `crux-override` does not excuse it. So a fork must contain the commit that Crux pins.

Crux's own `west.yml` pins every project by full commit SHA, with any tag only in a comment, because `scripts/bootstrap-zephyr.sh` runs `west update --narrow`, which fetches no tags, and a tag in the contract would then not resolve with `git rev-parse`.

A branch revision is checked through `manifest-rev` alone, because west keeps no ref for it and a local branch of that name proves nothing. So a manifest edited to name another branch, with no `west update` after it, is not detected. The command uses no network, so it cannot see an upstream branch that moved after the last `west update`. A tag not yet fetched is treated the same way.

Matching is by project name, so a module replaced under a new name reports `PRODUCT`. `OK` describes `HEAD` only, so a change applied to the checkout without a commit still reports `OK`; the build record refuses that checkout.

Declare a difference in the product manifest:

```yaml
userdata:
  crux-override: "fix for acme issue 123, drop when upstream has it"
```

### Zephyr baseline gate

The Crux Zephyr module compares the release numbers of the Zephyr in use with the release Crux was verified on, currently 4.5.0. A difference, or a version it cannot read, gives a CMake warning and the build continues. Crux evidence does not apply to that build. A fork with an `EXTRAVERSION` suffix stays quiet, because its release numbers are unchanged.

`-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON` turns the warning into an error that stops the build.

The gate runs while `CONFIG_CRUX_MODULE` is on, so an application that sets it to `n` turns the gate off with the module.

## Versions

| What | Form | Example | Notes |
| --- | --- | --- | --- |
| Crux | `v0.y.z`, SemVer | None | No tag exists |
| Fork | `v<upstream>-<org><n>` | `v4.4.2-acme3` | The upstream release, then a counter the organisation owns |
| Vendor delivery | `upstream/<delivery>` | `upstream/1.0.0` | The delivery as received, on its line's upstream branch |
| Released working-branch commit | `work/<delivery>-<org><n>` | `work/1.0.1-acme1` | A durable ref on the released SHA of a working branch |
| Product | `major.minor.patch+build` | `1.2.3+45` | Fits MCUboot's 8, 8, 16 and 32-bit fields |
| Security counter | A separate integer | `7` | Not derived from the version. Rollback protection is not enabled. The update agent's experimental security counter check (gate G8, off by default) compares it with the stored minimum ([update agent contract](update-agent-contract.md#security-counter-check-g8)) |

The field widths limit the product version to major and minor up to 255, patch up to 65535 and build up to 4294967295. MCUboot is only an example. A product with another boot loader records its own image identity.

`v0.y.z` promises a recorded pin set, a stated Zephyr baseline and listed breaking changes. It makes no compatibility promise before `v1`. A Zephyr baseline move or a change to a pinned module is listed in the release notes and raises `y`, except a move within the module's own patch line, which a `z` release may carry.
The version source, the bump rules and the release triggers are in [ADR-0008](decisions/0008-versioning-and-release-rules.md). The table of pinned revisions in the release notes is generated from `west.yml`, never written by hand: see the [compatibility table](compatibility-table.md), a provisional generator.

## Pin bot

The steps that use these scripts are in [Keeping the Crux pin current](product-dependencies.md#keeping-the-crux-pin-current). This section is the reference of the scripts and of the conditions on the CI system.

### Command

Run `crux-pin-bot.py` from the product repository in a west workspace that holds Crux. It needs Python 3, Git and PyYAML, which west installs.

Run the scripts from the Crux checkout at the revision the product pins, as `west update` leaves it, never from Crux `main`. Crux `main` is read only as data, through `git ls-remote` and a fetch for the log. A new version of the scripts then reaches a product only through a reviewed pin move, and a Crux commit never gets the product's write token unreviewed. A product whose Crux pin predates the scripts moves its pin once by hand. Give the token access to the one product repository only, to write contents and pull requests. Use the command in one job only when the hook runs nothing from the new Crux. A hook that runs `west update`, a build or tests belongs in a job without the token, and the token stage must be a separate one, see [Keeping the token from the build](#keeping-the-token-from-the-build).

```sh
cd product-x
python3 ../crux/scripts/crux-pin-bot.py --host github
```

It runs the two scripts below and exits `0` when the pull request is open and current, when the pin is already current, and when a person's commit kept the bot branch from being refreshed, with a warning. Anything else is an error. It takes `--manifest`, `--project`, `--to`, `--remote-url` and `--no-hook` of `update-crux-pin.py`, the options of `open-pin-pr.py` except `--message-file`, with `--allow-path` defaulting to the manifest, `--crux-branch` for the Crux branch to follow, and `--append-body FILE`, which may repeat, to add product evidence such as image hashes to the pull request text but not the commit. It runs the updater and the hook without the token's variable and without the `--user-env` variable, and only `open-pin-pr.py` gets them. It reads `open-pin-pr.py` before the hook runs and runs that copy, because a hook that runs `west update` moves the Crux checkout, the scripts included. It records the SHA-256 of `.git/config` before the hook and passes it as `--git-config-sha256`. After a person's commit on the bot branch the command also exits `0`, with a warning, because it must not overwrite that commit. A bot pull request that stays open and is not refreshed then needs a person's look.

| Variable | Use |
| --- | --- |
| `CRUX_PIN_TOKEN` | The token, for both hosts. Another name with `--token-env NAME` |

- **GitHub.** A GitHub App token or fine-grained token with contents and pull request write access, passed to `gh` as `GH_TOKEN`. Without one, `gh` uses its own login. A pull request pushed and opened with the default `GITHUB_TOKEN` starts no other workflow, so its checks would not run.
- **Bitbucket Cloud.** A repository or workspace access token with the `pullrequest:write` scope, sent as a Bearer token. With `--user-env NAME`, it is sent with the user name or e-mail address in that variable as Basic authentication instead.

The push goes to the `url` of the remote `origin`, never to its `pushurl`, or to `--push-url`, with the job's own Git credentials, which must be allowed to push the bot branch: an SSH key in the agent, or the header that the checkout stored in `.git/config`. A CI checkout that keeps the credential outside `.git/config`, or rewrites the remote, needs `--push-url` with the product's own URL, as a Jenkins checkout over HTTPS does. Git credential helpers are not used. The commit uses the repository's Git identity, or `Crux pin bot` when none is set.

### Scripts

`update-crux-pin.py` resolves the target to a full SHA, rewrites only the `revision:` value of the Crux project and drops that line's comment, which described the old revision. Exit status `0` means the pin moved, `3` that it is already current. Anything else is an error.

| Option | Default | Use |
| --- | --- | --- |
| `--manifest PATH` | `west.yml` | The product manifest |
| `--project NAME` | `crux`, or the old name `crux-pilot` | The Crux project |
| `--to REV` | Head of `--branch` | A full SHA, branch or tag. A short SHA is refused. A full SHA is taken as given |
| `--branch NAME` | `main` | The Crux branch to follow, resolved with `git ls-remote` |
| `--remote-url URL` | The manifest's URL | A mirror |
| `--summary FILE` | None | Write a commit message: a title, a blank line, the Crux log |
| `--checkout PATH` | Found from `.west` | The Crux checkout passed to the hook |
| `--log-limit N` | 100 | The most commits to list |
| `--no-hook` | Off | Skip the hook |
| `--dry-run` | Off | Leave the manifest alone and run no hook. `--summary` is still written |
| `--token-env NAME`, `--user-env NAME` | `CRUX_PIN_TOKEN`, none | Variables kept from Git and the hook |

If the product has an executable `scripts/crux-pin-hook`, it runs after the move, from the product root, so the product can update files that quote the pin, such as tests or documents. It never gets the token's variable. Its exit status `0` means success. Any other status fails the run with status `1` and leaves the manifest updated, so the bot opens no pull request.

| Variable | Value |
| --- | --- |
| `CRUX_PIN_OLD`, `CRUX_PIN_NEW` | The old revision and the new SHA |
| `CRUX_PIN_PROJECT` | The Crux project's name |
| `CRUX_PIN_MANIFEST` | The manifest's absolute path |
| `CRUX_PIN_CHECKOUT` | The Crux checkout, still at the old revision, or empty when none was found |

`open-pin-pr.py` commits the working tree's changes on top of `HEAD`, with a `Pin-Bot: open-pin-pr` trailer. Every changed or untracked file must lie under `--allow-path`, or it commits nothing and fails with the list. Repository hooks do not run in either script, and their Git processes do not get the token's variable. `open-pin-pr.py` also turns off `core.fsmonitor` and credential helpers for every Git call, and pushes to an explicit URL. With `--git-config-sha256`, it refuses to push when `.git/config`, followed by `config.worktree` when there is one, has a SHA-256 other than that value, which is what `sha256sum .git/config` prints for a plain clone. A token that the checkout stored in `.git/config` stays there for the push. It pushes the commit to the bot branch with `--force-with-lease`, and creates or updates the pull request. When the branch already holds the same change, it pushes nothing and leaves the open pull request's text alone, so evidence added to it stays. It never merges, never prints the token and never pushes another branch. Exit status `0` means the pull request is open and current, `3` that the working tree has no change, `4` that the bot branch holds a commit without the trailer. Anything else is an error.

| Option | Default | Use |
| --- | --- | --- |
| `--host` | Required | `github`, through `gh`, or `bitbucket-cloud`, through the REST API 2.0 |
| `--message-file FILE` | Required | The title line, a blank line and the pull request text. Keep it outside the repository |
| `--base NAME` | `main` | The target branch |
| `--branch NAME` | `bot/crux-pin` | The bot branch. `main`, `master`, `release*` and the base are refused |
| `--remote NAME` | `origin` | The remote whose `url` is pushed to. Its `pushurl` is ignored |
| `--push-url URL` | The remote's `url` | Push to this URL instead |
| `--git-config-sha256 HEX` | None | Refuse to push unless `.git/config` still has this SHA-256, recorded before the hook or a build ran |
| `--repo NAME` | Inferred by `gh` | `OWNER/REPO`, or `WORKSPACE/REPOSITORY`, required for Bitbucket |
| `--token-env NAME` | `CRUX_PIN_TOKEN` | The token's variable |
| `--user-env NAME` | None | Basic authentication for Bitbucket, see above |
| `--api-url URL` | `https://api.bitbucket.org/2.0` | The Bitbucket API root, `https` only |
| `--append-body FILE` | None | Add the file to the pull request text, not the commit. May repeat |
| `--allow-path PATH` | `west.yml` | A file or directory, from the repository root, that the commit may change, such as one the hook updates. May repeat |

### Keeping the token from the build

The hook and everything a job runs after it run as the same user as the bot. Without the token's variable in their environment, they can still read it from a parent process (`/proc/<pid>/environ`), and they can write what later steps trust: the scripts of the Crux checkout, `.git/config` entries such as `pushurl` and `core.fsmonitor`, `git replace` refs, staged files, and the manifest and pull request text. A process that a build leaves running in the same container can read the token too. `open-pin-pr.py` turns off what it can and refuses a changed `.git/config`, but only a separate stage in its own container keeps the token from the build.

Run the token stage with `crux-pin-stage.py`, in its own, freshly started container, and let it take nothing from the build's workspace:

1. **Update, without the token.** Resolve the target, move the pin with `update-crux-pin.py --to TARGET`, run the hook, then build and test. This stage's only outputs are the target SHA and pass or fail. Do not hand its files, its manifest or its summary to the next stage.
2. **Propose, with the token, in a fresh container.** `crux-pin-stage.py prepare` clones the product and Crux itself into an empty directory. It proposes nothing when the product's `main` has moved since the build. It refuses a target that is not on Crux `main` and a target that does not contain the pinned revision, so a build cannot choose an older commit. It takes `update-crux-pin.py` and `open-pin-pr.py` from Crux at the revision the clean manifest pins, never from the new revision, writes the manifest and the pull request text with them, and refuses to run from a copy of itself that differs from the pinned one. `crux-pin-stage.py propose` then runs only `open-pin-pr.py`, as `python3 -I -S`, with `PATH=/usr/bin:/bin` and a small environment, with Git ignoring the system and user configuration and ssh ignoring `~/.ssh/config`, and with `--push-url` set to the product URL it cloned. The wrapper takes the stage script from Crux at the pinned revision, and `prepare` checks that it did.

Because the stage clones everything itself, a build cannot change the commit's contents, the pull request text or the scripts. A product whose Crux pin predates `crux-pin-stage.py` moves its pin once by hand first.

| Option | Use |
| --- | --- |
| `prepare --workdir DIR` | An empty or missing directory that is not part of a workspace |
| `--product-remote URL`, `--crux-remote URL` | The URLs to clone. The product URL is also what is pushed to |
| `--product-commit SHA` | The product commit the build used. Another head on the product's `main` ends with status `3` |
| `--target SHA` | The full Crux SHA the build verified |
| `--crux-branch NAME` | The Crux branch the target must be on (default `main`) |
| `--manifest PATH`, `--project NAME` | As for `update-crux-pin.py` |
| `propose --workdir DIR` | The directory `prepare` filled. Takes `--host`, `--repo`, `--api-url`, `--base`, `--branch`, `--token-env`, `--user-env`, `--allow-path` and `--append-body` as for `open-pin-pr.py`, and `--path` for the `PATH` of the push (default `/usr/bin:/bin`) |

`prepare` exits `0` when it is ready, `3` when there is nothing to propose and `1` on an error. `propose` exits `0`, also when a person's commit kept the bot branch from being refreshed, and `1` on an error.

Conditions on the CI system:

- Every stage that runs code has its own container, removed when the stage ends. No stage gets the container runtime's socket, host process or IPC namespaces, extra privileges or volumes from another container. `/tmp` is local to the container.
- The image has Git 2.32 or later, `python3` in `/usr/bin`, and PyYAML that `python3 -I` can import. `/usr/bin:/bin` must hold `git`, `python3` and, for ssh remotes, `ssh`.
- The token stage's container has the hosts' keys in `~/.ssh/known_hosts` or `/etc/ssh/ssh_known_hosts`, because the scripts run ssh with `-F /dev/null` and so read no `ssh_config`. It can clone both remotes and push `bot/crux-pin` to the product remote, with an ssh agent or another credential that does not live in a configuration file. The token's scope is the pull requests of the one product repository and the push to the bot branch.
- The container runtime passes the token to the process without putting its value on the host's command line. Check this, or mount the host's `/proc` with `hidepid=2`.

The stage keeps the token from a build and from the new Crux. It does not protect against the CI system itself, or someone who can change the pipeline, reading the token. `crux-pin-bot.py` in one job suits a hook that only edits files.

## Identity

`firmware_identity` in `provenance.json` is for comparing builds across workspaces. This section is the definition of `crux-firmware-identity-v2`, and `scripts/firmware_identity.py` is its one implementation: `scripts/record-build-provenance.py`, the framework's budget and release scripts and the framework image build use it. Every record names the definition next to the value, in `provenance.json` in its `algorithm` field. The digest that the script prints is the SHA-256 of the record below, as JSON with sorted keys and the separators `,` and `:`:

- `algorithm`: `crux-firmware-identity-v2`;
- `target`: the build target, such as `mimxrt1060_evk@B//qspi`;
- `image_sha256`: the SHA-256 of `zephyr.bin`;
- `configuration_sha256`: the SHA-256 of the mapped configuration, made from `.config` in two steps:
  1. Remove blank lines and comment lines, but keep the `# CONFIG_X is not set` lines, because they carry meaning. End every kept line with a line feed.
  2. In the whole result, replace every `"<workspace>/` with `"WEST_TOPDIR/`, then every `"<workspace>"` with `"WEST_TOPDIR"`. This applies after any double quote, also an escaped quote inside a value. The workspace path stays everywhere else.

`<workspace>` is the west `topdir` that `west build` writes into `build_info.yml` in the build directory, without trailing `/` characters. If nothing is left of it, nothing is replaced. The script refuses a build without a `topdir`, and a build whose `topdir` is not the resolved workspace of the captured inputs: name a workspace that is reached through a symbolic link by its real path. No record holds the path.

`tests/build/test_firmware_identity.py` checks the module against fixed vectors.

**Why v2.** Since Zephyr v4.5.0, the Mbed TLS module sets the promptless Kconfig strings `TF_PSA_CRYPTO_MODULE_DIR` and `TF_PSA_CRYPTO_DISPATCH_DIR` to absolute paths in the workspace, and a configuration file cannot change them. `crux-firmware-identity-v1` hashed step 1 only, so the same firmware built in two workspaces got two identities. v2 replaces only the workspace prefix, so another module path or a path outside the workspace still gives another identity: a fault shows as "different", never as "same". Building every time in one fixed path was rejected, because it hides path faults and binds every setup to one layout. Removing the two symbols before hashing was rejected, because it is a deny list that misses the next path symbol.

**Compare only values of one definition.** The name is inside the hashed record, so a v1 and a v2 value of the same build always differ. Values recorded before v2, such as those under `docs/evidence/`, are v1 and stay as recorded. A v1 record's `configuration_sha256` equals the v2 field only if its configuration holds no quoted workspace path. This was checked for two records only: the C8 bench image build (`tests/build/test_firmware_identity.py`) and the S2 test fixture (`tests/build/test_m5_s2_image.py`). Their `image_sha256` and `configuration_sha256` compare field by field with a v2 record. Do not assume it for other records, whatever their Zephyr release.

| Point | Label | Source |
| --- | --- | --- |
| Build outputs should not depend on the build path; a fixed build path is a work-around | Standard | Reproducible Builds, [Build path](https://reproducible-builds.org/docs/build-path/) |
| Rewrite a path prefix to a fixed token | Documented but optional | GCC [`-ffile-prefix-map`](https://gcc.gnu.org/onlinedocs/gcc/Overall-Options.html) |
| The token `WEST_TOPDIR` | Zephyr convention, not a standard | Zephyr v4.5.0 `CMakeLists.txt`, which uses it only in `-fmacro-prefix-map` |
| The workspace from `west.topdir` in `build_info.yml` | Zephyr implementation behaviour, not a documented interface | Zephyr v4.5.0 `scripts/west_commands/build.py:265-278`, which writes it, and `cmake/llext-edk.cmake:191`, which reads it |
| The algorithm name in each record | Standard practice | SLSA [build provenance v1.2](https://slsa.dev/spec/v1.2/build-provenance): `buildType` says how the other fields are read |
| Mapping paths in a configuration hash, the name, refusing a build without a `topdir` | Project-specific workaround | None found |

One real measurement backs the table. The template application, built from one frozen manifest at two workspace paths on a GitHub runner, gave the same `firmware_identity` and the same `zephyr.bin`. Its `build_id`, `.elf` and whole-file `.config` differed. One application is not a general proof. See [Limits](#limits).

| Value | Compare across workspace paths? | Why |
| --- | --- | --- |
| `firmware_identity` | Yes | Comes from the image and the decided configuration |
| `build_id` | No | Hashes `.elf`, `.map`, the whole `.config` and tool paths |
| `.elf`, `.map` | No | Hold absolute paths |
| Whole-file `.config` | No | Its comment lines and, since Zephyr v4.5.0, some quoted values hold absolute paths |

`firmware_identity` hashes the unsigned `zephyr.bin`. The template's signed build is built and its signature checked in CI with MCUboot's development key only ([Signed release](product-release.md#signed-release-with-sysbuild-and-mcuboot)). Whether identity is taken before or after signing is undecided.

## SBOM

At Zephyr v4.5.0, from its release notes and migration guide:

- `west spdx` needs `CONFIG_BUILD_OUTPUT_META`, which the template sets. The build itself prepares what `west spdx` reads, so run `west spdx -d <build>` after the build. Do not run `west spdx --init`, which Zephyr plans to remove in 5.0.
- It emits SPDX 2.3 by default and SPDX 3.0 with `--spdx-version 3.0`; SPDX 3.1 is experimental.
- Prebuilt libraries linked into the image are listed, with the version and URL that their module declares.
- Zephyr and its modules get a purl pinned to the built revision, and Zephyr a CPE built from its `VERSION` file.

At Zephyr v4.5.0, from its serializers (`scripts/pylib/zspdx/serializers/spdx2` and `spdx3`):

- Each form gives one file per document: `app`, `zephyr`, `build` and `modules-deps`, and `sdk` with `--include-sdk`. A document with no package is not written. SPDX 2.3 is tag-value, `<name>.spdx`. SPDX 3.0 writes spec version 3.0.1 as JSON-LD, `<name>.jsonld`, and needs the Python package `spdx-python-model`, which Zephyr's `scripts/requirements-base.txt` installs.
- An SPDX 3.0 document imports what it references from the other documents through `ExternalMap` entries with the `locationHint` `./<name>.jsonld`, so read and pass on the files together.

A release writes both forms from the same build:

- **SPDX 2.3** in `spdx/` is the input of a product's release gates and of vulnerability matching. The SBOM decoder list of Syft, read on its main branch in November 2026, has SPDX tag-value and SPDX JSON decoders and none for SPDX 3 JSON-LD.
- **SPDX 3.0** in `spdx3/` is the form for receivers who ask for SPDX 3. The outward SBOM is reduced from this set. It has its own folder so that no `*.jsonld` file lands among the `*.spdx` files that a product's gates read.
- `scripts/check-spdx-output.py --spdx2 <dir> --spdx3 <dir>` checks the pair: the four documents in each folder and no file of the other form, the 2.3 header, the SPDX 3.0.1 JSON-LD context, exactly one `SpdxDocument` and spec version 3.0.1 in each 3.0 file, `ExternalMap` hints that name a file in the folder, and the same package names in both forms. It checks structure only. It does not validate against the SPDX JSON Schema or the SHACL shapes of the SPDX model, and it does not judge suppliers, identifiers or licences.
- `scripts/test-product-template.sh` writes both forms from the build of the Core product sample `samples/core_product` and runs the check, so CI checks real output of the pinned Zephyr.

What follows was read in the source at v4.4.2 and not read again at v4.5.0:

- It does not support `native_sim`.
- A default set exposes file names, copyright text and internal URLs. Reduce it before giving it outward.
- `zspdx/walker.py` `_build_purl` accepts only `git@` and `http(s)://` URLs, so a fork on an `ssh://` URL gets no purl.
- Only an exact `vX.Y.Z` tag gives the package version and the CPE, so a fork tag such as `v4.4.2-acme1` does not. A release step can add the upstream base identity back. A fork on an `https://` URL was not tested.
- A repair step must cover each modified package, including the module dependency records in `modules-deps` (`.spdx` and `.jsonld`), whose references come from `module.yml` and not from the fork.
- `_build_purl` on an `https://` URL gives a purl that carries the host and path, so a reduction must remove it for an internal host. The host without its last label becomes the purl type, and the tag, when one is passed, follows `@`. `https://git.example/scm/acme/zephyr` gives `pkg:git/scm/acme/zephyr`, and `@v4.4.2` is appended for that tag.
- The walker builds a purl for each tag on the Zephyr commit, so an organisation string in a fork tag on an `https://` URL appears in the outward SBOM unless it is removed.

A real product must scan its own image for private strings. `.elf` and `.map` stay internal.

### MCUboot image

A product that ships the MCUboot bootloader lists its image in the full SBOM as well. The Cyber Resilience Act (CRA), Annex I Part II (1), asks the manufacturer to identify and document the components of the product, including by an SBOM in a commonly used, machine-readable format that covers at least the top-level dependencies. Crux reads the bootloader image as one of them; this is a project interpretation, not a reading of guidance on the Act. `west spdx` on the application's build folder covers the application image only. `scripts/write-mcuboot-spdx.py` writes one SPDX 2.3 tag-value document for the MCUboot image of a sysbuild build. `--build-dir` is the sysbuild build folder, which holds the `mcuboot` folder next to the application's folder; the [release flow](product-release.md#release-flow) builds without sysbuild, so a product that ships MCUboot builds with `--sysbuild` instead.

The script takes the MCUboot revision from the image's build record, `mcuboot/zephyr/zephyr.meta`, which Zephyr writes at build time when the image sets `CONFIG_BUILD_OUTPUT_META`. The template sets that option for the MCUboot image in `templates/product/app/sysbuild/mcuboot.conf`, so the build command of [Signed release](product-release.md#signed-release-with-sysbuild-and-mcuboot) writes the record. Sysbuild ignores that file when the build sets `mcuboot_CONF_FILE`, `mcuboot_EXTRA_CONF_FILE` or `mcuboot_OVERLAY_CONFIG`, and reads `sysbuild/mcuboot_<suffix>.conf` in its place when `FILE_SUFFIX` is set and that file exists (Zephyr v4.4.0 `share/sysbuild/cmake/modules/sysbuild_extensions.cmake`). Such a build writes no `zephyr.meta` unless it sets the option another way. The script then refuses, so the gap fails closed, but its message names `sysbuild/mcuboot.conf`, which already sets the option: set it in the file that the build uses, or pass `-Dmcuboot_CONFIG_BUILD_OUTPUT_META=y`. Then write the document and check it against the build in the release workspace:

```sh
python3 crux/scripts/write-mcuboot-spdx.py --release --build-dir product-x/build/signed \
    --manifest product-x/locks/west.frozen.yml --workspace . \
    --supplier "Organization: <product maker>" \
    --output product-x/build/signed/spdx-mcuboot/mcuboot-image.spdx
python3 crux/scripts/check-mcuboot-spdx.py --release --build-dir product-x/build/signed \
    --spdx product-x/build/signed/spdx-mcuboot/mcuboot-image.spdx \
    --manifest product-x/locks/west.frozen.yml --workspace . \
    --supplier "Organization: <product maker>"
```

`--release` makes the document a release SBOM. Without it, both scripts work on a developer SBOM: the `DocumentComment` starts with `Developer SBOM, not a release SBOM: written without --release.` and lists the states that `--release` refuses, and each of those states is a warning on stderr. The check takes the same flag, so a developer SBOM never passes a release check and a release SBOM never passes a developer check. Crux ships no release build script: the product's release build script, or its release procedure, passes `--release` to both scripts ([release steps](../templates/product/RELEASE.md)).

The default, with no flag, is developer mode. A forgotten `--release` gives a developer document that passes the check without `--release`, and neither `check_sbom.py` nor the release bundle gates refuse the marker. So the release build must pass `--release` to both scripts. A release gate that refuses the marker belongs to the open item of wiring the check into the release flow.

The document holds two packages:

| Package | Fields | Where each value comes from |
| --- | --- | --- |
| `mcuboot-image` | Version, file name, supplier, SHA-256, package URL (purl), `PrimaryPackagePurpose: FIRMWARE` | The image `mcuboot/zephyr/zephyr.bin` of the build folder; the supplier is the `--supplier` argument; the purl is `pkg:generic/mcuboot-image@<version>?checksum=sha256:<hash>` |
| `mcuboot` | Version, supplier, download location, purl, declared licence, `PrimaryPackagePurpose: SOURCE` | The commit and tags of the `mcuboot` module in `zephyr.meta`: the version of an exact `vX.Y.Z` tag that it lists, otherwise the commit. The URL of the west manifest's project: for an `https://github.com/<owner>/<repository>` URL, with or without a `.git` suffix and a trailing `/`, the owner as `Organization:` supplier and `pkg:github/<owner>/<repository>@<commit>`, both in lowercase; any other form, `git@github.com:` and `ssh://` on `github.com` included, gives supplier `NOASSERTION` and no purl. `Apache-2.0` when the `LICENSE` file at the recorded commit, read from the checkout with `git show`, is the Apache License 2.0 |

`SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image` and `SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot` relate them. The element check `scripts/framework/release/check_sbom.py --dir <folder>` finds no missing element in this document for an `https://github.com/<owner>/<repository>` URL. For any other URL form it reports two findings for the `mcuboot` package: `no supplier` and `no purl or CPE`.

The script refuses (exit 1) and writes nothing when:

- the image is missing or empty;
- `mcuboot/zephyr/.config` lacks `CONFIG_MCUBOOT=y`, so the folder is not the MCUboot image;
- `zephyr.meta` is missing or malformed, lists no `mcuboot` module or more than one, or gives it a revision that is not a full lowercase commit;
- `zephyr.meta` marks the `mcuboot` revision with any state: `-dirty` (the checkout had changes at build time), `-off` or another suffix. Zephyr marks a module `-off` when its checkout was not at the manifest's revision of the last `west update`, when its remote was not the manifest's URL, and when the checkout had no remote or more than one, so such a checkout is refused;
- `zephyr.meta` lists more than one `vX.Y.Z` tag for the commit, so the version is ambiguous;
- the recorded commit is not the manifest's pin, or the manifest has no `mcuboot` project;
- the checkout is missing or lacks the recorded commit.

With `--release` it also refuses (exit 1) these states in `zephyr.meta`, for Zephyr and for every other module in its `modules` list:

- a revision with a suffix: `-dirty`, `-off`, `-extra` or any other;
- the revision `unknown`, which Zephyr writes for a module that is not a Git checkout, or any other revision that is not a commit;
- the workspace's `extra` flag, which Zephyr sets when modules are added with `ZEPHYR_EXTRA_MODULES`. Zephyr writes `-extra` only into the Zephyr revision and the manifest repository's revision in `west.projects`, which the scripts do not read, and only with `CONFIG_BUILD_OUTPUT_META_STATE_PROPAGATE`, so the flag is read as well.

The `mcuboot` module is refused in any state, with or without `--release`. Without `--release`, Crux refuses everything that it refused before the flag existed, and only warns about the other modules, which it did not read before.

A checkout that moves after the build changes nothing in the document. Reading a real `zephyr.meta`, which is block YAML, needs PyYAML, which west installs; without it a build record or manifest that is not JSON stops the script with a usage error (exit 2). It refuses an output folder that holds the SPDX 2.3 or SPDX 3.0 documents of `west spdx`, because `check-spdx-output.py` refuses any other file there. It refuses a `--supplier` with a control or line break character, and a `--project` that is not a west project name of ASCII letters, digits, `_`, `.` and `-` starting with a letter or digit (both exit 2). It refuses a manifest URL with whitespace, a control or line break character, or a `#` fragment (exit 1). Each value then stays on its own line. With `SOURCE_DATE_EPOCH` set, the same inputs give the same bytes. The document is UTF-8 with LF line ends and holds file names, never an absolute path.

`scripts/check-mcuboot-spdx.py` compares a written document with the build output. It takes the same `--build-dir`, `--manifest`, `--workspace`, `--supplier`, `--project`, `--namespace-prefix` and `--release` as the script and regenerates the document with the script's own code. **The rule: the document must equal the regenerated document, byte for byte.** The one free value is the `Created` time: on the line where the script writes it, it must be an SPDX date `YYYY-MM-DDThh:mm:ssZ` with ASCII digits and a real date and time, and the check regenerates with that value. The namespace is a UUID of the rest of the document, so a changed `Created` without its namespace fails as well.

Every refusal in the list above applies to the check too, and so do the argument and URL refusals and the usage error for a `zephyr.meta` or manifest that is not JSON when PyYAML is missing (exit 2); the output-folder refusal and `SOURCE_DATE_EPOCH` do not, because the check writes nothing and takes the time from the document. The check computes the image SHA-256 from `zephyr.bin` itself. It refuses a document larger than 1 MiB before it checks the arguments, so such a document with a malformed `--supplier` fails with exit 1, not 2. Any other difference fails (exit 1) with one line that names the first difference without quoting the document: a byte order mark, bytes that are not UTF-8, a carriage return, a line break character such as U+2028 inside a line, the first differing line and the line expected there, or a difference at the end. This diagnosis never passes a document; only equality does. A malformed argument is a usage error (exit 2).

The check does not parse the document, so it has no reading of its own that another SPDX reader could disagree with: a second `SPDXID`, an extra package, a purl in another spelling, a `#` in the download location, a lone CR or text after `</text>` each makes the bytes differ. The SPDX elements are checked by `check_sbom.py` above. No CI job and no Crux script runs the check. The template's release steps list both scripts with `--release`; running them from a release build script is the product's job, and wiring the check into CI is a separate decision.

Choices and their sources:

| Choice | Label | Source |
| --- | --- | --- |
| SPDX 2.3 tag-value, the form of the release gates' input | Standard | SPDX 2.3 specification; the SPDX 2.3 output of `west spdx` above |
| The SHA-256 of the image, in `PackageChecksum` | Documented but optional | SPDX 2.3 clause 7.10 (0..*); NTIA "The Minimum Elements for an SBOM" lists the hash among its recommended fields, not its minimum |
| `GENERATED_FROM` from the image to the source | Standard | SPDX 2.3 clause 11 relationship types |
| `PrimaryPackagePurpose` `FIRMWARE` for the image and `SOURCE` for the source | Standard | SPDX 2.3 clause 7.24 |
| The download location `git+<URL>@<commit>` | Standard | SPDX 2.3 clause 7.7, VCS location |
| The MCUboot commit and tags from the image's build record `zephyr.meta` | Documented but optional | Zephyr v4.5.0 `Kconfig.zephyr`, `BUILD_OUTPUT_META` (off by default): a build meta file with the name, path and revision of each module, and the `dirty` and `off` states. Zephyr's `west spdx` page asks for the option. The key names (`modules`, `name`, `revision`, `tags`) and the `-dirty` and `-off` suffixes are not documented; they come from Zephyr v4.5.0 `scripts/zephyr_module.py` (`process_meta`) |
| `CONFIG_BUILD_OUTPUT_META=y` in the template's `sysbuild/mcuboot.conf` sets the option in the MCUboot image only | Standard | Zephyr's `west spdx` page lists the option as a prerequisite. Zephyr v4.4.0 "Sysbuild", "Zephyr application Kconfig fragment and devicetree overlay" (`doc/build/sysbuild/index.rst`, read in the local checkout): `sysbuild/<image>.conf` is a Kconfig fragment for that image. A file in the template, rather than `-Dmcuboot_CONFIG_BUILD_OUTPUT_META=y` on each build command, cannot be forgotten in one build |
| Refuse a `-dirty` or `-off` revision and a commit other than the pin | Project-specific | A release must be built from the pinned source; Zephyr only records the state |
| With `--release`, refuse a state of Zephyr, another module or the workspace; without it, warn and mark the document as a developer SBOM | Project-specific | Zephyr v4.4.0 `Kconfig.zephyr` (`BUILD_OUTPUT_META`, read in the local checkout) documents the `dirty`, `extra` and `off` states and gives no policy for them. A release SBOM must name the true revision of each component, which the CRA asks the manufacturer to identify. A developer SBOM must not pass as a release SBOM, so it says what it is and fails a release check. The rejected alternative, refusing in every build, would stop each local build of a workspace with changes |
| The check regenerates the document and requires byte equality, instead of parsing it | Project-specific | Nothing in Zephyr or SPDX checks an SBOM against the build output. A hand-written tag-value reader can disagree with other readers on the same bytes; equality with the generator's output leaves nothing to read differently. The rejected alternative, validating the parsed document, needed a new rule for each reader difference that review found |
| `Created` is the one free value, taken from the document and validated | Project-specific | The script writes the time of the run when `SOURCE_DATE_EPOCH` is not set, and the document is the only record of it. Requiring `SOURCE_DATE_EPOCH` at check time would refuse such documents for no fault in their content. The value must still have the SPDX 2.3 clause 6.9 form. The namespace UUID is recomputed from it; it is not a seal, so anyone who edits the document can choose `Created` |
| A purl `ExternalRef` has three fields | Standard | SPDX 2.3 clause 7.21: `<category> <type> <locator>` |
| The supplier of the image is the `--supplier` argument | Project-specific | The product that builds and ships the image names itself; nothing in the build records it |
| The supplier of the source is the owner in an `https://github.com/<owner>/<repository>` pinned URL | Project-specific | SPDX 2.3 clause 7.5 defines the supplier as the actual distribution source. NTIA defines it as the entity that creates, defines and identifies components, and adds that it refers to the originator or manufacturer. The manifest records neither, so no `PackageOriginator` is written |
| The version from an exact `vX.Y.Z` tag, otherwise the commit | Project-specific | The rule that the Zephyr SPDX walker applies to its `zephyr-deps` package (`zspdx/walker.py`, read at Zephyr v4.4.0) |
| The version of the image is the version of the MCUboot source | Project-specific | The image has no version of its own in the build output |
| `pkg:github` and `pkg:generic` with a `checksum` qualifier | Documented but optional | The purl specification, type definitions `github` and `generic` |
| The namespace is a version 5 UUID of the rest of the document | Documented but optional | SPDX 2.3 clause 6.5 requires a unique URI and suggests the form `<website>/<path>/<name>-<UUID>` with a version 4 UUID or a version 5 UUID from a SHA-1 checksum. A content-derived UUID keeps the output reproducible; `west spdx` uses a random one |
| `Created` from `SOURCE_DATE_EPOCH` | Standard | The `SOURCE_DATE_EPOCH` specification of reproducible-builds.org |
| The licence from the title of `LICENSE` only | Project-specific | A heuristic; any other text gives `NOASSERTION` |

Limits:

- `zephyr.meta` records the state of the MCUboot checkout when the build ran, not a hash of the compiled sources. Zephyr writes it in a post-build step, so it reflects the last build that linked the image. Zephyr's `-dirty` comes from `git diff-index HEAD`, which ignores untracked files, so an untracked file in the checkout does not mark it dirty. `--release` covers Zephyr and every module in the record's `modules` list, which holds each module that the MCUboot build included. That is wider than the code compiled into the image, so a module that the image does not compile can still stop a release. With `CONFIG_BUILD_OUTPUT_META_STATE_PROPAGATE`, Zephyr also adds the workspace's states to the Zephyr revision, so those stop a release too. Not covered: west projects that are not Zephyr modules, and the workspace's `dirty` and `off` flags, which count them. In the template, the product repository is the manifest repository and a Zephyr module (`product-x`). It is therefore in `modules`, and `--release` refuses its `-dirty` state (inference from Zephyr v4.4.0 `scripts/zephyr_module.py` and west 1.5.0 `manifest.py`, not run). Zephyr records no `-off` state in its `modules` entry and does not see untracked files. When the product repository has no single remote, Zephyr writes `-off` into its `west.projects` entry and sets the workspace's `off` flag; the scripts read neither, but with `CONFIG_BUILD_OUTPUT_META_STATE_PROPAGATE` the Zephyr revision gets `-off`, which `--release` refuses. A product repository without `zephyr/module.yml` is not covered. The [clean-tree check](product-release.md#clean-tree-check) covers every west project, the product repository and untracked files included, before and after a release build. The scripts do not compare the module's `remote` in `zephyr.meta` with the `--manifest` URL. Zephyr marks the module `-off` when its remote is not the URL in the workspace's west manifest, which the scripts refuse; a `--manifest` other than the one the workspace used is not compared.
- The files compiled into the image, Zephyr and its modules among them, are not in this document. Zephyr's documentation of `west spdx` says to run it on the image's own folder in a sysbuild build. **Inference, not run:** `west spdx -d <build>/mcuboot` would write them for a build of the template, whose `sysbuild/mcuboot.conf` sets `CONFIG_BUILD_OUTPUT_META=y`; the [boot composition](boot-composition.md) does not set it. The two documents are not linked by an `ExternalDocumentRef`.
- The check trusts `zephyr.meta`, the manifest, the checkout and the script code in this repository. It proves that the document is the one these inputs and the image give, not that the build record is true.
- A document written by an older or newer version of the script fails the check, because the bytes differ. Check a document with the script version that wrote it.
- For a URL that is neither `http(s)://` nor `ssh://`, `git@github.com:` URLs included, the document has no commit in a download location or purl. With a `vX.Y.Z` tag it names no commit at all, only the version; without one, the version line is the commit. The check still refuses a record whose commit is not the pin, but the document does not show the commit. An scp-style URL such as `git@host:org/mcuboot` is the usual case. An `ssh://` or `http://` URL on `github.com` gets a download location with the commit, but no supplier and no purl.
- The document is SPDX 2.3 only. The outward SBOM is reduced from the SPDX 3.0 set ([Release bundle](product-release.md#release-bundle)), so the image reaches it only if the product adds it there.
- `scripts/framework/release/assemble_bundle.py` hashes the `.spdx` files of one folder, so a bundle made by it records no hash of this document.
- The supplier of the source for a URL other than `https://github.com/<owner>/<repository>`, the copyright text and a concluded licence are `NOASSERTION`. The document has no `PackageOriginator` line.
- A mirror URL appears in `PackageDownloadLocation`. Reduce it before the document goes outward, as for the rest of the SBOM.
- Neither script has read real sysbuild output: their tests use build folders and `zephyr.meta` files that they make themselves (`tests/build/test_write_mcuboot_spdx.py`, `tests/build/test_check_mcuboot_spdx.py`). No CI check runs them.

## Migration notes

These notes say what a product changes after an incompatible Crux change, such as a rename.

### Master switch name

The master switch of the Crux Zephyr module is `CONFIG_CRUX_MODULE`. It was renamed from `CONFIG_CRUX_PILOT_MODULE`, and there is no alias: a product that still sets the old name fails at configuration, because Zephyr rejects an assignment to an undefined symbol. To migrate, replace `CONFIG_CRUX_PILOT_MODULE` by `CONFIG_CRUX_MODULE` in every `prj.conf` and overlay. `CONFIG_ZEPHYR_CRUX_MODULE` is a different symbol that Zephyr makes from the module name, see [Module name](#module-name).

### Module name

`zephyr/module.yml` sets `name: crux`, so the symbols Zephyr generates for the module no longer depend on the folder Crux is checked out in. They are `CONFIG_ZEPHYR_CRUX_MODULE` in Kconfig and `ZEPHYR_CRUX_MODULE_DIR` in CMake. Before, Zephyr took the name from the folder, so a `crux-pilot` checkout and a checkout under another folder name gave different symbols. Zephyr keeps no alias for the old names. To migrate a product:

- Replace `ZEPHYR_CRUX_PILOT_MODULE_DIR` by `ZEPHYR_CRUX_MODULE_DIR` in CMake files.
- Replace `CONFIG_ZEPHYR_CRUX_PILOT_MODULE` by `CONFIG_ZEPHYR_CRUX_MODULE` in Kconfig, `prj.conf`, overlays and C code.

The master switch `CONFIG_CRUX_MODULE` is unchanged. `west.yml` places Crux at `crux`.

### Framework roles and volume directories

A product with devices that run the role `read-only` or the earlier directory names of the framework volume follows
the [Migration notes of the framework](framework/capabilities.md#migration-notes).

### Log source of undeclared tags

On Zephyr, a line of `crux_log_write()` whose tag has no [log source of its own](logging-contract.md#product-log-sources) now prints as `<inf> app.other: my-tag: text`. Before, it printed as `<inf> crux_logging: my-tag: text`. To migrate:

- Replace `crux_logging` by `app.other` in every test, script, log filter and syslog server rule that matches it.
- Rename a log tag `other` that the product declares with `CRUX_LOG_SOURCE_DEFINE()`. The build refuses it now.

### Old name crux-pilot

`crux-pilot` is the old name of the Crux project and of its clone folder, kept only until products and clones have moved to `crux`. The tools still accept it, and print one note on standard error when they pick it up by default. Exit status, output files and pull request text do not change.

| Tool | Accepts `crux-pilot` as |
| --- | --- |
| `scripts/bootstrap-zephyr.sh` | The clone folder name, as well as `crux` |
| `scripts/update-crux-pin.py`, `scripts/crux-pin-bot.py`, `scripts/crux-pin-stage.py` | The project name in the product manifest, when `--project` is not given. `update-crux-pin.py` prints the note; the other two run it. `crux-pin-stage.py` runs the copy at the pinned Crux revision, so its note appears once the pin includes it |

`west crux-pins` finds Crux from its own location, so any project name works. `--project crux-pilot` keeps working and prints no note.

To move a product off the old name:

1. In the product `west.yml`, rename the project `crux-pilot` to `crux`. Without a `path:`, the next `west update` checks Crux out again at `crux`, beside the old `crux-pilot` folder, which west then ignores. Add `path: crux-pilot` to keep the old folder, or change every product file that names that folder. Without a `url:` or `repo-path:`, the fetch URL becomes `<url-base>/crux`, the repository's current name.
2. In each existing workspace, run `west update`, and start every build directory again (`west build -p always`), because CMake caches hold the old paths.

To move a clone, rename its folder to `crux`, then run `west config manifest.path crux` in the workspace. That is the local setting where west records the folder of the manifest repository. Then start every build directory again, because CMake caches hold absolute paths, and reopen the Dev Container, which opens the folder by name.

## Linux

This page does not cover Linux products. There is no Yocto layer.

## Tasks on other pages

Each heading below names a task section that products copied from the templates still cite. Each links the section's home.

### Composition

How a product writes its `west.yml` is in [Composition](product-dependencies.md#composition).

### Keeping the Crux pin current

The steps of the pin bot are in [Keeping the Crux pin current](product-dependencies.md#keeping-the-crux-pin-current), and its options in [Pin bot](#pin-bot).

### Upgrades and security fixes

How a product takes an advisory or an upstream release is in [Upgrades and security fixes](product-dependencies.md#upgrades-and-security-fixes).

### Crypto library pins

What a product can and must do with the crypto library pins is in [Crypto library pins](product-dependencies.md#crypto-library-pins).

### Taking a Zephyr patch release

The steps for a Zephyr patch release are in [Taking a Zephyr patch release](product-dependencies.md#taking-a-zephyr-patch-release).

### Modifying third-party code

How to choose a route for a change to third-party code is in [Modifying third-party code in a product](third-party-code.md).

### Vendor branch

How to keep vendor deliveries on upstream and working branches is in [Vendor branch](third-party-code.md#vendor-branch).

### Commercial editions

How to use a commercial edition of a module that Crux pins is in [Commercial editions](third-party-code.md#commercial-editions).

### Soft forks

How to carry changes to a public upstream in a fork is in [Soft forks](third-party-code.md#soft-forks).

### Release

The release steps are in [Release flow](product-release.md#release-flow).

### Release bundle

What a release bundle holds is in [Release bundle](product-release.md#release-bundle).

## Limits

**What was run**

- A throwaway proof of concept built one small application that links `crux::time`. It used Zephyr v4.4.2, west 1.4.0 and SDK 1.0.1, in the amd64 Dev Container image under emulation. It was a cross-build only, for the current EVKB target. Nothing ran on a board. It exercised the composition, fork, `west patch`, SBOM, frozen-manifest and two-path image comparisons. Its copy of the application is not byte-for-byte the template's.
- That proof of concept ran prototype versions of the pin check and the gate, not the ones in this repository. Its `.config` comparison across paths also removed `# CONFIG_X is not set`, which `firmware_identity` keeps.
- `tests/build/test_product_template.py` runs the template manifest through real west 1.5.0, `west crux-pins`, the frozen-manifest flow and input capture for the build record. West 1.5.0 is the version that the Zephyr workflow and the Dev Container pin, and the `host-foundation` CI workflow on Linux installs it and runs the tests that need it. The tests use local throwaway repositories in place of every remote and build nothing with Zephyr.
- A one-off check on a GitHub runner followed the [release flow](product-release.md#release-flow) through the template's own manifest, against the real upstream repositories. It used the tools in this repository, with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, at two workspace paths. `west crux-pins` reported `OK`, the build record passed, and `firmware_identity` and `zephyr.bin` were identical. Builds with `-DBUILD_VERSION` set were also byte-identical across the two paths. With Zephyr v4.4.0 in the manifest, `west crux-pins` failed on `zephyr` and `hal_nxp`, a default configure warned and continued, and the required option stopped it. That check is not part of CI.
- `scripts/test-product-template.sh <board>` runs in one [shard](ci-zephyr-shards.md#shards) of the Zephyr workflow, and that workflow does not run for [documentation-only changes](ci-zephyr-shards.md#documentation-only-changes). It runs the west-based tests, runs `west crux-pins` on Crux's own workspace, cross-builds the Core product sample `samples/core_product` for the board, runs it on `native_sim/native/64` with Twister, and writes and checks the SPDX 2.3 and SPDX 3.0 SBOM of the board build.
- `tests/build/test_product_template.py` also takes these routes through real west 1.5.0 and `west crux-pins`: an upstream branch across two deliveries, delivery lines with a fix on the older one, the hash-list check, a commercial edition under a new project name, a reused project name that must fail, a hand-pinned manifest with no import or with a Zephyr-only import, and the steps for a Zephyr patch release. All of these used invented local repositories. None of these routes built anything with Zephyr.
- `tests/build/test_crux_pins.py` runs `west crux-pins` through real west 1.5.0 on local throwaway repositories, and `tests/build/test_zephyr_baseline.py` evaluates the gate in `zephyr/CMakeLists.txt` with a mock Zephyr. Neither uses a real Zephyr build.
- `tests/build/test_update_crux_pin.py`, `tests/build/test_open_pin_pr.py` and `tests/build/test_crux_pin_bot.py` run the pin scripts on local throwaway Git repositories, with a fake `gh` and a local fake of the Bitbucket Cloud pull request API. No real GitHub, Bitbucket or Jenkins job ran them.
- `tests/framework/template/run.sh` builds a copy of the application template through its own manifest in the `framework-template` CI job, which every ready pull request that is not documentation-only runs. Its board step, nightly in the `framework-base` job, also makes the template's signed build with sysbuild and MCUboot, signed with MCUboot's published development key, checks it with `imgtool verify` and writes and checks the SBOM of the application image.

**What was not run**

- A real hosted git server. Local repositories stood in for it, so server behaviour, authentication and clone URL forms are untested.
- A real commercial module or vendor delivery. `vendor-runtime` was an invented stand-in. A vendor merge with a conflict was not tried.
- The comparison of a soft fork with patch files on a fresh workspace.
- `west blobs`, or a delivery kept outside the checkout. What [Modifying third-party code in a product](third-party-code.md) says of `west blobs` comes from reading its source at v4.4.2.
- A real product bundle through the [release bundle checker](release-bundle-checker.md). Its tests use invented bundles, and nothing was built with Zephyr for them. No generic product assembler is built.
- Signing with a product key, a build record of a sysbuild build, a physical board, or a baseline upgrade through a fork.
- A real Zephyr patch release, or the baseline gate on one. The [steps](product-dependencies.md#taking-a-zephyr-patch-release) ran on fake repositories only.
- A vendor project built as a Zephyr module. What [Vendor branch](third-party-code.md#vendor-branch) says of its place in the SBOM, and what [SBOM](#sbom) says of a purl on an `https://` URL, come from reading `zspdx/walker.py` at v4.4.2.
- More than one application or SDK. Image comparison across paths holds for that one case, on each machine it ran on.
- Linux, Yocto or any other build system.
