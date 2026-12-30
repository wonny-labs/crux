# Managing a product's dependencies

This how-to is for a product team on Crux. It shows how to compose the product's west workspace, keep the Crux pin current, and take upgrades and security fixes.
Start from a product repository copied from the [application template](../templates/product/README.md).
The checks, version forms and pin bot options are in the [Product Composition Guide](product-composition.md).
This practice is adopted but provisional until the first products have tried it, and no product release has been made with it. What was run is in the guide's [Limits](product-composition.md#limits).

## Composition

The product uses west's T2 topology: the product repository is the manifest repository, and Crux and Zephyr are projects in its workspace.

The active part of the [template manifest](../templates/product/west.yml), with the comments of its `crux` entry:

```yaml
manifest:
  version: "1.2"
  group-filter: [+crux-secure-management, +crux-framework-test, +crux-boot]
  remotes:
    - name: crux
      url-base: https://github.com/wonny-labs
  projects:
    - name: crux
      remote: crux
      # A template cannot name the Crux commit that holds it, so it follows main.
      # Pin a tag or SHA before the first build: run crux/scripts/update-crux-pin.py
      # once, as README.md says, then let the pin bot move it. See "Keeping the Crux
      # pin current" in the guide. Never build a release from a branch.
      revision: main
      import:
        name-blocklist:
          - wolfssl
          - wolfssh
          - wolfpsa
  self:
    path: product-x
    userdata:
      template-revision: none
```

