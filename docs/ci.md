# Continuous integration

This page is the reference for Crux CI. Reader: a developer or maintainer who runs, adds or reruns a check, sets up CI in a product repository, or sets up a Jenkins job.
Every CI system runs the same entry point, `scripts/ci/run-tier.sh`, in one of three tiers (`fast`, `full`, `nightly`). A map file, `scripts/ci/checks.toml`, holds the checks, and rules select which checks each tier runs.
The Jenkins pipeline description starts at [Jenkins](#jenkins); its unverified and unmeasured points are in [Limits](#limits).
The reasons and the options considered are in [ADR-0009](decisions/0009-tiered-ci.md).

## Tier model

| Tier | Runs | Checks | Purpose |
| --- | --- | --- | --- |
| `fast` | On GitHub, on every push to a draft pull request; on Jenkins, on a build of a branch other than `main` | The quick checks of every change (format, static analysis, Host build and unit tests, the Python tooling tests, documentation links, Zephyr smoke builds and patch style) plus the checks of the components that the change touches | Feedback within minutes while a change is developed |
| `full` | On GitHub, on a pull request that is ready for review and on every push to it; on Jenkins, on every change request build, draft or not; on both, after a merge to the default branch | Every check that the change can affect, with Host coverage and its gate | The gate before merge |
| `nightly` | Once a day on the default branch | Every full check whatever the change, plus advisory `native_sim` coverage | Catch what path rules and merge order can miss |

A product repository uses the same three names and the same rules: its own map file lists its own checks.

## Entry point

Every CI system and every developer runs the same command from the repository root:

```sh
scripts/ci/run-tier.sh fast|full|nightly|auto [--job JOB] [--check ID] [--base REF] [--plan] [--count]
```

| Option | Effect |
| --- | --- |
| `auto` | Decides the tier and the comparison base from the CI environment ([When each tier runs](#when-each-tier-runs)); on a developer machine it is `fast` against `origin/main` |
| `--job JOB` | Runs only that job's checks; repeatable. `--list-jobs` prints the jobs |
| `--check ID` | Runs only that check, whether the tier selects it or not; repeatable |
| `--base REF` | Compares the change with this ref or commit instead of the one `auto` derives; the variable `CRUX_CI_BASE` does the same |
| `--plan` | Prints the selected checks and why, and runs nothing |
| `--count` | Prints the number of selected checks |

It needs Python 3.11 or later as `python3`, or the interpreter named by `CRUX_CI_PYTHON`, and Git.
It compares commits, so uncommitted edits are not part of the change.

Within a job the checks run in the map file's order, each as `bash -eo pipefail -c` from the repository root.
The first failing check stops the job, and the checks after it are reported as skipped.
An advisory check runs after a failure too, and its own failure prints a warning without failing the job.

| Exit status | Meaning |
| --- | --- |
| 0 | Every selected check passed, or none was selected |
| 1 | A check failed; the message names it and the command that reruns it |
| 2 | A usage or map file error |

Each job writes `build/ci/<job>.junit.xml`, with one test case per check, and each check's output to `build/ci/logs/<job>/<check>.log`.
Every GitHub job that runs the entry point uploads `build/ci/`, and the Jenkinsfile archives it.
A check sees `CRUX_CI_TIER`, `CRUX_CI_EVENT`, `CRUX_CI_JOB` and, when the change is known, `CRUX_CI_DIFF_BASE`, the commit the change was compared with.

## Map file

[`scripts/ci/checks.toml`](../scripts/ci/checks.toml) is the one list of CI checks, the [framework jobs](#framework-jobs) included. [`scripts/ci/tiers.py`](../scripts/ci/tiers.py) reads it.

| Table | Holds |
| --- | --- |
| `[selection]` | `docs`: the patterns of documentation; `escalate`: the patterns that make a fast run fall back to the full tier; `max_components` |
| `[components]` | Each component's path patterns |
| `[scopes]` | Named lists of path patterns that a check can use as its scope |
| `[jobs.<name>]` | One CI job: a `description` and optional `env` defaults that its checks see |
| `[[check]]` | One check, with the keys below |

| Key | Meaning |
| --- | --- |
| `id` | A unique name |
| `job` | The job that runs it |
| `run` | The shell commands |
| `scope` | The changes that need it in the full tier: `code` (the default), `always` for every change, or the name of a scope in `[scopes]` |
| `fast` | `"always"`, or the list of components whose changes select it in the fast tier; without it the check runs in the full tier only |
| `tiers` | `["full"]` (the default) or `["nightly"]` for a nightly-only check |
| `advisory` | `true` for a check whose failure must not fail the job |

Patterns follow the GitHub Actions path filter syntax: `**` matches across folders, `*` within one, and a later pattern that starts with `!` removes the paths that earlier patterns matched.

## Selection rules

**Full.** A check runs when its scope matches the change:

- `code` runs for every change, except a documentation-only change (every file in `docs/**` or any `*.md`) while it is developed: in a change request, a branch build or a local run. After a merge it runs.
- `always` runs for every change.
- A named scope runs when a changed file matches its patterns, on every event. The Zephyr jobs, the HAB signing job and Host coverage use `not-docs`, the PSA jobs `psa-crypto` and the web jobs `web-ui`. The GitHub workflows have no path filters: these scopes are the only path rules.

A change that is unknown runs every full check.

**Fast.** The fast tier falls back to the full tier, and prints why, when any of these holds:

- the change is unknown or empty;
- a changed file matches `escalate`: CI and build files, scripts, shared configuration, the Zephyr module root, any Kconfig, `.conf` or `.overlay` file, the hardware tools, the templates, the board samples, and the components that the others build on (Base, Interrupt, Sync, Thread, Time);
- a changed file is neither documentation nor part of a component;
- the change touches more components than `max_components` (3).

Otherwise the fast tier runs the full tier's checks that have `fast = "always"` or name a touched component.
It never runs a check that the full tier would not run for the same change.

**Nightly.** Every check of the full and nightly tiers, whatever the change.

**Coverage.** The `coverage-host` checks are in the full tier with the scope `not-docs`, so every ready change except a documentation-only one measures Host coverage and checks the [coverage gate](../tests/suites.md#test-coverage). A fast run selects them too for a change to `framework-product` or `framework-host-tests`, as the framework's own gate did before ([ADR-0009](decisions/0009-tiered-ci.md#t12-one-host-coverage-gate)); otherwise a GitHub draft pull request measures it only when its fast run falls back to the full tier. The `coverage-native-sim` checks are nightly-only.
On GitHub both run in `coverage.yml`, which plans with the entry point and then calls the coverage scripts directly with its own report steps; the map file lists the same commands for other CI systems, and `tests/build/test_ci_tiers.py` keeps them equal.

### Comparison base

The change is the list of files that `git diff --name-only --no-renames` reports between the merge base of the comparison base and `HEAD`, and `HEAD`.
A renamed file counts as both paths.
When the merge base cannot be found, the plain comparison with the base is used, which can only list more files.
When the base itself cannot be found or fetched, the change is unknown.
A post-merge run with no previous commit fails the patch style check, which needs one; [`scripts/ci/check-patch-range.sh`](../scripts/ci/check-patch-range.sh) checks the latest commit when a manual run has no base.

## When each tier runs

| Event | GitHub Actions | Jenkins Multibranch Pipeline | Tier | Comparison base |
| --- | --- | --- | --- | --- |
| Draft change request, opened or pushed | `pull_request` with `draft: true` | — (see [Drafts on Jenkins](#drafts-on-jenkins)) | `fast` | Target branch |
| Change request ready for review, or pushed while ready | `pull_request` types `opened`, `synchronize`, `reopened`, `ready_for_review` | A change request build (`CHANGE_ID` set), draft or not | `full` | Target branch (`GITHUB_BASE_REF`, `CHANGE_TARGET`) |
| Push to a branch without a change request | Not built; open a draft pull request or run the workflow by hand | A branch build | `fast` | `origin/main` |
| Merge to the default branch | `push` to `main` | A build of `main` | `full` | The previous commit (`before`, `GIT_PREVIOUS_SUCCESSFUL_COMMIT`); none for the first Jenkins build of the branch |
| Merge queue | `merge_group`, which `auto` handles; `ci.yml` lists it once a merge queue is enabled | — | `full` | The queue's base commit |
| Nightly | `schedule`, 02:17 UTC | `cron('H 2 * * *')` on `main`, which sets `CRUX_CI_TRIGGER=timer` | `nightly` | None |
| By hand | `workflow_dispatch` with the `tier` and `base` inputs | The `TIER` and `BASE` parameters | As chosen | `base` or `BASE` when given; otherwise none for GitHub and derived for Jenkins |

The default branch is `main`.
The `Jenkinsfile` fixes that name for the nightly timer, for the exception from aborting older builds and for the CI image push.
`tiers.py` takes the name for the tier and the comparison base from `CRUX_CI_DEFAULT_BRANCH` (default `main`); on GitHub the default branch in the event wins.
So on Jenkins the variable alone does not support another default branch: the `main` references in the `Jenkinsfile` must change with it.
On GitHub a newer push to a pull request cancels its older run of `ci.yml`; runs on `main` are never cancelled.
On Jenkins a newer build of a branch or change request aborts the older one, except on `main`.

### Drafts on Jenkins

`tiers.py` reads no draft state, so a draft that Jenkins builds as a change request runs `full`.
The Bitbucket branch source can be set to skip draft pull requests (since [release 937.3.0](https://github.com/jenkinsci/bitbucket-branch-source-plugin/releases/tag/937.3.0)).
A skipped draft has no change request build. Its branch is built, in the `fast` tier, only when branch discovery includes it (not verified on a server).

## Merge rule

The full tier must pass on a change before it merges.
On GitHub a draft pull request cannot be merged, and a pull request that is ready runs the full tier on every push and when it is marked ready.
The check `ci-gate` reports whether it passed ([Merge gate](#merge-gate)); a repository rule that requires it enforces the merge rule, and choosing that rule is the owner's decision.
Until such a rule exists a ready pull request can be merged while its full run is still pending or after it failed.
Even with it, an administrator can change the rule, a bypass actor of the rule can merge past it, and a merge does not rerun the full tier on the merged result before it lands (a merge queue would).

## Merge gate

[`.github/workflows/ci.yml`](../.github/workflows/ci.yml) is the only workflow that pull requests, merges to `main` and the nightly schedule start.
It calls `docs.yml`, `host.yml`, `zephyr.yml`, `psa-crypto.yml`, `hab-signing.yml`, `secret-scan.yml`, `web.yml`, `coverage.yml` and `framework.yml` as reusable workflows, and its last job, `ci-gate`, needs all of them.
Each called workflow can still run alone by hand. The [wolf suites](#wolf-suites) run only by hand and are not part of the gate.

- `ci-gate` passes only when every called job concluded `success`; a failed, cancelled or skipped job fails it ([`scripts/ci/ci_gate.py`](../scripts/ci/ci_gate.py)). It runs with `always()`, so it also reports when a job before it failed or the run was cancelled.
- Every job runs for every change. A job whose tier selected no check skips its steps after the plan and succeeds, so the [selection rules](#selection-rules) replace path filters, which would leave a required check pending.
- A called workflow reports `success` to `ci-gate` when one of its own jobs is skipped by a condition, so no job in a called workflow has one, except the Zephyr summary's `always()`.
- A fast run, from a draft pull request or a manual run with tier `fast`, reports the gate as `ci-gate (fast)`. Only a full or nightly run reports `ci-gate`, so a draft's pass never satisfies a rule that requires `ci-gate` on the same commit.
- A called job's check name starts with the name of the job that calls it, for example `zephyr / zephyr io`.
- A coverage job fails `ci-gate` when its instrumented build or its tests fail, and the Host job also when its [coverage gate](../tests/suites.md#test-coverage) fails. A failed report step only leaves a warning; the gate then fails, because nothing was measured.
- [`tests/build/test_ci_gate.py`](../tests/build/test_ci_gate.py) fails when another workflow runs for pull requests, a called workflow is not called or not needed by `ci-gate`, a called job gains a condition or a path filter returns.

| Part | Basis |
| --- | --- |
| Required status checks and auto-merge | Standard GitHub features: [troubleshooting required status checks](https://docs.github.com/en/pull-requests/collaborating-with-pull-requests/collaborating-on-repositories-with-code-quality-features/troubleshooting-required-status-checks), [automatically merging a pull request](https://docs.github.com/en/pull-requests/collaborating-with-pull-requests/incorporating-changes-from-a-pull-request/automatically-merging-a-pull-request) |
| One workflow calling the others | Standard: [reusing workflow configurations](https://docs.github.com/en/actions/reference/workflows-and-actions/reusing-workflow-configurations) |
| A job with `needs` and `always()` as the only required check | Documented but optional: built from documented features ([workflow syntax, `needs`](https://docs.github.com/en/actions/reference/workflows-and-actions/workflow-syntax)); one aggregate check is this project's choice |
| Another name for fast runs | Project-specific: a job name may use the `github` and `inputs` contexts ([contexts](https://docs.github.com/en/actions/reference/workflows-and-actions/contexts)) |
| Host coverage on every ready pull request | Project choice, the owner's decision of 28 November 2026 ([ADR-0009](decisions/0009-tiered-ci.md#t11-host-coverage-in-the-full-tier)); whether coverage per change is common practice is not verified |
| One Host line-coverage gate for Core and the framework | Project policy, the owner's decision of 2 December 2026 ([ADR-0009](decisions/0009-tiered-ci.md#t12-one-host-coverage-gate)); the threshold check is modelled on gcovr's documented `--fail-under-line` |

Limits:

- A pull request can change `ci.yml`, or add a workflow with a job named `ci-gate`, and so pass its own gate, as with any check that a workflow reports; review of `.github/` changes is the guard.
- When a ready pull request is turned into a draft and back without a new commit, the earlier full run's `ci-gate` stays on that commit while the new run works. Which of two same-named checks GitHub uses is not documented.
- A pull request opened before `ci.yml` existed reports no `ci-gate` until it gets a new commit or is rebased.

To enforce the gate, a ruleset on the default branch requires the status check `ci-gate` from GitHub Actions. Auto-merge then waits for it.

## Jenkins

The root [`Jenkinsfile`](../Jenkinsfile) is a declarative Multibranch Pipeline with nine stages in a fixed order.
Each job of the map file runs as one parallel stage inside `Build and Test` or `Code Analysis`.
A job stage checks the repository out as `<stage workspace>/crux` and runs [`scripts/ci/jenkins/run-job.sh`](../scripts/ci/jenkins/run-job.sh), which installs the job's pinned tools, prepares the west workspace and calls the entry point.
Most job stages run in the [CI image](#ci-image). The four web jobs and `framework-devcontainer` run on their agent instead, which needs the tools that [Set up a Jenkins job](#set-up-a-jenkins-job) step 1 lists.
A build stops after 3 hours. What a build keeps, and for how long, is in [Archived files](#archived-files).
Docker Pipeline runs the job container as the agent's user (`-u` with its user and group IDs) and does not pass the agent's `HOME`, so the image need not know that user. Two settings make that work for any user ID:

- A folder on the agent, mounted at `/opt/crux-cache`, keeps the Zephyr SDK between builds. [`scripts/ci/jenkins/cache-dir.sh`](../scripts/ci/jenkins/cache-dir.sh) creates it as the agent's user before the container starts, so that user owns it. The folder is `$HOME/.cache/crux-ci` of the agent's user, or the absolute path in `CRUX_CI_AGENT_CACHE`. To override it, set `CRUX_CI_AGENT_CACHE` as an environment variable in the node's configuration, or as a global or folder environment variable when every agent uses the same path.
- `HOME` in the container is `<stage workspace>`, which the stage removes at its end.

The container also gets `<stage workspace>` at the same path, because the job writes its tools and the west workspace there; Docker Pipeline mounts only the checkout and its `@tmp` folder.
Both mounts carry the options `rw,z`, as Docker Pipeline's own mounts do, so an agent with SELinux relabels them for the container.
A stage workspace or cache path with a single quote stops the job with an error.

### Archived files

Each job stage archives these files with `archiveArtifacts` before it removes its workspace, also when the job fails. A path is relative to the checkout; a job that does not write a file archives nothing for it.
The step keeps `allowEmptyArchive: true`, because most jobs, and every job whose tier selects none of its checks, write none of these SBOMs, and without it `archiveArtifacts` fails the build when no file matches.

| Path | What | Written by |
| --- | --- | --- |
| `build/ci/` | The JUnit report and the log of each check ([Entry point](#entry-point)) | Every job |
| `build/base/spdx/` | The SPDX 2.3 SBOM of the framework base image | Check `base-sbom`, job `framework-base`, full and nightly tiers |
| `build/zephyr/core-product/spdx/` | The SPDX 2.3 SBOM of the Core product sample board build | Check `product-template`, job `zephyr-smoke`, full and nightly tiers |
| `build/zephyr/core-product/spdx3/` | The SPDX 3.0 SBOM of the same build | Check `product-template` |
| `web/crux-web.cdx.json` | The CycloneDX SBOM of the web client's dependencies | Check `web-client-sbom`, job `web-client`: in the full tier when a changed file matches the `web-ui` scope, in the fast tier when the change touches the `web-ui` component, and in every nightly build |

Code Analysis archives `build/ci/` and Prepare CI Image archives `build/ci/ci-image.txt`.

Jenkins keeps archived files as long as it keeps their build. `buildDiscarder(logRotator(numToKeepStr: '30'))` in the `Jenkinsfile` keeps the last 30 builds of each branch and change request, with their logs and archived files; how long that is depends on how often each branch builds. A Multibranch Pipeline makes one job for each branch and change request, so a branch job that Jenkins removes takes its builds with it; when that happens is a setting of the Jenkins job, not of the `Jenkinsfile`. The retention period is the owner's decision. This archive is a CI record, not the store of release SBOMs: a product keeps its release SBOMs itself ([Product composition](product-composition.md#sbom)). These SBOM files can carry site details such as internal repository URLs, so check them before you publish them or give them to a customer. The Publish stage sends them unreduced, to the private development feed only ([Azure Artifacts](#azure-artifacts)).

These SBOMs are not archived:

- The SBOMs of the release dry run (`framework-release`), the product integration image (`framework-product-integration`, nightly) and the starter image's board build (`template-board-build`, nightly). Those checks write outside the checkout, under `${RUNNER_TEMP:-/tmp}`, which is `/tmp` on Jenkins, and `archiveArtifacts` archives only files in the workspace.
- The MCUboot SBOM of [`scripts/write-mcuboot-spdx.py`](../scripts/write-mcuboot-spdx.py). No CI check runs that script.

Sources: [`archiveArtifacts`](https://www.jenkins.io/doc/pipeline/steps/core/) (standard: comma-separated Ant patterns relative to the workspace; files outside the workspace cannot be archived; artifacts are kept as long as the build log), [`buildDiscarder`](https://www.jenkins.io/doc/book/pipeline/syntax/) (standard: keeps artifacts and console output of the given number of recent runs) and [Multibranch Pipeline](https://www.jenkins.io/doc/book/pipeline/multibranch/) (standard: one item for each branch with a `Jenkinsfile`).

### Stages

| # | Stage | Content today |
| --- | --- | --- |
| 1 | Checkout | The pipeline's checkout, then the [pre-check](#pre-check) of the agent |
| 2 | Prepare CI Image | [`scripts/ci/jenkins/ci-image.sh`](../scripts/ci/jenkins/ci-image.sh) `prepare` pulls or builds the [CI image](#ci-image), pushes a new one from the default branch, checks its tools, records its digest in `build/ci/ci-image.txt` and hands its reference to the later stages |
| 3 | Build and Test | Every job of `scripts/ci/checks.toml`, one parallel stage each, for the tier of the build, and on request the [wolf suites](#wolf-suites); the `coverage-host` stage holds the [coverage gate](../tests/suites.md#test-coverage) |
| 4 | Code Analysis | The `sonar` stage for every build: the `coverage-host` job again, for the report, then the [SonarCloud](#sonarcloud) analysis of the first-party C code; a job failure after the report, such as the gate, still sends the analysis and then fails the stage |
| 5 | Quality Gate | Passes only when the quality gate of this build's analysis is `OK` |
| 6 | Security Scan | No content yet |
| 7 | Package | No content yet |
| 8 | Sign | No content yet |
| 9 | Publish | Provisional: in a build of `main` with the settings of [Azure Artifacts](#azure-artifacts) set, sends this build's archived JUnit reports and SBOMs, and development images when their package is named, to an internal Azure Artifacts development feed; otherwise not built |

The job stages keep the job ids as their names, for example `Build and Test / zephyr-io`.

### Stage switches

`stageModes()` at the top of the `Jenkinsfile` is the one place that sets each stage:

| Mode | A failure in the stage | Shown as |
| --- | --- | --- |
| `blocking` | Fails the stage and the build | Red |
| `warning` | Marks the stage and the build `UNSTABLE`; the next stages run | Yellow |
| `off` | The stage is skipped before it takes an agent | Grey (skipped); the build is marked `UNSTABLE` when the stage has content |

| # | Stage | Default | Why this default |
| --- | --- | --- | --- |
| 1 | Checkout | `blocking` | A build without its sources or with a blocked required host cannot pass |
| 2 | Prepare CI Image | `blocking` | Every job stage needs the image |
| 3 | Build and Test | `blocking` | The full tier is the gate before merge ([Merge rule](#merge-rule)) |
| 4 | Code Analysis | `warning` | Making the SonarCloud analysis block a merge is a decision still open; the Host coverage gate blocks in Build and Test |
| 5 | Quality Gate | `warning` | Making the gate block a merge is a decision still open; until SonarCloud is set up the stage fails, so the build is `UNSTABLE` |
| 6 | Security Scan | `off` | No content yet |
| 7 | Package | `off` | No content yet |
| 8 | Sign | `off` | No content yet |
| 9 | Publish | `warning` | The stage has never run against a feed, so a failed upload must not fail a `main` build yet; without its settings the stage is not built and changes nothing |

Rules:

- A stage that is off or did not run never shows green: Jenkins shows it as skipped, and a stage with content that is off marks the whole build `UNSTABLE`.
- A stage without content can only be `off`. Any other mode fails the build before any stage runs, and its steps fail if they ever run.
- A switch other than `blocking`, `warning` or `off`, or a switch for a name that is not a stage, fails the build before any stage runs: the `when` of Checkout, the first stage, checks every switch.
- An abort or a timeout still stops the build in `warning` mode.
- The build log ends with every stage's switch.
- A job stage whose tier selects no check shows as not built (grey) and sets nothing up; the build result stays as it is. Publish does the same when it has nothing to do.

To change a switch, edit `stageModes()` and the defaults in [`tests/build/test_jenkins_pipeline.py`](../tests/build/test_jenkins_pipeline.py) in the same change; that test also keeps the table above equal to the file.
To give a stage content, remove it from `stagesWithoutContent()`, replace its `noContent` step with a call of a repository script, and update the two tables.

### Pre-check

[`scripts/ci/jenkins/pre-check.sh`](../scripts/ci/jenkins/pre-check.sh) reports whether an agent reaches what a build needs, before a build fails on it.
The Checkout stage runs it on every build. Run it by hand on a new agent from the repository root:

```sh
scripts/ci/jenkins/pre-check.sh
```

| Target | Default | Checks | Required by default |
| --- | --- | --- | --- |
| `github` | `https://github.com` | HTTPS answer. Builds fetch Zephyr, its modules, the SDK and GoogleTest from GitHub | Yes |
| `releases` | A GitHub release download: the Zephyr SDK checksum file | The first byte, following redirects, with an HTTP 2xx answer. GitHub redirects release downloads (the Zephyr SDK, gitleaks, grype) to another host, `release-assets.githubusercontent.com` today; a proxy can block it while `github.com` passes. The line names the host that answered last | Yes |
| `bitbucket` | `https://bitbucket.org` | HTTPS answer | No |
| `pypi` | `https://pypi.org/simple/` | HTTPS answer. The jobs install pinned Python tools | Yes |
| `registry` | `https://mcr.microsoft.com/v2/` | HTTPS answer of the base image registry | Yes |
| `scanner` | `https://binaries.sonarsource.com/` | HTTPS answer. The CI image build downloads the SonarScanner CLI from it | Yes |
| `sonarcloud` | `https://sonarcloud.io` | HTTPS answer | No |
| `docker` | — | The Docker daemon answers the agent's user, with BuildKit (`docker buildx`); the Dockerfile uses `RUN --mount` | Yes |
| `disk` | 50 GiB in the current folder | Free space | Yes |
| `ca` | Agent trust store | No host failed certificate checks; when `CRUX_PRECHECK_CA_FILE` is set, that file holds a PEM certificate | Yes |

A host counts as reachable when it answers with HTTP 2xx, 3xx or 401; for `releases`, only 2xx after the redirects. Any other answer, or a DNS, connection, timeout, TLS or certificate error, is a failure, and the line names the cause.
A required target that fails prints `FAIL` and fails the script; another target prints `warn`. A target whose URL is set to the empty string prints `skip`, and fails when it is required.
The output shows host names only: no user name, password, path or proxy setting.

| Setting | Effect |
| --- | --- |
| `CRUX_PRECHECK_GITHUB_URL`, `CRUX_PRECHECK_RELEASES_URL`, `CRUX_PRECHECK_BITBUCKET_URL`, `CRUX_PRECHECK_PYPI_URL`, `CRUX_PRECHECK_REGISTRY_URL`, `CRUX_PRECHECK_SCANNER_URL`, `CRUX_PRECHECK_SONAR_URL` | The URL to check, such as your mirror or `https://registry.example.com/v2/`; empty skips the target |
| `CRUX_PRECHECK_REQUIRED` | The targets that fail the script, separated by spaces; default `github releases pypi registry scanner docker disk ca` |
| `CRUX_PRECHECK_CA_FILE` | Your organisation's root CA as PEM, checked when set |
| `CRUX_PRECHECK_DISK_PATH`, `CRUX_PRECHECK_MIN_DISK_GIB` | The folder whose free space is checked, and the minimum in GiB |
| `CRUX_PRECHECK_TIMEOUT` | Seconds per host, default 15 |

Set them as environment variables of the agent. The checks run on the agent itself, not in the CI image, so they see the agent's network, proxy and trust store.

### Set up a Jenkins job

Replace every `example` value with your own. This repository holds no host name, credential ID or certificate of any organisation.

1. **Agents.** Linux agents with Docker Engine and the buildx plugin, the agent's user in the `docker` group, and enough disk for the image and one west workspace per parallel stage. The agent's user can have any user ID; the job cache lives in its home folder unless `CRUX_CI_AGENT_CACHE` names another folder that the user owns ([Jenkins](#jenkins)). The four web jobs need an agent labelled `crux-web` with Node.js, npm and Google Chrome, and Python 3.11 or later as `python3`; the Dev Container has neither Node.js nor Chrome. They run on the agent, not in the CI image. The Node.js version is `engines.node` in the job's `package.json`: `web/api/lint/package.json` for `web-specification`, `samples/web/angular/package.json` for `web-angular`, and `web/package.json` for the other web jobs. GitHub CI installs the same version, because its `setup-node` step reads the same file. `run-job.sh` checks that `npm` exists, and `google-chrome` for `web-browser`. It stops a web job before its checks when `node --version` on the agent differs from that version; it installs nothing, so the agent must provide it. The `framework-devcontainer` stage builds the Dev Container image itself, so it needs an agent labelled `docker` with Docker and Python 3.11 or later. Agents for job stages run directly on the host, not in a container, because the job containers mount a host path.
2. **Job.** Create a Multibranch Pipeline with your repository as the branch source, discovering branches and change requests; for Bitbucket Cloud, the source is Bitbucket from the Bitbucket Branch Source plugin. The script path is `Jenkinsfile`. The checkout must also fetch the target branch: without it the change is unknown and the full set runs. The job container cannot fetch it later, because the checkout credential does not reach it. The Bitbucket source fetches only the built branch for a branch build, and the target branch of a pull request only with the merge strategy ([`BitbucketGitSCMBuilder.java`](https://github.com/jenkinsci/bitbucket-branch-source-plugin/blob/master/src/main/java/com/cloudbees/jenkins/plugins/bitbucket/BitbucketGitSCMBuilder.java)). So add the behaviour **Specify ref specs** with `+refs/heads/*:refs/remotes/@{remote}/*`, which fetches every branch (not verified on a server).
3. **Credentials.** Create the ones you use. The pipeline reads their IDs from the Jenkins environment variables below, never from this repository.

   | Purpose | Jenkins credential kind | Example ID | Environment variable |
   | --- | --- | --- | --- |
   | Read the repository (Bitbucket Cloud) | Secret text: a repository or workspace access token with read access to repositories. Or username with password: a user API token with read access to workspace, project, repositories and pull requests, and the Atlassian account e-mail, not the user name, as the user name. App passwords are not supported | `example-scm-read` | None: the branch source |
   | Pull and push the CI image | Username with password | `example-registry` | `CRUX_CI_REGISTRY_CREDENTIALS` |
   | SonarCloud token | Secret text | `example-sonar-token` | `CRUX_SONAR_CREDENTIALS` |
   | Organisation root CA | Secret file | `example-org-ca` | `CRUX_CI_ORG_CA_CREDENTIALS` |
   | Publish to Azure Artifacts (optional) | Secret text: an Azure DevOps personal access token ([Azure Artifacts](#azure-artifacts)) | `example-azure-artifacts` | `CRUX_AZURE_ARTIFACTS_CREDENTIALS` |

   The repository credential of the branch source also checks out the sources. To check out over SSH instead, add the behaviour **Checkout over SSH** with an SSH username with private key credential; the scan still uses the token. These kinds follow the plugin's [user guide](https://github.com/jenkinsci/bitbucket-branch-source-plugin/blob/master/docs/USER_GUIDE.adoc).
4. **Triggers.** Bitbucket Cloud sends its webhooks from Atlassian's network to `<Jenkins URL>/bitbucket-scmsource-hook/notify`, so that URL must be reachable from the internet, and your firewall may have to allow Bitbucket Cloud's IP addresses ([Manage webhooks](https://support.atlassian.com/bitbucket-cloud/docs/manage-webhooks/)). Jenkins registers the webhooks itself when **Manage hooks** is on in the Bitbucket endpoint of the system configuration; its credential then also needs read and write access to webhooks. When Bitbucket Cloud cannot reach Jenkins, turn on **Scan Multibranch Pipeline Triggers**, **Periodically if not otherwise run** in the job instead ([Multibranch Pipelines](https://www.jenkins.io/doc/book/pipeline/multibranch/)); a build then starts up to one interval after a push. Do not turn on the webhook's **Skip certificate verification**; give Jenkins a publicly trusted certificate.
5. **Environment.** Set the Jenkins URL in the system configuration. Jenkins sets `JENKINS_URL` only then ([Using a Jenkinsfile](https://www.jenkins.io/doc/book/pipeline/jenkinsfile/)). Without it, `auto` treats every build as a local run: `fast` against `origin/main`, also for a change request, `main` and the nightly timer. Then set the variables of [CI image](#ci-image) and [SonarCloud](#sonarcloud) as global or folder environment variables in Jenkins. For these variables, empty or unset means not used.
6. **CA.** Where a proxy re-signs HTTPS, the agent itself must trust your root CA: its operating system trust store for checkout and the pre-check, and the Docker daemon for image pulls. For the CI image, set `CRUX_CI_ORG_CA_CREDENTIALS` ([Organisation CA](#organisation-ca)).
7. **Registry.** The image's base comes from `mcr.microsoft.com`. Behind a mirror, set `CRUX_PRECHECK_REGISTRY_URL` to it. Setting up the registry for the CI image is your organisation's task; give the pipeline its address in `CRUX_CI_REGISTRY`.
8. **SonarCloud.** Do the steps in [Before the first analysis](#before-the-first-analysis).
   **Azure Artifacts** is optional and provisional: leave its variables unset until [Azure Artifacts](#azure-artifacts) is set up.
9. **Stage switches.** Start with the defaults. Run the pre-check on each agent, then build a branch and a change request before relying on the job. Until SonarCloud is set up, Code Analysis and Quality Gate fail in `warning` mode, so a build whose other stages pass ends `UNSTABLE`, not `SUCCESS`; that result is expected ([Stage switches](#stage-switches)).

### CI image

[`scripts/ci/jenkins/ci-image.sh`](../scripts/ci/jenkins/ci-image.sh) gives every job stage the same image: the `ci` stage of `.devcontainer/Dockerfile`, built with `--target ci --build-arg CRUX_JLINK=0`.
The `ci` stage adds the tools that only CI uses (the SonarScanner CLI) to the shared `base` stage. The Dev Container builds the `dev` stage, the last one and so the default, which has no scanner; BuildKit skips the `ci` stage there.
The image is rebuilt only when its inputs change.

- **Tag.** `ci-` and 20 hexadecimal digits of a SHA-256 over the inputs: the Git blob ids of the tracked files under `.devcontainer/` except `devcontainer.json` and `*.md`, the build argument, the target, and the SHA-256 of the organisation CA when one is set. A README edit keeps the tag; a Dockerfile edit changes it.
- **With a registry.** Prepare CI Image pulls the tag, or builds it when it is missing. Only a build of the default branch pushes it (`CRUX_CI_IMAGE_PUSH`); a change request or another branch with new image inputs builds on its agents and pushes nothing. Prepare CI Image records the reference, the registry digest, the image ID and whether it pushed in `build/ci/ci-image.txt`, archived with the build, and the job stages pull that reference. A job stage builds on its agent only when the pull fails.
- **Without a registry.** Each agent builds the tag once and reuses it; nothing is pushed.

| Environment variable | Effect |
| --- | --- |
| `CRUX_CI_REGISTRY` | Registry host and path, such as `registry.example.com/team`, without a scheme. Empty: no registry |
| `CRUX_CI_REGISTRY_CREDENTIALS` | ID of the registry credential; the pipeline logs in with `docker.withRegistry` |
| `CRUX_CI_IMAGE_REPOSITORY` | Image name in the registry, default `crux-ci` |
| `CRUX_CI_ORG_CA_CREDENTIALS` | ID of the secret file credential of your root CA ([Organisation CA](#organisation-ca)) |
| `CRUX_CI_IMAGE` | Set by Prepare CI Image for the job stages; a value set in Jenkins is replaced. Do not set it |

**Regular rebuild.** Build the default branch with the parameter `REBUILD_IMAGE` at least once a month and after a security advisory for a package in the image. Prepare CI Image then builds with `--no-cache`, so every step runs again and picks up the current Ubuntu packages that the Dockerfile does not pin. It also passes `--pull`, but the Dockerfile pins the base image by digest, so the base stays the same. It pushes the image under the same tag and records the new digest. To update the base image or a pinned tool, change the Dockerfile; that changes the tag.
The pipeline has no timer for this rebuild. To schedule it, add a timer that sets `REBUILD_IMAGE` (for example with the Parameterized Scheduler plugin, not verified) or a separate Jenkins job.

#### Organisation CA

When `CRUX_CI_ORG_CA_CREDENTIALS` is set, `ci-image.sh` copies the secret file to `.devcontainer/certs/ci-org-ca.crt` just before `docker build` and removes it right after, also when the build fails or is stopped.
The image build installs it as described in [Organisation root CA folder](../.devcontainer/certs/README.md); the build log prints the subject of each CA it installs, not the file.
The file never reaches a job container, Git (the folder is ignored) or the archived files; `build/ci/ci-image.txt` only says whether a CA was given.
If a file of that name is already in the workspace, the script stops and keeps it.

### SonarCloud

The `sonar` stage of Code Analysis runs [`scripts/ci/jenkins/sonar.sh`](../scripts/ci/jenkins/sonar.sh) in the CI image:

1. It runs the `coverage-host` job with the tier `nightly`. The job's checks are in the full tier and skip documentation-only changes; the `nightly` tier selects them for every build, so a fast branch build measures Host coverage too. The token is removed from that job's environment. The job ends with the coverage gate, which blocks in the `coverage-host` stage of Build and Test; when the job fails after its report exists, the script goes on, sends the analysis and fails at the end with the job's exit status.
2. It converts the gcovr reports of the components and, when it exists, of the framework to SonarQube's generic coverage format (`build/ci/sonar/coverage.xml`).
3. It configures, without building, the framework host tests (`tests/framework/host`) for their compilation database and adds it to the one of the coverage build, `build/coverage/host/compile_commands.json`, in `build/ci/sonar/compile_commands.json`; the scanner reads one database.
4. Without the settings below, it fails here: Host coverage ran and no analysis was sent. The stage is then never green.
5. It runs `sonar-scanner` from the CI image with [`sonar-project.properties`](../sonar-project.properties) and that compilation database. The `ci` stage of the Dockerfile installs the scanner with its version and the published SHA-256 of each platform's archive pinned and checked; it downloads from `binaries.sonarsource.com`.

Scope: the C code under `components/` and `framework/` as main code; the C and C++ tests under `tests/` as test code, which is analysed with test rules and does not count towards coverage. Of the framework, only the sources that its host tests build are in the database, and their coverage comes from the framework report of the same `coverage-host` job. SonarCloud analyses the files that are both in the compilation database and in this scope, so files the build fetched, such as GoogleTest, are not analysed. Samples, templates, Python and TypeScript are out of this first scope; change `sonar-project.properties` to widen it.

The project uses the built-in quality gate, Sonar way, on new code. In a change request, new code is the change against its target. On the default branch, new code is what changed since the last version: the pipeline passes `sonar.projectVersion` from `components/base/include/crux/version.h`.

| Environment variable | Effect |
| --- | --- |
| `CRUX_SONAR_ORGANIZATION`, `CRUX_SONAR_PROJECT_KEY` | Your SonarCloud organisation and project keys |
| `CRUX_SONAR_GATE_MODE` | `scanner` (default): the scanner waits for the gate (`sonar.qualitygate.wait`). Exit status 0 hands `OK` to Quality Gate; a failure after the upload hands `NOT_PASSED` (the gate failed or the wait timed out; the scanner log says which). `webhook`: Quality Gate waits through the SonarQube plugin (`waitForQualityGate`), for up to 15 minutes |
| `CRUX_SONAR_CREDENTIALS` | `scanner` mode: ID of the token credential, passed as `SONAR_TOKEN` |
| `CRUX_SONAR_SERVER` | `webhook` mode: the name of the SonarQube server in the Jenkins configuration, used with `withSonarQubeEnv` |
| `CRUX_SONAR_HOST_URL` | `scanner` mode: default `https://sonarcloud.io` |
| `CRUX_SONAR_GATE_TIMEOUT` | Seconds the scanner waits for the gate, default 300 |
| `CRUX_SONAR_PROJECT_VERSION` | Overrides the version from `version.h` |
| `CRUX_SONAR_SCANNER` | The scanner command, default `sonar-scanner` of the CI image |

A change request passes `sonar.pullrequest.key`, `.branch` and `.base` from the Branch Source variables; other builds pass `sonar.branch.name`.

#### Before the first analysis

1. Create the project in SonarCloud, bound to your repository.
2. Set its new code definition to **Previous version** before the first analysis. SonarCloud sets no organisation default; with this definition the new code period starts at the first analysis of each `sonar.projectVersion` ([About new code](https://docs.sonarsource.com/sonarqube-cloud/standards/about-new-code/)).
3. Keep the quality gate **Sonar way**, the built-in default.
4. If the project has automatic analysis on, turn it off, because this pipeline sends a CI-based analysis (not verified against a live project).
5. Set the environment variables, and for `webhook` mode a webhook from SonarCloud to `<your Jenkins>/sonarqube-webhook/`.
6. Build the default branch once, then a change request, and check that Code Analysis shows the coverage and Quality Gate shows the gate.

Which subscription plan, gate mode and scope apply are open decisions; see [Limits](#limits).

### Azure Artifacts

Status: provisional. The Publish stage has never run on a Jenkins server or against an Azure Artifacts feed. Until the variables below are set, it does nothing.

**Scope (owner decision of 27 December 2026).** Each build of `main` may send its development outputs to one internal development feed without a further approval. Development images may go to that private feed only, never to a public repository or to GitHub. Releases, a release feed and a product signing key are outside this decision. The pipeline cannot check whether a feed is private or for development, so `CRUX_AZURE_ARTIFACTS_FEED` must name such a feed.

**What it does.** In a build of `main` with every required variable set, the Publish stage does these steps:

1. When `CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE` is set, it takes any agent with Docker and builds the development images in the [CI image](#ci-image) with [`scripts/ci/jenkins/build-dev-image.sh`](../scripts/ci/jenkins/build-dev-image.sh). They reach the next step in a Jenkins `stash`, which ends with the build. They are never archived.
2. It takes an agent labelled `azure-cli`, checks the repository out and copies this build's archive ([Archived files](#archived-files)) into `build/publish/archive/` with the `unarchive` step.
3. [`scripts/ci/jenkins/publish-azure-artifacts.sh`](../scripts/ci/jenkins/publish-azure-artifacts.sh) copies the allowed files below into fresh folders, sends each folder as one Universal Package with `az artifacts universal publish`, downloads the package again and compares the SHA-256 of every file.

**What the packages hold.** Each package holds `SHA256SUMS`, the hash of every other file in it.

- The package `CRUX_AZURE_ARTIFACTS_PACKAGE` holds only these archive paths, unchanged; each is there when the build wrote it:
  - `build/ci/*.junit.xml`: the JUnit report of each job;
  - `build/base/spdx/`, `build/zephyr/core-product/spdx/`, `build/zephyr/core-product/spdx3/` and `web/crux-web.cdx.json`: the SBOMs.
- The package `CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE` holds the starter image of `templates/product/` for the reference board: `app.signed.bin`, `mcuboot.bin` and `README.txt`. No ELF, map or key goes with them. **Never program these images:** they are signed with MCUboot's published development key ([Signed release](product-release.md#signed-release-with-sysbuild-and-mcuboot)).

The check logs (`build/ci/logs/`), the SonarCloud files (`build/ci/sonar/`) and `build/ci/ci-image.txt` stay in Jenkins, because they can carry agent paths, site URLs and the registry address. The SBOMs can also hold absolute build paths and internal repository URLs. They go out unreduced, which is acceptable only because the feed is private: check them before they leave that feed.

An archive with none of the allowed files fails the stage. So does a failed image build, and then the build sends no package at all. The packages go out one after the other, so when the image package fails after the first one, the reports and SBOMs of that version stay in the feed without images.

**When it does nothing.** A change request build (forks included), a build of another branch, or a build where a required variable is empty marks the stage not built (grey), prints why, and takes no agent; the build result stays as it is. A failure in the stage marks the build `UNSTABLE` ([Stage switches](#stage-switches)). When the variables are set but no agent has the label `azure-cli`, the stage waits in the queue until the 3-hour build timeout aborts the build, so set up the agent before the variables. The image build sets up its own west workspace and counts towards the same timeout.

**Version.** Both packages of a build have the version `<MAJOR.MINOR.PATCH from components/base/include/crux/version.h>-dev.<UTC time>.g<first 8 hex digits of the commit>`, for example `1.4.2-dev.20270104153000.g01234567`. It is always a pre-release. The package description holds the full commit and the Jenkins build number. Azure Artifacts never accepts a version twice, not even after a deletion of its package, so the version holds the time: Jenkins build numbers start again when the job is created again.

| Environment variable | Effect |
| --- | --- |
| `CRUX_AZURE_ARTIFACTS_ORGANIZATION` | Required. The organisation URL, `https://dev.azure.com/<organisation>` or `https://<organisation>.visualstudio.com`. The script refuses any other address, because the token goes there |
| `CRUX_AZURE_ARTIFACTS_PROJECT` | The project of a project-scoped feed. Empty: a feed of the organisation |
| `CRUX_AZURE_ARTIFACTS_FEED` | Required. The name of the private development feed |
| `CRUX_AZURE_ARTIFACTS_PACKAGE` | Required. The package name: lowercase letters and digits, separated by single dashes, underscores or periods |
| `CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE` | The package name of the development images, by the same rule and different from the one above. Empty: no image is built or sent |
| `CRUX_AZURE_ARTIFACTS_CREDENTIALS` | Required. ID of the secret text credential with the token. The pipeline binds it as `AZURE_DEVOPS_EXT_PAT` only around the publish script, on the agent; it never reaches a job container |

**What Azure DevOps must provide.** Universal Packages exist in Azure DevOps Services only, not in Azure DevOps Server; this section assumes Services.

1. A private development feed for Crux, best in a project of its own, and the package names. The free storage is 2 GiB for the whole organisation; when it is full, nothing can be published until billing is set up.
2. An identity with the **Feed Publisher (Contributor)** role on that feed, and a personal access token of it, scoped to that organisation with **Packaging (read and write)** only and a short lifetime, stored as the Jenkins credential above, with an owner who rotates it. Store that credential in the folder of the Crux job, not as a global credential. Feed Owners can delete packages, and Project Collection Administrators and Azure Artifacts Administrators are Feed Owners of every feed in the project, so keep these roles to few people. Do not use a global token (**All accessible organizations**): Azure DevOps is retiring them. Microsoft prefers a service principal or managed identity to any token. The stage does not support one yet, because it is not verified that this command accepts it, so the token is an interim choice.
3. Agents labelled `azure-cli` with the Azure CLI 2.10.1 or later and its `azure-devops` extension 0.14.0 or later installed. On its first publish the CLI downloads a helper tool, ArtifactTool, from a URL that the service returns; the download is not pinned to a version or hash, so prefer a reviewed copy on the agent, named by `AZURE_DEVOPS_EXT_ARTIFACTTOOL_OVERRIDE_PATH` in the agent's environment. The agent also needs `sha256sum`. Use these agents for nothing else: set the node's **Usage** to **Only build jobs with label expressions matching this node**, and give them their own operating system user and home folder, or a fresh machine for each build. Other stages run change request code on the agent itself, and that code could replace the Azure CLI and read the token.

Not covered yet: installing pip or npm packages through a feed, signing with a product or team key, release packages, promotion to a feed view, and the long-term record of release evidence. A feed owner can delete packages, so this feed is not that record.

### Common errors

| Message or symptom | Cause | Action |
| --- | --- | --- |
| Pre-check: `cannot resolve`, `cannot connect`, `no answer` or `answered HTTP 403` | DNS, firewall or proxy blocks the host | Allow the host for the agent, or set its URL setting to your mirror |
| Pre-check: `the certificate of <host> is not trusted` | A proxy re-signs HTTPS with a CA the agent does not trust. The required `ca` target then fails too, even when the host itself is optional | Add your root CA to the agent's trust store |
| Pre-check: `the proxy asks for authentication` | The proxy needs credentials | Give the agent proxy credentials |
| Pre-check: `releases` fails while `github` passes | A proxy or firewall allows `github.com` but blocks the host that GitHub redirects release downloads to; the line names it | Allow that host for the agent, or set `CRUX_PRECHECK_RELEASES_URL` to your mirror |
| `the agent's user cannot create or write <folder>` | The job cache folder belongs to another user, or its parent is not writable | Give the agent's user the folder, or set `CRUX_CI_AGENT_CACHE` to a folder it owns |
| Pre-check: `the Docker daemon does not answer this user` | Docker is stopped, or the user is not in the `docker` group | Start Docker, or add the user to the group |
| Pre-check: `has no BuildKit (buildx)` | The buildx plugin is missing | Install the Docker buildx plugin |
| `the CI image did not build` | Dockerfile, CA or proxy problem during `docker build` | Read the build output above it; run the pre-check |
| `job <web job> needs Node.js <version> (engines.node in <file>, as on GitHub), and the agent has <version>` | The `crux-web` agent has another Node.js version first on its `PATH` | Install the named version on the agent and put it first on the `PATH` of the agent's user |
| `job <web job> cannot read engines.node from <file>` | The file is missing, is not JSON, or has no `engines.node` | Restore the exact Node.js version in `engines.node` of that file |
| `the CI image lacks llvm-cov-18` or `job coverage-host needs llvm-cov-18` | The image was built from an older Dockerfile | Rebuild the image from the current `.devcontainer/Dockerfile` |
| `could not pull <image>; building the CI image on this agent` | The registry is unreachable, the tag was never pushed, or the credential cannot pull | Check `CRUX_CI_REGISTRY` and `CRUX_CI_REGISTRY_CREDENTIALS`; a new tag appears after the default branch builds it |
| `the CI image could not be pushed` | The registry credential has no push permission | Give the credential push permission |
| `CRUX_CI_ORG_CA_FILE names no readable file` | The CA credential is missing or empty | Check the secret file credential named in `CRUX_CI_ORG_CA_CREDENTIALS` |
| `SonarCloud is not configured, so no analysis was sent` | The SonarCloud settings are missing | Set the variables in [SonarCloud](#sonarcloud) |
| `the CI image lacks sonar-scanner` | The image was built from an older Dockerfile | Rebuild the image from the current `.devcontainer/Dockerfile` |
| `the scanner then failed with exit status <n>`, then `The quality gate is NOT_PASSED` | The gate failed, or the wait timed out | Read the scanner log; for a failed gate open the analysis and fix the new issues, never add exclusions to pass; for a timeout raise `CRUX_SONAR_GATE_TIMEOUT` |
| `The quality gate is ERROR` (webhook mode) | New code fails Sonar way | Open the analysis and fix the new issues |
| `No analysis result reached the Quality Gate stage` | Code Analysis is off or failed before the analysis | Read the `sonar` stage log |
| `Stage '<stage>' has no content yet, so it cannot be blocking` | A stage without content was switched on | Set it to `off` in `stageModes()` |
| Build `UNSTABLE` with `Stage '<stage>' is off` | A stage with content is switched off | Set it to `blocking` or `warning` when its checks should run |
| Every full check runs on a change request | The checkout lacks the target branch, so the change is unknown | Make the branch source fetch the target branch |
| Publish not built: `Azure Artifacts is not set up (unset: ...)` | Expected until Azure Artifacts is set up for Crux | Set the named variables ([Azure Artifacts](#azure-artifacts)) |
| `this agent has no Azure CLI (az)` or `lacks the azure-devops extension` | The `azure-cli` agent lacks the tools | Install the Azure CLI and its `azure-devops` extension on the agent |
| `nothing to publish: build/publish/archive holds no JUnit report or SBOM` | Build and Test was off or archived nothing | Read the Build and Test stages |
| `GIT_COMMIT is ''` | The checkout returned no commit | Check that the branch source is Git; read the Publish stage log |
| `the publish to Azure Artifacts failed with exit status <n>` | Wrong feed or project, a token without the permission, or full feed storage | Read the Azure CLI output above the message |
| `was sent but could not be downloaded again` or `differs from what this build published` | The feed or the transfer failed after the upload | Do not use that version; the next `main` build publishes a new one |
| `build/publish/images holds no <file>` | The image build did not hand on its files | Read the output of `build-dev-image.sh` in the Publish stage |

### Limits

The Jenkinsfile has not run on a Jenkins server. These points are unverified:

- whether the Bitbucket Cloud branch source passes a draft flag to the pipeline, and what it builds when it skips drafts ([Drafts on Jenkins](#drafts-on-jenkins));
- whether a Multibranch checkout fetches the target branch for `git merge-base`;
- the agent cache folder and `HOME` of the job container on a Jenkins agent: a plain `docker run` showed that the former named volume and `HOME=/` are not writable for a user ID the image lacks, and that an agent-owned folder and a `HOME` in the stage workspace are;
- how each Jenkins view shows a skipped, `NOT_BUILT` or `UNSTABLE` stage, and whether `catchError` accepts `NOT_BUILT` as a stage result;
- whether `agent { node { label '' } }` takes any agent, and whether the later stages see the `CRUX_CI_IMAGE` that Prepare CI Image sets;
- an agent that runs in a container is not supported, because the mount of the stage workspace can hide the checkout (inferred, not tested); the stage workspace and cache mounts have not been tried on a real agent, and their `z` option not on an SELinux host;
- whether `waitForQualityGate` finds the analysis when the scanner's working directory is `build/sonar-work`;
- the Publish stage: whether `unarchive` with the pattern `**` copies every archived file of the build, whether the map that `checkout scm` returns holds `GIT_COMMIT` for the Bitbucket source, whether `az artifacts universal publish` and its ArtifactTool accept the token from `AZURE_DEVOPS_EXT_PAT` on a Jenkins agent, and what the Azure CLI prints; the script was tested only with a stub `az`, and no Azure Artifacts feed was used;
- the image build of the Publish stage: `build-dev-image.sh` was tested only with stubs for the build steps, and `node`, `ws`, `stash` and `unstash` not at all.

Each branch and change request build runs its own branch's `Jenkinsfile`, so a branch that changes the `Jenkinsfile` could bind any credential its job can see, the Azure Artifacts token included (inferred, not verified on a server). The check for `main` prevents mistakes, not misuse; a token with the smallest scope and a short lifetime limits the damage. Code of a change request that runs on an `azure-cli` agent could also reach the token, so keep those agents separate. A person who may replay a `main` build can change its pipeline and publish with the token.

Other open items:

- **The time of a first build on a cold cache is not measured.** It needs the Zephyr SDK download (`bootstrap-zephyr.sh --install-sdk`) and, without a registry that holds the tag, a build of the CI image.
- **The 3-hour build timeout is not checked against a full build.** `Build and Test` has 38 parallel job stages, and agents with few executors queue them.
- **A ThreadSanitizer test can fail in a job container.** ThreadSanitizer needs a memory layout that high address randomisation can break; it then tries to run the test again with randomisation off, through `personality(ADDR_NO_RANDOMIZE)`, and [`scripts/test-mgmt-services.sh`](../scripts/test-mgmt-services.sh) tries `setarch -R`, which uses the same call. Docker's default seccomp profile refuses that call, so in a container both fail. On an agent whose kernel uses many randomisation bits, a lower `vm.mmap_rnd_bits`, for example 28, avoids the failure, but it weakens address space layout randomisation (ASLR) for every process on that agent. That is a change to the agent host, and the Jenkins administrator decides it. Not verified on a Jenkins agent. Sources: [ThreadSanitizer re-exec without ASLR](https://github.com/llvm/llvm-project/commit/0784b1eefa36d4acbb0dacd2d18796e26313b6c5) (standard: upstream LLVM behaviour), [Docker seccomp profiles](https://docs.docker.com/engine/security/seccomp/) and the [default profile](https://github.com/moby/profiles/blob/main/seccomp/default.json) (standard: `personality` is allowed only with a few fixed values, not `ADDR_NO_RANDOMIZE`), [sanitizers report on ThreadSanitizer and high-entropy ASLR](https://github.com/google/sanitizers/issues/1716) (documented but optional: the lower `vm.mmap_rnd_bits` is a workaround in the upstream issue tracker, not in the LLVM manual).

Open decisions that change these defaults:

| Decision | Affects |
| --- | --- |
| Subscription plan | The Free plan analyses only the main branch and pull requests into it, up to 50k lines of private code ([Subscription plans](https://docs.sonarsource.com/sonarqube-cloud/administering-sonarcloud/managing-subscription/subscription-plans/)), and has no pipeline pause, so no `webhook` mode ([Jenkins pipeline pause](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/ci-based-analysis/jenkins/pipeline-pause/)). Other branch builds then fail Code Analysis |
| Webhook from SonarCloud to Jenkins possible | `CRUX_SONAR_GATE_MODE` |
| Agents, executors and labels | `label ''` of the job stages; the time of a full build |
| How the `crux-web` agent gets the pinned Node.js: in the agent's image, or through the Jenkins NodeJS plugin | The agent set-up; `run-job.sh` only checks the version |
| Registry and its credentials | `CRUX_CI_REGISTRY`; without one each agent builds the image. Every build logs in with `CRUX_CI_REGISTRY_CREDENTIALS`, so a push-capable credential is available to change request builds too; a separate pull-only credential for them is not implemented |
| CA and proxy as Jenkins credentials | `CRUX_CI_ORG_CA_CREDENTIALS` |
| Scope beyond `components/` | `sonar-project.properties` |
| Whether Code Analysis and Quality Gate block a merge | Their switches |

Two job stages on one agent without a registry can build the same tag at once; the result is the same image.

Every job stage gets the image and checks the repository out even when its job has nothing selected; the stage then marks itself not built before the set-up. Host coverage adds about 5 minutes of agent time to every build in the `sonar` stage (not re-measured since the framework host tests joined the job), and as much again in the `coverage-host` stage when the tier selects it (the gate); the nightly build also runs `coverage-native-sim`, an hour or more of `native_sim` agent time.

The `changeset` condition of Jenkins is not used: in a change request build it reports the commits since the last build, not the change against the target ([JENKINS-54285](https://issues.jenkins.io/browse/JENKINS-54285)).

### Basis of the Jenkins choices

| Part | Basis |
| --- | --- |
| A skipped stage through `when`, checked before the agent with `beforeAgent true` | Standard: [Pipeline syntax](https://www.jenkins.io/doc/book/pipeline/syntax/) |
| `warning` through `catchError` with `UNSTABLE` and `catchInterruptions: false`; `unstable` for a stage with content that is off | Standard steps: [Pipeline basic steps](https://www.jenkins.io/doc/pipeline/steps/workflow-basic-steps/). The three modes are this project's choice |
| A job stage with no check selected marked `NOT_BUILT` through `catchError` with `stageResult: 'NOT_BUILT'` and `buildResult: 'SUCCESS'` | Documented but optional: `SUCCESS` leaves the build result unchanged ([Pipeline basic steps](https://www.jenkins.io/doc/pipeline/steps/workflow-basic-steps/)); that page gives no full list of stage results, so `NOT_BUILT` there is not verified |
| The nine stage names | Documented but optional: Jenkins names no standard stages; its examples use Build, Test and Deploy ([Using a Jenkinsfile](https://www.jenkins.io/doc/book/pipeline/jenkinsfile/)) |
| Switches in a function, not a global variable | Documented but optional: Jenkins discourages fields for global variables ([Extending with Shared Libraries](https://www.jenkins.io/doc/book/pipeline/shared-libraries/)) |
| Pre-check causes from curl's exit codes, and no `--insecure` | Standard: [curl exit codes](https://everything.curl.dev/cmdline/exitcode.html) |
| BuildKit checked through `docker buildx` | Documented but optional: [BuildKit](https://docs.docker.com/build/buildkit/) |
| A web job checks the agent's Node.js against `engines.node` of the job's `package.json`, the file that GitHub CI's `setup-node` step reads, and installs nothing | Project-specific workaround, built on documented inputs. `setup-node` reads the version from `node-version-file` and, for a `package.json`, takes `volta.node`, then `engines.node` (the [advanced usage](https://github.com/actions/setup-node/blob/49933ea5288caeca8642d1e84afbd3f7d6820020/docs/advanced-usage.md) of v4.4.0, the version that GitHub CI pins); these files hold only `engines.node`, which `web/tools/check-pins.ts` requires to be exact. npm itself treats `engines` as advisory ([package.json](https://docs.npmjs.com/cli/v11/configuring-npm/package-json#engines)), hence the check. The pre-check runs on any agent, not on `crux-web`, so the check is in `run-job.sh`. Rejected: installing Node.js in the script, or a Jenkins NodeJS plugin tool, whose version is set in the Jenkins configuration, not read from a file ([NodeJS plugin](https://plugins.jenkins.io/nodejs/)); both are a new download or Jenkins set-up for the owner to decide |
| `llvm-cov-18` from the Ubuntu package `llvm-18` | Standard: [Ubuntu package file list](https://packages.ubuntu.com/noble/amd64/llvm-18/filelist) |
| Host coverage on every build by running the `coverage-host` job with the tier `nightly` | Project-specific workaround: the job's checks are in the full tier, which a fast branch build does not run |
| The framework jobs as parallel stages of `Build and Test`, `framework-devcontainer` on an agent selected by the label `docker` | Standard: a `parallel` section of nested stages and `agent { node { label ...; customWorkspace ... } }` ([Pipeline syntax](https://www.jenkins.io/doc/book/pipeline/syntax/)). The label name is this project's choice |
| The secret scan as a parallel stage of its own, so another job's failure cannot stop it | Documented but optional: parallel stages are aborted together only with `failFast true` or the option `parallelsAlwaysFailFast()`, which this pipeline does not set ([Pipeline syntax](https://www.jenkins.io/doc/book/pipeline/syntax/)). The [OWASP DevSecOps Guideline](https://owasp.github.io/www-project-devsecops-guideline/latest) lists secrets management as a step of its own (section 1-a, in its pre-commit phase); it names no CI job layout |
| Job stages in a prepared image through `docker.image(...).inside(...)` and `docker.withRegistry` | Documented but optional: [Using Docker with Pipeline](https://www.jenkins.io/doc/book/pipeline/docker/) |
| `<stage workspace>` bind-mounted into the job container at the same path | Project-specific workaround. Extra volumes on `inside()` are documented but optional ([Using Docker with Pipeline](https://www.jenkins.io/doc/book/pipeline/docker/)); the plugin itself mounts only the workspace and its `@tmp` folder ([WithContainerStep.java](https://github.com/jenkinsci/docker-workflow-plugin/blob/master/src/main/java/org/jenkinsci/plugins/docker/workflow/WithContainerStep.java)). Rejected: `checkoutToSubdirectory('crux')` ([Pipeline syntax](https://www.jenkins.io/doc/book/pipeline/syntax/)), which would make the workspace the west workspace but move every stage's paths, including report, archive and clean-up steps. It would also work for an agent in a container (inferred). |
| The job cache in a folder of the agent's user, bind-mounted at `/opt/crux-cache` | Documented but optional: a host folder mounted with `inside()` arguments is Jenkins' example for caching data for containers ([Using Docker with Pipeline](https://www.jenkins.io/doc/book/pipeline/docker/)). The folder is created before the container starts, because Docker creates a missing source folder itself ([Bind mounts](https://docs.docker.com/engine/storage/bind-mounts/)). Rejected: a named volume, which takes the owner of the image's folder, so a container run as another user ID cannot write it |
| `HOME` set to `<stage workspace>` in the job container | Project-specific workaround: Docker Pipeline passes the agent's user ID with `-u` and drops the variables that equal the agent's own, `HOME` among them ([WithContainerStep.java](https://github.com/jenkinsci/docker-workflow-plugin/blob/master/src/main/java/org/jenkinsci/plugins/docker/workflow/WithContainerStep.java), [DockerClient.java](https://github.com/jenkinsci/docker-workflow-plugin/blob/master/src/main/java/org/jenkinsci/plugins/docker/workflow/client/DockerClient.java)); for a user ID the image lacks, `HOME` is then `/` (seen with `docker run -u`) |
| `rw,z` on the bind mounts | Documented but optional: `z` marks bind-mount content as shared between containers for SELinux ([Bind mounts](https://docs.docker.com/engine/storage/bind-mounts/)); Docker Pipeline gives its own mounts `rw,z` ([DockerClient.java](https://github.com/jenkinsci/docker-workflow-plugin/blob/master/src/main/java/org/jenkinsci/plugins/docker/workflow/client/DockerClient.java)). The mounted folders are the job's own, never a system folder such as `/home` |
| Pre-check of release downloads through the redirect, one byte (`curl -L -r 0-0`), naming the host of the URL fetched last | Project-specific workaround, built from documented curl options: `-L` follows a redirect, `-r` fetches a byte range, and the write-out variable `url_effective` is the URL fetched last ([curl manual](https://curl.se/docs/manpage.html)). GitHub states that a client downloading a release asset must handle an HTTP 200 or 302 answer ([Release assets](https://docs.github.com/en/rest/releases/assets)), so a check of `github.com` alone can pass while the download fails. The redirect host `release-assets.githubusercontent.com` was seen in a live run; it was not checked against a GitHub document |
| Bitbucket Cloud credential kinds, webhook path, **Manage hooks** and **Checkout over SSH** | Standard: the Bitbucket Branch Source [user guide](https://github.com/jenkinsci/bitbucket-branch-source-plugin/blob/master/docs/USER_GUIDE.adoc) |
| Periodic branch scanning when webhooks cannot reach Jenkins | Standard: [Multibranch Pipelines](https://www.jenkins.io/doc/book/pipeline/multibranch/) |
| **Specify ref specs** with the default `+refs/heads/*:refs/remotes/@{remote}/*` | Documented but optional: the trait and its default are in the Git plugin ([RefSpecsSCMSourceTrait.java](https://github.com/jenkinsci/git-plugin/blob/master/src/main/java/jenkins/plugins/git/traits/RefSpecsSCMSourceTrait.java), [AbstractGitSCMSource.java](https://github.com/jenkinsci/git-plugin/blob/master/src/main/java/jenkins/plugins/git/AbstractGitSCMSource.java)), and the Bitbucket source builds on that plugin's builder. Not verified on a server |
| Image tag from a hash of the image inputs, so the image is rebuilt only when they change | Project-specific workaround, required for this project. Docker's documented tags name the commit, branch, version or date ([metadata-action](https://github.com/docker/metadata-action)) and reuse unchanged layers through a build cache ([Registry cache](https://docs.docker.com/build/cache/backends/registry/)); that rebuilds the image on every commit. A key from a hash of the input files is the documented pattern for CI caches ([Dependency caching](https://docs.github.com/en/actions/reference/workflows-and-actions/dependency-caching)) |
| Push from the default branch only; other builds build without pushing | Documented but optional: Docker's examples build pull requests without pushing ([Manage tags and labels](https://docs.docker.com/build/ci/github-actions/manage-tags-labels/)) |
| Job stages pull the recorded digest; regular rebuild with `--no-cache` | Standard: [Docker build best practices](https://docs.docker.com/build/building/best-practices/) (pin by digest, rebuild often with `--no-cache`). The monthly interval and the manual trigger are this project's choice |
| CA copied into `.devcontainer/certs/` for the build | Project-specific workaround. The Dockerfile reads organisation CAs from that folder for developers and CI alike, so CI uses the same single path. Rejected: a BuildKit secret mount ([Build secrets](https://docs.docker.com/build/building/secrets/)) would add a second CA path to the Dockerfile; a CA certificate is public data, not a secret |
| SonarScanner CLI installed in the CI image from the vendor's archive, version and SHA-256 pinned | Standard: [SonarScanner CLI](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/ci-based-analysis/sonarscanner-cli/) (expand the archive, put `bin` on the PATH). The scanner's Docker image cannot run compilation database analysis ([C/C++ prerequisites](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/languages/c-family/prerequisites/)). Downloaded with `wget -nv`, which still prints error messages; `-q` hides them ([GNU Wget manual](https://www.gnu.org/software/wget/manual/wget.html)) |
| CI-only tools in a `ci` stage built with `--target ci`; the Dev Container builds the last stage, `dev` | Standard: [Multi-stage builds](https://docs.docker.com/build/building/multi-stage/) (stop at a target stage; BuildKit builds only the stages the target needs). Rejected: a build argument that switches the step on, like `CRUX_JLINK`; it works, but a target is Docker's documented way to build variants of one Dockerfile, and the CI image reuses every layer of the shared `base` stage |
| The CMake compilation database passed as it is | Documented: the analysed files are those both in the database and in the analysis scope ([Understanding the analysis](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/languages/c-family/understanding-the-analysis/)) |
| Compilation database from CMake (`CMAKE_EXPORT_COMPILE_COMMANDS`), analysis in the build container | Documented but optional: [SonarQube Cloud C/C++ prerequisites](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/languages/c-family/prerequisites/) lists CMake and says the scanner's Docker image does not support this mode; `sonar.cfamily.compile-commands` from [Running the analysis](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/languages/c-family/running-the-analysis/) |
| Coverage through gcovr `--sonarqube` and `sonar.coverageReportPaths` | Standard: [gcovr SonarQube output](https://gcovr.com/en/stable/output/sonarqube.html), [Generic test data](https://docs.sonarsource.com/sonarqube-cloud/enriching/test-coverage/generic-test-data/) |
| `scanner` mode: the gate through `sonar.qualitygate.wait` and the scanner's exit status; pull request and branch parameters; `SONAR_TOKEN` from the environment | Standard: [Parameters not settable in the UI](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/analysis-parameters/parameters-not-settable-in-ui/). Handing the result to the Quality Gate stage, and telling an upload failure from a gate failure by `report-task.txt`, is this project's choice |
| `webhook` mode with `withSonarQubeEnv` and `waitForQualityGate` | Documented but optional: [Jenkins pipeline pause](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/ci-based-analysis/jenkins/pipeline-pause/); it needs a paid plan and a webhook |
| New code definition **Previous version** with `sonar.projectVersion` | Documented but optional: [About new code](https://docs.sonarsource.com/sonarqube-cloud/standards/about-new-code/); no organisation default is set |
| Built-in Sonar way gate | Standard: SonarCloud's default quality gate ([Introduction to quality gates](https://docs.sonarsource.com/sonarqube-cloud/standards/managing-quality-gates/introduction-to-quality-gates/)) |
| Publish with `az artifacts universal publish`: organisation, feed, package name, version, folder, and `--project` with `--scope project` for a project-scoped feed; Azure DevOps Services only; CLI 2.10.1 and extension 0.14.0 or later | Standard: [Publish Universal Packages](https://learn.microsoft.com/en-us/azure/devops/artifacts/quickstarts/universal-packages), [`az artifacts universal`](https://learn.microsoft.com/en-us/cli/azure/artifacts/universal) |
| Package name and version rules: lowercase, no build metadata (`+`), SemVer 2.0 | Standard: [Publish Universal Packages](https://learn.microsoft.com/en-us/azure/devops/artifacts/quickstarts/universal-packages), [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html). The `-dev.<UTC time>.g<commit>` pre-release form is this project's choice. A version is never accepted twice, also after a deletion ([Delete and recover packages](https://learn.microsoft.com/en-us/azure/devops/artifacts/how-to/delete-and-recover-packages)). Rejected: the Jenkins build number, which starts again when the job is created again |
| Token in `AZURE_DEVOPS_EXT_PAT` for a non-interactive CLI | Documented but optional: [Sign in with a personal access token](https://learn.microsoft.com/en-us/azure/devops/cli/log-in-via-pat). Microsoft prefers Microsoft Entra tokens or a service principal over tokens for automation ([Use personal access tokens](https://learn.microsoft.com/en-us/azure/devops/organizations/accounts/use-personal-access-tokens-to-authenticate)); a service principal with this command is not verified, so changing to one is an open decision. Azure DevOps is retiring global tokens ([Retirement of global personal access tokens](https://devblogs.microsoft.com/devops/retirement-of-global-personal-access-tokens-in-azure-devops/)). The token scope is **Packaging (read and write)** ([OAuth scopes](https://learn.microsoft.com/en-us/azure/devops/integrate/get-started/authentication/oauth)) |
| Feed Publisher (Contributor) to publish; only Feed Owners delete | Standard: [Manage permissions](https://learn.microsoft.com/en-us/azure/devops/artifacts/feeds/feed-permissions) |
| ArtifactTool downloaded on first use; `AZURE_DEVOPS_EXT_ARTIFACTTOOL_OVERRIDE_PATH` names a local copy | Documented but optional: the CLI extension's source ([`artifacttool_updater.py`](https://github.com/Azure/azure-devops-cli-extension/blob/master/azure-devops/azext_devops/dev/common/artifacttool_updater.py), [`const.py`](https://github.com/Azure/azure-devops-cli-extension/blob/master/azure-devops/azext_devops/dev/common/const.py)); not in the Microsoft Learn pages read |
| Token bound with `withCredentials` around one single-quoted `sh` step | Standard: [Credentials Binding](https://www.jenkins.io/doc/pipeline/steps/credentials-binding/) (the variable exists only inside the block; single quotes let the shell, not Groovy, expand the secret) |
| The build's archived files copied with `unarchive`, then an allow-list of JUnit reports and SBOMs copied into the package | Documented but optional: [Pipeline basic steps](https://www.jenkins.io/doc/pipeline/steps/workflow-basic-steps/) names the step without a description; its source copies from the current build and fails when nothing matches ([`ArtifactUnarchiverStepExecution.java`](https://github.com/jenkinsci/workflow-basic-steps-plugin/blob/master/src/main/java/org/jenkinsci/plugins/workflow/steps/ArtifactUnarchiverStepExecution.java)). Rejected: `stash` in each job stage, which the same page intends for small files, and the Copy Artifact plugin, a new plugin to install. The allow-list is this project's choice |
| Development images handed over with `stash` and `unstash` | Standard: [Pipeline basic steps](https://www.jenkins.io/doc/pipeline/steps/workflow-basic-steps/) (small files for a later step of the same build; discarded at its end, and not visible to other builds). Rejected: `archiveArtifacts`, which would keep the images in Jenkins. Building them again in this stage is a project choice: the nightly check that builds the same image writes outside the workspace |
| Download after the publish and SHA-256 comparison | Project choice, with [`az artifacts universal download`](https://learn.microsoft.com/en-us/cli/azure/artifacts/universal) |
| The commit passed with `def scmVars = checkout scm` and `withEnv` | Documented but optional: in a `node` block, `checkout` returns the SCM variables and does not set them in the build's environment ([`SCMStep.java`](https://github.com/jenkinsci/workflow-scm-step-plugin/blob/master/src/main/java/org/jenkinsci/plugins/workflow/steps/scm/SCMStep.java)); the Git plugin lists `GIT_COMMIT` among its variables ([Git plugin](https://plugins.jenkins.io/git/)). Not verified on a server |
| Publish only from `main`, never from a change request | Project-specific workaround, matching the CI image push. A `node` step inside the stage, after the check, so that an untrusted or unset build never waits for an `azure-cli` agent; the `when` of every stage holds only its switch ([Stage switches](#stage-switches)) |

### Copies without .github/

A copy of the repository without `.github/` runs CI through the `Jenkinsfile` only. In such a copy:

- the tests that read `.github/workflows` skip with a reason when the folder is missing (a single missing workflow fails them): the workflow parts of `tests/build/test_ci_tiers.py` (`JenkinsTest`), `test_zephyr_ci_shards.py`, `test_ci_wiring.py`, the workflow part of `test_ci_gate.py`, `test_coverage_workflow.py`, the workflow part of `test_ci_apt_sources.py`, the host CI pin part of `test_target_requirements.py` and the matrix part of `test_boot_composition.py`, and the workflow parts of the framework tooling tests (`ci_map.needs_workflows` in `tests/framework/tooling/ci_map.py`); the map file and Jenkinsfile parts still run;
- the link to `zephyr.yml` in [Zephyr CI shards](ci-zephyr-shards.md) points at a missing file and must be rewritten or removed;
- the copy gate must check both, because a skip passes.

## Framework jobs

The jobs whose names start with `framework-` check the framework (`framework/`, `tests/framework`) and the application template (`templates/product`).
They are jobs of the same map file and run through the same entry point, tiers and selection rules as every other job. The differences:

- **Workspace.** The clone is the folder `crux` of a west workspace folder made from [`scripts/ci/west-framework.yml`](../scripts/ci/west-framework.yml), Crux's manifest without the wolf projects. [`scripts/ci/prepare-job.sh`](../scripts/ci/prepare-job.sh) sets up that workspace before the first check of a job, and a check that needs it starts with `cd ..`.
- **Runners.** On GitHub they run in [`framework.yml`](../.github/workflows/framework.yml), which `ci.yml` calls; its job ids keep the names they had before the jobs joined the map file (`tooling`, `base`, `budget` and so on). On Jenkins each is a stage of `Build and Test` named after the job. `framework-devcontainer` builds the Dev Container image on its agent ([Set up a Jenkins job](#set-up-a-jenkins-job)); the other stages run in the [CI image](#ci-image) with the tools of [`scripts/ci/requirements-tools.txt`](../scripts/ci/requirements-tools.txt) and the image's default compiler, not the `clang-18` of the Crux jobs.
- **Components.** The framework parts are the `framework-*` entries of `[components]`. A change to any CMake file, the framework budgets or a framework part outside the components falls back to the full tier, as a change to a Crux build file does.
- **Scopes.** Most framework checks have the scope `code`, so a documentation-only change runs only the three checks of `framework-tooling`, which read documents. `framework-devcontainer`, `framework-rebuild` and `framework-release` run only for the paths in their named scopes.
- **Application template.** `framework-template` builds, runs and tests a copy of `templates/product` on `native_sim` in the full tier, so every ready pull request that is not documentation-only builds the application template ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)). Its board build stays in the nightly checks of `framework-base`.

The framework guide lists what each framework job checks ([framework checks](framework/contributing.md#build-and-test)).

## Boundary checks

These checks of the map file cover the boundary checks that replace the separate framework repository ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md#boundary-checks-that-replace-the-separate-repository)), B-4 only in part, as the table says.
Each runs in the full tier, and the comment above it in `scripts/ci/checks.toml` names its rule; `tests/build/test_ci_tiers.py` fails when one is missing.

| Rule | Checks | What fails |
| --- | --- | --- |
| B-1 | `template-check` (`framework-tooling`); `template-workspace`, `template-build`, `template-run`, `template-test` and `template-joining-steps` (`framework-template`) | A build file of the application template that reaches outside it, or an out-of-tree copy that does not build, run and pass its test with the public headers, targets and composition interfaces |
| B-2 | `boundary-check` (`framework-boundary`) | A file under `framework/` that includes a header outside its zone's rule, or a CMake file under `framework/` that links an item other than a `crux::` target, `zephyr_interface` or a framework target, or links into a target other than a framework target or `app`. The owner allowed `zephyr_interface` and `app` on 2026-12-05 |
| B-3 | `core-framework-boundary` (`host`), [`scripts/check-core-framework-boundary.py`](../scripts/check-core-framework-boundary.py) | A file under `components/` that includes a framework header, uses a framework name (`crux_framework`, `crux_app`, `CONFIG_CRUX_FRAMEWORK` and so on) or links `crux::framework` |
| B-4, retired-name half | `retired-prefix-check` (`host`, every change) | A retired framework name (the old prefix of `scripts/framework/rename-map.tsv` and its spellings) anywhere in the tree. The other half of B-4, a framework name or `framework/src` path in the template or a product fixture that no public header declares, has no check yet |

## Secret scan

The check `secret-scan` runs [`scripts/ci/secret-scan.sh`](../scripts/ci/secret-scan.sh) on every change: Gitleaks, at the release pinned in the script and checked against its SHA-256, with its default rules.
Any finding fails the check, and the output shows each finding with the secret redacted.

- **Job.** The check is the only check of the job `secret-scan`, so no other check can stop it before it runs. The job reads only the checkout and prepares no west workspace. On GitHub it runs in [`secret-scan.yml`](../.github/workflows/secret-scan.yml), which `ci.yml` calls; on Jenkins it is the parallel stage `Build and Test / secret-scan` in the [CI image](#ci-image), which installs no further tool.
- **Scope.** Every tracked file of the repository. The script scans a copy of the framework's tracked files, then an export of every tracked file (`git checkout-index`). Untracked files, build output and `.git` are not scanned. Git history is not scanned. After the scans, the script runs its own tests with the downloaded binary: a test token planted in a temporary repository must fail the scan in a framework path and in a Crux path.
- **Reviewed false positives.** [`.gitleaksignore`](../.gitleaksignore) lists one fingerprint (`path:rule:line`) per reviewed finding, with a comment line that says what it is. It never holds a secret value. [`tests/framework/tooling/test_secret_scan.py`](../tests/framework/tooling/test_secret_scan.py) holds the same list and fails when the line that an entry names does not hold the expected text.
- **Files read.** The framework-copy scan reads the working-tree files. The whole-tree scan reads the staged files (the index), which in CI are the files of the commit under test.
- **Run it locally.** The script runs on Linux x64 only, because it downloads that build. On another system, run the scan tests with `CRUX_TEST_GITLEAKS_BIN` set to a Gitleaks binary of the pinned release; only the tests read this variable.

To add a reviewed false positive, copy the fingerprint from the check output into `.gitleaksignore` under a comment line, add it with the text of its line to `ALLOWED` in the test, and say in the pull request why it is not a credential.
When an edit moves a listed line, change the line number in both places.
A real secret is never added: remove it and rotate it.

## Wolf suites

`scripts/test-syslog-tls.sh` (syslog over TLS) and `scripts/test-ssh-mbedtls.sh` (SSH beside Mbed TLS) need wolfSSL and wolfSSH, which default CI must not select.
So no tier and no event runs them: a person starts them, for a change of these parts or of a wolf pin. They run on `native_sim` only.

| Where | How to start them |
| --- | --- |
| GitHub | `gh workflow run wolf-suites.yml --ref <branch>`, or **Run workflow** on the Actions page of [`wolf-suites`](../.github/workflows/wolf-suites.yml). `ci-gate` does not include the result |
| Jenkins | Build with the parameter `WOLF_SUITES`. It is off by default, also for the nightly timer. The stage `Build and Test / wolf-suites` then runs under the switch of Build and Test |
| Linux Dev Container | `scripts/ci/wolf-suites.sh`, with the clone as the folder `crux` of a folder without a west workspace |

All three run [`scripts/ci/wolf-suites.sh`](../scripts/ci/wolf-suites.sh), which makes a west workspace of its own with the wolf projects.
No CI system uploads, archives or caches the build output, because it contains wolf code; the log of the run is the only record.
[`scripts/check-ssh-boundaries.py`](../scripts/check-ssh-boundaries.py) fails when `wolf-suites.yml` gets another trigger or an action that could keep files, and when another workflow or a check of `checks.toml` names these suites. [`tests/build/test_jenkins_pipeline.py`](../tests/build/test_jenkins_pipeline.py) holds the Jenkins default.

Basis: a manual trigger is standard ([`workflow_dispatch`](https://docs.github.com/en/actions/reference/workflows-and-actions/events-that-trigger-workflows#workflow_dispatch), which needs the workflow on the default branch; Jenkins [`parameters` and `when`](https://www.jenkins.io/doc/book/pipeline/syntax/)). The check that no other trigger selects the stacks is specific to this project.

## Add a check

1. Add a `[[check]]` to `scripts/ci/checks.toml` in the job whose work is closest, at the place in the order where its inputs exist.
2. Give it `fast` if one component owns it and it takes a few minutes at most.
3. Add its id to `EXPECTED_FULL` in [`tests/build/test_ci_tiers.py`](../tests/build/test_ci_tiers.py), or, for a framework job, in [`tests/framework/tooling/test_ci_tiers.py`](../tests/framework/tooling/test_ci_tiers.py).
4. Add new output paths to the job's upload step in its GitHub workflow.

A new job also needs a runner in each CI system: a matrix entry or job in a GitHub workflow, a stage in the `Jenkinsfile`, and its tools in `run-job.sh`.
A new GitHub workflow is called from `ci.yml` and added to the `needs` of `ci-gate`. The only exception is the manual workflow of the [wolf suites](#wolf-suites).
`tests/build/test_ci_tiers.py` and `tests/build/test_zephyr_ci_shards.py` fail when a check or job is missing on either side.
Removing a check from the full tier needs an approved change.

## Rerun a check

```sh
scripts/ci/run-tier.sh full --job zephyr-io --check gpio-zephyr
```

The failure message prints this command for the failed check. Run it in the Dev Container with the job's set-up done ([Build](build.md)).

## Flaky checks

A check is not retried automatically: a retry can hide a defect.
Rerun a failing check with `--check` to tell a flaky failure from a real one, and record a flaky check in an issue.
Taking a check out of the full tier, as Twister's quarantine list does for a test, needs an approved change that names the issue.

## Add a CI system

Another CI system is added by one thin configuration file that calls `scripts/ci/run-tier.sh fast|full|nightly` (or `auto`, after adding the system's variables to `ci_context` in `tiers.py`) once per job.
Run it on that system before relying on it.
Bitbucket Pipelines, for example, would be one `bitbucket-pipelines.yml`; none is set up.

## Use in a product repository

A product repository copies `scripts/ci/run-tier.sh`, `scripts/ci/tiers.py` and `scripts/ci/run_unittests.py`, writes its own `checks.toml` with its own components and checks, and copies the tests of `tests/build/test_ci_tiers.py` that hold the selector's rules.
Its workflows and Jenkinsfile follow this page: one job per runner, the tier from `auto` or the manual input, and `build/ci/` archived.
