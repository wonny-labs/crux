# Documentation map

The Crux documentation starts at the [Crux documentation map](../README.md); this page covers the framework pages only.

This page finds the right page for what you want to do. The [framework entry page](repository-readme.md) says what the
framework is and holds the quick start; the [Tutorial](tutorial.md) is the first build and run. Each page has one type, listed in [All documents](#all-documents), and links to
the one page that owns a fact; the [documentation guidelines](documentation-guidelines.md) say how.

## Paths by task

### I want to run it

[Getting started](getting-started.md) first, then the [Tutorial](tutorial.md). Crux's [Getting started](../getting-started.md) and [Set up without the Dev Container](native-setup.md) hold the setup details;
[native-sim-interactive.md](native-sim-interactive.md) runs the base image by hand without a board, [troubleshooting.md](troubleshooting.md) is for a failure, [crash-dump.md](crash-dump.md) for a device that reset after a fatal error, and [board-bring-up.md](board-bring-up.md) for a board.

### I want to change code

[first-change.md](first-change.md), then [CONTRIBUTING.md](../../CONTRIBUTING.md) and the [framework checks](contributing.md). Its [source map](contributing.md#source-map) says
which directory holds what, and [architecture.md](architecture.md) explains how the parts fit; [composition-zone.md](composition-zone.md) explains a failed boundary check.

### I want to add a capability

[adding-a-capability.md](adding-a-capability.md), with [architecture.md](architecture.md) for the zones and port headers.

### I want to review

[reviewing.md](reviewing.md), the three verdicts in [CONTRIBUTING.md](../../CONTRIBUTING.md#pull-requests-and-review), and the
[files that need a reviewed change](adding-a-capability.md#files-that-need-a-reviewed-change).

### I want to start a product

[templates/product/README.md](../../templates/product/README.md), the application template that a product team copies once, with
[design/framework.md](design/framework.md) for how a product joins the framework.

### I want to look up how a capability behaves

[capabilities.md](capabilities.md) is the reference for the services of the base image, the build configurations and the code to read.

### I want to know why

The [capabilities](capabilities.md), the [roadmap](roadmap.md), [why a zone](composition-zone.md#why-a-zone) and the
[decision records](../decisions/README.md).

## Where decisions are recorded

- **Rules for working here**: [CONTRIBUTING.md](../../CONTRIBUTING.md), with the commands and CI jobs in the [framework checks](contributing.md). [release.md](release.md) covers tags and releases, and
  [security.md](security.md) covers vulnerability reports.
- **Boundary rules and the reason for each allow-list entry**: [composition-zone.md](composition-zone.md). The lists
  themselves are in `scripts/framework/check_boundary.py`.
- **Platform-wide decisions**: the decision records in `docs/decisions/` ([index](../decisions/README.md)).
- **What exists and what ran on a board**: [roadmap.md](roadmap.md), with the board records in
  `docs/evidence/framework/` ([index](../evidence/framework/README.md)).
- **Tracking**: the issues and pull requests of the public repository.

## All documents

### In `docs/framework/`

| Document | Type | What it is |
|---|---|---|
| [architecture.md](architecture.md) | Explanation | For a contributor: how the framework is built, with the source trees, the startup sequence, how Crux is consumed and the threads. |
| [capabilities.md](capabilities.md) | Reference | How the services of the base image behave: policy, settings and limits; the build configurations and the code to read. |
| [roadmap.md](roadmap.md) | Reference | What is built on `main`, the static size per build configuration and what has run on a board. |
| [tutorial.md](tutorial.md) | Tutorial | The first build and run: the host tests, the `native_sim` scenarios and the board image. |
| [getting-started.md](getting-started.md) | Entry | Prerequisites, the Dev Container set-up and a first command. |
| [native-sim-interactive.md](native-sim-interactive.md) | How-to guide | Run the base image on `native_sim` and operate it by hand: the serial command line in a terminal, web management in a browser. |
| [native-setup.md](native-setup.md) | How-to guide | Set up on Ubuntu 24.04 without the Dev Container, run the scenarios and checks, and build the base image. |
| [crash-dump.md](crash-dump.md) | How-to guide | Find the cause of a fatal error: keep the registers and the stack over the reset and open them in GDB. |
| [troubleshooting.md](troubleshooting.md) | Reference | A failure looked up by its message: cause, fix and the page that explains more. |
| [first-change.md](first-change.md) | Tutorial | One small host-test change from branch to pull request. |
| [adding-a-capability.md](adding-a-capability.md) | How-to guide | Add a capability (a service of the framework in the base image), with the checklist. |
| [reviewing.md](reviewing.md) | Explanation | A checklist for the reviewer. |
| [composition-zone.md](composition-zone.md) | Reference | The include rules of the composition and adapter zones. |
| [glossary.md](glossary.md) | Reference | A pointer page: the words are in the Crux [glossary](../glossary.md). |
| [documentation-guidelines.md](documentation-guidelines.md) | Reference | A pointer page: the rules for every page are in the Crux [documentation guidelines](../documentation-guidelines.md). |
| [dependencies.md](dependencies.md) | Reference | What `west.yml` fetches, why, under which licence, and how the Crux import is narrowed. |
| [board-bring-up.md](board-bring-up.md) | How-to guide | The RT1060-EVKB Rev B board route. |
| [repository-readme.md](repository-readme.md) | Entry | What the repository is, what it provides, the quick start and where to read next. |
| [contributing.md](contributing.md) | Reference | The framework checks: the boundary trees, build and test, the CI jobs and tiers, why CI is the reference, the workspace manifest, the analysis scope and the source map. |
| [release.md](release.md) | Reference | The release dry run, what the bundle holds and what a tag needs. |
| [security.md](security.md) | Reference | How to report a vulnerability, the response times, and what the repository promises about support. |
| [security-advisory-template.md](security-advisory-template.md) | Reference | The text of a private security advisory, or of the restricted Jira issue. |
| [design/framework.md](design/framework.md) | Explanation | For a product developer: what the framework gives, who does what and how a product joins it. |
| [design/framework-spec.md](design/framework-spec.md) | Reference | The framework's requirements, application interface, operating model, verification and decisions. |
| [design/framework-platform-gaps.md](design/framework-platform-gaps.md) | Reference | The Crux constraints on the framework, with the Crux change that lifts each one. |
| [design/framework-threat-model.md](design/framework-threat-model.md) | Reference | The framework's assets, interfaces, threats and Annex I applicability. |

### Outside `docs/framework/`

| Document | Type | What it is |
|---|---|---|
| [templates/product/README.md](../../templates/product/README.md) | How-to guide | Start a product repository from a copy of the application template. |
| [docs/evidence/framework/README.md](../evidence/framework/README.md) | Dated | The two board records of the framework's images, kept unchanged. |
