# Command line contract

Reader: a developer who adds commands, or composes the command line on a serial console or SSH.
Purpose: the reference for `components/cli`: registry, input rules, serial console, channel adapter and the Zephyr shell rule.

In short:

- A project registers command tables with `<crux/cli.h>`. Each command has an access class, and an unknown, hidden or wrong-channel command looks the same.
- On Zephyr, a module registers its table at build time with `CRUX_CLI_MODULE()`. The build lists every command of the image and refuses an invalid one: [below](#registering-module-commands-at-build-time).
- A product starts the serial console with `crux_cli_serial_start()` of `<crux/cli_zephyr.h>` (target `crux::cli_zephyr`, ADR-0004 phase 1b, Experimental). It owns the console thread and the UART of the devicetree alias `crux-serial0`.
- The console also runs over SSH: see [the CLI over SSH](cli-over-ssh.md).
- The serial login ran in the [template board run](component-readiness.md#template-board-run), which has no published record. [Component readiness](component-readiness.md) records the board state.

The decisions and reasoning are in [the accepted proposal](plans/cli-contract-proposal.md). L1 to L6 are accepted and AC2 is declined, as [the gate record](https://github.com/wonny-labs/crux/pull/209) says.
Where this page and the proposal differ, [the choices](#choices-the-proposal-left-open) apply.
Delivery evidence is in the [validation record](cli-validation.md).

Owner: `components/cli`.

| Header | Target | Used by |
| --- | --- | --- |
| `<crux/cli.h>` | `crux::cli` | Projects: command tables and handlers |
| `crux_cli_adapter.h` | `crux_cli_adapter`, linked PRIVATE | The serial console and the SSH adapter |
| `crux_cli_console.h` | `crux_cli_console` | The composition that owns the console thread |
| `src/cli_port.h` | Private | The provider of the event port |

## What exists

| Item | State |
| --- | --- |
| Registry, bounded parser and line editor (no history, L6), session entry points, transport | Built |
| Built-in commands `help`, `logout`, `passwd`, `account list` | Built |
| Built-in [account commands](#account-commands) `account create`, `account remove`, `account role`, `account password`, `account key` | Built. Host tests only |
| Serial login loop, first-account setup `!setup` (L4) and serial console over `crux_serial` (L1) | Built. Host tests, and `native_sim` in `tests/native/cli_console` and the scenario `crux.framework.native_sim.interactive` |
| Security events | `crux_cli_security_events`: [below](#connecting-the-real-security-events) |
| Zephyr shell rule (L5) | [Below](#zephyr-shell-rule) |
| SSH shell and exec | Built in [the CLI over SSH](cli-over-ssh.md) |
| Console compositions | `CONFIG_CRUX_CLI_CONSOLE` in `tests/native/cli_console`, the framework's `native_sim` images and `templates/product/app/prj.conf`. On Zephyr, `CONFIG_CRUX_ACCESS` brings the PSA ports. |
| Module commands registered at build time, the command list and its check | Built, Experimental. [Below](#registering-module-commands-at-build-time) |
| LPUART3 wiring | Compile only (`tests/zephyr/cli_serial_compile`). **Never flashed, and not evidence of a console.** |
| `status` | Not in this component. A [framework image](framework/capabilities.md) registers it, serial only. |
| `config *`, `device fingerprint` | Not built. They register in a command table when added. |
| Network commands `network recover`, `network show`, `network set` | The module record `crux_network_settings`: [below](#registering-the-network-recovery-command) |
| Physical serial login | Not done. Hardware was not approved. |

## Structure

```mermaid
flowchart TB
    project["Project: command tables and handlers"] -->|"crux::cli"| public["&lt;crux/cli.h&gt;"]
    subgraph channels["Channel adapters, linking crux_cli_adapter PRIVATE"]
        console["Serial console<br/>components/cli/console"]
        ssh["SSH adapter<br/>components/ssh/cli"]
    end
    console -->|"crux_cli_io_t"| core
    ssh -->|"crux_cli_io_t"| core
    public --> core["crux_cli_core<br/>registry, parser, sessions, built-ins"]
    core --> access["crux_access<br/>check, permitted, touch, change password"]
    console --> access2["crux_access adapter<br/>login, first account, logout"]
    console --> serial["crux_serial<br/>LPUART3 on the EVKB"]
    ssh --> provider["SSH provider"]
    core --> port["crux_cli_port_event"]
    console --> port
    port -.->|"Host tests"| fake["Recording fake"]
    port -.->|"thin provider"| events["crux_security_event_emit"]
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

Memory: a `crux_cli_context_t` is about 800 bytes on 64-bit Linux, with the line, the argument pointers and three password buffers, and it belongs to the caller, one per session. Keeping the secrets there rather than on the stack makes "cleared on every path" testable. No session allocates. **Stack use is unmeasured.** `account list` holds up to 8 account records on the stack, about 640 bytes, and `account key` holds a decoded key of up to 192 bytes. No image's cost on a target is measured.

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

The session is checked after each read, whether it brought a byte or timed out, and before the byte acts. A line end is not checked here, because `crux_access_touch` follows a complete line. After a secret that is too long, the next read or write checks. Ctrl-U takes the echo of a long line back eight bytes at a time, with a check between the writes. So a session ends at its limits whatever the client types and however slowly it takes the echo. Only a complete line refreshes the idle timer. Finishing a secret prompt does too.

## Output and the session

- **A write goes on for as long as its session lasts.** However little the transport takes at a time, the CLI sends the rest, so a slow client still gets the whole output.
- **The session is checked between attempts**: after an attempt that timed out, after one that took only a part, and at the start of each `crux_cli_write`. An ended session therefore stops a command's output after at most two more attempts. The second is a terminal's line end, which is an attempt of its own.
- **The time this takes is a number of transport waits**, each at most the write or read timeout. After the session ends, only these can still follow, in this order: the write in progress with its line end, which a terminal gets as two writes, CR and LF; a fixed answer of the CLI, such as a usage line; the prompt; one read; and the echo of a line end that this read brings. That is at most 13 waits on a terminal. A command that writes again stops sooner, after at most 3. `session ended` then takes at most three more.
- **Once a write has found the session ended, further writes of the command return at once**, and its exit status is a failure, even if the handler ignores the result. They do not ask Access again, so it does not record an event for each write.
- **The answer of a module's command is not guaranteed.** A command that made its change while its session ended shows `session ended` and status 1. The change stands. Check the state in a new session, for example with `update status`.
- **Output is no user activity.** Neither the check nor the bytes that a client takes refresh the idle timer.
- **A fixed answer of the CLI is always started**, because a command such as `account remove` can end its own session, and the answer still belongs to it.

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
    args -- right --> guard{"guard set, and it refuses?"}
    guard -- yes --> refused["service unavailable, status 1"]
    guard -- no --> run["Handler"]
```

Rule L3 is the fan-in to `unknown command`: hidden, wrong channel, forced change and unknown give the same words and status 127. Every limit comes before the lookup, so it cannot tell them apart either. Only a command the session can run reaches `not available for exec` or a usage line. Output timing is not equalised, as the proposal says.

The guard is one function that a composition sets with `crux_cli_set_guard()`, once and before `crux_cli_init()`. It runs on every call that passed all the checks above, and it can only refuse. It must be quick and take no lock, because sessions on several threads call it. `help` still lists a command that the guard refuses.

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

## Account commands

Each command needs `access.manage`, on serial and SSH, and calls one `crux_access` function. Access decides every rule: names, roles, password policy, the last administrator, key types and table limits. The command adds no rule of its own. To a session without `access.manage`, each is an `unknown command` (rule L3), and Access records `access.permission_denied`. During a forced password change each is also an `unknown command`, but the command line refuses it before the permission check, so it records `cli.line_rejected` with outcome `DENIED` and Access records no `access.permission_denied`. Access also records one event per change (`access.account_created`, `access.account_removed`, `access.role_changed`, `access.password_reset`, `access.key_added`, `access.key_removed`) and `access.change_rejected` for a refusal, as the [security event contract](security-event-contract.md) lists. Their fields hold no password and no key.

| Command | Access call | Notes |
| --- | --- | --- |
| `account create <user> <role>` | `crux_access_account_create` | Prompts `password: ` and `repeat: `, with no echo. Entries that differ give `passwords differ`, and nothing is created. A password is never an argument. Interactive only: `exec` gives `not available for exec`. |
| `account remove <user>` | `crux_access_account_remove` | Access ends the account's sessions. Removing your own account ends your session. |
| `account role <user> <role>` | `crux_access_account_set_role` | |
| `account password <user>` | `crux_access_account_reset_password` | Prompts `new password: ` and `repeat: `, under the rules of `account create`. [What it does to the account](#setting-a-users-password). |
| `account key add <user> <key line>` | `crux_access_account_add_key` | The key line is `<type> <base64> [comment]` |
| `account key remove <user> <key line>` | `crux_access_account_remove_key` | The same line as was added. The comment may differ. |

Lines for Access's answers. Any other answer is `command failed`. Each refusal has `exec` status 1.

| Answer | `create` | `remove` | `role` | `password` | `key add` | `key remove` |
| --- | --- | --- | --- | --- | --- | --- |
| `OK` (status 0) | `account created` | `account removed` | `role set` | `password set` | `key added` | `key removed` |
| `ALREADY_EXISTS` | `account exists` | | | | `key already added` | |
| `NOT_FOUND` | | `no such account` | `no such account` | `no such account` | `no such account` | `no such account or key` |
| `INVALID_ARGUMENT` | `invalid name or role` | `invalid name` | `invalid name or role` | `invalid name` | `invalid name or key` | `invalid name or key` |
| `NO_RESOURCES` | `account table full` | | | | `key table full` | |
| `LAST_ADMINISTRATOR` | | `last administrator, not changed` | `last administrator, not changed` | | | |
| `PASSWORD_REJECTED` | `password not accepted`, then the rule's text | | | The same | | |
| `DENIED`, `BUSY`, `STORE`, `NOT_READY` | `permission denied`, `busy, try again`, `could not save, a later boot may use either`, `service unavailable` | The same | The same | The same | The same | The same |
| `SESSION_INVALID` | `session ended`, and the session stops | The same | The same | The same | The same | The same |

<a id="setting-a-users-password"></a>

What `account password` does to the account:

- It ends all of the user's sessions, on serial, SSH and the web.
- The user must change the password at the next password login. Until then a command line session has only `help`, `passwd`, `logout` and a session-only command that sets `CRUX_CLI_FLAG_FORCED_CHANGE_OK`. `passwd` accepts the same password again.
- Until that change the account's keys are refused at login. They are not removed: after a suspected compromise, also use `account key remove`.
- It does not enable a disabled account.
- It works on your own account too, the last administrator's included. It does not ask for the current password, and it ends your session. To change your own password, use `passwd`, which asks for it and keeps your session.
- After `could not save`, the running device keeps the old password and the sessions go on.

The administrator knows the new password until the user changes it, so give it to the user over a channel that you trust.
The command departs from two requirements of OWASP [ASVS 5.0](https://github.com/OWASP/ASVS/blob/v5.0.0/5.0/en/0x15-V6-Authentication.md):

- 6.4.6 (level 3): an administrator can start a reset but not choose the password. Crux has no channel, such as e-mail, that takes a reset link to the user.
- 6.2.3 (level 1), on your own account only: a password change requires the current password. Access decides who may reset an account, and it makes no exception for your own.

The key line follows the OpenSSH `authorized_keys` form, without options ([sshd(8)](https://man.openbsd.org/sshd.8), "AUTHORIZED_KEYS FILE FORMAT"). The base64 text is decoded strictly ([RFC 4648](https://www.rfc-editor.org/rfc/rfc4648) sections 3.3 and 3.5): whole groups of four, padding only at the end, no other character, and zero pad bits. The decoded key must start with the type name of the line ([RFC 4253](https://www.rfc-editor.org/rfc/rfc4253) section 6.6), and the type name must not be empty ([RFC 4251](https://www.rfc-editor.org/rfc/rfc4251) section 6). A line that fails gives `invalid key line`, status 1, and calls nothing. On `add`, Access accepts `ssh-ed25519` ([RFC 8709](https://www.rfc-editor.org/rfc/rfc8709)) and `ecdsa-sha2-nistp256` with an uncompressed point ([RFC 5656](https://www.rfc-editor.org/rfc/rfc5656)), and refuses other types as `invalid name or key`. On `remove`, Access does not check the type: it removes the stored key with the same bytes, and a key the account does not hold, of any type, gives `no such account or key`.

Limits:

- A decoded key over 192 bytes, Access's own limit, is `invalid key line`. Each supported type fits.
- The longest supported line without a comment is 211 bytes: `account key remove`, a 31-byte user and an ECDSA key (`account key add` gives 208). It fits the smallest allowed line limit, 301 bytes, and a build check keeps it so.
- `account key` needs at least 6 tokens. With `CRUX_CLI_TOKENS_MAX` below 6 it is not registered. Each comment word uses one token, so the default of 10 allows four; more is `invalid line`.
- Access holds up to 8 accounts and 2 keys for each.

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

A wrong password, an unknown name and a disabled account print the same words. Nothing about the device appears before login, except log text other than security events in the shared mode below. The name is in the line buffer and the password in the context's own buffers, and both are zeroed on every path, which `tests/cli/login.c` and `login_real.c` check by scanning the context.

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
- **Log text can appear before login**, at the login prompt. That is the same physical-access exposure as a separate log UART, except for security events.
- **Security event lines (source `crux.security`) appear only while a session is open on the console**, so that every failed login has the same answer on this UART. At any other time, which includes the start, a port that is down and a panic, the backend discards them for this UART only, without a count; a security line that does not fit the log queue is still counted in the dropped-messages line. The [event store](security-event-contract.md#file-store), the [file log](logging-contract.md#file-log) and [`GET /api/v1/events`](security-event-contract.md#read-over-https) still have them where the image includes them. Without any of these, only the RAM ring keeps the event, until it is overwritten or the device resets.
- **The rate bounds the log text.** Direct output goes at the devicetree's `current-speed`, which is why it must equal the console's rate. An idle console writes about 512 bytes of log text per 100 ms wait, which at 115200 baud is about 3.5 kB/s. A faster sustained rate fills the queue, and the rest is dropped and counted.

Limits: a line longer than a prompt and `CRUX_CLI_LINE_MAX` is not redrawn, and the log text starts on a new line instead. After a panic, if the product's fatal error handler lets the system go on, console output and panic output can interleave. A close that fails and keeps the handle (`CRUX_ERR_BUSY`) keeps log text in the queue until a later close succeeds. When a Serial binding is quarantined because it could not restore the UART's settings, the UART's state is unknown, and direct log text may be garbled. Locks, ISR context and the panic path are described at the top of `components/logging/ports/zephyr/logging_console_backend.c`. Tests: `tests/cli/console_log.c` and `tests/cli/console_shared.c` on the Host, and the fixture `tests/native/cli_console/shared` on `native_sim`, with the refusals, from `tests/native/cli_console/run.sh`. The shared mode is also cross-built for `mimxrt1060_evk@B//qspi`, with the console on LPUART1, by `scripts/test-management-mbed-rt1060.sh build` ([the fixture and its checks](../tests/zephyr/cli_console_shared_compile/run.sh)); a build check only, which flashes and runs nothing ([what has run](component-readiness.md)). That build sets `CONFIG_UART_CONSOLE=n`: the board turns Zephyr's UART console on, which would own the console's UART, and the build refuses it.

<a id="what-193-uses"></a>

## What the SSH adapter uses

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

| SSH provider | Transport |
| --- | --- |
| `read`: `CRUX_OK` | `*transferred` |
| `read`: `CRUX_ERR_TIMEOUT` | 0 |
| `read`: `CRUX_ERR_NO_DATA`, `CRUX_ERR_IO`, `CRUX_ERR_INVALID_STATE` | -1 |
| `write`: `CRUX_OK` | `*transferred`, which can be short |
| `write`: `CRUX_ERR_TIMEOUT` | 0 |
| `write`: `CRUX_ERR_IO`, `CRUX_ERR_INVALID_STATE` | -1 |

The two entry points, `crux_ssh_cli_shell` and `crux_ssh_cli_exec`, are in `components/ssh/cli/crux_ssh_cli.c`: each wraps the provider's `read` and `write` as the table says, and `crux_ssh_cli_shell` passes the `terminal` flag to set `echo` and the line-end mapping. A shell returns 0 when `crux_cli_run` ends in `CRUX_CLI_OK` and 1 otherwise. An exec returns the exit status that `crux_cli_exec` set.

`tests/cli/ssh_shape.c` runs exactly this mapping against a stand-in with the provider's statuses, and shows that permitted and rejected commands print the same as on serial. The real entry points are in `components/ssh/cli/crux_ssh_cli.c`, and `tests/ssh/cli` runs them through the fake provider: see [the CLI over SSH](cli-over-ssh.md). The provider applies its own `io_timeout_ms`, so `timeout_ms` goes unused. `crux_access_logout` stays with the access adapter's `connection_closed`, and the CLI calls `crux_access_touch` itself for each complete line. `crux_cli_run` reads one byte per call.

The `shell` callback says whether the client asked for a terminal, and that sets `echo` and the line-end mapping. The `exec` callback does not, so exec always has neither.

## Connecting the real security events

The CLI reaches security events only through its event port. An image links one provider of the port, and an image with none does not link.

The provider is `components/cli/src/cli_security_events.c`, the object target `crux_cli_security_events`. It holds no state:

- It translates the port's outcomes (`INVALID`, `LIMIT`, `DENIED`, `FAILED`) to the matching security event results.
- It picks `cli.line_rejected` (0x0500) or `cli.console_error` (0x0501) by the event type.
- It passes the channel and the user name, or none for an empty name.

The emit needs no session and does not wait on storage. Nothing else in `components/cli` names a security event.
`tests/management_providers` tests the provider, and it runs in the [services image](native-management-services.md).

## Registering module commands at build time

On Zephyr, a module puts its commands in the image itself. The command set is fixed at link time, in the image's constant data, and no function adds or removes a command at run time. This part is Experimental and needs `CONFIG_CRUX_CLI_CONSOLE`.

```c
/* pump_cli.h, private to the module */
#define PUMP_COMMAND_COUNT 2
extern const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT];

/* pump_cli_record.c, the one file that includes a Zephyr-side header */
#include <crux/cli_zephyr.h>
#include "pump_cli.h"
CRUX_CLI_MODULE(pump, pump_commands);
```

The table itself stays portable, so a Host test passes it to `crux_cli_init()`. The whole example is `tests/native/cli_console/modules`.

| Rule | Reason |
| --- | --- |
| Add the record file to the target `app` with `target_sources(app PRIVATE ...)`, or to a library that a Zephyr module declares | Zephyr links only those whole. It chooses them before an application's `CMakeLists.txt` continues, so a library that the application declares comes too late, with `zephyr_library_named()` too, and the linker drops its record without a message |
| An id has 1 to 24 characters of `[a-z0-9_]`, written as itself and not as a macro | The id names a symbol, so the image has room for one record of an id. The linker or the check refuses a second one |
| An id starts with `crux_` exactly when the source is under `components/` or `framework/` of Crux | The place of the source decides, because a naming rule alone cannot stop a product. A generated `crux_` record is refused, so Crux checks its record files in |
| Give the record a Kconfig option, for example `CONFIG_PUMP_CLI`, with `default y` and `depends on CRUX_CLI_CONSOLE` | The option leaves the commands out and keeps the module |

The composition reads the records with `crux_cli_zephyr_modules()` and passes their tables to `crux_cli_init()`. `crux_cli_check()` validates tables in the same way, changes nothing, and names the table at fault, so a composition can drop one module and keep the others.

### The command list

The build of an image with the console prints its commands and stores them in `build/zephyr/crux_cli_commands.tsv`. The check that does this is part of the final link on a board, and it runs again when a library, an argument of the check or its script changes. A build that changes none of them does not print the list again, and the file stays. On `native_sim` the check runs in every build.

The file has a header line and one line for each command, with tabs between the columns, in ASCII with LF line ends. The built-in commands come first, then Crux's modules, then the others, each group sorted by id.

| Column | Content |
| --- | --- |
| `module` | The id, or `-` for a built-in command |
| `command` | One or two words |
| `access` | `session` or `permission` |
| `permission` | The permission, or `-` |
| `channels` | The channels that can reach the command in this image: `serial`, `ssh` or `serial,ssh`. `ssh` appears only with `CONFIG_CRUX_SSH_CLI`. `-` is an SSH-only command in an image without it |
| `flags` | `interactive`, `forced-change-ok`, both with a comma, or `-` |
| `min_args`, `max_args` | The argument count |

### What the build refuses

`scripts/check-cli-commands.py` reads the linked image. A refused image fails the build, also when it is repeated, and leaves no list. Its ELF, `.hex` and `.bin` files stay in the build folder and must not be used. The message names the module and the command.

An image without a module record is valid, and its list holds the built-in commands. The check still compares it with the libraries that the build linked or declared, so a lost record is refused there too.

- Everything that `crux_cli_check()` refuses, in the built-in commands too. `tests/cli/command_vectors.txt` keeps the two rule sets equal.
- A permission that is not printable ASCII, because the list could not show it. This rule is the build's own: `crux_cli_check()` takes any byte in a permission.
- A malformed id, and an id that breaks the `crux_` rule.
- One id from two objects of the image. The message names both source files. The linker stops such a pair only when it links both objects. The check does not run then, so the list of an earlier build stays.
- A lost record: one in a library that the link reads or that the build declares as a Zephyr library, and that the image lacks. On `native_sim` this includes the records of an image that never calls `crux_cli_zephyr_modules()`, because the final link drops them. A record that is compiled into any other library is accepted and not listed, because such a library is no part of the image.
- A record in a file that is compiled with link-time optimisation, which hides it from the check.
- An image without symbols or without debug information, which the check reads the table layout from.

A composition adds rules for the modules whose id does not start with `crux_`, through a global CMake property. It must be set before the `CMakeLists.txt` of the application ends:

```cmake
set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS
    --modules-max 16
    --application-permission app.read --application-permission app.write
    --application-ssh-refused-by CONFIG_MY_COMMANDS_SSH)
```

| Argument | Refuses |
| --- | --- |
| `--modules-max` | More modules than the number, Crux's included |
| `--application-permission`, once for each permission | An application command that is session-only, names another permission, or has `CRUX_CLI_FLAG_FORCED_CHANGE_OK` |
| `--application-ssh-refused-by` | An application command on the SSH channel of an image with SSH. The message names the option. Pass it only while the option is `n` |

### Limits of the list and the check

- **They cover the built-in commands and the records only.** A table that a composition passes to `crux_cli_init()` itself is not listed or checked at build time. A record that the composition does not pass on is listed and does not run. If nothing calls `crux_cli_zephyr_modules()`, `native_sim` refuses the record instead.
- They need `pyelftools`, which Zephyr's Python requirements install.
- The records are in flash and read-only on Arm. On `native_sim` their section is writable, as Zephyr's own iterable sections are there.
- Code that is loaded at run time cannot add a command. Its commands come from a module that is built into the image.

<a id="registering-the-recovery-command-of-213"></a>

## Registering the network recovery command

`CONFIG_CRUX_NETWORK_SETTINGS_CLI` (on by default with the service and a console) puts the commands in the image as the module record `crux_network_settings`. A composition that passes its table to `crux_cli_init()` itself takes `crux_network_settings_cli_commands()` of `<crux/network_settings_cli.h>` and sets the symbol to `n`, because the registry refuses a command that is there twice. The table holds three two-word permission commands. Their output and refusals are in the [network settings contract](network-settings-service.md#commands).
`NetworkSettings.cli` tests them through the real registry, and `tests/cli/registry.c` tests the shape of the recovery command.

| Command | Permission | Channels | Arguments |
| --- | --- | --- | --- |
| `network recover` | `network.write` | Serial only | None |
| `network show` | `network.read` | Serial and SSH | None |
| `network set` | `network.write` | Serial and SSH | `<address>/<prefix length> [<gateway>]` |

Each needs a session and its permission, so none can run before login. `network recover` does not exist on SSH, in any form.
A forced password change holds all three back, and a failed save of `network recover` reaches the user as one fixed line.
A command that needs its own wording for a failed save prints it and returns `CRUX_CLI_OK`.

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

The rule reads `CONFIG_CRUX_WEB` and `CONFIG_CRUX_SSH` by name. Both symbols exist in `zephyr/Kconfig`, so the rule applies to every image that sets them. Host tests cover the rule's logic for them. No document records the image check running on an image that sets `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH`.

Real builds cannot set `SHELL_BACKEND_WEBSOCKET` or `MCUMGR_GRP_SHELL`, because they need the mbedtls and zcbor modules. The default workspace, which CI uses, fetches neither, so Kconfig drops those symbols. That holds only for the default workspace: `mbedtls` is pinned in the optional `crux-secure-management` group and `zcbor` in the optional `crux-serial-recovery` group, so a workspace with the first group could set the first symbol, and one with the second group the second. Host tests cover those two at each level. A real build covers `SHELL`, the dummy backend, Telnet and MQTT. A marked image on `native_sim` also proves that the image check can fail, because it holds a real shell.

### SEGGER RTT rule

Every image, with or without management, may set `CONFIG_USE_SEGGER_RTT` or any other RTT symbol only with `CONFIG_CRUX_DEVELOPMENT_IMAGE`. `CONFIG_HAS_SEGGER_RTT`, the SoC capability, does not count. The rule narrows the third row of the table above. The mark depends on `CONFIG_CRUX_MODULE`, so an image with `CONFIG_CRUX_MODULE=n` cannot use RTT in a build that loads the Crux module. [The RTT guide](rtt-development-console.md) gives the steps and limits.

| Level | Where | Checks | Tested by |
| --- | --- | --- | --- |
| Configuration | `cmake/CruxDevelopmentRtt.cmake`, from `zephyr/CMakeLists.txt` for every image | RTT symbols without the mark | `tests/build/test_development_rtt.py` for the logic, `scripts/test-rtt-development.sh` on real EVKB builds |
| Script | `scripts/check-release-rtt.py --config` | The same, and by default the mark itself, so a release pipeline fails on a development image. `--allow-development` passes a marked image | Both |
| Image | The same script, `--elf` | No RTT control block `_SEGGER_RTT` in an unmarked image, and the kernel entry `z_cstart` present, so a stripped image fails | Saved `nm` output, and a real EVKB image in `scripts/test-rtt-development.sh` |

## Tests

`scripts/test-cli.sh` runs the suites under `host-debug` and `host-sanitize`, clang-tidy on the CLI sources, the boundary and session-only checks, the tests of the command list, and the shell rule's Host tests. The root build also runs them as `Cli.*` under `scripts/check-host.sh`. `scripts/test-cli.sh --zephyr` runs the rule on real builds and compiles the wiring.

| Suite | Covers |
| --- | --- |
| `tests/cli/parser.c` | Limits at and over the bound, quotes, escapes, line ends, backspace at the start, Ctrl-U, Ctrl-C, ANSI sequences split across reads, bytes above 0x7F, NUL, embedded controls, an overlong line followed by a good one, the longest `config set`, the line buffer cleared afterwards, the `exec` form |
| `tests/cli/registry.c` | Each refused entry and table, a zero-initialised entry, built-in clashes, not ready, a retried and a repeated init, the recovery command's shape |
| `tests/cli/module.c` | `crux_cli_check()`: the table at fault, clashes, and a registry left unchanged |
| `tests/cli/guard.c` | The guard runs after every other check and can only refuse, and it is set once, before the registry |
| `tests/cli/vectors.c`, `tests/build/test_cli_commands.py` | The same cases, `tests/cli/command_vectors.txt`, against the registry and against the build check. The second also runs the check on a saved image and on small linked images, which need `pyelftools` and a compiler that links ELF files |
| `tests/native/cli_console/modules` | Records found, sorted and run on `native_sim`, the leave-out option, the list, and each kind of image that the build refuses |
| `tests/cli/rejection.c` | L3 on both channels and in both forms: unknown, hidden, wrong channel, with wrong counts, interactive under `exec`, a hidden two-word name beside a visible first word, `help` on each, the limits, and the Zephyr shell's built-in names |
| `tests/cli/permissions.c` | Each class with no session, expired, unpermitted and permitted, a forced change for every class, `help` leaving no event, each handler result, prompts, the output path, a stuck write, a slow write and a series of writes each ended by expiry, a slow client that gets everything, input without a pause and a slow echo each ended by expiry, `passwd`, `account list`, and for each account command its hiding, each answer's line, its prompts or key lines, and passwords absent from output, events and the context, and key lines absent from the output of a session with echo off and from events (a public key is not treated as a secret: [declared limits](#declared-limits)) |
| `tests/cli/login.c` | Every row of both tables on a scripted access control, prompts, and each buffer cleared on each path |
| `tests/cli/login_real.c` | Every row again on the real `crux_access` with a fake store, login delay, forced change, permission denial with Access's event, expiry, a lost lock at each point, and known secrets absent from output, events and memory. Each account command on both channels: the change in the next `account list`, one Access event per change, refusal without `access.manage`, and Access's own refusals |
| `tests/cli/console.c` | A scripted Serial: open and close, CR LF across short writes, waits, the `IO` latch, a quarantined binding, a refused close, the run loop |
| `tests/cli/console_pty.c` | The real Linux Serial provider on a pseudo-terminal, from login to hang-up |
| `tests/cli/ssh_shape.c` | The SSH adapter's transport mapping, and the same output as serial |
| `tests/cli/fuzz.c` | Random input and every single-byte change of a line, from a fixed seed, through sessions, `exec` and login, asserting that no hidden command runs |
| `tests/cli_consumer`, `scripts/check-cli-boundary.py` | A project can reach neither the adapter nor the port, a command with no access class does not compile, a short line limit does not build, an image with no provider does not link, and a private adapter stays accepted |
| `scripts/check-cli-session-commands.py` | Every session-only command matches the reviewed list in `components/cli/session-only-commands.txt` |

Host tests show contract behaviour. They do not establish behaviour on the wire, timing, or that a production image exists. The fuzz run is a fixed-seed sweep, not coverage-guided fuzzing.

## Choices the proposal left open

These apply. Their reasons are in the [record](cli-validation.md).

| Point | Choice |
| --- | --- |
| Where the console's types live | `crux_cli_console.h` and target `crux_cli_console`, not the adapter header |
| Field order of `crux_cli_command_t` | Pointers first, so a table entry has no padding worth the name. `CRUX_CLI_COMMAND`'s argument order is the proposal's. |
| Line ends on a terminal | Added `crux_cli_write_terminal` and `crux_cli_line_ends_t` to the adapter header |
| Built-in commands | `help`, `logout`, `passwd`, `account list` and the [account commands](#account-commands) are always registered by `crux_cli_init`, `account key` only with 6 or more tokens. A project table cannot reuse their names. |
| Added result | `CRUX_CLI_ERR_CANCELLED`, for Ctrl-C at a prompt |
| Session over, from `crux_cli_run` and `crux_cli_exec` | `CRUX_CLI_ERR_DENIED`, with `session ended` |
| Output of a stuck or slow write ended by expiry | `CRUX_CLI_ERR_OUTPUT` |
| Output ended by expiry between two writes | `CRUX_CLI_ERR_DENIED`, with `session ended` |
| Words the proposal did not give | `line too long`, `invalid line`, `not available for exec`, `command failed`, `permission denied`, `service unavailable`, `session ended`, `input too long`, `password change required, use passwd`, `password changed`, `password not changed`, and the prompts `login: `, `password: `, `new user: `, `repeat: `, `current password: `, `new password: `, `> ` |
| "Prompt" for `passwords differ` in the setup table | The setup prompt |
| The rule's text after `password not accepted` | `crux_cli_set_password_rule`, one setting for setup and `passwd` |
| An empty name at the login prompt | Asks again, with no attempt |
| An empty or overlong name at the setup prompt | `invalid name` at once |
| A password over 128 bytes at the login prompt | `crux_access_login_password` with length 129 and a zeroed buffer |
| An abandoned password prompt | Gives up after 60 read timeouts, and clears |
| One byte per read | Always. A paste can outrun the receive ring sooner. |
| Session check while reading | After each read |
| Writes with no session | Three timed-out attempts, then a transport failure |
| Retry pause | 5 s, after every cycle, with an event per attempt |
| A serial close that returns `BUSY` | Keeps the handle and closes it first in the next cycle |
| Compile rule's form | `#if` and `#error`, not `BUILD_ASSERT` |
| Session-only check | Compares with a reviewed list, and fails on a difference |
| SEGGER RTT in an image without the mark | Refused in every image, as in the [SEGGER RTT rule](#segger-rtt-rule). Owner decision E1, 2026-11-28 |
| `CRUX_CLI_FLAG_FORCED_CHANGE_OK` on a `PERMISSION` command | It still needs its check, and Access denies everything during a forced change |

## Declared limits

- **Clearing covers the CLI's own buffers only.** The context's line and secret buffers are zeroed on every path, and the byte being read too. Typed password bytes also pass through buffers the CLI cannot reach, and they stay there until overwritten. On Zephyr, that is Serial's RX ring, `native.rx_storage` in `components/serial/ports/zephyr/serial_zephyr.c`, which neither `ring_buf_get` nor `ring_buf_reset` clears, and neither does close. It is also the UART driver's FIFO. On Linux, it is the Serial provider's staging buffer and the kernel's TTY queues. On SSH, it is the provider's and the SSH library's buffers. See the follow-up below.
- **A session-only command can set `CRUX_CLI_FLAG_FORCED_CHANGE_OK`.** Nothing refuses that, so a project's such command runs during a forced password change, before the new password is set, without a permission check. Only the review of its name in `session-only-commands.txt` would notice, and that list covers Crux's own code. Access still refuses a service's own check during a forced change, so the handler's service is what stops it.
- All of the proposal's limits stand: the serial wire is not encrypted, a session survives an unplugged cable until the idle limit, a paste beyond the receive ring can latch `IO` and end the session, a quarantined binding keeps the console down until a reset, a sensitive value cannot be set through `exec`, and a project handler's output is its own responsibility.
- **A new account is not made to change its password.** `crux_access_account_create` has no such option, so `account create` cannot ask for it. The administrator who sets the password knows it until the user changes it with `passwd`.
- **A public key is not treated as a secret.** An `account key` line is typed as an ordinary line, so a terminal with echo shows it, on serial and on an SSH shell with a terminal. The CLI zeroes its line buffer after the line, but the decoded key (up to 192 bytes) lives on the handler's stack and is not cleared. The serial console also records echoed bytes of the current line to redraw it, and a line end resets that record's length without erasing the bytes. Only a password is read with no echo and cleared on every path. The tests check a public key only in events and in the output of a session with echo off, not in memory or on a terminal with echo.
- A key is removed by its full line, because Access lists no keys and gives no fingerprint. `account list` shows only the number of keys.
- Only `access.manage` can add or remove keys from the command line, although Access also lets `access.self` change its own keys.
- A handler that returns success after a failed write still ends the session when it returns, because the failure is remembered.
- Two threads must not share a context. Nothing detects it.
- `crux_cli_init`, `crux_cli_set_guard` and `crux_cli_set_password_rule` must return before any session starts. They take no lock.
- `tests/zephyr/cli_serial_compile` does not call the console, so it does not show that the console fits a stack or links with real providers.
- A development image must say so in its identifier and in its evidence, as the proposal requires. Nothing checks that yet, because no image identifier carries the mark.
- `scripts/check-cli-session-commands.py` reads Crux's components and samples, with no preprocessor. It fails on what it cannot read, but a raw table entry whose class is a bare number or a cast is not found.
- The compile rule is a deny list, because the preprocessor cannot iterate over symbols. `tests/build/test_cli_composition.py` fails if Zephyr's shell Kconfig gains a backend that the list does not name.

## Follow-up

- **Zero Serial's RX ring (open).** The CLI does not change Serial, because every Serial consumer shares that code, which has its own [validation record](serial-validation.md). A likely narrow change is to zero `native.rx_storage` at close, and each byte as it leaves the ring. It needs its own contract line and a look at the cost, because the interrupt side shares the ring. It would not cover the driver's FIFO, or a byte still waiting in the ring.
