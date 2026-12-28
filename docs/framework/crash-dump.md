# Find the cause of a fatal error

For the developer who has a device that reset after a fatal error: how to keep the evidence, and how to read it.

With `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP` a fatal error leaves a **crash record** in RAM that the reset keeps. The next
start logs which code failed. For more, save the RAM with a debug probe and open it in GDB: the call stack and the local
variables of the thread that failed.

It needs an Arm Cortex-M processor. The record has run on an emulated Cortex-M7 (QEMU) only. No board has shown that its
RAM keeps the record over a reset.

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

## Open the dump in GDB

1. Save the area with the debug probe before the next power cycle, for example from a GDB that is connected to the device:

   ```text
   (gdb) dump binary memory area.bin 0x20276f00 0x2027ef00
   ```

2. Turn it into a file for Zephyr's tool. The script refuses an ELF file of another image.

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
- **Power loss.** The RAM is lost.

Two builds of the same commits and the same configuration have the same image identity, even when uncommitted changes
differ. Release images come from clean trees.

## Secrets

A dump can hold any data of the thread that failed: a password during a login, a session key, user data. It stays in RAM
until the next fault, a power cycle or a [factory reset](capabilities.md), which overwrites it. Whoever can connect a debug
probe can read it. The log shows no general register for that reason. Treat a saved area as confidential, and delete it
after use.

The rules and their reasons are in the
[specification](design/framework-spec.md#51-retained-region-and-reset-classification-d4).
