# Development history

Status: **historical.** This folder holds records of how Crux was built and checked. It keeps approval and run records, evidence tables with their row identifiers and superseded proposals. Earlier wording of the main documents is in Git history, not here. Nothing here is current guidance, with one exception: the [open questions of the first secure boot bench session](secure-boot-first-bench-session-notes.md#open-questions-for-the-first-bench-session) are still open, and the maintained procedure and bench kit link them as such.

For current behaviour start at the [repository README](../../README.md) and the [documentation map](../README.md).

## In this folder

| File | What it is |
| --- | --- |
| [`secure-boot-product-board-handoff.md`](secure-boot-product-board-handoff.md) | An example product-board hand-off checklist for secure boot. A product team keeps its own |
| [`secure-management-board-test-procedure.md`](secure-management-board-test-procedure.md) | An unrun bench procedure for the management services |
| [`secure-boot-first-bench-session-notes.md`](secure-boot-first-bench-session-notes.md) | Open questions and one-board observations removed from the secure boot board test procedure |
| [`adr-0001-record.md`](adr-0001-record.md), [`adr-0002-record.md`](adr-0002-record.md), [`adr-0003-record.md`](adr-0003-record.md), [`adr-0005-record.md`](adr-0005-record.md), [`adr-0032-record.md`](adr-0032-record.md) | Drafting narration, measurements, open questions and approval records of ADR-0001, 0002, 0003, 0005 and 0032 |
| [`component-readiness-record.md`](component-readiness-record.md) | The readiness table with its provenance, run records and progress markers |
| [`secure-boot-verification-ladder-record.md`](secure-boot-verification-ladder-record.md) | The verification ladder with its dated status, open points and method |
| [`rt1060-bench-freeze-and-capture-record.md`](rt1060-bench-freeze-and-capture-record.md) | The bench freeze and capture design as proposed: facts, options not taken, owner questions, order of work |
| [`management-in-a-product-record.md`](management-in-a-product-record.md) | Owner-decision logistics and run notes of the secure management product guide |
| [`execution-contract-proposal.md`](execution-contract-proposal.md), [`execution-validation.md`](execution-validation.md) | Superseded execution proposal and validation snapshot; current behaviour is in the [Thread and Sync contract](../thread-sync.md) |

## Historical records elsewhere in `docs/`

These records stay at their paths because other pages and checks name them:

| Page or folder | What it is |
| --- | --- |
| [`implementation-status.md`](../implementation-status.md) | Acceptance and execution status of the first Time implementation, phases M0 to M5 |
| [`baseline.md`](../baseline.md) | Frozen build and physical evidence of the first Time implementation, with exact commands and results |
| [`physical-verification-plan.md`](../physical-verification-plan.md) | Unexecuted plan, never an approval, for physical checks of GPIO, I2C and SPI |
| [`flash-safety-poc.md`](../flash-safety-poc.md) | Isolated proof of concept for Flash safety |
| [`messaging-validation.md`](../messaging-validation.md) | Software qualification record of the removed Crux Queue |
| [`plans/`](../plans/README.md) | Plans, designs and proposals; read each file's own status line |
| `evidence/` | Frozen validation records and review artefacts |

## Terms of the development history

| Term | Meaning |
| --- | --- |
| **Pilot**, **Time Pilot** | The first phase of this repository, which validated the Crux architecture with a Time implementation. Later, the name of this repository while it was the development and validation project of Crux. Records use the word for that phase, for limits that applied only then, and in the names of working sessions. The GitHub repository is now `wonny-labs/crux`, but the checkout folder in the west workspace is still `crux-pilot` |
| **M0 to M5 in `baseline.md` and `implementation-status.md`** | Phases of the first Time implementation plan, with acceptance identifiers such as `M5-03`. GitHub tracking numbers of this repository reuse some of these numbers: a page that cites those two records means the phase, and a page that cites issue numbers means the GitHub number |
| **Build A and Build B** | The two builds of the phase 1 experiment in ADR-0001 (decision D10): Build A uses plain Zephyr, Build B uses Crux with an adapter |
| **WP1a** | The first work package of the boot platform work, tasks 0 to 7 of issue #296 |
| **Evidence row identifiers** (E12, B65, F8, D165 ...) | A letter and a number that name one row of an evidence table, a findings list or a decision list in a record. They identify the row in that record only |
| **Draft PR, reviewer PASS** | Substantive changes arrive as Draft pull requests with recorded validation evidence and an independent review. A review PASS does not authorise a merge |
