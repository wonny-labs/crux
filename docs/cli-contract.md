# Command line contract

Status: implemented on Host with fake providers and a scripted transport. The owner's gate #183 has passed. It runs on `native_sim` in [the services image](native-management-services.md), over a test transport and over SSH in [the integrated image](ssh-integrated-image.md). The serial console runs on `native_sim` in `tests/native/cli_console` and in the framework's interactive image; [Component readiness](component-readiness.md) records its board state. A product starts it with `crux_cli_serial_start()` of `<crux/cli_zephyr.h>` (target `crux::cli_zephyr`, ADR-0004 phase 1b, Experimental), which owns the console thread and the UART of the devicetree alias `crux-serial0`. The decisions and reasoning are in
[the accepted proposal](plans/cli-contract-proposal.md), which this document does not repeat. L1 to L6 are accepted and AC2 is declined, as [the gate record, PR #209](https://github.com/wonny-labs/crux/pull/209) says. Where this document and the proposal differ, the choices below say why.

Owner: `components/cli`.

| Header | Target | Used by |
| --- | --- | --- |
| `<crux/cli.h>` | `crux::cli` | Projects: command tables and handlers |
| `crux_cli_adapter.h` | `crux_cli_adapter`, linked PRIVATE | The serial console, and the SSH adapter of #193 |
| `crux_cli_console.h` | `crux_cli_console` | The composition that owns the console thread |
| `src/cli_port.h` | Private | The provider of the event port |

## What exists

| Item | State | Evidence |
| --- | --- | --- |
| Registry: tables, validation, longest match, permission-aware help | Built | Host |
| Bounded parser and line editor, with no history (L6) | Built | Host, with random input under sanitizers |
| Session entry points `crux_cli_run` and `crux_cli_exec` | Built | Host |
| Transport `crux_cli_io_t`, with `crux_cli_write_terminal` for line ends | Built | Host, for serial and for a transport shaped like #205's |
| Built-in commands `help`, `logout`, `passwd`, `account list` | Built | Host, on a scripted and on the real `crux_access` |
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

## Structure

```mermaid
flowchart TB
    project["Project: command tables and handlers"] -->|"crux::cli"| public["&lt;crux/cli.h&gt;"]
    subgraph channels["Channel adapters, linking crux_cli_adapter PRIVATE"]
        console["Serial console<br/>components/cli/console"]
        ssh["SSH adapter, #193<br/>components/ssh/cli"]
    end
    console -->|"crux_cli_io_t"| core
    ssh -->|"crux_cli_io_t"| core
    public --> core["crux_cli_core<br/>registry, parser, sessions, built-ins"]
    core --> access["crux_access<br/>check, permitted, touch, change password"]
    console --> access2["crux_access adapter<br/>login, first account, logout"]
    console --> serial["crux_serial<br/>LPUART3 on the EVKB"]
    ssh --> provider["SSH provider, #205"]
    core --> port["crux_cli_port_event"]
    console --> port
    port -.->|"Host tests"| fake["Recording fake"]
    port -.->|"thin provider, #242"| events["crux_security_event_emit"]
```

Serial and SSH are two users of one transport. `crux_cli_adapter.h` names no serial or SSH type, and `scripts/check-cli-boundary.py` fails if it does.

## Limits

Defaults, each a build setting: `CRUX_CLI_LINE_MAX` and `CRUX_CLI_TOKENS_MAX` as CMake cache entries, and `CONFIG_CRUX_CLI_LINE_MAX` and `CONFIG_CRUX_CLI_TOKENS_MAX` on Zephyr.

| Limit | Default | When exceeded |
| --- | --- | --- |
| Input line, bytes before the line end | 320 | The rest is discarded, and the whole line is `line too long`, status 2, with nothing run |
| Tokens in the line, counting the command's words | 10 | `invalid line`, status 2, before any lookup |
| Command name | Two words | Longest match, then the remaining tokens are arguments |
| Quoted value | Double quotes, with `\"` and `\\` inside | Anything else is `invalid line`, status 2, before any lookup |
| Escape sequence | 32 bytes | Later bytes are ordinary input again |

A build check refuses a line limit below the 301 bytes that `config set <31-byte name> "<128-byte value>"` needs with every value byte escaped. That size comes from the proposal: no `config set` command is registered yet.

Memory: a `crux_cli_context_t` is about 800 bytes on 64-bit Linux, with the line, the argument pointers and three password buffers, and it belongs to the caller, one per session. Keeping the secrets there rather than on the stack makes "cleared on every path" testable. No session allocates. **Stack use is unmeasured.** `account list` holds up to 8 account records on the stack, about 640 bytes. The component's objects for the RT1060-EVKB hold about 6.5 KB of text and 20 bytes of BSS, compiled against Zephyr v4.4.0 with default options. That is a compile result, not an image's cost.

## Input

Bytes arrive one at a time, through one state machine shared by lines and secrets.

| Input | Line | Secret |
| --- | --- | --- |
| CR, LF, or CR LF, even across reads | Ends the line | Ends the entry |
| Backspace, DEL | Removes a byte | Removes a byte, with no echo |
| Ctrl-U | Clears | Clears, with no echo |
| Ctrl-C | Clears and prompts again | Stops the prompt, and the buffer is zeroed |
| ANSI escape sequence, including one split across reads | Dropped | Dropped |
| Line end or Ctrl-C inside a sequence | Still acts | Still acts |
| Other C0 controls, including NUL and TAB | Dropped | Dropped |
| Bytes above 0x7F | Only inside quotes, or the line is `invalid line` | Kept |

`crux_cli_exec` has no line editing, so a control byte in its line is `invalid line`, not dropped.

The session is checked at each read timeout and every 256 bytes, so a stream with no line end and no timeout cannot outlive the idle and absolute limits. Only a complete line refreshes the idle timer. Finishing a secret prompt does too.

## Dispatch

```mermaid
flowchart TD
    line["A complete line"] --> touch{"crux_access_touch"}
    touch -- "not OK" --> ended["session ended, and the session stops"]
    touch -- OK --> long{"over the line limit?"}
    long -- yes --> toolong["line too long, status 2, event"]
    long -- no --> tok{"tokenises?"}
    tok -- no --> invalid["invalid line, status 2, event"]
    tok -- yes --> find{"name found?"}
    find -- no --> unknown["unknown command, status 127"]
    find -- yes --> channel{"channel bit?"}
    channel -- no --> unknown
    channel -- yes --> forced{"forced change, and no flag?"}
    forced -- yes --> unknown
    forced -- no --> perm{"crux_access_check,<br/>for a PERMISSION command"}
    perm -- "not OK" --> unknown
    perm -- OK --> exec{"interactive, under exec?"}
    exec -- yes --> notexec["not available for exec, status 2"]
    exec -- no --> args{"argument count?"}
    args -- wrong --> usage["usage line, status 2"]
    args -- right --> run["Handler"]
```

Rule L3 is the fan-in to `unknown command`: hidden, wrong channel, forced change and unknown give the same words and status 127. Every limit comes before the lookup, so it cannot tell them apart either. Only a command the session can run reaches `not available for exec` or a usage line. Output timing is not equalised, as the proposal says.

| Handler result | Line | `exec` status |
| --- | --- | --- |
| `OK` | None | 0 |
| `FAILED`, `INVALID_ARGUMENT`, or a value outside the enumeration | `command failed` | 1 |
| `DENIED` | `permission denied` | 1 |
| `NOT_READY` | `service unavailable` | 1 |
| `USAGE` | `usage: <name>: <summary>` | 2 |
| `TOO_LONG` | `input too long` | 2 |
| `CANCELLED` | None, because the prompt already wrote `^C` | 1 |
| `OUTPUT` | None. The session stops. | 1 |

| Event | When | Fields |
| --- | --- | --- |
| `cli.line_rejected`, outcome `LIMIT` | Over the line or token limit | Channel, and the session's user. Never the line. |
| `cli.line_rejected`, outcome `INVALID` | Malformed, or an unknown name | The same |
| `cli.line_rejected`, outcome `DENIED` | Wrong channel, or a forced change | The same |
| Access's `permission_denied` | A typed `PERMISSION` command that fails the check | Access's own, with no CLI event on top |
| `cli.console_error`, outcome `FAILED` | A port that will not open, a transport failure, or a failed close | Channel |

`help` uses `crux_access_permitted`, so it leaves no denial, whatever it hides, and `help <hidden>` leaves no event at all.

## Serial console

```mermaid
stateDiagram-v2
    [*] --> Closed
    Closed --> LoginPrompt: open
    Closed --> Closed: open fails, event, pause 5 s
    LoginPrompt --> PasswordPrompt: a name, however malformed
    LoginPrompt --> LoginPrompt: empty line or Ctrl-C
    LoginPrompt --> Setup: exactly !setup
    PasswordPrompt --> LoginPrompt: Ctrl-C, 60 idle polls, or a refused login
    PasswordPrompt --> Session: login OK
    Setup --> Setup: differ, rejected password, invalid name
    Setup --> LoginPrompt: every other outcome, or Ctrl-C
    Session --> LoginPrompt: logout, expiry, lost lock
    LoginPrompt --> Closed: transport failure, event, close, pause 5 s
    PasswordPrompt --> Closed: transport failure, event, close, pause 5 s
    Setup --> Closed: transport failure, event, close, pause 5 s
    Session --> Closed: transport failure, logout, event, close, pause 5 s
```

```mermaid
sequenceDiagram
    participant U as Console user
    participant C as Login loop
    participant A as crux_access
    participant R as crux_cli_session_loop
    U->>C: alice
    C->>U: password:
    U->>C: password, not echoed, into the context's secret buffer
    C->>A: crux_access_login_password(name, password, serial origin)
    A-->>C: OK, session
    C->>C: zero the name and the password
    C->>R: run
    R->>U: must-change notice, if pending, and prompt
    U->>R: command
    R->>A: touch, must-change, check
    R->>U: output
    U->>R: logout
    R-->>C: OK
    C->>A: crux_access_logout
    C->>U: login:
```

The proposal's tables, as implemented:

| `crux_access` result at login | Console output |
| --- | --- |
| `OK` | The prompt, and the must-change notice if the session requires it |
| `DENIED`, `INVALID_ARGUMENT`, or anything without a row | `login failed` |
| `RETRY_LATER` | `try again in N s`, rounded up. The console does not sleep. |
| `BUSY` | `busy, try again` |
| `NO_RESOURCES` | `no session available` |
| `NOT_READY` | `login unavailable` |

| First-account setup | Console output | Next |
| --- | --- | --- |
| The two entries differ | `passwords differ`, with no call | Setup prompt |
| `OK` | `account created`, and no session opens | Login prompt |
| `DENIED`, or anything without a row | `setup not available` | Login prompt |
| `PASSWORD_REJECTED` | `password not accepted`, then the rule's text if `crux_cli_set_password_rule` set one | Setup prompt |
| `INVALID_ARGUMENT` | `invalid name` | Setup prompt |
| `STORE` | `could not save, a later boot may use either` | Login prompt |
| `NOT_READY` | `login unavailable` | Login prompt |

A wrong password, an unknown name and a disabled account print the same words. Nothing about the device appears before login, except log text in the shared mode below. The name is in the line buffer and the password in the context's own buffers, and both are zeroed on every path, which `tests/cli/login.c` and `login_real.c` check by scanning the context.

### Console and Logging on one UART

A product chooses with the Kconfig choice `CRUX_CLI_CONSOLE_UART`:

| Symbol | Behaviour |
| --- | --- |
| `CRUX_CLI_CONSOLE_UART_DEDICATED` (default) | The console owns the UART of `crux-serial0` alone. Logging uses Zephyr's UART backend on the UART that `zephyr,log-uart` names, which must be another one. |
| `CRUX_CLI_CONSOLE_UART_SHARED` | One UART. A Crux Logging backend replaces Zephyr's UART backend on the UART of `crux-serial0`, and the console prints what it queues. It needs `CONFIG_CRUX_LOGGING` and `CONFIG_LOG_BACKEND_UART=n`, and the UART's devicetree `current-speed` must equal `CONFIG_CRUX_CLI_CONSOLE_BAUD_RATE` (default 115200); the build refuses anything else. `zephyr,log-uart` is optional, and when chosen it names `crux-serial0`. The choice turns on Logging's own `CONFIG_CRUX_LOGGING_CONSOLE_BACKEND`, so Logging reads no command line symbol. |

In the shared mode, which follows the multiplexing of Zephyr's shell log backend without the Zephyr shell:

- **Before the console's thread starts, while the console has no port open, and after `log_panic()`**, the backend writes each message directly with `uart_poll_out`, as Zephyr's UART backend does. When an open fails (for example a quarantined Serial binding) or the port closes after a failure, and at the panic, it first writes, once and in order, what the console had not shown.
- **In between**, the backend formats each message and puts it in a queue of `CONFIG_CRUX_LOGGING_CONSOLE_QUEUE_BYTES` (default 2048), whole or not at all. The log thread never waits for the console's output; it waits only while the console switches the mode, and after a port failure while the queue is written out (2048 bytes take about 180 ms at 115200 baud). A message that does not fit is dropped and counted, and the console prints `--- N log messages dropped ---` where the gap is. A message longer than 512 bytes is cut and ends with `...`. A control byte other than LF and TAB is printed as `?`.
- **The console prints log text only while it waits for input**: it clears the input line (`CR`, `ESC [K`), writes up to about 512 bytes of log text, and redraws the prompt and the typed text. Typed input is read first. A secret is never redrawn, because it is never echoed: at a password prompt only the prompt comes back. Command output is never interleaved, because no read happens while a command prints; log text waits for the next prompt. While the console is idle at a prompt, a line waits at most 100 ms.
- **Log text can appear before login**, at the login prompt. That is the same physical-access exposure as a separate log UART.
- **The rate bounds the log text.** Direct output goes at the devicetree's `current-speed`, which is why it must equal the console's rate. An idle console writes about 512 bytes of log text per 100 ms wait, which at 115200 baud is about 3.5 kB/s. A faster sustained rate fills the queue, and the rest is dropped and counted.

Limits: a line longer than a prompt and `CRUX_CLI_LINE_MAX` is not redrawn, and the log text starts on a new line instead. After a panic, if the product's fatal error handler lets the system go on, console output and panic output can interleave. A close that fails and keeps the handle (`CRUX_ERR_BUSY`) keeps log text in the queue until a later close succeeds. When a Serial binding is quarantined because it could not restore the UART's settings, the UART's state is unknown, and direct log text may be garbled. Locks, ISR context and the panic path are described at the top of `components/logging/ports/zephyr/logging_console_backend.c`. Tests: `tests/cli/console_log.c` and `tests/cli/console_shared.c` on the Host, and the fixture `tests/native/cli_console/shared` on `native_sim`, with the refusals, from `tests/native/cli_console/run.sh`. The shared mode is also cross-built for `mimxrt1060_evk@B//qspi`, with the console on LPUART1, by `scripts/test-management-mbed-rt1060.sh build` ([the fixture and its checks](../tests/zephyr/cli_console_shared_compile/run.sh)); a build check only, which flashes and runs nothing ([what has run](component-readiness.md)). That build sets `CONFIG_UART_CONSOLE=n`: the board turns Zephyr's UART console on, which would own the console's UART, and the build refuses it.

## What #193 uses

The SSH adapter links `crux_cli_adapter` PRIVATE, and one `crux_cli_context_t` per session. From `crux_cli_adapter.h`:

```c
typedef struct {
    int (*read)(void *transport, void *buffer, size_t length, uint32_t timeout_ms);
    int (*write)(void *transport, const void *buffer, size_t length, uint32_t timeout_ms);
    void *transport;
    bool echo;
} crux_cli_io_t;

crux_cli_result_t crux_cli_run(crux_cli_context_t *context, const crux_cli_io_t *io,
                               crux_access_channel_t channel, crux_access_session_t session);
crux_cli_result_t crux_cli_exec(crux_cli_context_t *context, const crux_cli_io_t *io,
                                crux_access_channel_t channel, crux_access_session_t session,
                                const char *line, size_t length, int *exit_status);
int crux_cli_write_terminal(crux_cli_line_ends_t *state,
                            int (*write)(void *transport, const void *buffer, size_t length,
                                         uint32_t timeout_ms),
                            void *transport, const void *buffer, size_t length, uint32_t timeout_ms);
```

| Provider of #205 | Transport |
| --- | --- |
| `read`: `CRUX_OK` | `*transferred` |
| `read`: `CRUX_ERR_TIMEOUT` | 0 |
| `read`: `CRUX_ERR_NO_DATA`, `CRUX_ERR_IO`, `CRUX_ERR_INVALID_STATE` | -1 |
| `write`: `CRUX_OK` | `*transferred`, which can be short |
| `write`: `CRUX_ERR_TIMEOUT` | 0 |
| `write`: `CRUX_ERR_IO`, `CRUX_ERR_INVALID_STATE` | -1 |

The two entry points, `crux_ssh_cli_shell` and `crux_ssh_cli_exec`, are in `components/ssh/cli/crux_ssh_cli.c`: each wraps the provider's `read` and `write` as the table says, and `crux_ssh_cli_shell` passes the `terminal` flag to set `echo` and the line-end mapping. A shell returns 0 when `crux_cli_run` ends in `CRUX_CLI_OK` and 1 otherwise. An exec returns the exit status that `crux_cli_exec` set.

`tests/cli/ssh_shape.c` runs exactly this mapping against a stand-in with #205's statuses, and shows that permitted and rejected commands print the same as on serial. The real entry points are in `components/ssh/cli/crux_ssh_cli.c`, and `tests/ssh/cli` runs them through #205's fake provider: see [the CLI over SSH](cli-over-ssh.md). The provider applies its own `io_timeout_ms`, so `timeout_ms` goes unused. `crux_access_logout` stays with #192's `connection_closed`, and the CLI calls `crux_access_touch` itself for each complete line. `crux_cli_run` reads one byte per call.

The `shell` callback says whether the client asked for a terminal, and that sets `echo` and the line-end mapping. The `exec` callback does not, so exec always has neither.

## Connecting the real security events

This section was written when #234 had landed on `main` and the CLI was to stay connected to security events only through the port. #242 then added the provider, `crux_cli_security_events`, and this is its shape. A composition links that one file, the thin provider of the port, which translates and holds no state.

The provider is a few lines: it translates the port's four outcomes (`INVALID`, `LIMIT`, `DENIED`, `FAILED`) to the matching security event results, picks `cli.line_rejected` or `cli.console_error` by the event type, and passes the channel and the user name, or none for an empty name. It is `components/cli/src/cli_security_events.c`.

The identifiers `cli.line_rejected` and `cli.console_error` exist at 0x0500 and 0x0501, and the emit needs no session and does not wait on storage, as the port requires. The provider in the tree is `components/cli/src/cli_security_events.c`, the object target `crux_cli_security_events`. `tests/management_providers` tests it, and it runs in the [services image](native-management-services.md). Only that file changes if the header does, because nothing else in `components/cli` names a security event. An image with no provider does not link.

## Registering the recovery command of #213

The registry takes what #213 needs with no change, and `tests/cli/registry.c` tests this shape, which is a two-word serial-only permission command with its own context. The command itself is `crux_network_settings_cli_commands()` of `<crux/network_settings_cli.h>`, tested through the real registry by `NetworkSettings.cli`. It is this entry:

```c
static const crux_cli_command_t commands[] = {
    CRUX_CLI_COMMAND("network recover", "ignore the saved address at the next boot",
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_WRITE), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, recover, NULL),
};
```

It needs a session and its permission, so it cannot run before login. It does not exist on SSH, in any form. A forced password change holds it back, and its failed save reaches the user as one fixed line. A command that needs its own wording for a failed save prints it and returns `CRUX_CLI_OK`.

## Zephyr shell rule

| Level | Where | Checks | Tested by |
| --- | --- | --- | --- |
| Configuration | `cmake/CruxManagementShell.cmake`, from `zephyr/CMakeLists.txt` for every image | All three image rows | `tests/build/test_management_shell.py` for the logic, `test_cli_composition.py` on real builds |
| Compilation | `components/cli/ports/zephyr/cli_shell_rule.c` | The management rows | `test_management_shell.py`, compiling it with each symbol |
| Script | `scripts/check-management-shell.py --config` | All three rows on a built `.config` | Both |
| Image | The same script, `--elf` | No shell symbol, the shell's sections empty, and all 10 of their markers present, so a stripped image or an empty listing fails | Saved `nm` output, a real ELF on the Host, stripped and not, and real RT1060 and `native_sim` images |

| Image | `CONFIG_SHELL` | Backends |
| --- | --- | --- |
| Has `CONFIG_CRUX_CLI`, `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH`, and no `CONFIG_CRUX_DEVELOPMENT_IMAGE` | Must be `n` | None |
| Has one of those, and is marked | May be `y` | `SHELL_BACKEND_SERIAL` and its options only |
| Has none of those | May be `y` | Anything except the network backends (Telnet, WebSocket, MQTT and, from Zephyr v4.5.0, SSH) and `MCUMGR_GRP_SHELL`. `SHELL_BACKEND_RTT` also needs the mark, by the [SEGGER RTT rule](#segger-rtt-rule) |

The rule reads `CONFIG_CRUX_WEB` and `CONFIG_CRUX_SSH` by name. Both symbols now exist in `zephyr/Kconfig`, so the rule applies to every image that sets them. Host tests cover the rule's logic for them. No document records the image check running on an image that sets `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH`.

Real builds here cannot set `SHELL_BACKEND_WEBSOCKET` or `MCUMGR_GRP_SHELL`, because they need the mbedtls and zcbor modules. The default workspace, which CI uses, fetches neither, so Kconfig drops those symbols. That holds only for the default workspace: `mbedtls` is pinned in the optional `crux-secure-management` group, and a workspace with that group could set the first. `zcbor` is not pinned at all. Host tests cover those two at each level. A real build covers `SHELL`, the dummy backend, Telnet and MQTT. A marked image on `native_sim` also proves that the image check can fail, because it holds a real shell.

### SEGGER RTT rule

Every image, with or without management, may set `CONFIG_USE_SEGGER_RTT` or any other RTT symbol only with `CONFIG_CRUX_DEVELOPMENT_IMAGE`. `CONFIG_HAS_SEGGER_RTT`, the SoC capability, does not count. The rule narrows the third row of the table above. The mark depends on `CONFIG_CRUX_MODULE`, so an image with `CONFIG_CRUX_MODULE=n` cannot use RTT in a build that loads the Crux module. [The RTT guide](rtt-development-console.md) gives the steps and limits.

| Level | Where | Checks | Tested by |
| --- | --- | --- | --- |
| Configuration | `cmake/CruxDevelopmentRtt.cmake`, from `zephyr/CMakeLists.txt` for every image | RTT symbols without the mark | `tests/build/test_development_rtt.py` for the logic, `scripts/test-rtt-development.sh` on real EVKB builds |
| Script | `scripts/check-release-rtt.py --config` | The same, and by default the mark itself, so a release pipeline fails on a development image. `--allow-development` passes a marked image | Both |
| Image | The same script, `--elf` | No RTT control block `_SEGGER_RTT` in an unmarked image, and the kernel entry `z_cstart` present, so a stripped image fails | Saved `nm` output, and a real EVKB image in `scripts/test-rtt-development.sh` |

## Tests

`scripts/test-cli.sh` runs the suites under `host-debug` and `host-sanitize`, clang-tidy on the CLI sources, the boundary and session-only checks, and the shell rule's Host tests. The root build also runs them as `Cli.*` under `scripts/check-host.sh`. `scripts/test-cli.sh --zephyr` runs the rule on real builds and compiles the wiring.

| Suite | Covers |
| --- | --- |
| `tests/cli/parser.c` | Limits at and over the bound, quotes, escapes, line ends, backspace at the start, Ctrl-U, Ctrl-C, ANSI sequences split across reads, bytes above 0x7F, NUL, embedded controls, an overlong line followed by a good one, the longest `config set`, the line buffer cleared afterwards, the `exec` form |
| `tests/cli/registry.c` | Each refused entry and table, a zero-initialised entry, built-in clashes, not ready, a retried and a repeated init, the recovery command's shape |
| `tests/cli/rejection.c` | L3 on both channels and in both forms: unknown, hidden, wrong channel, with wrong counts, interactive under `exec`, a hidden two-word name beside a visible first word, `help` on each, the limits, and the Zephyr shell's built-in names |
| `tests/cli/permissions.c` | Each class with no session, expired, unpermitted and permitted, a forced change for every class, `help` leaving no event, each handler result, prompts, the output path, a stuck write ended by expiry, `passwd` and `account list` |
| `tests/cli/login.c` | Every row of both tables on a scripted access control, prompts, and each buffer cleared on each path |
| `tests/cli/login_real.c` | Every row again on the real `crux_access` with a fake store, login delay, forced change, permission denial with Access's event, expiry, a lost lock at each point, and known secrets absent from output, events and memory |
| `tests/cli/console.c` | A scripted Serial: open and close, CR LF across short writes, waits, the `IO` latch, a quarantined binding, a refused close, the run loop |
| `tests/cli/console_pty.c` | The real Linux Serial provider on a pseudo-terminal, from login to hang-up |
| `tests/cli/ssh_shape.c` | The transport as #193 will build it, and the same output as serial |
| `tests/cli/fuzz.c` | Random input and every single-byte change of a line, from a fixed seed, through sessions, `exec` and login, asserting that no hidden command runs |
| `tests/cli_consumer`, `scripts/check-cli-boundary.py` | A project can reach neither the adapter nor the port, a command with no access class does not compile, a short line limit does not build, an image with no provider does not link, and a private adapter stays accepted |
| `scripts/check-cli-session-commands.py` | Every session-only command matches the reviewed list in `components/cli/session-only-commands.txt` |

Host tests show contract behaviour. They do not establish behaviour on the wire, timing, or that a production image exists. The fuzz run is a fixed-seed sweep, not coverage-guided fuzzing.

## Choices the proposal left open

| Point | Choice | Reason |
| --- | --- | --- |
| Where the console's types live | `crux_cli_console.h` and target `crux_cli_console`, not the adapter header | The proposal put `crux_serial_config_t` in the adapter header, which would make the SSH adapter depend on Serial and defeat the narrow transport |
| Field order of `crux_cli_command_t` | Pointers first, so a table entry has no padding worth the name. `CRUX_CLI_COMMAND`'s argument order is the proposal's. | The analyser refuses the proposal's order for 9 bytes of padding per entry, and every project goes through the macro |
| Line ends on a terminal | Added `crux_cli_write_terminal` and `crux_cli_line_ends_t` to the adapter header | The proposal says that adapters map line ends, and serial and SSH with a terminal would each repeat the same mapping, including keeping its place across a short write |
| Built-in commands | `help`, `logout`, `passwd` and `account list` are always registered by `crux_cli_init` | A forced change needs `passwd` and `logout` to exist, whatever a project's tables say. `account list` needs only `crux_access`, and gives an image one real permission command. |
| Added result | `CRUX_CLI_ERR_CANCELLED`, for Ctrl-C at a prompt | Nothing in the proposal's list means this, and `FAILED` would print a line |
| Session over, from `crux_cli_run` and `crux_cli_exec` | `CRUX_CLI_ERR_DENIED`, with `session ended` | The proposal's list has no such result. `OUTPUT` would make the console close and reopen a healthy port. |
| Output of a stuck write ended by expiry | `CRUX_CLI_ERR_OUTPUT` | The contract's write has one failure result. The console reopens the port, which is harmless. |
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
| SEGGER RTT in an image without the mark | Refused in every image, as in the [SEGGER RTT rule](#segger-rtt-rule). Owner decision E1, 2026-11-28 | L5 allows any non-network shell backend in an image without management. An RTT shell has no login, so anyone with a debug probe on the board gets a shell, and RTT gives the probe a data channel into RAM |
| `CRUX_CLI_FLAG_FORCED_CHANGE_OK` on a `PERMISSION` command | It still needs its check, and Access denies everything during a forced change | The proposal's order: forced-change rule, then access class |

## Declared limits

- **Clearing covers the CLI's own buffers only.** The context's line and secret buffers are zeroed on every path, and the byte being read too. Typed password bytes also pass through buffers the CLI cannot reach, and they stay there until overwritten. On Zephyr, that is Serial's RX ring, `native.rx_storage` in `components/serial/ports/zephyr/serial_zephyr.c`, which neither `ring_buf_get` nor `ring_buf_reset` clears, and neither does close. It is also the UART driver's FIFO. On Linux, it is the Serial provider's staging buffer and the kernel's TTY queues. On SSH, it is the provider's and the SSH library's buffers. See the follow-up below.
- **A session-only command can set `CRUX_CLI_FLAG_FORCED_CHANGE_OK`.** Nothing refuses that, so a project's such command runs during a forced password change, before the new password is set, without a permission check. Only the review of its name in `session-only-commands.txt` would notice, and that list covers Crux's own code. Access still refuses a service's own check during a forced change, so the handler's service is what stops it.
- All of the proposal's limits stand: the serial wire is not encrypted, a session survives an unplugged cable until the idle limit, a paste beyond the receive ring can latch `IO` and end the session, a quarantined binding keeps the console down until a reset, a sensitive value cannot be set through `exec`, and a project handler's output is its own responsibility.
- A handler that returns success after a failed write still ends the session when it returns, because the failure is remembered.
- Two threads must not share a context. Nothing detects it.
- `crux_cli_init` and `crux_cli_set_password_rule` must return before any session starts. They take no lock.
- `tests/zephyr/cli_serial_compile` does not call the console, so it does not show that the console fits a stack or links with real providers.
- A development image must say so in its identifier and in its evidence, as the proposal requires. Nothing checks that yet, because no image identifier carries the mark.
- `scripts/check-cli-session-commands.py` reads Crux's components and samples, with no preprocessor. It fails on what it cannot read, but a raw table entry whose class is a bare number or a cast is not found.
- The compile rule is a deny list, because the preprocessor cannot iterate over symbols. `tests/build/test_cli_composition.py` fails if Zephyr's shell Kconfig gains a backend that the list does not name.

## Follow-up

- **Zero Serial's RX ring.** Issue #181 does not change Serial, because every Serial consumer shares that code and it has its own [validation record](serial-validation.md). A likely narrow change is to zero `native.rx_storage` at close, and each byte as it leaves the ring. It needs its own contract line and a look at the cost, because the interrupt side shares the ring. It would not cover the driver's FIFO, or a byte still waiting in the ring.
