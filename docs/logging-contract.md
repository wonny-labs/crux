# Portable Logging

The [approved design](design/logging-design.md) defines
`<crux/logging.h>` and `crux::logging`. The component depends publicly on Base.

Which code calls `crux_log_write`, and which uses Zephyr logging or `printk`, is in [Logging](coding-guidelines.md#logging).

Submit completed text with `crux_log_write(level, tag, text)`; configure the
process/boot-local threshold with `crux_log_set_level(maximum_level)`. Defaults
to INFO. ERROR, WARN, INFO and DEBUG are record levels; OFF is a setter value.
Invalid setters preserve the old level. Each valid submission samples the level
once; later filter changes do not withdraw already submitted native records.

Tags contain 1–24 ASCII letters, digits, `_`, `-` or `.`. Text contains 0–256
bytes with no control byte: every byte below 0x20 (CR, LF and TAB included) and
0x7F are rejected, so a record stays one line and cannot carry a terminal
sequence. Bytes from 0x80 are accepted as they are, so UTF-8 text passes
unchecked. Limits exclude the terminating NUL. Both strings must
be readable and unchanged until return. The caller may modify or free both strings after return. Zephyr packages
writable strings and can reference immutable image-resident strings. Percent characters are literal; applications own any
formatting they perform before submission. Invalid inputs are rejected even
when the record would be filtered. Invalid arguments return INVALID_ARGUMENT;
excess length returns OUT_OF_RANGE. There is no silent prefix truncation.

OK means a valid filtered call or a native submission attempt. It does not
acknowledge queue admission, completed output or delivery. The native Zephyr
queue may drop a new record after OK; its aggregate loss report remains enabled.
Crux Logging has no public per-record loss counter, flush, drain or retry operation.

Calls are task-context only after startup. ISR/pre-kernel calls return
NOT_SUPPORTED. Known unavailable devices return NOT_READY; known Host output
failure returns IO, potentially after partial output. Host output is synchronous
and serialized and may block in native locking/I/O. Zephyr uses its existing
deferred logger worker and buffer without waiting for capacity. Neither provider
promises a whole-call worst-case latency. Non-overlapping calls in one task keep
submission order among surviving records. Concurrent tasks have no total order.

The Linux provider writes `LEVEL tag: text` plus newline to stderr. It locally
blocks and consumes only a newly generated SIGPIPE when a pipe reader has gone
away, preserving the caller's mask and any previously pending SIGPIPE. It does
not install a process-wide handler. Unrelated raw stream writers are outside
the qualified composition.

The initial Zephyr provider maps to native LOG_ERR/WRN/INF/DBG with an explicit
DEBUG source ceiling, visible severity, a native line boundary and the common Crux filter. It requires deferred native
processing, UART TEXT output, autostart, drop-new, no capacity wait and no runtime
native filter. The [file log](#file-log) is the only extra backend. Each tag that Crux's own code writes prints as its
own native source, `crux.<tag>`, or the tag itself when it starts with `crux.`:
for example `<inf> crux.framework: text`. Crux's tags are `framework`, `time`, `cli`,
`mgmt`, `network`, `recovery`, `supervisor`, `ssh`, `update` and `crux.security`; each has its
own source. A line that a product writes with one of these tags, such as `network` or
`ssh`, prints under that Crux source. Any other tag prints under the source
`crux_logging` as `tag: text`. An explicit single enabled chosen log UART is
required. On `native_sim` it is a UART emulator or Zephyr's native PTY UART
(`zephyr,native-pty-uart`), such as `uart0`, the board's Console. For `uart0` the
product overlay names it in `zephyr,log-uart` and sets `current-speed = <115200>`
(the board's value is a placeholder), and the image sets `LOG_BACKEND_NATIVE_POSIX=n`
and follows the Console rule below. By default the log appears on that UART's
pseudo-terminal. For stdout, set `CONFIG_UART_NATIVE_PTY_0_ON_STDINOUT=y` (the first
PTY UART) or run the executable with `-uart_stdinout`. Of these three ways,
`crux.logging.native_pty` tests only the Kconfig option.
On any board the log UART is the enabled node that the devicetree chooses, of a reviewed
UART driver selected by compatible (`nxp,lpuart`); no board, SoC or revision is checked. The
EVKB composition chooses LPUART1.
An image whose log UART is also the Console compiles UART_CONSOLE as the
pinned backend's prerequisite but disables direct Console stdout, input and
subsystem helpers, early Console and Shell; printk routes through native Logging.
Build checks reject other Console-sharing configurations. A second shape: with
`CRUX_CLI_CONSOLE_UART_SHARED` the serial console's own backend replaces the UART backend
(`LOG_BACKEND_UART=n`) on the UART of `crux-serial0`, with the same drop-new rule and the
console's line redraw; see [the command line contract](cli-contract.md#console-and-logging-on-one-uart).
See validation evidence
before adopting a board composition. No physical verification is implied.

## File log

`crux::log_file` (`<crux/log_file.h>`, `CONFIG_CRUX_LOG_FILE`, Experimental) keeps the image's
log in files, so that messages from before a reset can be read after it. It is a second output next to the UART or
the console. It is Zephyr only: a Host build has no `crux::log_file`. The reasons for its design are in
[File log amendment](design/logging-design.md#file-log-amendment).

It is off by default, except in an image of the Crux framework that keeps its volume and settings. There the framework
starts it, gives it a root with a limit, checks the size of the volume and adds the commands
([log files](framework/capabilities.md#log-files)). The rest of this section is for every image.

It is not an audit log. Messages can be dropped, and the files are neither signed nor encrypted. Use the
[security event store](security-event-contract.md#file-store) for the record of management activity.

### Start and stop

The composition binds a File root for the log files alone and calls `crux_log_file_start(root, start_text)`. Messages
wait in RAM from the start of the system, so those from before the call are written too. The call makes no File
call: if the root is not bound yet, the messages wait until it is. `start_text` goes into the first line of this
start. Give it what tells one start from the next, such as the boot count, the image version and the reset cause.

`crux_log_file_sync()` writes what was logged before the call, for example before a planned restart. `CRUX_OK` is
the only result that says so: check it, and give it time for Zephyr's log thread and the storage. It returns
`CRUX_ERR_IO` when the call sees a loss of messages, even if it wrote others. While other threads
log without a pause it can take longer, or end with `CRUX_ERR_TIMEOUT`.
`crux_log_file_stop()` leaves no file open, for example before the root's files are erased. Remove the files with
Crux File; the file log has no call for it. Erase the [lines that a reset keeps](#lines-that-a-reset-keeps) as well.

`crux_log_file_get_status()` gives the state, the last File error and the counts. `progress_age_ms` above about a
minute means that a File call hangs.

### What the files hold

The files are `log-NNNNNNNNNN.log` in the root, numbered upwards. The newest is the current one. At most
`CONFIG_CRUX_LOG_FILE_FILES` are kept, each of at most `CONFIG_CRUX_LOG_FILE_FILE_BYTES`: 512 KiB with the defaults.
The oldest is removed first, and earlier when the volume is full.

The volume can hold other data too. Then size it for that data and the full set of log files: neither the build nor
`crux_log_file_start()` checks this. When other data fills the volume, the log gives up its own older files, down to the newest one,
and no file of others. When the log fills it, the others get "no space". A File root with a
[byte limit](file-contract.md#root-byte-limits) prevents that.

One message is one line that ends with a line feed:

```text
up=30120 inf crux_log_file: start: boot 12 version 1.4.0 reset power-on
up=812 inf crux.framework: device state=operational
up=81234 wall=2026-12-23T23:21:21.234Z wrn crux.network: link down
up=81240 wall=2026-12-23T23:21:21.240Z --- 12 log messages dropped ---
```

| Part | Meaning |
| --- | --- |
| `up=` | Milliseconds from the start of the system to the message |
| `wall=` | The UTC time of the message, `YYYY-MM-DDThh:mm:ss.sssZ` ([RFC 3339](https://www.rfc-editor.org/rfc/rfc3339#section-5.6)), only when the clock is set at the write. A line `clock set` follows the first lines without it. It is also left out of a message from before 2000, the first year of [Crux Time](time-contract.md). Needs `CONFIG_CRUX_TIME` |
| `err`, `wrn`, `inf`, `dbg` | The level |
| Source | The Zephyr log source, at most 64 characters. `printk` for `printk` text, when the image has `CONFIG_LOG_PRINTK=y` |
| Text | At most 512 bytes; a longer text ends with `...`. A line feed or tab becomes a space and any other control byte `?`, so a message cannot forge a line |

`wall=` is the clock's time at the write, less the age of the message. A clock that is set between the message and the
write therefore changes the time of the message too. The milliseconds are real, but no finer than the system tick, and
a thread that interrupts the calculation makes the time later by its run time. Use `up=` for the order of the lines of
one start. The `wall=` of a [security event line](security-event-contract.md#log-line) is a number of seconds instead.

A line that starts with `#` is what a power cut or a failed write left of a line. It holds no complete message.

The level for the files is `CRUX_LOG_INFO` until `crux_log_file_set_level()` changes it. The change applies to
messages that Zephyr's log thread has not handed over yet, so also to the last ones before the call. It cannot bring back what
`crux_log_set_level()` or a module's own level leaves out.

### When messages are written, and what can be lost

Messages are written 30 seconds after the first waiting one. An error or a half-full queue starts the write at once,
but not within 10 seconds of the last one. Each write opens the newest file, appends, syncs once and closes it.

| Event | Effect |
| --- | --- |
| Power cut | What was not written is lost: up to 30 seconds of messages, or more while writes fail. Lines from before the last sync stay |
| Fatal error or `log_panic()` | What was queued is lost, except [lines that a reset keeps](#lines-that-a-reset-keeps), and no other line is written until the restart. If threads still run, the File operation that had begun is finished: at most one line, with the change of files that it needs, or one sync and close. After `log_panic()` the UART or console still shows the messages, except security events on a [shared UART](cli-contract.md#console-and-logging-on-one-uart). The framework's fatal error handler resets without that call, so there they are lost too |
| Full queue | New messages are dropped. Their number is written as a line and counted in the status |
| File error | The state is `FAILED`, with a new attempt every minute. The line that failed is kept |
| Root not bound, or a reader holds the file | The state is `WAITING`, with a new attempt every 10 seconds |
| Failed sync | The messages of that write are counted as dropped, although some of them can be in the file |

Logging never waits for a file. The file log's own thread makes every File call, so a slow or hanging storage
delays neither the callers nor the other outputs. It can delay other users of Crux File: File makes one call at a
time, so each of them can wait for one File call of the file log, such as the write of a line or the sync.

### Lines that a reset keeps

With `CONFIG_CRUX_LOG_FILE_KEEP` each line for the files also goes into RAM that a reset does not clear. The next start
writes the lines that no file holds yet, at once and before its own. So the files show what came just before a crash:

```text
up=81234 inf app: valve 3 opened
up=81240 err app: valve 3 does not answer
up=505 --- 2 lines above kept in RAM over a reset, start: boot 12 version 1.4.0 reset power-on ---
up=505 inf crux_log_file: start: boot 13 version 1.4.0 reset software
```

The line with `---` ends the lines of each earlier start and repeats what that start said about itself. The lines above
it have the times of their own start. When the oldest lines had to make room, a line `log messages dropped` stands
first.

| What | Rule |
| --- | --- |
| Memory | A `zephyr,retained-ram` node with the label `crux_log_file_kept`, of at least 2048 bytes, that nothing else uses. Another retained memory driver must start in `PRE_KERNEL_1` too: with a later one no line is kept, and the log says so at each start. The option is on when the node is there and `CONFIG_RETAINED_MEM=y`. It takes the same size of normal RAM too |
| Which resets | Those that leave this memory alone, which is a fact of the board: check it there. A power loss clears it |
| Lost anyway | A line that Zephyr's log thread had not taken over yet. With Zephyr's defaults that is up to one second or nine messages. `CONFIG_LOG_PROCESS_TRIGGER_THRESHOLD=1` wakes the thread for each message |
| Twice | A reset in the moment between the sync of a file and the note of it in RAM repeats the lines of that write. After a failed sync a line can also stand twice |
| Damaged | Each line has a checksum. A damaged one is left out and counted as dropped |
| Another image | Its lines are written too: after an update that failed they are the ones that matter. A line that is longer than this image writes is counted as dropped, and an image without Crux Time leaves the wall time out |
| File log not started | Lines are kept all the same, and the next start of the file log writes them |
| Secrets | [The same rule](#what-must-not-be-logged) as for the files |

`crux_log_file_erase_kept()` erases them, for example with the files. Call it after `crux_log_file_stop()`. No line is
kept then until the next `crux_log_file_start()`. `CRUX_ERR_IO` means that earlier lines can still be there: go on with
the rest of the clean-up, report it, and cut the power to clear them.

### What the image must provide

- One of the `CONFIG_CRUX_FILE_*` selections, and deferred logging.
- One File handle and one listing while a write runs. With `CONFIG_CRUX_FILE_SERVICE` the pool defaults rise to 5
  handles and 3 listings, and the build refuses less.
- No `CONFIG_LOG_TIMESTAMP_USE_REALTIME`, which the build refuses, and no `log_set_timestamp_func()` of its own,
  which it cannot detect. Either makes `up=` wrong.
- A stack that fits the file system (`CONFIG_CRUX_LOG_FILE_STACK_BYTES`). The default has not been measured on a
  board.
- Its state messages follow `CONFIG_CRUX_LOG_FILE_LOG_LEVEL`, which starts at `CONFIG_LOG_DEFAULT_LEVEL`. With
  that at 0 they are off, and only the status shows a failure.

### What must not be logged

The files outlive a restart, and whoever may read the root reads all of the log. So the rules of
[what never goes into a line](terms-names-and-messages.md#what-never-goes-into-a-line) count more here. Crux's own lines hold no
password, key or token. They do hold account names, network addresses and the public fingerprints of the host key and
the certificate. A product must check its own lines and those of the libraries it adds, above all at `DEBUG` level.
