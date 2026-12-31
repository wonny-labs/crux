# Architecture decision records

Decision codes such as D4 or P9 are explained in the [glossary](../glossary.md).

A decision record holds one platform-wide decision that stays in force: its context, the options, their trade-offs, the recommendation and the owner's decision. A decision that belongs to one capability stays in that capability's contract or design document. Examples are the decision tables in the [product composition guide](../product-composition.md) and the [File root binding](../file-composition-interface.md).

| # | Title | Status |
| --- | --- | --- |
| [0001](0001-application-boundary-and-api-stability.md) | Application boundary and public API stability | Accepted, D10 phase 1 only. Amended by ADR-0002, ADR-0008 and ADR-0032 |
| [0002](0002-platform-direction-zephyr-execution-crux-services.md) | Platform direction: Zephyr for execution, Crux for services | Accepted, 13 November 2026. Amended by ADR-0003 |
| [0003](0003-p9-result-services-keep-narrow-thread-sync.md) | P9 result: services keep a narrow Crux Thread and Sync | Accepted, 14 November 2026 |
| [0004](0004-product-composition-of-management-services.md) | How a product composes the Crux management services | Accepted, 14 November 2026, as recommended (C8 deferred). Amended by ADR-0032 and ADR-0033 |
| [0005](0005-native-sim-test-watchdog-for-system-consumers.md) | How a consumer composes the Crux System service on native_sim with a test watchdog | Accepted, 14 November 2026, as recommended (S1 to S9) |
| [0006](0006-cryptographic-dependency-policy.md) | How Crux handles its cryptographic dependencies over time | Accepted, 14 November 2026, as recommended (Q1 to Q8) |
| [0007](0007-west-flash-and-debug-for-people-and-automation.md) | Zephyr's west flash and west debug for people and automation | Accepted, 21 November 2026, with conditions W1 to W3 |
| [0008](0008-versioning-and-release-rules.md) | Crux versioning and release rules | Accepted, 25 November 2026, as recommended (O2 to O8) |
| [0009](0009-tiered-ci.md) | Tiered CI for Crux and its product repositories | Proposed |
| [0032](0032-one-repository-for-crux-and-its-framework.md) | One repository for Crux and its optional framework | Accepted, 1 December 2026 |
| [0033](0033-ssh-start-as-a-composition-interface.md) | The SSH start as a composition interface | Accepted, 22 December 2026, as recommended (H1 and H2). Amends ADR-0004 C8. Amended by ADR-0034 |
| [0034](0034-mbed-tls-with-wolfcrypt-for-ssh.md) | Mbed TLS with wolfCrypt for SSH in one image | Accepted, 31 December 2026, as recommended (X1 to X5), Experimental. Amends ADR-0033 and D5 of the secure management design |

## Convention

- One file per decision, `NNNN-short-title.md`, numbered in order and never reused. The next new record is 0035: 0010 to 0031 are taken by records kept outside this repository.
- Each record has a status line: **Proposed**, **Accepted** (stating what the owner decided and the date, in the status line or in the record; the owner's words, and where they were given, may be kept in the record's linked history file under `docs/history/`), **Amended by ADR-NNNN** (the body stays and the later record names what it changes), **Superseded by ADR-NNNN** or **Withdrawn**.
- An accepted record's decisions are not rewritten. A later decision supersedes it with a new record, and the old record's status line links to the new one. The drafting narration, measurements and approval history of a record may move to `docs/history/`, with a pointer at the end of the record; the decisions and their consequences stay in the record.
- A record states options, trade-offs and a recommendation for each decision. It ends with a list of the decisions taken, by their codes.
- The facts behind a record, with their sources, can sit in a research note under [`docs/research/`](../research/app-boundary-and-api-stability.md).
- Accepting a record decides. It does not change code, checks or protected paths. Each of those is its own reviewed change.
