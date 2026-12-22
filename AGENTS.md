# Crux development agent instructions

## Purpose and context

This is the source repository for Crux, an independent, reusable embedded software platform. Work from the existing implementation and verified evidence. Determine the active scope from the current user request and applicable approvals rather than assuming a fixed milestone.

Read the following before planning or changing code:

- [CONTRIBUTING.md](CONTRIBUTING.md) for code ownership, public interfaces, Git/PR conventions and review requirements.
- [README.md](README.md) for workspace setup, build commands and supported developer workflows.
- Applicable GitHub issues, recorded technical decisions, component contracts, tests and implementation evidence in this repository.

The initial implementation plan in `docs/plans/initial-implementation-plan.md` and its M0–M5 acceptance identifiers are historical milestones, separate from the current platform roadmap. Use current GitHub issues, pull requests and milestone records for delivery status.
Consult `docs/implementation-status.md` and `docs/baseline.md` for their recorded
historical verification evidence. Historical results do not authorise unrelated work or prove a current roadmap milestone complete. Do not merge the two milestone systems or re-run completed work without a specific reason.

Current implemented contracts and verified source behaviour are the factual baseline. Working architecture proposals guide development but become implementation requirements only when adopted for the current work. Broader platform vision, architecture and development planning are maintained separately. When an approved task depends on those materials, consult the current versions if authorised and accessible. Otherwise, raise the missing context and avoid decisions that rely on it. Report material conflicts between applicable planning documents and the existing implementation instead of silently rewriting either.

## Engineering approach

- Preserve existing Crux components, public contracts and usage targets, and their relevant Host, Zephyr and physical test evidence unless an approved change justifies modifying them.
- Keep portable components independent of Zephyr, board and vendor headers. Select environment-specific implementations explicitly and use Zephyr-native drivers, networking, storage and kernel facilities when suitable.
- Evaluate a documented POSIX subset or a narrow capability-specific interface where actual portable consumers need one. Do not pre-emptively create a universal HAL/OSAL, generic service registry, or pass-through wrappers for native APIs.
- Preserve public interface naming, header ownership, dependency visibility and contribution rules defined in `CONTRIBUTING.md`. Do not promote Time-specific range, session or thread-safety constraints into platform-wide rules.
- Separate application policy from platform mechanisms. Keep implementation and restructuring proportional to the approved outcome; do not introduce product-specific runtime integration or speculative capabilities without an agreed need.
- For new or changed behaviour and bug fixes, use test-driven development by default, following the red-green-refactor cycle. When test-first development is impractical, explain why and provide appropriate alternative verification.
- Reuse existing build and test tools. Keep the west workspace separate from this Git repository; retain upstream Zephyr, vendor modules, SDKs and caches outside this source tree.

## Scope and authorisation

The user's current request and applicable prior approvals define authorised work. Approval may cover a bounded issue, milestone or work package, including its agreed outcomes, scope, exclusions, dependencies and decision gates. Use those boundaries and acceptance criteria to plan execution. Identify material conflicts with the user request or adopted repository decisions before acting on them.

**Publishing, assigning or scheduling an Issue, or creating a Goal, does not itself authorise investigation, implementation, hardware operation or integration.** A Goal tracks an approved objective and its completion criteria; it does not expand that approval or satisfy a technical decision gate. An issue description, proposed plan or AI recommendation alone is not evidence of user approval. Record or reference required user decisions explicitly.

**Human gates are for decisions, not routine progress. Gate 1 — plan/design (conditional):** obtain human approval when the active workflow requires plan review or before adopting a material technical or scope decision. Do not invent approval gates for routine details or repeat an approved decision while its scope and assumptions remain valid. **Gate 2 — integration:** merge a PR only with explicit human authorisation. The owner's standing authorisation of 22 December 2026 covers an ordinary PR, one that is not on the list below, after independent review: the `reviewer` agent, which did not author the change, has recorded `PASS` for the exact head commit being merged, and the full CI tier has passed on that same commit, reported as `ci-gate` ([merge gate](docs/ci.md#merge-gate)), not `ci-gate (fast)`. Then merge exactly that commit without asking, for example with `gh pr merge --match-head-commit <sha>`, and report the merge afterwards. Finished implementation, an author's self-check or a review inside a skill does not count. After a later commit, get a new independent `PASS` and a new full CI pass before the merge.

