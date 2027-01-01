# Documentation guidelines

Every documentation change in Crux passes this standard: what goes on each page, where each fact lives and how much detail it carries. It is for authors and reviewers of a documentation change. It covers the Markdown under `docs/`, the framework pages under `docs/framework/` included, and every `README.md`. Code comments and public API documentation follow the [coding guidelines](coding-guidelines.md). Links, the link checker and document versions follow [CONTRIBUTING.md](../CONTRIBUTING.md#documentation).

## 1. Review checklist

A change updates the whole page, not only the text that it adds.

- Remove or correct any text that the change makes wrong.
- Reorganise the sections, or move text to another page, when the change calls for it.
- Keep headings short, in [standard terms](https://developers.google.com/style/headings).
- Keep every rule, condition, limit, decision, open question and safety item that is still true; never cut one to save length.
  Never delete a fact that a reader needs and that has no other home: move it to a page whose type fits.

Then apply these tests in order to each page, section and sentence that the change adds or keeps.
Act on the first test that fails.

| # | Test | If it fails |
| --- | --- | --- |
| 1 | The page type fits the reader's task ([section 2](#2-one-purpose-per-page)). | Move the text to a page of the type that fits. |
| 2 | The text serves the heading it sits under. | Move it under the heading it serves. |
| 3 | The fact has no other home ([section 3](#3-one-home-per-fact)). | Keep it in its home and link there. |
| 4 | The reader of this page would fail or be confused without it ([section 4](#4-only-what-the-reader-needs)). | Move it to a page whose reader needs it, such as a record, the issue or the pull request, or cut it if no reader does. |
| 5 | It holds no history, provenance, status line, verification trail or measurement of a run, and no steps for a route that nobody ran; a limit stays in one short form ([section 5](#5-current-state-only)). | Move it to its home in section 3, or cut it if no reader needs it. |
| 6 | Its wording fits [section 7](#7-operating-systems-zephyr-and-other-platforms): Crux for any operating system, "Linux" in reader text, Zephyr linked rather than taught, no previous platform. | Reword it as section 7 says. |

## 2. One purpose per page

Each page has one type and one purpose. Its title names the subject, and its first paragraph says what the page is for and who reads it.

| Type | The reader wants to | It holds |
| --- | --- | --- |
| **Entry**: the repository README, the [documentation map](README.md), [Getting started](getting-started.md) | Decide quickly whether Crux fits, and start | What Crux is and for whom, in terms that fit any operating system ([section 7](#7-operating-systems-zephyr-and-other-platforms)), capabilities in plain words (no component names, Kconfig symbols or decision codes), a set-up path, links to the detail |
| **Tutorial** | Learn by doing | Numbered steps, each with its command and the result to expect; background is one sentence and a link |
| **How-to guide** | Finish one task they have chosen | Preconditions, the procedure and the result that shows it worked; background is one sentence and a link |
| **Reference**: contract, interface, policy, schema, glossary | Look up an exact fact | Every interface, behaviour, error, limit and option, exactly; a minimal example; migration notes when the contract requires them |
| **Explanation**: architecture, design rationale | Understand why the parts fit | Structure, reasons, alternatives and trade-offs, not procedures or option lists |
| **Dated**: record (one investigation, run, qualification or review; `docs/research/`), decision (`docs/decisions/`), plan (`docs/plans/`), history (`docs/history/`), evidence (`docs/evidence/`, `docs/baseline.md`) | Know what one activity found, decided, proposed or produced | That activity with its date, revision and limits. Never the only home of a current fact |
| **Template**: a file that a product copies and then owns, such as `templates/product/CONTRIBUTING.md` | Start a product file | Text the product owns after copying, without Crux history or status |

The first five types are **current-state pages**. Sections 4 and 5 apply to them.

### Which type is my page?

Take the first match: the dated folder's type; a record if the whole page is about one dated activity; a template; one of the three entry pages. Otherwise the reader's task decides: learning by doing (tutorial), doing a chosen task (how-to guide), looking facts up (reference), understanding (explanation). If a large part of the page fits another type, move that part to a page of its own type.

Record the specific type (`record`, `how-to` and so on) of each page outside the dated folders in [`tests/build/fixtures/docs_page_types.json`](../tests/build/fixtures/docs_page_types.json). A page that is not listed is checked as a reference page. Every page under `docs/framework/` has its type there; the check fails for one that has none.

## 3. One home per fact

Each fact, table, command and status lives on one page: the page whose type it belongs to. An option belongs to a reference page, a procedure to a how-to guide, a reason to an explanation or an ADR. Other pages link to it. Two exceptions keep pages usable: a tutorial or an entry page may repeat a command that it runs, exactly as its home writes it, with a link for the options; a how-to guide may repeat one configuration line in context.

Some content has a fixed home:

| Content | Home |
| --- | --- |
| A component's stability tier, planned removal, tested environments, evidence level and board testing | [Component readiness](component-readiness.md); [ADR-0001](decisions/0001-application-boundary-and-api-stability.md#decision-4-api-stability-and-change-policy) defines the tiers |
| What changed in a release | The release notes of each tag and the commit history ([ADR-0008](decisions/0008-versioning-and-release-rules.md)) |
| What a consumer changes to move to a new interface | The "Migration notes" section of that interface's contract |
| Why the project changed direction | The ADR that decided it; its drafting and approval narrative goes to [`docs/history/`](history/README.md) |
| Which pull request or issue delivered something, and who ran or reported what | The pull request and the issue |
| The results of a run: measured durations and sizes, logs, what was and was not verified | A record page, the pull request or `docs/evidence/` |
| Board runs of the framework and their evidence | The [framework roadmap](framework/roadmap.md) and the [framework board records](evidence/framework/README.md) |
| Proposals and open choices | `docs/plans/` or the issue |
| Rules for a change, review verdicts and approvals | [CONTRIBUTING.md](../CONTRIBUTING.md) |
| Include rules of each framework source tree | [Composition zone](framework/composition-zone.md) |
| Terms and decision codes | The [glossary](glossary.md); the management terms are in the [management glossary](management-glossary.md) |

Any current-state page keeps a limit at its point of use, in one short form ([section 5](#limits-stay-where-the-reader-uses-them)). A contract page, for example, may say in one sentence what a component's status means for the reader's code, such as `new product code does not use this header`, and link the readiness row.

### Paths and anchors that other files cite

Scripts, tests, public headers, templates and workflows cite some pages by path, anchor, heading, numbered section or step.
[`tests/docs/test_stable_anchors.py`](../tests/docs/test_stable_anchors.py) lists the registered targets with the files that cite them, and fails when one does not resolve.
It checks only the registered targets, not every reference.
To change a target, leave a heading at the old place with one sentence and a link, or change the target together with every file that cites it and update the list.

## 4. Only what the reader needs

Each page carries the detail that its type in section 2 names, and no more. Lead with what the reader needs most; prefer a link to a paragraph of background.

The reader of a guideline, a plan or an ADR needs the practice behind it: link the industry practice the page follows and say where it departs.

### Paragraphs and line breaks

Break text so that each block carries one idea, as the [Google developer documentation style guide](https://developers.google.com/style/paragraph-structure) and the [Microsoft Writing Style Guide](https://learn.microsoft.com/en-us/style-guide/scannable-content/) recommend.

- A paragraph covers one idea and stays short, about five sentences at most.
- Three or more parallel items become a list, and steps are numbered.
- Comparisons go in a table.
- A long paragraph of options or limits is split by topic.

Markdown ignores single newlines, so source line breaks do not change what readers see.
New or edited text puts one sentence on each line ([semantic line breaks](https://sembr.org/)), so that a diff shows which sentence changed.
Do not reflow text that a change does not otherwise touch.

In [CommonMark](https://spec.commonmark.org/0.31.2/#paragraphs), a blank line ends a paragraph and consecutive lines join into one, so the renderer sets the visible gap:

- Put one blank line between paragraphs and around every heading, list, table and fenced code block.
- Never put two blank lines in a row.
- Do not use `<br>` or other HTML for spacing.

These match the markdownlint rules MD012, MD022, MD031, MD032 and MD058 ([markdownlint](https://marketplace.visualstudio.com/items?itemName=DavidAnson.vscode-markdownlint), optional in VS Code).

## 5. Current state only

A current-state page states what is true at the revision it is read from. Outside the Migration notes section of a reference page, it holds none of the following; section 3 gives each its home.

- **Change narrative**: `was removed`, `previously`, `no longer`, `moved from`, `is now`, `since`, `will be removed`.
- **Dates and provenance**: the date of a change, `merged in PR #N`, who reported a result.
- **Verification trails**: `ran once on`, `has not been run yet`, `not yet verified`, `as reported by`.
- **Measurements of a run**: durations, sizes and timings from a run. A limit or guarantee that a contract makes is a fact, not a measurement.
- **Status lines**: only dated pages carry one at the top, such as `Proposal, not adopted`.
- **Routes that have not been run**: a procedure appears as steps only after it has been run. Until then the issue or a record holds it, and a known-limits note states the supported routes as a current fact.

An open item may link the open issue that tracks it, in one form only: `tracked in [#N](https://github.com/wonny-labs/crux/issues/N)`. Put a date that is a literal value, such as a default certificate start, in a code span.

Write the current rule instead of the change:

| Not this | This |
| --- | --- |
| `Crux Queue was removed in November; use k_msgq.` | `Use Zephyr k_msgq for queues.` The removal goes into the messaging contract's migration notes. |
| `The handle is no longer valid after close.` | `The handle is invalid after close.` |

### Limits stay where the reader uses them

A current-state page keeps each limit that its reader needs at the point of use: the experimental status of an API, an unsupported configuration, a feature that needs physical verification, a security limit, or the conditions of use.
Do not move such a limit away to Component readiness or a record, because a reader who does not see it there misses it.

- Write the limit in one short sentence, as a current fact, and link its home for the detail, such as the readiness row.
- Leave out its provenance (issue and pull request numbers, dates, who ran what) and its change narrative.
- State it once on the page, where the reader acts on it.

| Not this | This |
| --- | --- |
| `Nothing here has run on a board yet; see issue #123 from November.` | `Physical verification: no board evidence exists for this driver.`, with a link to its readiness row |

A limit stated with a lifecycle word needs no allowlist entry in [`test_docs_page_types.py`](../tests/build/test_docs_page_types.py); [Checks](#checks) lists what it counts.
Its allowlist falls only in the change that fixes the page: lower the entry in that change.
Never delete a limit to lower a count.

## 6. Onboarding and board pages

Onboarding follows the structure of [Zephyr's Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html): one path in which the board is a parameter (`-b <board>`), ending with a build and flash for the reader's board; `native_sim` is one more target. That path is the Zephyr one; after the shared set-up the reader may start with it or with Linux. The structure is the rule for Crux, for its [family repositories](naming-registry.md#who-may-use-the-crux-prefix), such as crux-codesys, and for product repositories.

| Page | Holds | Leaves out |
| --- | --- | --- |
| [Getting started](getting-started.md) | The Dev Container, a first build and one short "If you use a board" section with the one-time probe steps | Any step specific to one board |
| [Tutorial](tutorial.md) | Part A on Linux or Part B on Zephyr with `native_sim`, as the reader chooses after the shared set-up; neither needs the other. Part C runs a Part B sample on your board, with the table of supported boards | Board detail, and status (it links [Component readiness](component-readiness.md)) |
| Board pages: `docs/boards/<board>.md`, indexed by [`docs/boards/README.md`](boards/README.md) | Everything specific to one board, in the sections Board target, Switches and jumpers, Probe and connection, Flash and debug, Recovery, Board image profiles, Known limits | Anything not specific to that board |

Only the Crux board pages describe a board that Crux supports. A family or product repository links them and keeps only its own board steps, such as its image, wiring or fixtures. Adding a board is one board page, one row in the board index and one row in the tutorial's board table.

The framework pages under `docs/framework/` link the Crux board pages too and keep only the framework's own board steps: its image, its build command, the connection of the probe to its Dev Container, its VS Code tasks and debug profiles, and the log it expects.

## 7. Operating systems, Zephyr and other platforms

Crux is a platform for any team and for more than one operating system.
These rules apply to every current-state page, and most of all to entry pages.

- **Crux for any operating system.** Describe Crux as portable components, platform services and an implementation per environment, selected per target.
  Zephyr and Linux are the supported environments, and entry pages offer the Zephyr path and the Linux path side by side.
  Never call Crux `a Zephyr-based platform`, a Zephyr add-on or a Zephyr-only SDK.
  Where a page depends on today's Linux scope, state it in one short sentence as [Architecture](architecture.md#scope-and-support-boundaries) states it, and promise no dates or features.
  Leave room for the path of another environment, so that adding one does not rewrite the general pages.
- **"Linux" in reader text.** Call the environment "Linux", not "Host", "Host (Linux)" or "Linux Host".
  Existing identifiers keep their names and appear only as commands, paths or code: the `host` and `host-sanitize` presets, `scripts/check-host.sh`, directories and tests.
  The naming rule in [Architecture](architecture.md#component-ownership-and-source-layout) stays: `host` names the development and test role.
- **Zephyr is a linked prerequisite.** Crux pages do not teach Zephyr.
  Where the Zephyr path starts, list the Zephyr knowledge it needs as a prerequisite, such as west, Kconfig, devicetree and board targets, each with a link to the official Zephyr page.
  Where a Crux step depends on a Zephyr concept, one orienting sentence and a link are enough.
  Explain only what Crux adds or decides: which Zephyr facility Crux uses or expects, Crux conventions and Kconfig options, and where Crux deliberately differs.
- **No previous platform.** Present Crux as a new platform.
  A current-state page does not compare Crux with a previous platform or mention one, such as `FreeRTOS`, `lwIP` or a former in-house platform, and holds no term map or migration guide from one.
  Dated pages are records and keep their text.

## Status of a hypothesis or exit criterion

This section applies to a hypothesis, such as H1 to H4 of [ADR-0001](decisions/0001-application-boundary-and-api-stability.md#decision-5-crux-value-and-the-evidence-that-would-show-it), and to an exit criterion of a milestone, an issue or a decision record.
It governs how new or edited records state a status.
It does not restate any existing record, and it adds no approval: the gates in [AGENTS.md](../AGENTS.md#scope-and-authorisation) are unchanged.

| Status | Meaning |
| --- | --- |
| **Open** | No result yet, or results that cover only part of what the criterion says |
| **Blocked** | A recorded limitation stops the central claim from being tested or shown. The status names the limitation |
| **Failed** | A result tested the central claim and contradicted it |
| **Validated** | A result covers the criterion as worded, and no recorded limitation blocks its central claim |

1. **A result that proves only a narrow slice stays labelled as that slice.** The label names the component, environment, configuration, board, client and revision. It travels with the result when another document cites it.
2. **A recorded limitation that blocks the central hypothesis keeps the criterion Open, Blocked or Failed.** It is not counted as validated, whatever else passed.
3. **A narrow success never closes a broader criterion.** A result for one environment does not close a criterion worded for another, and the [kinds of evidence](architecture.md#engineering-and-validation-boundaries) do not imply one another. For example, a `native_sim` run of a management service is a `native_sim` result, and a criterion worded for a board stays Open or Blocked.
4. **Limits are written next to the result they limit**: in the same row, paragraph or status line, not only in another document or a later section.

The [component readiness table](component-readiness.md) applies the same reading to each component's evidence.

## Checks

| Check | What it enforces |
| --- | --- |
| [`test_docs_page_types.py`](../tests/build/test_docs_page_types.py) | Current-state pages, the framework pages included, hold no more change, provenance, status or verification markers than their allowlist entry in the fixture, and none of the wording that section 7 rules out. Verification markers, `Status:` lines and month-first dates count on `docs/framework/` pages only; board-run wording counts on the other pages only; `to be removed` counts everywhere. Lifecycle words such as `Experimental`, `Unstable`, `deprecated` and `frozen` do not count. Every framework page has a type in the fixture. Lower or remove an entry when you fix a page; never raise one. Raise a false positive in review. |
| [`test_docs_history_markers.py`](../tests/build/test_docs_history_markers.py) | Current-state pages hold no issue or pull request references other than the open-item form of section 5, no ISO 8601 dates outside code spans and no narration of runs (Results, Mutations, Local results, After review and Acceptance criteria headings, pass counts, commit hashes), except the counts in its baseline. Dated pages, templates, change log files and Migration notes, Change log, Release notes and Revision history sections are not counted. The baseline must equal the counts found, so it only shrinks: lower or remove the entry in the change that fixes the page. Raise a false positive in review. |
| [`test_stable_anchors.py`](../tests/docs/test_stable_anchors.py) | Each registered path, anchor, heading, numbered section and step that other files cite resolves; not every reference is checked ([section 3](#paths-and-anchors-that-other-files-cite)) |
| [`test_docs_onboarding.py`](../tests/build/test_docs_onboarding.py) | The structure of section 6 |
| [`test_readme_scope.py`](../tests/build/test_readme_scope.py) | No history or lifecycle markers in the repository README |
| `scripts/check_docs.py` | Local links and anchors, as [CONTRIBUTING.md](../CONTRIBUTING.md#documentation) describes |

The checks match text and structure only. Review applies the checklist in section 1 to everything else.

## Sources

[Diátaxis](https://diataxis.fr/), its [compass](https://diataxis.fr/compass/) and [how to use Diátaxis](https://diataxis.fr/how-to-use-diataxis/); Google [headings](https://developers.google.com/style/headings), [timeless documentation](https://developers.google.com/style/timeless-documentation) and [future features](https://developers.google.com/style/future); Google [paragraph structure](https://developers.google.com/style/paragraph-structure); Microsoft [top 10 tips](https://learn.microsoft.com/en-us/style-guide/top-10-tips-style-voice) and [scannable content](https://learn.microsoft.com/en-us/style-guide/scannable-content/); [semantic line breaks](https://sembr.org/); Write the Docs [principles](https://www.writethedocs.org/guide/writing/docs-principles/) and [docs as code](https://www.writethedocs.org/guide/docs-as-code/); Kubernetes [content guide](https://kubernetes.io/docs/contribute/style/content-guide/) and [page content types](https://kubernetes.io/docs/contribute/style/page-content-types/); GitLab [documentation style guide](https://docs.gitlab.com/development/documentation/styleguide/); [Zephyr Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). Keeping every rule, limit and safety item that is still true when a page is updated (section 1) is a Crux rule. Crux departs from GitLab and Kubernetes on one point: version notes stay out of current pages and go to the release notes and migration notes. As the Kubernetes [feature-state shortcode](https://kubernetes.io/docs/contribute/style/hugo-shortcodes/) shows a feature's state in the page that documents it, a Crux page keeps a limit where it applies, in one short form (section 5); the evidence level stays in Component readiness.