This resolves Zephyr and every allowlisted module at the revisions Crux pins. The product repeats no revision. Importing is recommended, not required. See [Pinning by hand](#pinning-by-hand). The application template is framework based, so its manifest switches on the Mbed TLS modules and the test-only picolibc, switches on MCUboot for its [signed build](../templates/product/README.md#build-a-signed-image), and blocks the wolf projects of the same group by name. The first `update-crux-pin.py` run writes the Crux SHA as `template-revision`, the record of the commit the copy was made from.

- **First definition wins.** West uses the first definition of a project name. Entries in the product manifest beat anything imported.
- **Optional groups are off by default.** Crux keeps its secure management stacks in the `crux-secure-management` group. An ordinary workspace does not fetch them. A second group, `crux-reliance`, holds the Reliance Edge file system source, which is GPLv2 only, and is off for the same reason. The wolfSSL TLS backend of those stacks needs a [Zephyr patch](../patches/zephyr/README.md#wolfssl-tls-socket-backend) that is not stored in this repository. How a product applies it is the owner's open decision under Issue #185: [HTTPS composition](https-composition.md#how-a-product-applies-the-wolfssl-patch) recommends that the product's own manifest pin a Zephyr fork with the patch applied, and adopts nothing. Crux keeps MCUboot in the `crux-boot` group, at 2.5.2, ahead of the 2.5.0 in the manifest of Crux's Zephyr pin, for the fix of GHSA-cr9j-p626-pwcc. It is Apache-2.0, so the group is off only to keep the fetch small. The `crux-serial-recovery` group holds zcbor (Apache-2.0), which only an MCUboot with serial recovery needs. **Use that group for development builds only until its pin moves:** MCUboot with serial recovery stays exposed to [GHSA-jchr-4hhc-j9gj](boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session) although it is at 2.5.2. A product that builds a bootloader enables `crux-boot` with `group-filter: [+crux-boot]`, and does not add a plain `mcuboot` entry of its own. A `name-allowlist` entry would not do: Zephyr puts `mcuboot` in its own `bootloader` group, which Zephyr's `group-filter` keeps active, so MCUboot would be fetched unless Crux also filtered that group, and a product could not turn it on under a Crux group name. The `crux-rtt` group holds the SEGGER RTT sources at Zephyr's pin, for [development images](rtt-development-console.md) only. Their file headers grant redistribution on one condition, that source copies keep the copyright notice, the condition and the disclaimer: a BSD-style licence close to BSD-1-Clause, with no LICENSE file in the repository. It is off so that an ordinary workspace cannot build RTT, and a release image must not use RTT.
- **A filter only narrows.** A product `name-allowlist` on the Crux import can remove what Crux allows. It cannot add what Crux left out.

| Goal | What to write | `west crux-pins` reports |
| --- | --- | --- |
| Use what Crux pins | `import: true` | `OK` |
| Enable an optional set | `group-filter: [+crux-secure-management]` or `[+crux-reliance]`, with no revision | `OK` |
| Enable the boot loader source | `group-filter: [+crux-boot]`, with no revision | `OK` |
| Enable the boot loader source with serial recovery | `group-filter: [+crux-boot, +crux-serial-recovery]`, with no revision, [for development builds only](boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session) until the zcbor pin moves | `OK` |
| Enable SEGGER RTT for development images | `group-filter: [+crux-rtt]`, with no revision, in a development workspace only ([RTT log and shell](rtt-development-console.md)) | `OK` |
| Add a product-only module | A plain project entry with its revision | `PRODUCT` |
| Replace a project Crux pins | An entry with the same name, its path, and `userdata: crux-override` | `OVERRIDE` |
| Use fewer modules | `import: name-allowlist: [...]` on `crux`, including `zephyr` | `OK` for what remains |
| Add a Zephyr module Crux did not allow | A plain project entry with its revision | `OK` at the revision in Zephyr's manifest. Another revision needs `crux-override` |
| Add such a module and own the module list | Redefine `zephyr`, with your own allowlist | `OK` while the Zephyr revision and modules match the contract |
| Import nothing | [Plain entries](#pinning-by-hand) for Crux, Zephyr and each module | `OK` while the pins match the contract |
| Import Zephyr only | [Crux as a plain entry](#pinning-by-hand), and `zephyr` with your own allowlist | `OK` while the pins match the contract |

Redefining `zephyr` drops Crux's Zephyr import. The product then owns the allowlist, and must repeat the Zephyr SHA and every module it needs.

### Pinning by hand

A product may pin Crux and Zephyr itself, with no `import`:

```yaml
  projects:
    - name: crux
      remote: crux
      revision: <Crux SHA>
      west-commands: scripts/west-commands.yml
    - name: zephyr
      remote: zephyrproject-rtos
      revision: <the SHA that Crux pins>
      west-commands: scripts/west-commands.yml
    - name: hal_nxp
      remote: zephyrproject-rtos
      revision: <the SHA in Zephyr's manifest at that pin>
      path: modules/hal/nxp
```

- **Commands.** With no import, west loads no commands from these projects. Without the `west-commands` line on `crux`, `west crux-pins` does not exist. Zephyr's own commands, such as `west build`, need the same line on `zephyr`.
- **The contract is unchanged.** `west crux-pins` still reads it from Crux at the pinned revision and from Zephyr at Crux's pin. Another Zephyr gives `MISMATCH`. A Zephyr module outside Crux's allowlist counts as `OK` if it matches Zephyr's manifest at Crux's pin.
- **The name `zephyr` is required.** Under any other name the command stops with `no zephyr project is pinned`.
- **Only what the workspace holds is reported.** A module the product left out gives no line.

A variant imports Zephyr only, with the product's own allowlist, and pins Crux as a plain entry:

```yaml
  projects:
    - name: crux
      remote: crux
      revision: <Crux SHA>
      west-commands: scripts/west-commands.yml
    - name: zephyr
      remote: zephyrproject-rtos
      revision: <the SHA that Crux pins>
      import:
        name-allowlist: [hal_nxp, <a module Crux did not allow>]
```

The contract is the same. Matching pins pass, and a module outside Crux's allowlist reports `OK` when it matches Zephyr's manifest at Crux's pin. Another Zephyr gives `MISMATCH`. Crux's optional projects are not in this workspace.

An older Crux revision has no `west crux-pins`, so such a product must first move its Crux pin to a revision that holds the command. The contract then comes from that revision.

## A stale or mismatched pin

What a product sees depends on how the pin went wrong.

| Situation | What the product sees | Fix |
| --- | --- | --- |
| The Crux pin is older than `west crux-pins` | West reports that the command is unknown. See [Pinning by hand](#pinning-by-hand) | Move the Crux pin to a revision that holds the command, then `west update` |
| The manifest was edited and `west update` was not run | `MISMATCH name sha: why`, with a non-zero exit, when a SHA or tag in the manifest is not what west fetched. A changed branch name is not detected until `west update` has run ([`west crux-pins`](product-composition.md#west-crux-pins)) | `west update`, then `west crux-pins` |
| Zephyr or a module is pinned apart from Crux's pin | `MISMATCH name sha (contract sha)` | Take Crux's pin, or declare the difference with `crux-override` and a reason |
| The Crux pin is old but the workspace matches it | `OK` on every line. The contract is read from Crux at the pinned revision, so an old Crux is a consistent contract | `west crux-pins` cannot see this. Compare the pin with the revision you intend to use, and see the [compatibility table](compatibility-table.md) for what a revision carries |

Crux publishes its version as macros in `<crux/version.h>`, which the root CMake project reads, but it has no compile-time check of the Crux version a product needs, and before 1.0 code must not test features by version number (the header's comment, ADR-0008). So a product that uses an API or Kconfig symbol its pinned Crux lacks fails in the ordinary way, with an unknown symbol or a missing header, and Crux adds no message. This is **Inference**: it was not run.

To move the pin, change the Crux `revision` in the product manifest to a newer SHA or tag, run `west update`, then `west crux-pins`. With `import: true` the Zephyr and module pins follow. With [hand pins](#pinning-by-hand) they must be moved to the new contract, or declared. [Upgrades and security fixes](#upgrades-and-security-fixes) covers what to review. The [pin bot](#keeping-the-crux-pin-current) opens one pull request per pin move.

## Keeping the Crux pin current

A product pins Crux by full commit SHA. A bot keeps one pull request open that moves the pin to the head of Crux `main`, and a person merges it.
The bot's scripts, options and CI conditions are in [Pin bot](product-composition.md#pin-bot).

- **Pin.** A full SHA, or a tag once Crux has them. A branch pin rebuilds differently from day to day, as Yocto's `AUTOREV` does, and the [build record](product-release.md#release-flow) refuses it.
- **One bot pull request.** The bot rebuilds the branch `bot/crux-pin` as one commit on the product's `main` and updates the one open pull request, as the Chromium autoroller and Renovate or Dependabot do, instead of opening one per Crux commit. Its text lists the Crux commits since the old pin. Zephyr moves its own module pins with reviewed manifest pull requests in the same way.
- **Checks.** The product's usual pull request checks, including `west crux-pins` and the build.
- **Merge.** A person merges. To adapt the product to a Crux change, push a commit to the bot branch. As in Renovate, the bot then stops refreshing the branch until the branch is deleted, which a merge does when the branch is set to close on merge. A person who amends the bot's commit instead loses that edit at the next run.
- **Early warning.** A scheduled build against Crux `main` that commits nothing reports a break before the next bot run.
- **Release branches.** The bot never moves them. They keep their frozen manifest, as Android's `repo` snapshot manifests do, see [Release](product-release.md#release-flow).

A team may later let the bot pull request merge itself. Allow it only on the default branch and only when every condition holds, enforced by required checks:

- All required checks pass, including `west crux-pins` and the build with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`.
- ROM and RAM use stay within the product's budgets.
- The new pin contains the old one. The bot's text warns when it does not.
- No Crux commit in the range is marked breaking (`!` or `BREAKING CHANGE` in Conventional Commits).
- No person has pushed to the bot branch.

### CI wrappers

Run [the command](product-composition.md#command) on a schedule, hourly to daily, one run at a time, on fresh checkouts. Turn the schedule on only once the token exists and the pin has reached a Crux commit that holds the scripts. A shallow checkout works, but the script then fetches the whole history, so the examples fetch it at once. These examples use `product-x` and a Crux project named `crux`, as the template does. Replace both names with your own. Both split the run as [Keeping the token from the build](product-composition.md#keeping-the-token-from-the-build) says. The GitHub Actions example takes the manifest and the text from the update job, which a person reviews before merging; only the Jenkins example uses `crux-pin-stage.py`, which closes that gap.

GitHub Actions. The update job has no token. The propose job's checkout keeps the token in `.git/config` for the push, so add no other steps to that job.

```yaml
name: Crux pin
on:
  schedule: [{cron: "17 3 * * *"}]
  workflow_dispatch:
concurrency: crux-pin
permissions: {contents: read}
jobs:
  update:
    runs-on: ubuntu-24.04
    outputs: {moved: "${{ steps.pin.outputs.moved }}"}
    steps:
      - uses: actions/checkout@v4
        with: {path: product-x, persist-credentials: false}
      - uses: actions/setup-python@v5
        with: {python-version: "3.12"}
      - id: pin
        run: |
          pip install west==1.5.0
          west init -l product-x && west update crux
          mkdir "$RUNNER_TEMP/pin" && cd product-x
          status=0
          python3 ../crux/scripts/update-crux-pin.py --summary "$RUNNER_TEMP/pin/message.txt" || status=$?
          if [ "$status" = 3 ]; then echo moved=false >> "$GITHUB_OUTPUT"; exit 0; fi
          [ "$status" = 0 ] || exit "$status"
          cp west.yml "$RUNNER_TEMP/pin/" && echo moved=true >> "$GITHUB_OUTPUT"
      # Build and test the new pin here, still without the token.
      - if: steps.pin.outputs.moved == 'true'
        uses: actions/upload-artifact@v4
        with: {name: crux-pin, path: "${{ runner.temp }}/pin"}
  propose:
    needs: update
    if: needs.update.outputs.moved == 'true'
    runs-on: ubuntu-24.04
    steps:
      - uses: actions/checkout@v4
        with: {path: product-x, fetch-depth: 0, token: "${{ secrets.CRUX_PIN_TOKEN }}"}
      - uses: actions/setup-python@v5
        with: {python-version: "3.12"}
      - uses: actions/download-artifact@v4
        with: {name: crux-pin, path: "${{ runner.temp }}/pin"}
      - env: {CRUX_PIN_TOKEN: "${{ secrets.CRUX_PIN_TOKEN }}"}
        run: |
          pip install west==1.5.0
          west init -l product-x && west update crux
          cp "$RUNNER_TEMP/pin/west.yml" product-x/west.yml
          cd product-x && python3 ../crux/scripts/open-pin-pr.py --host github \
            --message-file "$RUNNER_TEMP/pin/message.txt" --allow-path west.yml
```

Jenkins with Bitbucket Cloud, as a thin declarative pipeline on Docker agents with the product's Dev Container image. A pipeline that builds that image itself passes `--build-arg CRUX_JLINK=0`, so it never downloads the J-Link software from SEGGER ([CI and automated image builds](board-jlink-usbipd.md#ci-and-automated-image-builds)). The logic is in `update-crux-pin.py` and `crux-pin-stage.py`. Each stage starts its own container. This example is a product's pin bot, separate from Crux's own pipeline ([Jenkins](ci.md#jenkins)). `crux-pin-token` holds the access token, `crux-pin-read` a read-only key that may clone both repositories, and `crux-pin-ssh` a key that may also push the bot branch. The Update stage, which runs the new Crux's code, gets only the read-only key: a build that could push could put a commit on the bot branch and so stop every later pin move. Set `PRODUCT_REMOTE` and `CRUX_REMOTE` to the repositories' ssh URLs.

```groovy
pipeline {
  agent none
  triggers { cron('H 3 * * *') }
  options { disableConcurrentBuilds(); skipDefaultCheckout() }
  environment {
    PRODUCT_REMOTE = 'ssh://git@git.example/acme/product-x.git'
    CRUX_REMOTE = 'ssh://git@git.example/acme/crux.git'
  }
  stages {
    stage('Update') {
      agent { docker { image 'registry.example/acme/product-x-dev:1' } }
      steps {
        deleteDir()
        dir('product-x') { checkout scm }
        sshagent(['crux-pin-read']) {
          script {
            env.PRODUCT_COMMIT = sh(returnStdout: true, script: 'git -C product-x rev-parse HEAD').trim()
            env.CRUX_TARGET = sh(returnStdout: true,
                                 script: 'git ls-remote "$CRUX_REMOTE" refs/heads/main | cut -f1').trim()
            sh 'west init -l product-x && west update crux'
            def status = sh(returnStatus: true, script: '''
              cd product-x
              python3 ../crux/scripts/update-crux-pin.py --to "$CRUX_TARGET" --remote-url "$CRUX_REMOTE"
            ''')
            // Status 3: the pin is current, so the Propose stage is skipped.
            if (status != 0 && status != 3) { error "update-crux-pin.py failed with status ${status}" }
            // Build and test the new pin here, still without the token.
            env.PIN_MOVED = status == 0 ? 'true' : 'false'
          }
        }
      }
    }
    stage('Propose') {
      when { beforeAgent true; expression { env.PIN_MOVED == 'true' } }
      agent { docker { image 'registry.example/acme/product-x-dev:1' } }
      steps {
        deleteDir()   // The workspace may be the Update stage's: start empty.
        sshagent(['crux-pin-ssh']) {
          script {
            // No token yet: clone, read the pin and take the stage script from Crux at that revision.
            def status = sh(returnStatus: true, script: '''
              rm -rf /tmp/crux-pin && mkdir /tmp/crux-pin && cd /tmp/crux-pin
              git clone -q "$PRODUCT_REMOTE" product0
              pinned=$(python3 -I -c 'import sys, yaml; p = yaml.safe_load(open(sys.argv[1]))["manifest"]["projects"]; print(next(x["revision"] for x in p if x["name"] in ("crux", "crux-pilot")))' product0/west.yml)
              git clone -q --filter=blob:none --no-checkout "$CRUX_REMOTE" crux0
              git -C crux0 show "$pinned:scripts/crux-pin-stage.py" > stage.py
              python3 -I stage.py prepare --workdir /tmp/crux-pin/work --product-remote "$PRODUCT_REMOTE" \
                --crux-remote "$CRUX_REMOTE" --product-commit "$PRODUCT_COMMIT" --target "$CRUX_TARGET"
            ''')
            // Status 3: nothing to propose, such as a product that moved since the build.
            if (status != 0 && status != 3) { error "crux-pin-stage.py prepare failed with status ${status}" }
            if (status == 0) {
              withCredentials([string(credentialsId: 'crux-pin-token', variable: 'CRUX_PIN_TOKEN')]) {
                sh 'python3 -I /tmp/crux-pin/stage.py propose --workdir /tmp/crux-pin/work --host bitbucket-cloud --repo acme/product-x'
              }
            }
          }
        }
      }
    }
  }
}
```

The Propose stage starts with an emptied workspace and takes nothing from the Update stage. The token is bound only around `propose`, and `crux-pin-stage.py` passes it to `open-pin-pr.py` alone. Replace `acme/product-x` and the image with your own.

## Upgrades and security fixes

```mermaid
flowchart TD
    A["An advisory or upstream release arrives"] --> B["The product's named owner decides"]
    B -->|"Take it"| C["Change the fork, upstream branch or pin"]
    C --> D["Freeze again"]
    D --> E["Build"]
    E --> F["New product version"]
```

- **Owner.** Each product names one owner.
- **Rollback protection.** Rollback protection is not enabled. The update agent's experimental security counter check (gate G8, off by default) refuses an image whose counter is below the stored minimum; the flash-area counter store is experimental, and on a board only a build-only test image has its partition ([update agent contract](update-agent-contract.md#security-counter-check-g8)).
- **Maintenance branch.** A released product is maintained on a maintenance branch from its release tag.
- **Support period.** Each product must set its own. This guide gives no number, and Crux gives no support period of its own ([security policy](framework/security.md#support)).

### Crypto library pins

Crux pins `mbedtls` and `tf-psa-crypto` from Zephyr's forks, in the optional group `crux-secure-management`. A pin is an upstream release plus Zephyr's commits, and it follows Zephyr's own pin at the Zephyr tag unless a [dependency review](dependency-review.md) moves it. At Zephyr v4.5.0 they are the revisions that Zephyr's manifest pins (Mbed TLS 4.1.1 and TF-PSA-Crypto 1.1.1). The policy is [ADR-0006](decisions/0006-cryptographic-dependency-policy.md). `west crux-pins` reports the pin, not the library line or version. To see those, use the pin base check of the [guide](dependency-review.md#check-what-a-pin-is) and the release notes line that a pin move adds.

A product **can**:

- Take Crux's pins as they are.
- Move both pins to a later Zephyr-fork revision in its own manifest, and declare each with `crux-override`, with the advisory and the review as the reason. Crux's evidence does not cover that pin, so the product owns its own.

A product **must**:

- Keep `mbedtls` and `tf-psa-crypto` from the same line, as Zephyr pins them.
- Review the advisories against its own configuration and code with the [guide](dependency-review.md). Crux's review covers Crux's components and Mbed profile, not a product's TLS client, PKCS #7, RSA or certificate validation.
- Record which crypto line and version each released product carries.
- Meet the licence terms of every group it enables. The wolf projects are GPL-3.0-or-later or commercial.

### Taking a Zephyr patch release

A Zephyr patch release such as 4.5.1 trips both checks until Crux moves its baseline.

- **`west crux-pins`.** It reports `MISMATCH` on `zephyr` and on each module whose pin moved with it.
- **Baseline gate.** The [gate](product-composition.md#zephyr-baseline-gate) compares exact release numbers, so the build warns, and `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON` stops it. A required build then needs the option dropped, or Crux's baseline moved first.

To take the release in the product:

1. Redefine `zephyr` at the new revision, with `crux-override`.
2. Restate the allowlist under its `import`, because redefining `zephyr` drops Crux's.
3. Add an entry with `crux-override` for each module the new manifest moved, with its name, path and new revision. Each `MISMATCH` still reported names one.

```yaml
    - name: zephyr
      url: https://github.com/zephyrproject-rtos/zephyr
      revision: <the SHA of the patch release>
      import:
        name-allowlist: [<each module you need>]
      userdata:
        crux-override: "zephyr patch release, drop when Crux moves its baseline"
    - name: hal_nxp
      url: https://github.com/zephyrproject-rtos/hal_nxp
      revision: <the SHA in that release's manifest>
      path: modules/hal/nxp
      userdata:
        crux-override: "follows the zephyr patch release"
```

Then `zephyr` and each moved module report `OVERRIDE`, and the rest `OK`. Each commit Crux pins must stay reachable, or the command stops with an error that no override excuses. For a SHA pin, `west update` fetches every branch and tag of the remote, so the commit Crux pins need not be an ancestor of the new pin. `west update --narrow` fetches only the pin's history, so there it must be one.
