# Portable Logging

For product developers: what `<crux/logging.h>` (`crux::logging`) and its outputs do.
The component depends publicly on Base. The reasons are in the [Logging design](design/logging-design.md).

Which code calls `crux_log_write`, and which uses Zephyr logging or `printk`, is in [Logging](coding-guidelines.md#logging).

Submit completed text with `crux_log_write(level, tag, text)`; configure the
process/boot-local threshold with `crux_log_set_level(maximum_level)`. Defaults
to INFO. ERROR, WARN, INFO and DEBUG are record levels; OFF is a setter value.
Invalid setters preserve the old level. Each valid submission samples the level
once; later filter changes do not withdraw already submitted native records.

```c
(void)crux_log_write(CRUX_LOG_INFO, "valve", "opened");
```

The threshold is thread-safe, and a concurrent change may
affect either side of an overlapping call. It controls Crux submissions, not
other Zephyr modules or redirected printk. There is no per-tag filtering and no
persistent setting. There is no public init or shutdown call: the final native
composition owns static startup and backend readiness, and consumers do not
activate native backends.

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
String scans are bounded. C cannot validate arbitrary pointers, so callers provide
objects that are readable through their terminator or the checked size limit.
A filtered or dropped call keeps no caller storage. Records carry the severity
and tag with the text; Linux and Zephyr may render different prefixes and line
endings. Byte-identical rendering, a portable timestamp and a wire protocol are
not part of this contract.

OK means a valid filtered call or a native submission attempt. It does not
acknowledge queue admission, completed output or delivery. The native Zephyr
queue may drop a new record after OK; its aggregate loss report remains enabled.
Crux Logging has no public per-record loss counter, flush, drain or retry operation.
The native
UART backend's dropped-message report counts the whole system, not one Crux source
or call. Asynchronous UART or backend failures may not reach the submitter, and the
UART backend can report bytes consumed without an error. Native startup failures
are platform initialisation failures. There are no automatic retries: an IO result
may follow partial output, so a retry can duplicate a prefix.

Calls are task-context only after startup. ISR/pre-kernel calls return
NOT_SUPPORTED, and there is no crash, panic or interrupt logging guarantee. Known unavailable devices return NOT_READY; known Host output
failure returns IO, potentially after partial output. Host output is synchronous
and serialized and may block in native locking/I/O. Zephyr uses its existing
deferred logger worker and buffer without waiting for capacity. Neither provider
promises a whole-call worst-case latency. Non-overlapping calls in one task keep
submission order among surviving records. Concurrent tasks have no total order.
Each provider serialises whole Crux records, so concurrent Crux calls do not
interleave record bodies.

The Linux provider writes `LEVEL tag: text` plus newline to stderr. It locally
blocks and consumes only a newly generated SIGPIPE when a pipe reader has gone
away, preserving the caller's mask and any previously pending SIGPIPE. It does
not install a process-wide handler. Unrelated raw stream writers are outside
the qualified composition.

Common code (`components/logging/src/`) owns the bounded validation and the atomic
threshold. The providers are private ports and expose no native headers or
linkage. The Zephyr port uses the standard `LOG_*` API and no private `z_log_*`
entry point. `CRUX_LOGGING_PROVIDER` is `host` on Linux and `zephyr` on Zephyr;
an empty, unknown or second selection fails configuration.

The Zephyr provider maps to native LOG_ERR/WRN/INF/DBG with an explicit
DEBUG source ceiling, visible severity, a native line boundary and the common Crux filter. It requires deferred native
processing, a native process thread, UART TEXT output with polling, autostart, drop-new,
no capacity wait (`LOG_BLOCK_IN_THREAD=n`, `LOG_MODE_OVERFLOW=n`), no frontend and no runtime native filter. Every other native backend
is refused at configuration. The [file log](#file-log) and the [remote syslog output](#remote-syslog) are the only extra backends.
Each tag that Crux's own code writes prints as its own native source, `crux.<tag>`, or the tag itself when it starts
with `crux.`: for example `<inf> crux.framework: text`. Crux's tags are `framework`, `time`, `cli`,
`mgmt`, `network`, `recovery`, `supervisor`, `ssh`, `update` and `crux.security`; each has its
own source. A line that a product writes with one of these tags, such as `network` or
`ssh`, prints under that Crux source. A product can
[declare its own tags](#product-log-sources). Any other tag prints under the source
`app.other` as `tag: text`, so no line is lost. An explicit single enabled chosen log UART is
required. On `native_sim` it is a UART emulator or Zephyr's native PTY UART
(`zephyr,native-pty-uart`), such as `uart0`, the board's Console. For `uart0` the
product overlay names it in `zephyr,log-uart` and sets `current-speed = <115200>`
(the board's value is a placeholder), and the image sets `LOG_BACKEND_NATIVE_POSIX=n`
and follows the Console rule below. By default the log appears on that UART's
pseudo-terminal. For stdout, set `CONFIG_UART_NATIVE_PTY_0_ON_STDINOUT=y` (the first
PTY UART) or run the executable with `-uart_stdinout`. Of these three ways,
only the Kconfig option is tested.
On any board the log UART is the enabled node that the devicetree chooses, of a reviewed
UART driver selected by compatible (`nxp,lpuart`); no board, SoC or revision is checked. The
EVKB composition chooses LPUART1.
The log UART runs at 115200 8N1 without flow control; the build refuses another mode,
a UART with enabled child nodes, and a UART that the Shell, management, Bluetooth or Crux Serial
already owns (Crux Serial except in the shared console shape below). There is no implicit Console fallback.
A missing dependency fails the configuration of the enabled capability; the component is
never disabled with only a warning. Check the actual native configuration, not only the
requested flags.
The test compositions use a 4096-byte log buffer, a 2048-byte log thread stack and
priority 14. These are not capacity guarantees for a product: measure the linked static
resource use, and qualify stack and timing on the target.
An image whose log UART is also the Console compiles UART_CONSOLE as the
pinned backend's prerequisite but disables direct Console stdout, input and
subsystem helpers, early Console and Shell; printk routes through native Logging.
Build checks reject other Console-sharing configurations. A second shape: with
`CRUX_CLI_CONSOLE_UART_SHARED` the serial console's own backend replaces the UART backend
(`LOG_BACKEND_UART=n`) on the UART of `crux-serial0`, with the same drop-new rule and the
console's line redraw; see [the command line contract](cli-contract.md#console-and-logging-on-one-uart).
See validation evidence
before adopting a board composition. No physical verification is implied.

## Product log sources

A product on Zephyr can give a tag a log source of its own, `app.<tag>`.
Its lines then print as `<inf> app.valve: opened` instead of `<inf> app.other: valve: opened`.
The code that calls `crux_log_write()` does not change.
The interface is `crux::logging_zephyr` with `<crux/logging_zephyr.h>`, a [composition interface](composition-interfaces.md#the-log-sources-of-a-product) (Experimental).

Declare each tag once, at file scope, in the product's composition code, and link `crux::logging_zephyr` to it:

```c
#include <crux/logging_zephyr.h>

CRUX_LOG_SOURCE_DEFINE(valve);
```

| What | Rule |
| --- | --- |
| Tag | Written without quotes: 1 to 24 letters, digits or `_`. A tag with `-` or `.` cannot be declared and keeps printing under `app.other` |
| Refused by the build | A tag that is declared twice, in C or C++; a tag that is too long or is the name of a macro; and a word that follows `crux.` in one of [Crux's own sources](#portable-logging), such as `network` or `security`; and `other`, the source of the tags without a declaration |
| Tags that Crux adds later | They break the build of a product that already declares the same tag. The product then renames its own |
| Where | A source of the target `app`, or of a library that a Zephyr module declares. In another library the linker can leave the declaration out: then the build passes and the tag prints as if it were not declared |
| Level | All levels. The filter is `crux_log_set_level()`, as for every tag |
| Outputs | The source name is the same on the UART, on the console, in the [file log](#file-log) and in [remote syslog](#remote-syslog). The longest one has 28 characters and fits all of them |
| Without `CONFIG_CRUX_LOGGING` | The target `crux::logging_zephyr` does not exist, and CMake stops |

The Linux provider has no sources and always writes `LEVEL tag: text`.

## File log

`crux::log_file` (`<crux/log_file.h>`, `CONFIG_CRUX_LOG_FILE`, Experimental) keeps the image's
log in files, so that messages from before a reset can be read after it. It is a second output next to the UART or
the console. It is Zephyr only: a Host build has no `crux::log_file`. The reasons for its design are in
[File log design](design/logging-design.md#file-log).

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

## Remote syslog

`crux::syslog` (`<crux/syslog.h>`, `CONFIG_CRUX_SYSLOG`, Experimental, off by default) sends the image's log to one
syslog server over TLS. It is a further output next to the UART or console and the file log, with a queue and a thread
of its own. It is Zephyr only. The reasons for its design are in
[Remote syslog design](design/logging-design.md#remote-syslog).

Its TLS connection is tested on `native_sim` only, over the sockets of the host computer. It is not tested over
Zephyr's own TCP stack or on a board. The build refuses an image without a TLS library.

It is not an audit log: messages can be lost, and syslog has no receipt.

### Start, trust and stop

`crux_syslog_start()` takes the server's IPv4 address and port (6514 is the standard one) and how the device knows the
server. There is no connection without that check, and never one in clear text.

| Trust | The server is accepted when | Not checked |
| --- | --- | --- |
| One or two fingerprints: the current certificate and the next one | The SHA-256 of its whole certificate is one of them, and it proves that it has the key | Name, dates and issuer |
| One or two authorities, with the server name | Its certificate leads to one of them, is valid now and has the name | Whether the certificate was revoked |

Authorities need a set clock ([Crux Time](time-contract.md)). Until then the state is `WAITING` with the error
`NO_CLOCK`. Fingerprints work without a clock. The two kinds cannot be combined.

With authorities, the server name must be a full DNS name, such as `syslog.example.com`. With an IP address or a name
without a dot, `crux_syslog_start()` returns `CRUX_OK`, but each attempt fails with the error `TLS`. A certificate for
`*.example.com` is right for `syslog.example.com`, but not for `example.com` or `a.syslog.example.com`.

The server's key must be one of these, whatever fingerprint or authority its certificate has:

- An RSA key of at least 2048 bits, as [RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.5 requires. By
  default wolfSSL has the sizes 2048, 3072 and 4096 only. An image without `CONFIG_WOLFSSL_RSA` accepts no RSA key.
- An ECDSA key on a curve that the image's wolfSSL has. That is P-256, unless the image adds others, and only P-256 is
  tested.

A certificate whose key is marked for RSA-PSS only is refused.

With authorities, an authority with a shorter RSA key is refused too. That limit is
[less exact](dependency-review-wolfssl-5.9.6.md#7-the-client-role) in an image whose wolfSSL has other sizes. With
fingerprints, the authorities and their keys do not count.

With authorities, a server is refused when its certificate, or an authority that it sends along, has a SHA-1 signature
([RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.5). The signature on a configured authority itself does
not count, because the configuration makes it trusted. With fingerprints, no authority's signature counts.

The connection is TLS 1.3 or 1.2 with AES-GCM. Each connection checks the server again: no session is kept or resumed.

The output departs from [RFC 5425](https://www.rfc-editor.org/rfc/rfc5425) and
[RFC 9662](https://www.rfc-editor.org/rfc/rfc9662), so it does not conform to them:

| They require | This output |
| --- | --- |
| The cipher suite `TLS_RSA_WITH_AES_128_CBC_SHA`, for old servers | Does not offer it, because it has no forward secrecy ([RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.1) |
| A client certificate, which the device can make itself | Sends none. A server that demands one ends the connection. With TLS 1.3 that comes after the connection was made, so messages can be lost at each attempt |
| Fingerprints with SHA-1 | SHA-256 only, because SHA-1 is broken |

`crux_syslog_stop()` ends the connection. It can wait for about 10 seconds, the longest network step. Messages that were
not sent stay in the queue for a later start.

`crux_syslog_get_status()` gives the state, the error of the last attempt and the counts. `progress_age_ms` above about a
minute means that a network call hangs.

### What the server gets

Each message is one [RFC 5424](https://www.rfc-editor.org/rfc/rfc5424) message behind its length in bytes:

```text
144 <134>1 2025-12-23T23:21:21.234Z 192.0.2.17 crux.network - - [timeQuality tzKnown="1" isSynced="1"][meta sequenceId="7" sysUpTime="8123"] link up
```

| Part | Meaning |
| --- | --- |
| `<134>` | Eight times the facility, plus the severity. Facility 10 for the source `crux.security`, else 16 (local0). Severity 3 for `ERROR`, 4 for `WARN`, 6 for `INFO`, 7 for `DEBUG` |
| Time | The UTC time of the message, or `-` while the clock is not set |
| Host | The device's IPv4 address on this connection |
| Source | The Zephyr log source, at most 48 characters, or `printk` |
| `isSynced` | `1` when the clock follows a time source |
| `sequenceId` | 1 for the first message after the start of the system, then one more each time, and 1 again after 2147483647 |
| `sysUpTime` | Hundredths of a second from the start of the system to the message |
| Text | As in the [file log](#what-the-files-hold): at most 512 bytes, on one line |

Dropped messages keep their numbers, so the server sees a gap. A warning `--- N log messages dropped ---` without a
`sequenceId` stands in it. For messages dropped from the output's own full queue, the gap is exact. When Zephyr's own
log buffer overflows, the gap is an upper bound: Zephyr also counts messages that this output would not have sent.
Zephyr reports that number only with a later message, in a flood minutes later, and the gap is there. A number that
comes twice is a copy of one message: after a failure the output sends the last message again.

The level is `CRUX_LOG_INFO` until `crux_syslog_set_level()` changes it. `crux_syslog_set_security_events(false)` keeps
the lines of security events, with their account names and network addresses, away from the server.
[What must not be logged](#what-must-not-be-logged) counts here too, because the messages leave the device.

### What can be lost

| Event | Effect |
| --- | --- |
| Server not reachable, or refused | The state is `FAILED`. The next attempt follows after 5 seconds, then after twice as long each time, up to 5 minutes, each with 20 % of random variation. Messages wait in the queue |
| Server does not read, or sends TLS data without end | After 5 seconds the connection is closed and made again. Until then `progress_age_ms` grows |
| No free network transmit buffer | The output tries again for up to 5 seconds, or 10 seconds while it connects. Then the connection is closed and made again, and the error is `RESOURCES` |
| Full queue | New messages are dropped and counted |
| Flood of received frames, with [`CONFIG_CRUX_NETIF_RECEIVE_LIMIT`](networking-contract.md#receive-limit) on | Messages wait in the queue, which can overflow |
| Connection or server lost | What was sent and did not arrive is lost, without a count. The output notices only when it sends: with no messages, the state stays `CONNECTED` |
| Fatal error, `log_panic()` or restart | What was queued is lost, and nothing more is sent. The [file log](#file-log) keeps messages over a restart |

Logging never waits for the network.

### What the image must provide

- Deferred logging, a cryptographically secure random number generator and [Crux Time](time-contract.md).
- wolfSSL, from the `crux-secure-management` west group: its
  [licence and review](dependency-review-wolfssl-5.9.6.md#7-the-client-role) count for the image. An image without
  wolfSSL's TLS layer (`CONFIG_WOLFSSL_CRYPTO_ONLY=y`), such as one with
  [SSH beside Mbed TLS](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md), cannot have this output: the build refuses it.
- One socket, heap for one TLS session, and a stack that fits the handshake (`CONFIG_CRUX_SYSLOG_STACK_BYTES`). The
  [review](dependency-review-wolfssl-5.9.6.md#7-the-client-role) has heap figures from `native_sim`; measure both on
  the target.
- Network transmit buffers for the largest message in TLS, about 800 bytes, beside those that the rest of the image uses
  (`CONFIG_NET_BUF_TX_COUNT`). Sent data keeps its buffers until the server acknowledges it.
- No log line for each send. At a level that this output takes, a line that the network or TLS code logs while it sends
  is a new message to send, and so on without end. An example is debug logging of Zephyr's TCP stack
  (`CONFIG_NET_TCP_LOG_LEVEL_DBG`) after `crux_syslog_set_level(CRUX_LOG_DEBUG)`.
- A thread for `crux_syslog_start()` and `crux_syslog_stop()` other than the log thread.
- Its state messages follow `CONFIG_CRUX_SYSLOG_LOG_LEVEL`, which starts at `CONFIG_LOG_DEFAULT_LEVEL`. With that at 0
  they are off, and only the status shows a failure.
