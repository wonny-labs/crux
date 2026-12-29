# Reviewing a change

This page is a checklist for the person who reviews a pull request in this repository. The rules come from
[CONTRIBUTING.md](../../CONTRIBUTING.md), and each item names the section that states its rule. An item marked
"Practice." is something the repository's own files show but CONTRIBUTING.md does not state as a rule. Where
CONTRIBUTING.md says nothing, the page says so and invents no rule.

The words `PASS`, `REVISE`, `ESCALATE`, "owner" and "reviewer" are in the [glossary](../glossary.md#people-and-board-procedures).

## 1. Who reviews, and what they read

CONTRIBUTING.md, section "Pull requests and review":

- A material change gets an independent review by someone who did not write it.
- The reviewer reads the actual files and the checks, not the summary.
- AI assistance is not approval and not evidence. A claim about a test needs the actual result.

CONTRIBUTING.md does not define "material", does not say how many reviewers a change needs, and does not say how to
record the revision that you reviewed. Name the commit you reviewed in your comment: the checks that the author lists
are tied to a revision, and a review that names none cannot be compared with them.

## 2. The three verdicts

| Verdict | Meaning, from CONTRIBUTING.md "Pull requests and review", which links AGENTS.md |
|---|---|
| `PASS` | There is no blocking finding. |
| `REVISE` | There are blocking findings that the author can fix. The author fixes them and gets one re-check. |
| `ESCALATE` | The owner has to decide. |

A blocking finding is an unmet acceptance criterion, a broken rule of AGENTS.md or CONTRIBUTING.md, or a factual error. Other
findings go in the pull request. A `PASS` does not grant merge, scope, hardware or release authority.

When the re-check still finds a blocking problem, the verdict is `ESCALATE`, which sends the decision to the owner
(AGENTS.md). CONTRIBUTING.md does not say how a finding is closed, or who may close it.

Write the verdict, the revision it applies to, the checks you ran yourself and what you did not check. A `PASS`
that does not say what it covered is hard to use later.

## 3. Every change

- [ ] **The pull request text is complete.** It says what changed and why, lists under `Testing` each check that the
  author or a reviewer ran, with who ran it and its result, and names what was not run. The revision that each check
  ran on is in a pull request comment (CONTRIBUTING.md, "Pull requests and review").
- [ ] **No check is reported as passing that did not run.** A CI build is not described as a run on a board
  (CONTRIBUTING.md, "Pull requests and review").
- [ ] **The commit subjects follow the format.** `<type>: <summary>` in English, a lowercase imperative verb, no
  final full stop, aiming for fewer than 72 characters, with a type from the list in CONTRIBUTING.md ("Commit messages").
- [ ] **One logical change.** CONTRIBUTING.md, "Making changes", asks for one coherent purpose in a pull
  request.
- [ ] **Tests came first.** New behaviour and fixes have a test that the author watched fail. No test or check was
  weakened or deleted to make a change pass. An existing assertion changed only because the approved behaviour
  changed, and the pull request says so (CONTRIBUTING.md, "Making changes").
- [ ] **CI results were read for the head commit.** Practice. A green CI result does not replace review. CI is the
  reference for the Zephyr builds and the Twister runs, and a local result does not replace it (CONTRIBUTING.md,
  "The framework").
- [ ] **A claim about a board matches the record.** Of the images that `main` builds, only boot log lines of `base`
  across resets are recorded ([board record](../evidence/framework/base-reset-buttons.md)). The other board record is of the `net` image,
  which `main` does not build, twice, on one bench ([board record](../evidence/framework/s2-first-board-run.md)). A change must not claim
  more (CONTRIBUTING.md, "Pull requests and review"; the records are listed in
  [framework checks](contributing.md#what-the-framework-is-and-is-not)).
- [ ] **The text is fit for a public repository.** No name of an employer or customer, no proprietary product, runtime
  or private repository, no reference to a private planning document, no memory sizes of a real product, no
  secrets or absolute paths of a personal or build machine, no text that cannot be published under Apache-2.0
  (CONTRIBUTING.md, "Content rules"). `tests/framework/tooling/test_public_text.py` fails on the usual forms of the planning references
  and does not catch the rest. Read for those yourself.
- [ ] **Hashes only.** No firmware image, `.elf` or `.map` file goes into the repository, a release bundle or a CI
  artefact (CONTRIBUTING.md, "Content rules", and [release.md](release.md)). One exception: development images in
  a private internal feed ([Release bundle](../product-release.md#release-bundle), "Policy").
- [ ] **The tooling tests pass.** Practice: run `python -m unittest discover -s tests/framework/tooling` on the head commit, or read the
  `Tooling tests` job ([framework checks](contributing.md#build-and-test)). Several documents are pinned by these tests.

## 4. Documentation changes

CONTRIBUTING.md, "Documentation", asks for the link check and the documentation guidelines; beyond them and the
content rules above, these items are practice, taken from how the tests and the board records are written.

- [ ] **Each fact matches a file.** Open every file, command, number and name that a changed sentence cites.
  Some of these are pinned by tests, many are not. A sentence that cites a path, a job name or an option must still
  name something that exists.
- [ ] **No claim about an environment that nobody ran.** CI shows the runs. A document that says
  "works on" a system cites a recorded run (the pull request that adds the claim records it) or does not say it.
- [ ] **No claim that a CI build is a board run,** and no claim that a `native_sim` pass shows board behaviour
  (CONTRIBUTING.md, "Pull requests and review", and the glossary entry for `native_sim`).
- [ ] **No private names.** The same rule as in section 3 (CONTRIBUTING.md, "Content rules"), applied to quoted approvals and to examples.
- [ ] **The pinned text and its pin changed together.** Several tests pin sentences, for example the role sentence in
  `README.md` (`tests/framework/tooling/test_docs.py`). Change a pin only together with the text, and only when the approved
  behaviour changes (CONTRIBUTING.md, "Making changes"). The tooling tests show which sentence is pinned.
- [ ] **The links resolve.** `tests/framework/tooling/test_docs_navigation.py` checks the links of the index, of the pages that
  it names and of the edited pages. Check the others by opening them.
- [ ] **A board record is kept as written.** A later result is added as a dated update or a banner, and the earlier
  reading is not rewritten (the records under `docs/evidence/framework/`). Each statement in a record carries a label that fits its
  evidence (see the glossary entry "Finding"): **Measured** (run, with the command or CI job named), **Inferred** (read
  from source at a named revision and not run), **Recorded** (a CI result read from the logs at a named revision, or,
  in the `base` record, stated in the issue that reported the run), **Open** (not known) or **Not shown** (the record
  does not show it). The label set differs between records, so check the record's own definitions.
- [ ] **Dates and "now" are tied to a record or absent.** A date belongs to a recorded result. A phrase such as
  "currently" or "at the time of writing" becomes false later. Practice only.

## 5. Capability and driver changes

A change that adds a capability, a Crux component, a zone entry or a build option. The repository builds one image,
the base image (decision D8 of the [specification](design/framework-spec.md#9-decision-register)), so a
capability is a service of the framework in that image, not a build configuration of its own.
[adding-a-capability.md](adding-a-capability.md) has the recipe and the mechanical checklist; the points below are what
a reviewer verifies.

- [ ] **The base image stays the one image.** Practice, from decision D8 of the specification: a capability adds
  no build configuration, CI job or `Budget` row of its own. Offering a second image is a decision of the owner.
- [ ] **No limit changed to make a build pass.** `tests/framework/fixture/image/budgets/limits.json` holds the rows of `minimal` and `base`; its own
  comment says that a change there is a reviewed change, and CONTRIBUTING.md says a limit is not changed in the same
  pull request to make a change pass.
- [ ] **The boundary lists changed together.** A new allowed include means a change of `scripts/framework/check_boundary.py`,
  `tests/framework/tooling/test_boundary.py` and `docs/framework/composition-zone.md` in one pull request that is reviewed as such, with
  the reason why the public interface is not enough (CONTRIBUTING.md, "The framework"). There is no exception,
  waiver or per-file opt-out.
- [ ] **No include path in CMake.** `tests/framework/fixture/image/CMakeLists.txt`, `framework/management/management.cmake` and
  `framework/management/entropy.cmake` add none, because the check reads includes only (CONTRIBUTING.md, "The framework").
- [ ] **Kconfig dependencies hold in the resolved configuration.** An unmet dependency only prints a warning, and the
  image builds without the service. Look for the checks of the resolved `.config` and `zephyr.dts` in the `framework-base`
  job (`base-config`, `base-symbols`) and for the `REQUIRE` list of the `framework-budget-base` job in `scripts/ci/checks.toml`,
  each extended for the new service. Practice.
- [ ] **The service is tested where its code is.** Its portable part has host tests in `tests/framework/host`, and its Zephyr
  part runs in a scenario of `tests/framework`, which the `base` job runs (CONTRIBUTING.md, "Making changes").
- [ ] **Existing checks are extended, not loosened.** CONTRIBUTING.md, "Making changes", says: "Extend a check
  rather than loosen it." A new check id goes into `EXPECTED_FULL` in `tests/framework/tooling/test_ci_tiers.py`
  ([Crux CI, "Framework jobs"](../ci.md#framework-jobs)).
- [ ] **A driver or HAL question is raised, not settled in passing.** A change that adds GPIO, I2C or SPI use, or a
  Zephyr driver header in `tests/framework/fixture/image/src`, meets the rules in [adding-a-capability.md](adding-a-capability.md), section 5. The
  roadmap records GPIO, I2C and SPI as out of scope. CONTRIBUTING.md does not rule on them.

## 6. Evidence in the pull request

- [ ] Each check names **who ran it**, a pull request comment records the **revision** it ran on, and the description
  names what was not run (CONTRIBUTING.md, "Pull requests and review"). Practice: it also gives the command or
  configuration, so that a reviewer can repeat the check. A check that only the author says passed, with no revision,
  is not evidence yet.
- [ ] Practice: the kinds of result are kept apart: tooling tests, host tests, `native_sim` scenarios (CI), the
  cross-build for the board (CI) and a run on a board. None of them implies another. CONTRIBUTING.md says only that
  a CI build is not described as a run on a board.
- [ ] A check that did not run is described as not run (CONTRIBUTING.md, "Pull requests and review"). Practice:
  failures and skipped checks are listed too.
- [ ] For a change that moves the base image: the hashes are under `Testing` and the budget tables in a pull request
  comment (CONTRIBUTING.md, "The framework"), and nothing in the pull request publishes an image (CONTRIBUTING.md, "Content rules").

## 7. Files that need a reviewed change

When the change touches one of the files in the list
[Files that need a reviewed change](adding-a-capability.md#files-that-need-a-reviewed-change), say so in the review and
check the rule that stands next to it in that list. List the files of the change with:

```bash
git diff --name-only --no-renames origin/main...HEAD
```

CONTRIBUTING.md asks for the three boundary files to change together. `.github/workflows/*.yml` and
`scripts/framework/check_mbed_only.py` are protected paths of [AGENTS.md](../../AGENTS.md#protected-paths), because they
hold the checks and the licence gate of the Mbed TLS group: a change to them needs an approval that covers it.

Nothing enforces the list. A ruleset on `main` blocks deletion and force-push and requires a pull request and the
`ci-gate` check, but it requires no approving review and has no rule for the protected paths (AGENTS.md, "Protected
paths").

## 8. What the owner's approval must cover

CONTRIBUTING.md, "Pull requests and review" and "Versions and releases", reserve to the owner: merging a pull request, tags,
GitHub Releases and forks. A `PASS` or a green CI result does not give any of them. `docs/framework/board-bring-up.md` reserves
any run on a board, and [release.md](release.md) reserves a tag.

CONTRIBUTING.md does not say how an approval is recorded or how wide it is; AGENTS.md asks a pull request that
changes a protected path to link or quote the approval. The files of the repository show this practice:

- The approval names what it covers: this pull request, this tag, this run. [release.md](release.md) says that a tag needs the
  approval "given for that tag", and `docs/framework/board-bring-up.md` says that an earlier approval does not carry over to a
  new task.
- A review `PASS` informs the owner's decision and does not replace it.

When you review a change that needs an approval that is not in the pull request, give `ESCALATE` or say in the
review that the approval is missing. Do not treat your own `PASS` as that approval.
