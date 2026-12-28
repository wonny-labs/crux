# The command line over SSH

Reader: a developer who composes the command line into an SSH image.
Purpose: the reference for the adapter that connects the [SSH provider contract](ssh-provider-contract.md) to the session entry points of the [command line contract](cli-contract.md).

In short:

- `components/ssh/cli` runs `crux_cli_run` (shell) and `crux_cli_exec` (exec) on the worker of one connection. It has no lock and no thread.
- A composition calls `crux_ssh_cli_set_provider()` before `start()`. Until it succeeds, every session gets exit status 255.
- The Zephyr shell is not reachable.
- It runs on `native_sim`, also in [the integrated image](ssh-integrated-image.md). In the [template board run](component-readiness.md#template-board-run), login, `help` as an exec command and use beside the serial console ran, and the session's logout event was seen. Timing and stack use on a Cortex-M7 are not measured.

Run results are in the [SSH validation record](ssh-validation.md).

## What is built, faked and untested

| Part | State | Where |
| --- | --- | --- |
| `crux_ssh_cli_shell`, `crux_ssh_cli_exec`, `crux_ssh_cli_set_provider` | Built | `components/ssh/cli/crux_ssh_cli.c` and `.h` |
| Refusing entry points, for an image with no command line | Built | `components/ssh/cli/crux_ssh_cli_refuse.c` |
| Host tests | Fake SSH provider on the calling thread, a provider double for the threaded suite, real serial console on a scripted Serial, scripted or real Access with fake ports | `tests/ssh/cli`, `tests/cli`, `tests/access` |
| wolfSSH provider and OpenSSH | Real on `native_sim`, with test commands (`probe-read`, `flood`) that no product has | `tests/ssh/cli/openssh/` |
| Security events | `crux_cli_security_events` records in the [services image](native-management-services.md) and the [integrated image](ssh-integrated-image.md) | [The contract](cli-contract.md#connecting-the-real-security-events) |
| A composition that selects SSH | `CONFIG_CRUX_SSH` and `CONFIG_CRUX_SSH_CLI`, run on `native_sim` only. For a product, [the framework](framework/capabilities.md) starts SSH through [`crux_ssh_start()`](composition-interfaces.md#the-ssh-start), which takes the host key from the credential store; a product's module commands run over SSH only with `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH`, **off by default**. | `zephyr/Kconfig`, `framework/compose/ssh_start.c`, `tests/native/management_ssh/`, `tests/framework/ssh/` |

An image selects the real entry points with `CRUX_SSH_CLI_COMMAND_LINE`. Without it the refusing ones link, so the image fails closed.
On the Host, the `crux_ssh_cli` target holds the refusing sources, and `crux_ssh_cli_sessions` holds the real ones.

## How a session runs

```mermaid
sequenceDiagram
    participant C as OpenSSH client
    participant W as Provider worker
    participant A as crux_ssh_cli_*
    participant S as SSH access adapter
    participant R as crux_cli_run or crux_cli_exec
    participant X as crux_access
    C->>W: pty-req, optional
    C->>W: shell, or exec with a command
    W->>A: shell(attachment, channel, terminal)
    A->>S: crux_ssh_attachment_session(attachment)
    S-->>A: the session the attachment holds, unchecked
    alt no provider, no channel, a NULL command or a zero session
        A-->>W: 255, and nothing written
    else usable
        A->>R: run on a transport over the channel
        loop each byte, each line, each command
            R->>W: read or write, waiting up to io_timeout_ms
            W-->>R: bytes, a timeout or an end
            R->>X: touch on a line, session check after any other read and between writes
        end
        R-->>A: result or exit status
        A->>W: close: EOF to the client
        A-->>W: exit status
    end
    W->>C: exit-status, then close
    W->>S: connection_closed
    S->>X: crux_access_logout
```

Everything between `shell` or `exec` and its return runs on the worker of one connection. The adapter holds a transport and a `crux_cli_context_t` on that stack, and has no lock and no thread of its own.

## What follows `terminal`

`terminal` is true when the client asked for a pseudo-terminal (`pty-req`, RFC 4254 §6.2) before the shell. The `exec` callback does not carry it: see [limits](#declared-limits).

| Client | `pty-req` | Form | Echo | LF on the wire | Example |
| --- | --- | --- | --- | --- | --- |
| `ssh host` from a terminal | Yes | Shell | Yes | CR LF | `> status\r\nran\r\n> ` |
| `ssh -T host` | No | Shell | No | LF | `> ran\n> ` |
| `ssh host command` | No | Exec | No | LF | `ran\n` |
| `ssh -t host command` | Yes | Exec | No | **LF** | `ran\n`. See [limits](#declared-limits). |

CR LF comes from `crux_cli_write_terminal`, the helper the serial console uses, with one state for each session. A short write cannot lose or double a line end.

## Exit status

| Form | Outcome | Status |
| --- | --- | --- |
| Any | No provider, no channel, a zero session, or exec with a NULL command | 255, with nothing read or written |
| Shell | `logout` | 0 |
| Shell | Client EOF, a dropped connection, expiry, or a registry that is not ready | 1 |
| Exec | As `crux_cli_exec` reports: success 0, failed or denied 1, usage or length 2, unknown or hidden 127 | 0, 1, 2, 127 |
| Exec | An empty line, which is a command of no length and not a NULL one | 0, with nothing written |
| Exec | A session lost at the permission check | 127, with `unknown command` and then `session ended`, because the line was refused before the loss was known |

`crux_access_logout` stays with `connection_closed`, so a CLI `logout` ends the shell and the provider then ends the session.

## Mapping onto the provider

This is the table in [the command line contract](cli-contract.md#what-the-ssh-adapter-uses). The one addition is that `CRUX_OK` with a count of 0 or more than was asked is a provider against its contract, and ends the session. The CLI checks most counts itself, but not that of the CR it writes through `crux_cli_write_terminal`, and a count of 0 would otherwise read as a timeout for as long as the session lasts.

## A slow client

| Situation | What holds | What ends it | Evidence |
| --- | --- | --- | --- |
| Client sends nothing | Its worker, in `read` | The idle limit, seen at a read timeout | `Ssh.cli_real_access`, `an_idle_shell_ends_at_the_idle_limit` |
| Client stops reading, window full | Its worker, in `write` | Its catching up, or the idle limit, seen at each write timeout | `Ssh.cli_session`, `Ssh.cli_real_access`, `a_stuck_client_ends_at_the_idle_limit` |
| Client reads slowly, a few bytes at a time | Its worker, in `write` | The end of the output, or a session limit, seen before the next attempt | `Ssh.cli_real_access`, `Cli.permissions` |
| Another client during either | Nothing of the first | It runs to its end | `Ssh.cli_concurrency`, `a_slow_client_holds_only_itself` |

The session is checked before each further `write` attempt, whether the last one took bytes or timed out: see [output and the session](cli-contract.md#output-and-the-session). Each `read` and `write` of the channel waits at most `io_timeout_ms`. A terminal's line end is two writes, CR and LF, so that attempt waits at most twice as long. The contract page counts the waits that can follow the end of a session. Output needs no buffer of its own here, because each `crux_cli_write` passes through to the channel and waits on that connection alone. `native_sim` also shows the slot being freed after the provider has drained, for a next client.

## Why the Zephyr shell is not reachable

| Check | What it shows |
| --- | --- |
| `Ssh.cli_session`: generated lines on a shell with and without a terminal and on exec, covering every root command that Zephyr registers at the pin, every `kernel` and `kernel thread` subcommand, and shell syntax | `unknown command`, status 127, no handler, an event for each rejected line |
| `check_zephyr_shell_lines.py`, in `test-compile.sh` | That list equals what the pinned Zephyr registers in `subsys`, `drivers`, `kernel`, `lib`, `arch` and `soc`, so an upgrade has to bring it along. Modules outside the Zephyr tree are not covered. |
| The same suite: `help` | Exactly the registry's list, in its order. Tab and the history keys do nothing. |
| `Ssh.cli_entry_symbols`: `nm` on the entry points' object | They reach only `crux_cli_run`, `crux_cli_exec`, `crux_cli_write_terminal` and `crux_ssh_attachment_session` |
| `the_zephyr_shell_is_not_reachable` with OpenSSH | Such lines through exec and one terminal shell, and no `uart:~$` prompt |
| `scripts/check-management-shell.py --config --elf` on the running image | `CONFIG_SHELL=n`, no shell symbol, and its sections empty |

Rule L5 of the command line contract applies to an image that sets `CONFIG_CRUX_SSH` or `CONFIG_CRUX_CLI`.

## Decisions for review

These were taken without the owner, and apply until the owner changes them.
Their reasons and alternatives are in the [record](ssh-validation.md).

| # | Point | Choice |
| --- | --- | --- |
| 1 | How the entry points reach the provider's `read`, `write` and `close`. The shared table has `.context = NULL`, and the contract does not say. | `crux_ssh_cli_set_provider()`, a private call that a composition makes before `start()`. Until it succeeds, every session gets 255. |
| 2 | An image with no command line, such as the settings probe, links the table and so the entry points | A composition selects the real ones with `CRUX_SSH_CLI_COMMAND_LINE`. Without it `crux_ssh_cli_refuse.c` links, so `Ssh.cli_stub` and the provider's own images work with no command line. |
| 4 | Where a session's `crux_cli_context_t` lives | On the worker's stack |
| 5 | Keeping the context the size that the core was built with, on Zephyr, where the composition compiles this source with no `crux_cli_adapter` target | `sources.cmake` copies `CONFIG_CRUX_CLI_LINE_MAX` and `CONFIG_CRUX_CLI_TOKENS_MAX` onto the source. `test-compile.sh` checks the flags, and the image raises the limit to 400 and runs a line of that length. A mismatch overruns memory with no error. |
| 6 | A session that cannot start | 255, and the channel is not touched, not even `close` |
| 7 | Shell exit status at client EOF | 1, as the contract's snippet has it. Scripts should use exec. |
| 8 | `close` | Called once before returning on every session that started |
| 9 | History, which the issue names | None, as accepted rule L6 says |
| 11 | Echo of a byte above 0x7F, including 0x9B | Declared and pinned as the same as serial. |
| 14 | OpenSSH case in CI | None. `test-openssh.sh` is local, as the provider's script is. |
| 15 | `CONFIG_CRUX_CLI_LINE_MAX`, which can reach 4096, and grows a context on a fixed worker stack | `crux_ssh_cli.c` refuses to compile above `CRUX_SSH_CLI_LINE_MAX_ON_STACK`, 1024 by default. A composition raises the worker's stack first, then this. `Ssh.cli_line_at_the_stack_bound` and `Ssh.cli_line_over_the_stack_bound` hold it. The value of 1024 is a judgement, not a measurement. |
| 16 | A build with the command line that lacks a target these suites need | `tests/ssh/cli/CMakeLists.txt` stops at configuration. A build that deselects the CLI, Serial or Thread says so and carries on. Only the second path has run, with `CRUX_BUILD_CLI=OFF`. |

## Declared limits

- **`ssh -t host command`.** The exec callback does not say whether a terminal was requested, so the output has LF only, and a raw terminal shows a staircase for a command of several lines. Passing the flag to `exec` changes the shared callback table: [Issue #269](https://github.com/wonny-labs/crux/issues/269).
- **`ssh -T` from a real terminal shows `passwd` entries on the user's own screen.** With no `pty-req` the client leaves its terminal's local echo on, and the server cannot turn that off. The server does not echo it. Use `ssh` with a terminal for `passwd`.
- **A command whose output outlasts the idle limit ends with the session.** Neither the output nor its reading is user activity, so a slow reader has the idle limit, 15 minutes in the reference policy, from its last line to take the whole output.
- **A longer line needs a larger worker stack**, as decision 15 says. The context is about 470 B plus the line on a 64-bit image, and each token of the limit adds a pointer.
- **Ctrl-D does nothing in a terminal shell**, because the CLI drops C0 controls, as on serial. Use `logout`.
- **A byte above 0x7F is echoed raw**, including 0x9B, as on serial. It goes back only to the client that sent it.
- **Typed bytes pass through the provider's and wolfSSH's buffers**, which the CLI cannot clear, as [the contract declares](cli-contract.md#declared-limits).
- **A stuck client keeps its slot** until the idle limit, 15 minutes in the reference policy. `max_connections` bounds how many can do that.
- **An account holds three sessions by default, and the oldest then ends**, so a fourth `ssh` of one user ends the first with `session ended`. That is Access's rule, and it applies here.
- **`Ssh.cli_concurrency` uses a provider double**, so it shows that the adapter and the CLI share no lock, and says nothing about wolfSSH. `a_slow_client_holds_only_itself` covers that on `native_sim`.

## Not verified

- Anything on a board beyond login, `help` as an exec command and use beside the serial console; timing, or the worker's stack on a Cortex-M7.
- The interactive SSH shell on a board.
- WinSCP, or any SSH client other than OpenSSH 9.6.
- A rekey started by the server, or with any client but OpenSSH.
- `window-change` over the wire: the Host covers it through the fake, and it has no effect by contract.
- The commands `account key add` and `account key remove` register a user key for an administrator, over SSH and serial ([contract](cli-contract.md#account-commands), [Issue #318](https://github.com/wonny-labs/crux/issues/318)). The SSH provider has no route of its own that does.
- `ssh.host_key_missing` in a running image, and the open cases of the attempt limit report: see [the provider](ssh-wolf-provider.md#open-cases-of-the-attempt-limit-report-on-wolfssh). `ssh.auth_limit` was seen in the [template board run](component-readiness.md#template-board-run). A refusal before a callback has no event.
- CI does not run `tests/ssh/cli/test-openssh.sh`.