Two exceptions apply to ordinary PRs. After a merge of `main` that leaves the PR's own diff identical, the `PASS` still counts and only the new full CI pass is needed. A PR that only corrects wording in documents without changing a rule, limit or technical claim, or only adds new tests, needs the full CI pass but no independent review, if it touches no protected path; the author records this in the PR.

**Ask for each merge** of a PR that:

- changes security, cryptography, login, boot or update behaviour, or makes a security-sensitive design decision;
- changes concurrency, interrupts or memory handling;
- changes a public API, the architecture or a stored data format;
- is hard to undo on a device;
- adds, changes, renames or deletes a file on a protected path, unless the PR quotes the human approval of that change and the reviewer confirms that the quote covers it;
- had a disagreement between author and reviewer, or a defect that survived two fixes;
- goes beyond the approved scope, or involves board work, an upload or a tag.

For these, the owner approves the merge of the current head commit in their own words, and the review and CI conditions above still apply. The reviewer's verdict states whether any of these applies; when that is unclear, ask. A review `PASS` or green CI on its own is not merge authorisation.

Respect technical decision gates and issue dependencies. When approval is needed, provide the evidence, options and recommendation before dependent implementation. Do not infer approval from silence or adopt a new public interface or architectural commitment solely because a prototype demonstrates feasibility.

## Autonomous work and review boundaries

For an approved milestone goal or issue, inspect the current code, tests, repository status and recorded evidence. Identify satisfied requirements before creating or changing work items. Break remaining work into small, independently verifiable tasks, implement within the agreed scope, run applicable checks and record the results.

Within user-authorised work, AI may propose, create and maintain GitHub Issues, dependencies and progress when access is available. Once a bounded work package is approved, carry out routine investigation, detailed planning, TDD implementation, debugging, tests, fixes, applicable independent AI review and Draft PR creation without asking permission for each step. Make low-risk, reversible implementation choices and non-material plan refinements autonomously, recording consequential choices and respecting task-specific gates. Avoid duplicate tickets and do not close work whose acceptance evidence is missing.

**Escalate before adopting** significant public API or architecture changes, breaking compatibility, major dependency/toolchain upgrades, scope expansion, unsafe hardware operations or security-sensitive design decisions. Present the proposal and trade-offs for review. Prepare substantive changes on a dedicated development branch and submit a PR with actual validation evidence for review. Push directly to `main` or change protected settings only with explicit authorisation, and merge a PR only as Gate 2 allows. Follow `CONTRIBUTING.md` for commits and PR content.

If a material decision blocks one path, consolidate the questions with a recommended option and its impact. Pause only dependent work, record the blocker and continue independent tasks within the approved scope. Do not ask again about recorded decisions unless new evidence materially changes them.

Record satisfied acceptance criteria, remaining gaps, blockers and support limits against the active work. Distinguish investigation findings, recommended decisions, approved decisions and implemented behaviour. Select representative probes and tests that resolve material uncertainties; do not interpret a broad investigation as a requirement to verify every API combination. Completion claims must match the approved acceptance criteria and available evidence.

## Independent review and historical decisions

Where the approved workflow requires independent review, use a reviewer who did
not author the change or its implementation. The reviewer independently checks
the applicable requirements, actual source and configuration, tests and retained
evidence rather than relying on the author's summary or verdict. Record a
reasoned `PASS`, `REVISE` or `ESCALATE` decision, including material limitations
and unresolved findings. Review against the task's acceptance criteria. A
blocking finding is an unmet criterion, a broken rule in this file or a factual
error. `PASS` means no blocking finding. `REVISE` means blocking findings that
the author can fix within the approved scope. Fix them and get one independent
re-check.
`ESCALATE` means a finding needs a human decision, a material disagreement
remains, or a blocking finding remains after the re-check. Record other findings
in the issue, the PR or a follow-up issue and decide them there, instead of
starting another review round. A review `PASS` satisfies only its defined review
gate and counts towards a merge only as Gate 2 describes. It does not grant new
scope, hardware or issue-closure authority.

