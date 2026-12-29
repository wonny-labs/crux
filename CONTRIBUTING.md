# Contributing to Crux

## Purpose and scope

This guide defines the contribution and review practices for Crux. It applies to source code, samples, tests, documentation, build configuration and CI workflows in this repository.

Follow the decisions and validation requirements adopted for the work at hand. Approved GitHub issues and recorded decisions establish the applicable scope and acceptance criteria. The [architecture overview](docs/architecture.md) explains platform-wide ownership and integration boundaries. Relevant [capability contracts](docs/architecture.md#current-capability-integration) and verification evidence define supported behaviour. Historical plans and status records provide traceability, not current roadmap or implementation instructions. Working proposals become requirements only when adopted.

The [README](README.md) provides getting-started commands, the [Build and Integration Guide](docs/build.md) covers supported integration paths, the [test guide](tests/README.md) covers validation, and [AGENTS.md](AGENTS.md) defines AI execution boundaries.

## Making changes

- Keep each change focused on one coherent purpose. Separate unrelated changes where doing so improves review and testing.
- Review adopted repository decisions and applicable contracts before changing public interfaces, dependency boundaries, module ownership or platform integration. Architecture proposals may inform the review, but do not constrain implementation unless this repository adopts them. Discuss material architecture changes before implementation, including alternatives and consumer impact. For accepted incompatible changes, explain the compatibility impact and required migration.
- Reuse suitable native Zephyr facilities and existing components rather than introducing speculative abstraction layers.
- Use `crux_` for Crux-owned public C functions, types and exported variables, `CRUX_` for macros, enum constants and public header guards, and `crux` as the root namespace for Crux-owned C++ APIs. These prefixes are fixed for Crux, and platform names carry no tag. A Crux family repository listed in the [naming registry](docs/naming-registry.md) may use `crux_`, `CRUX_` and `CONFIG_CRUX_` only with its registered tag: `crux_<tag>_`, `CRUX_<TAG>_` and `CONFIG_CRUX_<TAG>_`, plus `CONFIG_CRUX_<TAG>` (Kconfig symbol `CRUX_<TAG>`) as its enabling symbol. A product never uses `crux_`, `CRUX_` or `CONFIG_CRUX_`. Detailed naming patterns and language standards are selected for the relevant interfaces and modules. Do not rename native Zephyr, vendor or third-party identifiers.
- Follow the [rules for Crux names](docs/naming-registry.md#rules-for-crux-names), with their registered area words and exceptions, for every new or renamed Crux name.
- Follow the [Coding Guidelines](docs/coding-guidelines.md) for new or materially changed Crux-owned code, alongside the existing format, compiler warning and static-analysis checks. Define memory ownership and concurrency assumptions. Do not introduce blocking operations in interrupt context, and assess dynamic allocation and resource bounds where timing or predictability matters.
- Write the test first for new behaviour and for a fix, and watch it fail. Never weaken or delete a test, or relax a check, to make a change pass. Change an existing assertion only when the approved behaviour changes, and say so in the pull request. Extend a check rather than loosen it.
- Include appropriate tests and documentation changes when behaviour, public interfaces or supported configurations change. Document supported inputs, outputs, errors, ownership, lifetime and execution-context or thread-safety guarantees. Use Doxygen-compatible comments for new or materially changed public declarations, without requiring a generated reference website or retroactive conversion of untouched headers.
- Treat third-party and generated code according to its applicable upstream rules. Record the source, licence and any maintained local patches. Follow upstream contribution requirements when submitting changes to upstream projects.
- Keep Crux independent of employer-owned software and confidential materials. Do not import employer-owned or other unauthorised proprietary code, restricted information, secrets or credentials.

## Port and test names

Use the owning `ports/<os>/` directory for platform implementations. When a
filename distinguishes an OS implementation, use its OS name (for example,
`file_linux.c`); keep shared `*_port_*` interfaces platform-neutral. Retain
`native` for internal native-operation contracts and `host` for development/test
roles. Name tests by their purpose, such as port fault handling or OS integration.
Existing public targets, provider values and configuration names require a
separate compatibility decision before renaming.

## Public headers and module dependencies

Keep platform public headers in the owning component at
`components/<component>/include/crux/`. Repeated `include/crux/` directories are intentional:
components own their files while consumers use the shared `<crux/...>` include namespace.
Public paths must be unique across components; physical separation does not prevent collisions.
Do not create a second central copy of a public header.

The framework keeps its public headers `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`
in `framework/include/crux/`. Its test-only header `<crux/framework_test.h>` sits in the test-only include
root `framework/test/include/crux/`, never in a public include root
([ADR-0032](docs/decisions/0032-one-repository-for-crux-and-its-framework.md), M2 and M3).

- Publish only interfaces required by consumers. Keep private ports, implementation helpers and
  native OS/chip headers in the owning implementation directory, outside public include roots.
  Backends implementing an existing API do not each need a new public header tree.
- Keep test controls outside public headers and expose their directories only to the affected
  test targets. Sample-owned headers belong to samples, not the platform API.
- Applications consume public CMake usage targets, such as `crux::time` or `crux::logging`,
  instead of naming implementation/backend targets or adding another component's include directory
  themselves.
  The target propagates its public headers and required dependencies.
- Use target-scoped CMake requirements. Use PUBLIC/INTERFACE for requirements consumers need,
  and PRIVATE for implementation-only requirements. Avoid directory/global include paths that
  make undeclared Crux dependencies available everywhere. Keep native dependencies out of
  portable public contracts and do not expose private directories transitively.
- Module/composition build definitions may wire their own implementation targets and private
  paths, including instrumented test variants. A reusable sample helper may receive public
  declarations without binding a backend; the final application/test composition selects one
  backend. Such wiring is internal and is not a supported consumer interface.

Header placement supports ownership; dependency declarations and review enforce the boundaries.
It does not establish binary ABI stability or require separate repositories/packages per module.
See [component ownership and source layout](docs/architecture.md#component-ownership-and-source-layout)
for the platform-wide structure. The [native-free consumer policy](docs/native-interface-policy.md) defines the
application/runtime/provider roles, standard-API limits and required source/build
checks when introducing portable consumers or public usage targets.

## The framework

The framework in `framework/` is an optional layer above the components. Its interface rules are F1 to F6 of
[ADR-0032](docs/decisions/0032-one-repository-for-crux-and-its-framework.md) M4: it is off unless `CONFIG_CRUX_FRAMEWORK` is enabled, it uses only public headers, public
targets and composition interfaces, no component depends on it, its public headers include no native header, it
stays Experimental until a product has validated it on a board, and a gap is fixed in the owning component under
that component's interface decision, never by private reach-through. The [framework checks](docs/framework/contributing.md)
page lists the commands, CI jobs and analysis scope.

- `scripts/framework/check_boundary.py` checks what each framework tree may include
  ([the trees](docs/framework/contributing.md#the-boundary)). There is no exception, waiver or per-file opt-out.
  To widen the boundary, change `scripts/framework/check_boundary.py`, `tests/framework/tooling/test_boundary.py`
  and `docs/framework/composition-zone.md` together in one pull request that is reviewed as such, and say in it
  why the public interface is not enough. Do not add include paths in CMake, because the check reads includes only.
- CI is the reference for the framework's Zephyr builds and Twister runs. A local result does not replace CI. A
  change to the base image, its configuration, overlays or `tests/framework` takes its evidence from CI, and the
  pull request says so.
- A change that moves the base image, a Crux change included, states in the pull request the SHA-256 of
  `zephyr.bin` and the `firmware_identity` from the release dry run, and in a pull request comment the budget tables of
  the `Budget` jobs.
  Compare identities only under the same definition. A limit in `tests/framework/fixture/image/budgets/limits.json`
  is not changed in the same pull request to make a change pass.
- picolibc's entry in `scripts/ci/west-framework.yml` stays equal to Crux's `west.yml`:
  `west crux-pins` must print no `MISMATCH`.

## Git workflow

Use a short-lived branch based on the current default branch for substantive code or architecture changes. Open a pull request (PR) for review before integration. Trivial documentation corrections may use a lighter process where appropriate.

Keep branch names descriptive. No mandatory prefix list is defined. Before requesting review, inspect the complete diff, remove temporary changes and confirm the reported validation results.

**Merge method:** Merge a reviewed pull request with a merge commit, as the recent history of `main` shows. Every commit of the pull request and the pull request title follow the commit message convention below. Keep each commit buildable and testable where practical. These are repository practices, not claims that GitHub merge rules or branch protection have been configured.

Requirements in this guide apply even when GitHub settings do not enforce them. Automated gates are limited to checks configured in the repository workflows; recommendations and proposals are not claims about configured enforcement.

## Commit messages

Use a small subset of the [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/) format:

```text
<type>: <short summary>

[explanation when needed]

[optional footers]
```

Use one of the following types.

| Type | Use for |
| --- | --- |
| `feat` | A new feature, capability or developer-facing behaviour |
| `fix` | Correcting faulty behaviour |
| `refactor` | Restructuring without intended behaviour change |
| `perf` | A performance improvement supported by evidence |
| `test` | Adding or improving tests without changing product behaviour |
| `docs` | Documentation-only changes |
| `style` | Formatting-only changes with no behaviour change, such as whitespace or `clang-format` output |
| `build` | Build definitions, toolchains and dependency configuration |
| `ci` | Continuous-integration workflows and related automation |
| `chore` | Repository maintenance that fits none of the above |
| `revert` | Reverting an earlier commit or change |

Write commit messages and pull requests in English. Begin the summary with a concise, lowercase imperative verb. Preserve the usual capitalisation of proper names and acronyms, and omit the final full stop. Keep the title to at most 71 characters, including the type. The commit and title checks below enforce this limit. Describe the change rather than the work undertaken.

**Scope policy.** Scopes are optional. Use an existing owning component name when it makes the subject clearer, such as `fix(serial)` or `test(thread)`. Omit scopes for cross-component or repository-wide changes and when they add no value. Do not invent scopes from filenames, issue numbers or incidental implementation details. Introducing new non-component scope conventions or enforcing scopes requires a separate decision.

For substantial changes, use the commit body to explain **why** the change is needed, including significant behaviour changes or trade-offs. Put detailed test results in a PR comment rather than duplicating them. When reverting a change, identify the original commit and explain why.

For intentional incompatible changes, include a `BREAKING CHANGE:` footer. An optional `!` may also appear after the type. These markers do not by themselves set a Crux release version.

Examples:

```text
feat: add a portable queue interface
fix(serial): reject unsupported UART configurations
refactor: simplify native provider selection
test(thread): cover early wake-up handling
build: pin Zephyr module revisions
ci: validate portable consumers on Host and Zephyr
docs: clarify component ownership
revert: undo unsupported storage configuration
```

Example with context:

```text
fix(file): reject impossible transfer counts

Reject a native provider count greater than the requested length
before exposing it as a successful transfer.
```

Example of an intentional incompatible change:

```text
feat!: change the queue creation contract

BREAKING CHANGE: Consumers must use the revised queue options.
```

**Check your messages.** Before you open or update a pull request, run `scripts/gitlint/check-commits.sh` for the commits of your branch (default range `origin/main..HEAD`) and `scripts/gitlint/check-pr-title.sh "<title>"` for its title. Both apply the rules in [.gitlint](.gitlint) with [gitlint](https://jorisroovers.com/gitlint/), which `scripts/bootstrap.sh` installs. They check the type, the form, the length and the lowercase first letter of the summary, not the imperative mood. The commit check skips merge commits and commits whose title starts with `Revert`, `fixup!`, `amend!` or `squash!`; the title check does not. CI does not run these checks yet.

## Pull requests and review

Write the description for a reviewer who has not seen the work, starting from the [pull request template](.github/pull_request_template.md). It is an opening paragraph, which says what changes and why, and only these `###` headings, in this order. Omit a heading with nothing under it, except `Testing`.

| Heading | Content |
| --- | --- |
| `Breaking changes` | Each incompatible change and the action a user of the code must take. The commit still needs the `BREAKING CHANGE:` footer. |
| `Known limits` | Known limitations, outstanding uncertainty, follow-up work and changes required for integration. |
| `Protected paths` | Only where the merge rules need it: each changed file on a protected path, and beside it the approval that covers it, as [AGENTS.md](AGENTS.md#protected-paths) asks. |
| `Approvals` | An approval that [AGENTS.md](AGENTS.md#scope-and-authorisation) Gate 2 needs, other than for a protected path. |
| `Testing` | Each check that you or a reviewer ran, who ran it and its result; CI shows its own results. Add the toolchain, configuration or target details needed to read a result. Put each check that did not run after `Not run:`, with the reason, and never report it as passed. Write `Not run: none` when nothing was skipped. |

The opening paragraph also links the issue and, where they matter, names the affected capability contracts, modules, environments and compatibility. What other sections of this guide ask a pull request to state goes under these headings: the reason for a changed assertion or a wider framework boundary in the opening paragraph, and the CI evidence and hashes of a base image change under `Testing`. Its budget tables go in a pull request comment.

Use at most 250 words, not counting `Breaking changes` and `Protected paths`. Leave out:

- the machine a test ran on, dates except in an approval, counts per suite and session labels, such as the name of a chat or work session;
- commit IDs, except in an approval or a dependency pin;
- lists that the diff or the commits already show, apart from the changed protected files;
- approval statements that the platform itself enforces.

The approval record for a protected path keeps its quote, time and place, as [AGENTS.md](AGENTS.md#protected-paths) asks. Record the revision that each check ran on in a pull request comment, such as the review record. Do not describe a CI build or a `native_sim` run as a run on a board.

A material change gets an independent review by someone who did not write it. The reviewer reads the actual files and checks, not the summary, and records `PASS`, `REVISE` or `ESCALATE` as [AGENTS.md](AGENTS.md#independent-review-and-historical-decisions) defines them. A `PASS` or a green CI result does not grant merge, scope, hardware or release authority: merging a pull request needs the owner's approval.

Review should consider correctness, architectural boundaries, ownership, public API documentation, test adequacy, portability where promised, resource and execution-context effects where relevant, and maintainability. Crux-owned code must meet the applicable compiler warning policy and configured static-analysis checks. Report checks that are not yet available or were not run rather than claiming they passed. Address material review feedback and re-run affected checks. A green CI result does not replace engineering review.

For AI-assisted contributions, the responsible human reviews the proposed plan and completed changes at the gates required by the active workflow. AI-generated claims about tests or target execution must be supported by actual results. Do not treat AI assistance as approval or as evidence of correctness.

## Testing and validation

Owned Host C/C++ targets use `-Wall -Wextra -Wpedantic -Werror`. Owned Zephyr
component libraries and sample/test application targets use private
`-Wall -Wextra -Werror` options. Zephyr's native headers use GNU extensions, so
the Host pedantic policy is not applied to that composition. These options do
not propagate to upstream Zephyr, vendor or generated targets. The pinned native
warning selection is retained, including its disabled format-zero-length,
pointer-sign and unused-but-set-variable categories; these are known configured
limits for the Zephyr composition, not claims of exhaustive analysis.
No additional suppression is introduced for Crux code. Any future suppression must
be scoped and justified in review; a successful build with upstream warnings
is not permission to ignore owned-code warnings.

Choose tests according to the change and the claims being made. The table guides which evidence is appropriate; it does not require every environment to run for every PR.

| Change | Validation to select when applicable |
| --- | --- |
| Portable logic or a public capability contract | Native host tests and applicable contract/conformance cases |
| Zephyr integration or configuration | Applicable Zephyr build, `ztest`/Twister or `native_sim` checks |
| BSP, peripheral, timing or physical behaviour | Relevant physical-target validation and measured evidence |
| Samples or reference applications | Build and run applicable scenarios, including failure cases where useful |
| Documentation-only change | Review technical accuracy, links and consistency |

Use repository scripts for local validation. The workflows in `.github/workflows/` and the `Jenkinsfile` define the automated CI checks currently configured, and the [CI page](docs/ci.md) describes their tiers. Consult the [README](README.md) and [test guide](tests/README.md) for commands, and the applicable approved issues and linked validation records for evidence. Do not assume a proposed test tool, command or CI gate is implemented until it is present and working. Record failures and tests not run transparently. Security-sensitive changes require verification proportionate to their risk.

## Content rules

Everything in this repository is public. Do not add:

- a name of an employer or customer, a proprietary product or runtime, or a private repository, or a link to one;
- a reference to a private planning document (`tests/framework/tooling/test_public_text.py` fails on the usual forms, in the framework trees only; read for the rest yourself);
- the memory sizes of a real product, secrets, keys or credentials, or an absolute path of a personal or build machine;
- code or text that you are not allowed to publish under Apache-2.0.

Hashes only, for the framework: no firmware image, `.elf` or `.map` file of a framework build goes into the
repository, a release bundle or a CI artefact. One exception: the Jenkins Publish stage may send development images of
the starter image, built from `main` only and signed with a public development key, to a private internal Azure
Artifacts feed ([Azure Artifacts](docs/ci.md#azure-artifacts)). The framework workflows (`framework-*.yml`) upload no artefact and
the framework Jenkins file archives only the check reports and the software bill of materials (SBOM) files; tests fail if either changes. Other workflows upload
check reports and logs.

## Versions and releases

This section applies to people and to automated coding assistants alike. Crux follows [ADR-0008](docs/decisions/0008-versioning-and-release-rules.md). The framework has no version of its own (ADR-0032 M1).

- `main` carries the next planned release with `-dev`, now `0.1.0-dev`, only in `<crux/version.h>`. No pull request outside a release task changes the version macros, and `tests/build/test_version.py`, which CI runs, fails when the version parts and the string disagree. Code must not test features by version number before 1.0.0.
- Builds are told apart by commit SHA. The version string does not order two snapshots of `main`.
- Release notes per tag replace a change log: no running change log is kept in `docs/` (ADR-0008 O8). Mark a breaking change to a public interface with a `BREAKING CHANGE:` footer and in the pull request.
- Tags, GitHub Releases and forks of this repository need the owner's approval. A green check is not that approval. No workflow tags or publishes; the framework workflows run with `contents: read` ([framework release page](docs/framework/release.md#tags)). No support period is promised; only the latest release, if one exists, is supported.

The framework's release dry run and bundle are described in the [framework release page](docs/framework/release.md).

## Security and licence

Report a suspected vulnerability privately, never in a public issue or pull request. Until the Crux security policy lands (#654), the only recorded reporting route is the framework security policy, [docs/framework/security.md](docs/framework/security.md). That page is scoped to the framework and sends a weakness in Crux itself to the Crux repository, which is now this repository; whether it covers all of Crux until then awaits the owner's confirmation.

The licence is Apache-2.0 ([LICENSE](LICENSE)). Section 5 of the licence applies to a contribution that you submit, unless you state otherwise.

Put the SPDX licence identifier line in each first-party C, header, CMake, Kconfig, Python and shell file that a pull request adds or changes. Use `/* SPDX-License-Identifier: Apache-2.0 */` in `.c` and `.h` files and `# SPDX-License-Identifier: Apache-2.0` in the others, as the first line, or as the second line after a shebang. Do not change a file only to add the line. Third-party, vendored and generated files keep their upstream headers. `scripts/framework/check_spdx.py` enforces the line in the framework's paths; the reviewer checks the rest.

## Documentation

Keep documentation clear and consistent with the current architecture decisions. Use relative links for general cross-document references, without embedding the referenced document’s version.

Documentation follows the [documentation guidelines](docs/documentation-guidelines.md) and uses the terms of the [glossary](docs/glossary.md): the Markdown under `docs/`, the framework pages under `docs/framework/` included, and every `README.md`. `tests/build/test_docs_page_types.py` guards the page types and markers, and `tests/docs/test_stable_anchors.py` checks the registered paths and anchors that other files cite, not every reference.

Use **Python 3.11 or later** for the documentation checker (CI uses Python 3.12). Check local Markdown links and section anchors with `python3 scripts/check_docs.py`. Install the pinned lychee executable once with `python3 scripts/check_docs.py --install`, or use `--list` to inspect the selected documents and exclusion reasons. The [selection policy](doc-links.toml) includes maintained platform guidance and accepted contracts, but excludes frozen evidence and historical plans as scan inputs. Links *from* maintained documents *to* those records remain checked. External URLs are not verified by this offline check.

Use Git history for document revisions rather than maintaining document-specific version numbers or last-updated dates. Preserve meaningful document status, approval records and historical decision dates. Use a Git commit or tag when a particular historical baseline must be reproduced.
