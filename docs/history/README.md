# Development history

Status: **historical.** This folder holds the drafting narration, measurements, open questions and approval records of five decision records, as the [decision record convention](../decisions/README.md) places them here. Nothing here is current guidance: each decision stays in its record under `docs/decisions/`. Earlier wording of other pages, superseded proposals and run notes are in Git history, not here.

For current behaviour start at the [repository README](../../README.md) and the [documentation map](../README.md).

## In this folder

| File | Record of |
| --- | --- |
| [`adr-0001-record.md`](adr-0001-record.md) | ADR-0001, application boundary and public API stability |
| [`adr-0002-record.md`](adr-0002-record.md) | ADR-0002, platform direction |
| [`adr-0003-record.md`](adr-0003-record.md) | ADR-0003, services keep a narrow Crux Thread and Sync |
| [`adr-0005-record.md`](adr-0005-record.md) | ADR-0005, the System service on `native_sim` with a test watchdog |
| [`adr-0032-record.md`](adr-0032-record.md) | ADR-0032, one repository for Crux and its framework |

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
