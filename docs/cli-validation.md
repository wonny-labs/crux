# Command line: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2026-12-10.

Reader: someone who checks how the command line was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from those pages, as written, with links adjusted. Small wording edits are in Git history.
It is not the home of current rules: those are on the linked pages.

## From [`cli-contract.md`](cli-contract.md)

### Opening text

Status: implemented on Host with fake providers and a scripted transport. The owner's gate #183 has passed. It runs on `native_sim` in [the services image](native-management-services.md), over a test transport and over SSH in [the integrated image](ssh-integrated-image.md). The serial console runs on `native_sim` in `tests/native/cli_console` and in the framework's interactive image; [Component readiness](component-readiness.md) records its board state. A product starts it with `crux_cli_serial_start()` of `<crux/cli_zephyr.h>` (target `crux::cli_zephyr`, ADR-0004 phase 1b, Experimental), which owns the console thread and the UART of the devicetree alias `crux-serial0`. The decisions and reasoning are in
[the accepted proposal](plans/cli-contract-proposal.md), which this document does not repeat. L1 to L6 are accepted and AC2 is declined, as [the gate record, PR #209](https://github.com/wonny-labs/crux/pull/209) says. Where this document and the proposal differ, the choices below say why.

Owner: `components/cli`.

| Header | Target | Used by |
| --- | --- | --- |
| `<crux/cli.h>` | `crux::cli` | Projects: command tables and handlers |
| `crux_cli_adapter.h` | `crux_cli_adapter`, linked PRIVATE | The serial console, and the SSH adapter of #193 |
| `crux_cli_console.h` | `crux_cli_console` | The composition that owns the console thread |
| `src/cli_port.h` | Private | The provider of the event port |

### What exists

| Item | State | Evidence |
| --- | --- | --- |
| Registry: tables, validation, longest match, permission-aware help | Built | Host |
| Bounded parser and line editor, with no history (L6) | Built | Host, with random input under sanitizers |
| Session entry points `crux_cli_run` and `crux_cli_exec` | Built | Host |
| Transport `crux_cli_io_t`, with `crux_cli_write_terminal` for line ends | Built | Host, for serial and for a transport shaped like #205's |
| Built-in commands `help`, `logout`, `passwd`, `account list`, `account create`, `account remove`, `account role` and `account key` | Built | Host, on a scripted and on the real `crux_access` |
| Serial login loop and first-account setup `!setup` (L4) | Built | Host, on both. `native_sim` in `tests/native/cli_console` and in the scenario `crux.framework.native_sim.interactive` |
| Serial console over `crux_serial` (L1) | Built | Host: a scripted Serial and the real Linux provider on a pseudo-terminal |
| Security events | Port and recording fake. #234 is on `main`, and the provider that connects them was not added here. **#242 added it**, `crux_cli_security_events`, mapped as [the event contract](security-event-contract.md#from-the-command-line-and-file-service-ports) states. | Host here. The provider: Host, and `native_sim` in the [services image](native-management-services.md). |
| Shell rule (L5) at configuration, at compilation, by script and by image check | Built | Host for the rule's logic. Real builds in `scripts/test-cli.sh --zephyr`, which runs in the Zephyr CI job. |
| LPUART3 wiring | Compile only: `tests/zephyr/cli_serial_compile` | RT1060-EVKB compile and link, in CI. **Never flashed, and not evidence of a console.** |
| `crux_access` on Zephyr | Available to a composition, which lists the PSA ports: it runs on `native_sim` in [the management composition](native-management-composition.md). The serial console is composed under `CONFIG_CRUX_CLI_CONSOLE` in the test fixture `tests/native/cli_console` and in the framework's `native_sim` images (for example `tests/framework/interactive/prj.conf` and `tests/framework/fixture/image/conf/base.conf`). The application template, which is not one of the framework's test images and is one application for every board, also composes it in `templates/product/app/prj.conf`; [Component readiness](component-readiness.md) records its board state. | `native_sim` for Access. For the console, `native_sim` in `tests/native/cli_console` and in the Twister scenario `crux.framework.native_sim.interactive`, which makes the first account with `!setup` through the console's pseudo-terminal. No board. |
| `status`, `config *`, `device fingerprint` | Not built. They need #180 and #178. They register in a table when those land. | |
| Recovery command of #213 | Not built. Its shape is tested, below. | Host |
| SSH shell and exec | Built in [the CLI over SSH](cli-over-ssh.md), as below | Host through the fake provider. `native_sim` with OpenSSH: see that document. |
| `native_sim` console over a UART emulator | Built: the test fixture `tests/native/cli_console` starts the console on an emulated UART and creates the first account with `!setup` | `native_sim`, run by `tests/native/cli_console/run.sh` from `scripts/test-management-module.sh` |
| Physical serial login, acceptance criterion 3 of #181 | Not done. Hardware was not approved. | |

### Limits

Memory: a `crux_cli_context_t` is about 800 bytes on 64-bit Linux, with the line, the argument pointers and three password buffers, and it belongs to the caller, one per session. Keeping the secrets there rather than on the stack makes "cleared on every path" testable. No session allocates. **Stack use is unmeasured.** `account list` holds up to 8 account records on the stack, about 640 bytes. The component's objects for the RT1060-EVKB hold about 6.5 KB of text and 20 bytes of BSS, compiled against Zephyr v4.4.0 with default options. That is a compile result, not an image's cost.

### Connecting the real security events

This section was written when #234 had landed on `main` and the CLI was to stay connected to security events only through the port. #242 then added the provider, `crux_cli_security_events`, and this is its shape. A composition links that one file, the thin provider of the port, which translates and holds no state.

The provider is a few lines: it translates the port's four outcomes (`INVALID`, `LIMIT`, `DENIED`, `FAILED`) to the matching security event results, picks `cli.line_rejected` or `cli.console_error` by the event type, and passes the channel and the user name, or none for an empty name. It is `components/cli/src/cli_security_events.c`.

The identifiers `cli.line_rejected` and `cli.console_error` exist at 0x0500 and 0x0501, and the emit needs no session and does not wait on storage, as the port requires. The provider in the tree is `components/cli/src/cli_security_events.c`, the object target `crux_cli_security_events`. `tests/management_providers` tests it, and it runs in the [services image](native-management-services.md). Only that file changes if the header does, because nothing else in `components/cli` names a security event. An image with no provider does not link.

### Registering the recovery command of #213

The registry takes what #213 needs with no change, and `tests/cli/registry.c` tests this shape, which is a two-word serial-only permission command with its own context. The command itself is `crux_network_settings_cli_commands()` of `<crux/network_settings_cli.h>`, tested through the real registry by `NetworkSettings.cli`. It is this entry:

```c
static const crux_cli_command_t commands[] = {
    CRUX_CLI_COMMAND("network recover", "ignore the saved address at the next boot",
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_WRITE), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, recover, NULL),
};
```

It needs a session and its permission, so it cannot run before login. It does not exist on SSH, in any form. A forced password change holds it back, and its failed save reaches the user as one fixed line. A command that needs its own wording for a failed save prints it and returns `CRUX_CLI_OK`.

### Choices the proposal left open

| Point | Choice | Reason |
| --- | --- | --- |
| Where the console's types live | `crux_cli_console.h` and target `crux_cli_console`, not the adapter header | The proposal put `crux_serial_config_t` in the adapter header, which would make the SSH adapter depend on Serial and defeat the narrow transport |
| Field order of `crux_cli_command_t` | Pointers first, so a table entry has no padding worth the name. `CRUX_CLI_COMMAND`'s argument order is the proposal's. | The analyser refuses the proposal's order for 9 bytes of padding per entry, and every project goes through the macro |
| Line ends on a terminal | Added `crux_cli_write_terminal` and `crux_cli_line_ends_t` to the adapter header | The proposal says that adapters map line ends, and serial and SSH with a terminal would each repeat the same mapping, including keeping its place across a short write |
| Built-in commands | `help`, `logout`, `passwd`, `account list`, `account create`, `account remove` and `account role` are always registered by `crux_cli_init`, and `account key` with 6 or more tokens | A forced change needs `passwd` and `logout` to exist, whatever a project's tables say. The account commands need only `crux_access`, and give an image real permission commands: [contract](cli-contract.md#account-commands). |
| Added result | `CRUX_CLI_ERR_CANCELLED`, for Ctrl-C at a prompt | Nothing in the proposal's list means this, and `FAILED` would print a line |
| Session over, from `crux_cli_run` and `crux_cli_exec` | `CRUX_CLI_ERR_DENIED`, with `session ended` | The proposal's list has no such result. `OUTPUT` would make the console close and reopen a healthy port. |
| Output of a stuck or slow write ended by expiry | `CRUX_CLI_ERR_OUTPUT` | The contract's write has one failure result. The console reopens the port, which is harmless. |
| Output ended by expiry between two writes | `CRUX_CLI_ERR_DENIED`, with `session ended` | The transport took everything so far, so it can still take the reason |
| Words the proposal did not give | `line too long`, `invalid line`, `not available for exec`, `command failed`, `permission denied`, `service unavailable`, `session ended`, `input too long`, `password change required, use passwd`, `password changed`, `password not changed`, and the prompts `login: `, `password: `, `new user: `, `repeat: `, `current password: `, `new password: `, `> ` | Fixed words, open to change |
| "Prompt" for `passwords differ` in the setup table | The setup prompt | A typing mistake is the likely cause, and Ctrl-C leaves |
| The rule's text after `password not accepted` | `crux_cli_set_password_rule`, one setting for setup and `passwd` | The access policy holds a function and no text, and SSH's `passwd` needs it too |
| An empty name at the login prompt | Asks again, with no attempt | It is usually a key press to wake the console, and reveals nothing |
| An empty or overlong name at the setup prompt | `invalid name` at once | The password prompts would be wasted |
| A password over 128 bytes at the login prompt | `crux_access_login_password` with length 129 and a zeroed buffer | Access denies it by length with its own event, so the outcome stays in one place |
| An abandoned password prompt | Gives up after 60 read timeouts, and clears | An unattended console should not hold a partly typed secret. The proposal did not ask for this. |
| One byte per read | Always | No secret sits in a pending-input buffer of the CLI's own, and no read-ahead has to be kept between prompts. The transport's buffers are another matter, under declared limits. A paste can outrun the ring sooner. |
| Session check while reading a stream | Every 256 bytes | Otherwise a client that never pauses outlives the idle limit |
| Writes with no session | Three timed-out attempts, then a transport failure | There is no session limit to end them |
| Retry pause | 5 s, after every cycle, with an event per attempt | "Slow rate" was not given. The ring keeps other events under a persistent failure, and a user waits 5 s after a serial error. |
| A serial close that returns `BUSY` | Keeps the handle and closes it first in the next cycle | Nothing overlaps here, so this should not happen, and opening a second handle would be wrong |
| Compile rule's form | `#if` and `#error`, not `BUILD_ASSERT` | The proposal said `BUILD_ASSERT`. This file has the same effect and can be tested on the Host with no Zephyr headers. |
| Session-only check | Compares with a reviewed list, and fails on a difference | The proposal says "lists for review". A list that nothing compares is easy to miss. |
| SEGGER RTT in an image without the mark | Refused in every image, as in the [SEGGER RTT rule](cli-contract.md#segger-rtt-rule). Owner decision E1, 2026-11-28 | L5 allows any non-network shell backend in an image without management. An RTT shell has no login, so anyone with a debug probe on the board gets a shell, and RTT gives the probe a data channel into RAM |
| `CRUX_CLI_FLAG_FORCED_CHANGE_OK` on a `PERMISSION` command | It still needs its check, and Access denies everything during a forced change | The proposal's order: forced-change rule, then access class |
