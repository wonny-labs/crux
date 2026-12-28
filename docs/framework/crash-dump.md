# Find the cause of a fatal error

For the developer who has a device that reset after a fatal error: how to keep the evidence, and how to read it.

With `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP` a fatal error leaves a **crash record** in RAM that the reset keeps. The next
start logs which code failed, and with one more option [stores the record as files](#store-the-record-as-files). For more
than the log shows, open the record in GDB: the call stack and the local variables of the thread that failed.

It needs an Arm Cortex-M processor. The record has run on an emulated Cortex-M7 (QEMU) only, and the files in Host tests
and on `native_sim` only. **No board has shown that its RAM keeps the record over a reset**, and without that there is
nothing to log or to store.

## Turn it on

1. Reserve retained RAM and give it the node label `crux_framework_crash`. 32 KiB hold a thread stack of 16 KiB; the
   smallest area is 1 KiB. No other part of the image, the bootloader or the boot ROM may use the range, so take it out of
   the RAM of both images. The [application template](../../templates/product/README.md) does this for the reference board.

   ```dts
   crash_ram: retained-ram@20276f00 {
       compatible = "mmio-sram";
       reg = <0x20276f00 0x8000>;
       status = "okay";

       crux_framework_crash: crash-record {
           compatible = "zephyr,retained-ram";
           status = "okay";
       };
   };
   ```

2. Set `CONFIG_RETAINED_MEM=y` and `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP=y`. The second selects Zephyr's core dump with the framework as its backend and sets the
   other options that it needs. The build stops with a message when the product sets one of them to another value.
3. If thread stacks lie outside `zephyr,sram` and `zephyr,dtcm`, give their memory node the label
   `crux_framework_crash_ram`. The record reads memory only in these ranges.
4. Keep `zephyr.elf` of every image that you ship. Without it a dump cannot be read.

Zephyr's own report of a fatal error on the console (`ZEPHYR FATAL ERROR`) is off with this option, because it runs before
the dump and reads the thread that failed.

## Read the log of the next start

```text
last fault fatal net_worker 6023 sequence=1
last crash reason=25 thread=net_worker pc=0x00009b3a lr=0x00009b53 exception=0 uptime_ms=6023
last crash cfsr=0x00008200 hfsr=0x00000000 mmfar=0x00000000 bfar=0x90000004
last crash image=<framework commit>-<application commit>-<configuration hash>
last crash dump=379 bytes in RAM
```

- `reason`: Zephyr's number, below 16 from `include/zephyr/fatal_types.h` and from 16 on from
  `include/zephyr/arch/arm/arch.h`. 2 is a stack overflow and 4 a panic or a failed assertion.
- `pc`: the instruction that failed. `arm-zephyr-eabi-addr2line -e zephyr.elf 0x00009b3a` names the line.
- `exception`: 0 in a thread, otherwise the number of the exception or interrupt that ran.
- `cfsr` to `bfar`: the fault status registers of the Arm Cortex-M. A panic has none, so the line is missing.

## Store the record as files

`CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE=y` copies the record to the volume at the next start, so that nobody needs a debug
probe. Off by default; a product may turn it on. No board has shown yet that its RAM keeps the record. Read
[Secrets](#secrets) before you turn it on. It needs [Access](capabilities.md) on the image, and the
[file area](capabilities.md#file-area) for the download.

The storage worker begins about 10 seconds after the start, in safe mode too. Each record is two files in the directory
`crashes`:

| File | Content |
|---|---|
| `crash-<n>.bin` | The record as it was in RAM, for `scripts/crash_dump.py` |
| `crash-<n>.txt` | The lines that the log shows, for a reader without tools. Its last line is `end` |

A user with `access.manage` downloads them over SFTP from the area `crashes`, which nobody can write. The same user has
two commands, over serial and SSH:

| Command | What it does |
|---|---|
| `crash list` | Shows the text of each stored record |
| `crash clear` | Removes the files and the record in RAM, and leaves the security event `crash.files_cleared`. A file that is being read stays, and the answer counts it |

- **How many stay.** `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES`, 5 by default. The oldest goes only when a newer one is
  complete. The volume needs room for one record more than that.
- **The same fault again.** Two records of one place in one image are stored, a third is only logged. A device that fails
  at every start then neither wears the medium nor loses the record of another fault. The place is the reason, `pc` and
  `lr`, and the thread when `pc` is zero.
- **Failed assertions are one place.** Zephyr reports all of them from one function, so `pc` and `lr` are the same for
  each. After two, a third is stored only when one of those is gone, for example after `crash clear`. Until then it stays
  in RAM.
- **What is not stored stays in RAM** for the next start, for example when the volume is full. When two starts in a row
  reset while they store a record, the third erases its dump and keeps the cause.
- **After it is stored**, the RAM is erased on a volume that keeps its files (`CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP`). On a
  RAM disk the record stays in RAM, because the files go with the next reset.

The log says what happened: `crash record stored as crash-<n>.bin`, or `crash record not stored` with the reason.

## Open the dump in GDB

1. Download `crash-<n>.bin`, or save the area with the debug probe before the next power cycle, for example from a GDB
   that is connected to the device:

   ```text
   (gdb) dump binary memory area.bin 0x20276f00 0x2027ef00
   ```

2. Turn it into a file for Zephyr's tool. The script takes either file and refuses an ELF file of another image.

   ```sh
   scripts/crash_dump.py area.bin --elf build/zephyr/zephyr.elf --output core.bin
   ```

3. Start GDB with the command that the script prints. It connects through a pipe, because Zephyr's server otherwise
   listens on every network interface of the PC, and the dump can hold secrets.

With a stack overflow `pc` and `lr` can be zero, because the processor had no room to store them, and `backtrace` shows
nothing. `x/64a $sp` lists the stack with the functions that its return addresses belong to.

## What the record does not have

- **Other threads, global data and the interrupt stack.** For a fault in an interrupt handler, the registers show the
  place, and the dump has the thread that was interrupted.
- **A hang.** A watchdog reset is no fatal error; `last fault channel` names the thread.
- **The second fault.** Only the first fault of a start is kept. If the dump itself fails, for example on a damaged thread
  pointer, the cause and the registers stay and the dump is missing.
- **Some faults on a damaged thread pointer.** Zephyr can read the thread before it calls the dump, fault again and lock
  up. Then only the watchdog resets the device, and nothing is stored.
- **A fault before the retained region is ready.** The RAM can hold the record, but the next start does not report it.
- **Power loss.** The RAM is lost. Only a record that is already stored as files stays.

Two builds of the same commits and the same configuration have the same image identity, even when uncommitted changes
differ. Release images come from clean trees.

## Secrets

A dump can hold any data of the thread that failed: a password during a login, a session key, user data. It stays in RAM
until the next fault, a power cycle, or a [factory reset](capabilities.md) or `crash clear`, which overwrite it. A volume
that keeps its files also lets the store overwrite it, once the record is a file. Whoever can connect a debug probe can
read it. The log shows no general register for that reason. Treat a saved area as confidential, and delete it after use.

A stored record is at more risk: it outlives a power cycle, it is not encrypted, and whoever has the medium can read it.
Over the device only a user with `access.manage` reaches it. It stays until `crash clear`, a newer record or a factory
reset removes it, and a removed file can leave its blocks on the medium.

The rules and their reasons are in the
[specification](design/framework-spec.md#51-retained-region-and-reset-classification-d4).
