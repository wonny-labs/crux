# Finding: reset buttons and the boot record of `base` on a board (30 November 2026)

Status: the repository owner ran a `base` image on one MIMXRT1060-EVKB, revision not confirmed, and reported it in
[issue 137](https://github.com/wonny-labs/crux-controller/issues/137).
This note says what the issue records and what it does not show.
It was written from the issue alone: no log capture, image hash or run procedure is published with it.

**Recorded** means stated in the issue; **Not shown** means that the issue does not show it.

## What ran

| Item | Value (Recorded) |
|---|---|
| Board | MIMXRT1060-EVKB, revision not confirmed; target `mimxrt1060_evk@B//qspi` |
| Image | `base` with `boards/retained.overlay`, built from a source export whose code matches `main` at `23c682d3bb8d2b3147e58e69d3aad66bbc78505f` (Crux as `west.yml` pins it there) |
| Programming | `west flash --runner jlink` |
| Console | the UART log |
| Supply | not removed for the first two button presses |

## Results

| Boot | Log lines | Times | Label |
|---|---|---|---|
| First boot after the flash | `reset cause=0x024`, `boot class=fault counter=1 threshold=3 safe mode=no retained region` | once | Recorded |
| After SW7, the power-on reset button | `reset cause=0x002`, `boot class=power counter=0` | twice | Recorded |
| After SW1, on the same image | `reset cause=0x002`, `boot class=normal counter=0` | once | Recorded |

`0x002` is the pin reset flag of Crux (`CRUX_RESET_CAUSE_PIN`).
`boot class=normal` needs a valid retained region, and `boot class=power` with that cause means an invalid one
(`framework/src/boot_record.c`): the region survived SW1 and did not survive SW7.

Both buttons report the same reset cause, so the cause line does not tell them apart.
The issue reports the first two presses as an unexplained loss of the record, and a later comment names the button as SW7.

## Not shown

- A watchdog reset, a software reset from the image, and a removal of the supply.
- What caused the first boot's reset cause: the issue gives the log line after the flash and no more.
- A non-zero boot counter across SW1, the last-fault record and the operator reset marker.
- The position of jumper J6, which selects how SW1 reaches the SoC, and the order of the SW1 press among the boots.
- Repeatability: another board, bench or board revision, and a second SW1 press.
- The network, web management, the serial command line, time synchronisation, the watchdog and safe mode.
- This was not the board check of [specification section 5.6](../design/controller-framework-spec.md#56-board-facts).
