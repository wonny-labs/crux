# RTT log and shell in development images

For developers who debug a board through a SEGGER J-Link and have no serial port at hand. This page shows how to build a development image with Zephyr logging and the Zephyr shell on SEGGER Real-Time Transfer (RTT), and how to read them.

RTT is for development images only. A build without the development mark stops if it sets RTT, and `scripts/check-release-rtt.py` refuses a development image unless you pass `--allow-development`.

## What Crux provides

| Item | What it does |
| --- | --- |
| Snippet `crux-rtt-log` | Zephyr logging on RTT **channel 0**, the RTT terminal (`CONFIG_LOG_BACKEND_RTT`) |
| Snippet `crux-rtt-shell` | The Zephyr shell on RTT **channel 1** (`CONFIG_SHELL_BACKEND_RTT`). Log text is not repeated in this shell |
| Mark `CONFIG_CRUX_DEVELOPMENT_IMAGE` | Both snippets set it. Without it, a build that sets `CONFIG_USE_SEGGER_RTT` or any other RTT symbol stops at configuration ([`cmake/CruxDevelopmentRtt.cmake`](../cmake/CruxDevelopmentRtt.cmake)). This applies to every image, with or without management (the [command line contract](cli-contract.md#segger-rtt-rule)) |
| West group `crux-rtt` | The SEGGER RTT sources (`modules/debug/segger`), at the revision that Zephyr's own manifest pins. It is off by default, so an ordinary workspace cannot build RTT |
| [`scripts/check-release-rtt.py`](../scripts/check-release-rtt.py) | Release check of a built image: no development mark and no RTT symbol in `.config`, and with `--elf` no RTT control block `_SEGGER_RTT` in the image. `--allow-development` passes a marked image, for development CI only |

Log and shell use separate channels because Zephyr refuses them on the same channel (a `BUILD_ASSERT` in Zephyr's `subsys/shell/backends/shell_rtt.c`). Use one snippet or both.

## Limits

- An image with Crux management (`CONFIG_CRUX_CLI`, `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH`) cannot use `crux-rtt-shell`. Rule L5 of the [command line contract](cli-contract.md) allows only the serial shell backend there, and the build stops. `crux-rtt-log` works in such an image.
- An image with Crux Logging (`CONFIG_CRUX_LOGGING`) cannot use `crux-rtt-log`: Crux Logging refuses `CONFIG_LOG_BACKEND_RTT`.
- An image with `CONFIG_CRUX_MODULE=n` cannot use RTT in a build that loads the Crux module, for example with `-DZEPHYR_EXTRA_MODULES` naming this repository. The rule applies to every such build, and the mark depends on `CONFIG_CRUX_MODULE`, so Kconfig drops it. This also stops Zephyr's own `rtt-console` and `rtt-tracing` snippets. The Crux snippets do not set `CONFIG_CRUX_MODULE`: set it in the image.
- RTT needs a probe that supports it and a SoC for which Zephyr sets `CONFIG_HAS_SEGGER_RTT`. `native_sim` has no RTT.
- RTT uses RAM for its buffers, and the shell polls for input every 10 ms.
- Only one host program should read a channel at a time. Two readers take data from each other.

## Steps

Run the commands in the Dev Container, from the repository root (`/workspace/crux`). The board commands follow the [J-Link board route](board-jlink-usbipd.md): set that route up first. Flashing and attaching are physical operations, and each needs authorisation for the current task ([AGENTS.md](../AGENTS.md#safety-and-workspace-boundaries)).

1. **Fetch the RTT sources.** The first command **replaces** the workspace's group filter, so list every group that you use, for example `+crux-rtt,+crux-boot`.

   ~~~sh
   west config manifest.group-filter -- +crux-rtt
   west update segger
   ~~~

   Pass: `west list segger` prints the path `modules/debug/segger`.

2. **Build with the snippets.** This example builds the Time sample for the RT1060-EVKB with log and shell on RTT. Leave out the snippet that you do not need.

   ~~~sh
   west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/time_rtt samples/time/shell/zephyr \
       -S crux-rtt-log -S crux-rtt-shell
   ~~~

   Pass: the build ends with `zephyr.elf`, and `grep -E 'CONFIG_(CRUX_DEVELOPMENT_IMAGE|USE_SEGGER_RTT)=y' build/time_rtt/zephyr/.config` prints both lines.

3. **Flash** the image, only with authorisation for that operation:

   ~~~sh
   west flash -d build/time_rtt -r jlink
   ~~~

   Pass: `west flash` exits with status 0.

4. **Open the shell** on channel 1. `west rtt` starts the J-Link GDB Server without halting the target and connects a terminal to its RTT port (19021). Stop it with Ctrl+C.

   ~~~sh
   west rtt -d build/time_rtt -r jlink --rtt-channel 1
   ~~~

   Pass: the prompt `rtt:~$` appears, and `time help` answers.

5. **Read the log** on channel 0. Without the shell snippet, run `west rtt -d build/time_rtt -r jlink` in step 4 instead: channel 0 is its default. With both snippets, `west rtt` holds the RTT port for the shell, so read the log with SEGGER's RTT logger in a second terminal:

   ~~~sh
   JLinkRTTLogger -Device MIMXRT1062xxx6A -If SWD -Speed 4000 -RTTChannel 0 build/time_rtt/rtt-log.txt
   ~~~

   Pass: `build/time_rtt/rtt-log.txt` grows with log lines.

## RTT during a debug session

`west debug` and `west attach` with `-r jlink` start the J-Link GDB Server with its RTT port 19021 open. While the debug session runs, connect to channel 0 from a second terminal with `nc localhost 19021`. To choose channel 1 instead, send `$$SEGGER_TELNET_ConfigStr=RTTCh;1$$` within 100 ms of connecting; `west rtt --rtt-channel 1` does this for you, but it starts its own GDB Server, so stop the debug session first. RTT output pauses while GDB halts the target.

## Check that a release image has no RTT

Run the check on every image that you release, with the image's own build directory and no other option:

~~~sh
python3 scripts/check-release-rtt.py --config build/<image>/zephyr/.config --elf build/<image>/zephyr/zephyr.elf
~~~

Pass: it prints `OK: release image without RTT` and exits with status 0. For a cross-built image, set `NM` to the toolchain's `nm`, for example `NM=arm-zephyr-eabi-nm`. It exits with status 1 for an image with `CONFIG_CRUX_DEVELOPMENT_IMAGE`, with or without RTT.

Development CI may pass `--allow-development` to accept a marked image; the check then prints `OK: development image, allowed by --allow-development`. Never pass it in a release pipeline. It does not allow RTT in an image without the mark.

