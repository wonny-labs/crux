# Framework board records

For a reviewer or a board user who needs to know what the framework's images have shown on a physical board. These
two records are the only board evidence of the framework. They are kept unchanged.

| Record | What it records | Revision read |
|---|---|---|
| [s2-first-board-run.md](s2-first-board-run.md) | The two runs of the former `net` image on one RT1060-EVKB Rev B on one bench (9 and 12 November 2026): link up, ping answered, one TCP exchange echoed, and what the runs do not show. | Crux pin `37c92b18` |
| [base-reset-buttons.md](base-reset-buttons.md) | The `base` image on one MIMXRT1060-EVKB, revision not confirmed (30 November 2026): which reset button kept the retained boot record, and what the run does not show. | the pin at `23c682d` |

## Where the records came from

Both records were written in `docs/framework/findings/` and moved here byte for byte from `d2440ff0`. A test
(`tests/docs/test_documentation_set.py`, `MovedBoardRecords`) compares the Git blob of each file with the one it had
there. The other findings notes of that folder were deleted; Git history keeps them.

Because the text is unchanged, two things in the records still refer to their first home:

- A relative link resolves from `docs/framework/findings/`: `../glossary.md` is
  [docs/framework/glossary.md](../../framework/glossary.md) and `../design/controller-framework-spec.md` is
  [docs/framework/design/controller-framework-spec.md](../../framework/design/controller-framework-spec.md).
- A step id names a build configuration of that time. S2 is the `net` image and S3 the `file` configuration, which
  `main` no longer builds. A file, job or option named with a step id corresponds to the one with the configuration
  name: `app/conf/s2.conf` to `app/conf/net.conf`, and the CI job `S2 build` to `net build`.

The `net` record names Crux's repository by its former name; its commit hashes did not change. Each record defines
the labels it uses: **Measured** and **Not shown** in the `net` record, **Recorded** and **Not shown** in the `base`
record.