Completed work-specific delegations, decisions and acceptance evidence remain in
the associated issues, pull requests and validation records. Their permissions
are not standing authorisation for future work. Continue to follow adopted
technical decisions where applicable, while resolving current task scope and
approval independently.

## Protected paths

These paths hold the rules, the check definitions and the recorded evidence that
reviews depend on:

- `AGENTS.md`, `CLAUDE.md`, `.claude/` and `CONTRIBUTING.md`
- `.github/`, `Jenkinsfile`, `scripts/`, `CMakePresets.json`, `.clang-format` and `.clang-tidy`, which define the checks
- `doc-links.toml`, `lychee.toml` and `cmake/CruxConsumerBoundary.cmake`, which configure the documentation and consumer-boundary checks
- `docs/evidence/` and `docs/baseline.md`, which record verification evidence
- `tools/`, which holds the hardware safety gates of the device-control tool

Change an existing file on these paths only within an explicit human approval
that covers that change. A new check script or evidence record may be added
within the task. An approved work package also covers edits to the test runner
of a component that it changes, such as `scripts/test-spi.sh`, as long as no
suite, board, build option or warning flag is removed. Keep accepted evidence
unchanged. In the PR description, name each path of the list above that the
change touches, with its number of changed files (for example `scripts/`,
2 files), and the human approval that covers it: a link or, when it was given
in a session, a quote with its time and place. The per-file list is the diff:
`git diff --name-only --no-renames origin/main...HEAD`. Get a material
independent review.

Tests change with behaviour under test-driven development and are not protected.
Change an existing assertion only when the approved behaviour changes, and never
weaken or delete a test to make a check pass.

Nothing enforces this list yet. A ruleset on `main` blocks deletion and
force-push and requires a pull request and the `ci-gate` check, but it requires
no approving review and has no rule for these paths. The standard control, a
`CODEOWNERS` file for these paths with required review from code owners, is not
set up. Issue #162 tests which GitHub controls hold. A ruleset alone cannot
check the scope of an approval or that the independent review ran.

## Validation and evidence

Use the existing repository checks as applicable:

- `scripts/check-host.sh` and `CRUX_HOST_PRESET=host-sanitize scripts/check-host.sh` for host behaviour and sanitizers.
- `scripts/check-format.sh`, `scripts/analyze-host.sh` and `scripts/check-dependencies.sh` for formatting, static analysis and architecture boundaries.
- `scripts/check-zephyr-smoke.sh`, `scripts/test-zephyr-time.sh 'mimxrt1060_evk@B//qspi'`, `scripts/test-execution.sh` and `scripts/test-time-periodic.sh` for applicable Zephyr builds, Twister/`native_sim`, execution and periodic scenario checks.
- `scripts/test-integration-probe.sh` for device, networking and integrated probe software checks and EVKB cross-builds. It does not operate or qualify the physical board.
- [Test guide](tests/README.md) and the active issue/PR for additional suites and their actual validation status.

Use the Linux Dev Container and documented west workspace configuration for supported commands. Choose tests appropriate to the change; do not rerun costly unrelated checks without a reason. Distinguish passing host tests, passing `native_sim` or Twister runs, passing GitHub Actions, successful EVKB compilation and **physical-board test evidence**. None implies the others. Record the tested revision, commands, configurations, failures, skipped checks and relevant artefacts in the issue/PR or applicable evidence document. Do not report unexecuted or blocked tests as passing.

## Safety and workspace boundaries

Verify Git status and the baseline commit before modifying work. Preserve unrelated or uncommitted changes. Do not use destructive Git resets, force pushes, clean-ups or file deletion to resolve environmental problems without explicit approval.

Physical programming, reset and other hardware operations require explicit authorisation for the **current task**, verified target/probe/Flash configuration and a safe execution setup. Past hardware approvals do not authorise unattended operations in a new task.

Use original work and appropriately licensed upstream material only. Do not import employer-owned or other confidential code, documents, credentials or restricted assets. Keep secrets and unrelated personal paths outside the repository and container. Do not mount the user home directory or Docker socket by default. Routine dependency setup using documented commands such as `west init` and `west update` is permitted. Do not otherwise modify other repositories or separately maintained planning materials without explicit authorisation for the current task.
