# Portable Logging — approved contract and TDD outline

Status: **approved for implementation** by the user on 24 October 2026, at
proposal commit `ed6f3bd`. Approval includes the completed-text contract and
TDD outline; hardware, merge and issue closure remain excluded. The
[file log amendment](#file-log-amendment) is approved too, and so is the
[remote syslog amendment](#remote-syslog-amendment) (owner, 29 December 2026).
The feature of the [product log sources amendment](#product-log-sources-amendment)
is approved (owner, 30 December 2026, chat).

## Intent, baseline and scope

Issue #29 needs one small, independently consumable diagnostic capability for a
periodic scenario and a separate runtime-shaped consumer. Follow the merged
platform validation plan, current native-free boundary and component ownership rules.

Starting `main`: `6a5814501197b995b96e2e2661ad3730270247b9`, the squash merge
of PR #58. Serial's approved public contract and static resource checks are part
of this baseline; Issue #27 remains open. Zephyr is pinned at
`684c9e8f32e4373a21098559f748f06915f950c9` (4.4.0).

Keep existing integration probe compositions and their evidence intact. Existing native output
uses Zephyr deferred logging, UART output, a 2048-byte native logger stack and
nonblocking drop-new buffering. The integrated probe profile reserves 16 KiB; its
older diagnostic fixture uses 4 KiB. Neither establishes this new capability's
physical qualification or production sizing.

Do not add a second logging framework, Crux queue/worker, backend registry,
instances, dynamic backend switching, file/network persistence, panic/fatal
logging, hexdump, public flush/drain, per-module filter registry or timestamps.
The [file log amendment](#file-log-amendment) lifts this for one output: persistence
in files, with its own queue, thread, times and sync.
The [remote syslog amendment](#remote-syslog-amendment) lifts it for a second
output, to a server over the network.
The native logging worker and buffer remain owned by Zephyr. No dependency on
`crux::serial`, `crux::thread`, `crux::sync` or `crux::queue` is needed.

## Alternatives and selected direction

1. Expose Zephyr `LOG_*` plus a Host compatibility header: reuses its features,
   but puts native macros/configuration in portable application sources and fails
   the required independently consumable native-free contract. Rejected.
2. Small Crux completed-text interface with native providers: common validation
   and level filtering, native Host output and actual Zephyr logging backend.
   Narrow format/lifetime semantics and no second formatting engine. **Selected
   and approved by the user.**
3. Crux printf-style submission: convenient, but introduces format/variadic and
   truncation/error portability into this first capability. Deferred; applications
   can use suitable ISO C formatting and check their own formatting results.

## Proposed public surface

Owned by `components/logging/include/crux/logging.h`, C17 with C++17 C linkage;
public target `crux::logging`, requiring only `crux::base`.

```c
typedef enum {
    CRUX_LOG_OFF = 0,
    CRUX_LOG_ERROR = 1,
    CRUX_LOG_WARN = 2,
    CRUX_LOG_INFO = 3,
    CRUX_LOG_DEBUG = 4
} crux_log_level_t;

crux_status_t crux_log_set_level(crux_log_level_t maximum_level);
crux_status_t crux_log_write(crux_log_level_t level,
                            const char *tag, const char *text);
```

Only these two functions are proposed. No public native types, configuration
objects, handle creation/destruction, getter, delivery receipt or loss-counter
API. Use component-owned public constants for the initial 24-byte tag and
256-byte text limits, excluding the terminating NUL.

### Severity, filtering and lifecycle

Default threshold INFO. Emit ERROR/WARN/INFO at that threshold; DEBUG is filtered.
The threshold permits non-OFF record levels numerically <= its value; OFF
suppresses all Crux records. OFF is valid for the setter and invalid as a record
severity. Invalid enum values return INVALID_ARGUMENT. Invalid setters preserve
the previous threshold.

The threshold is process/boot-local and thread-safe. Each submission samples it
once after validation; a concurrent change may affect either side of an
overlapping call. Already submitted native records are not cancelled or
retroactively filtered. It controls Crux submissions, not other Zephyr modules
or redirected printk. No per-tag filtering or persistent settings.

No public init/shutdown call: final native composition owns static startup and
backend readiness. Calls are supported only in normal task context after runtime
startup. ISR/pre-kernel contexts return NOT_SUPPORTED; no crash/panic/interrupt
logging guarantee. There is no consumer-controlled native backend activation.

### Text, formatting and ownership

Both strings are nonnull NUL-terminated readable strings, valid and unchanged
until return. Tags contain 1..24 ASCII letters/digits, underscore, hyphen or dot.
Text contains 0..256 bytes and no CR/LF; it is submitted literally, including `%`.
No encoding conversion or UTF-8 validity guarantee is made. Callers omit the
newline; the selected provider renders one record boundary. Other control-byte
interpretation is caller policy, not a terminal-sanitisation feature.

Null pointers, malformed tags, CR/LF or invalid severity return INVALID_ARGUMENT;
overlong tag/text returns OUT_OF_RANGE. Validate these even when filtered, with
bounded string scans. C cannot validate arbitrary pointers: callers must provide
readable objects through their terminator or through the checked size limit.
No oversized record is silently truncated or submitted as a valid prefix.

After return the caller can modify/free both strings, for every result. Host
uses them only during the call. Zephyr uses fixed native format strings and
copies writable string data into the native deferred record before returning;
the selected native packaging configuration must preserve that behaviour, proven
by delayed processing with mutated stack buffers. A filtered/dropped call retains
no caller storage.

Metadata includes the actual severity and tag plus text. Host and Zephyr may
render different native prefixes/line endings; exact byte-identical rendering,
a portable timestamp and wire protocol are not part of this contract. Tests must
check content, level and record boundaries on each selected provider.

### Return values, overflow and delivery

**CRUX_OK means a valid call was handled: filtered, or forwarded as a native
logging attempt. It does not confirm queue acceptance, output completion or
peer receipt.** Zephyr's standard `LOG_*` macros return no per-record admission
result; native capacity loss may therefore follow a CRUX_OK submission. This
weaker diagnostic success meaning is intentional and was approved by the user.

Selected Zephyr policy: deferred native logging, no capacity wait, drop the new
record when full (`LOG_BLOCK_IN_THREAD=n`, `LOG_MODE_OVERFLOW=n`). The native UART
backend's aggregate dropped-message report is retained and verified. It is a
native system-wide loss report, not an exact per-Crux-source/per-call counter.
Do not steal/reset native global drop counters or introduce a new observer backend
in production just to manufacture per-record acknowledgement.

Report known pre-submission backend unready state as NOT_READY and known Host
output failure as IO. Native asynchronous UART/backend failures may not be
reported to the submitter. The existing UART backend can report bytes consumed
without an error result; do not promote that into a delivery guarantee. Native
startup failures remain platform-initialisation failures, not promised recoverable
Logging lifecycle errors. No automatic retries: an IO result may follow a partial
Host output, so retry can duplicate a prefix.

### Concurrency and blocking

Normal tasks may submit concurrently using separate caller buffers. One task's
sequential nonoverlapping submissions preserve submission order among surviving
records. There is no total ordering promise for overlapping calls or for other
native output sources. Selected providers serialize complete Crux records so
concurrent Crux calls do not interleave record bodies. Other raw/unregistered
writers to the same resource violate the declared composition boundary.

Host output is synchronous and may block on native stream serialization/I/O.
Zephyr submission does not wait for native buffer capacity or UART transmission;
formatting/copying, short native critical sections and scheduling still take time.
Neither provider offers a whole-call/WCET bound. No new timeout parameter, Crux
worker or reliability protocol is introduced.

## Providers and static composition

Common `components/logging/src/` owns bounded validation and atomic threshold.
Private `ports/linux/` renders to stderr using suitable native stream facilities;
private `ports/zephyr/` maps severities to the standard Zephyr `LOG_*` API and its
existing UART backend. No `z_log_*` private entry point or maintained Zephyr patch.
Native linkage/headers stay private; native-free consumer guards remain enabled.

Provider selection follows the current component pattern: Host/Zephyr are the
only respective supported selections; empty/unknown/multiple selections fail
configuration. Native backend selection uses existing Zephyr configuration, not a
new registry or runtime API. Initial Zephyr profile:

- LOG enabled, deferred mode, native process thread and UART text backend;
  autostart, polling UART output, no frontend, immediate/minimal/async mode.
- Native maximum level DEBUG and an explicit DEBUG-capable Crux source; native
  runtime filtering disabled so it cannot silently override the Crux threshold.
- All other pinned native logging backends, including native_posix/RTT/file/network,
  disabled. The backends of the [file log](#file-log-amendment) and of the
  [remote syslog output](#remote-syslog-amendment) are Crux's own and allowed. Reject
  additional/unsupported selections at build/configuration time.
- Explicit `zephyr,log-uart` chosen list containing exactly one enabled UART;
  no implicit Console fallback in the initial Crux profile. Reject missing,
  disabled or unsupported bindings.
- Native_sim uses a dedicated UART emulator; EVKB candidate uses LPUART1 at
  115200 8N1, with Serial remaining on its existing LPUART3 binding if enabled.
- Reject an enabled Serial/Console/Shell/management/Bluetooth/other known child
  owner claiming that UART. Reject unsupported electrical modes. No Serial/
  Logging sharing, no new project-wide resource model; arbitrary direct native
  users remain subject to the declared composition rule and review.

On 24 October 2026 the user approved a narrow EVKB composition amendment:
the pinned native UART backend requires `UART_CONSOLE=y`, so Console support is
compiled as its prerequisite. On shared LPUART1, direct Console stdout/input,
Console subsystem helpers, early Console and Shell are disabled; printk is
routed through native logging (`LOG_PRINTK=y`). Build checks enforce this
exception only for the qualified revision-B EVKB LPUART1 profile. Native_sim keeps separate
UARTs and does not gain a shared Console exception. No upstream patch or extra
UART owner is introduced.
This does not rewrite or requalify existing integration probe Console/Shell images. Native_sim
keeps its test harness Console on a different UART with `LOG_PRINTK=n`, so native
logging capture cannot swallow Twister/ztest control output. The actual native configuration must be inspected,
not merely the requested flags. Missing dependencies must fail the enabled
capability's configuration, not quietly disable the component with a warning.

Initial qualification configuration: native log buffer 4096 bytes, native worker
stack 2048 bytes and priority 14, based on existing diagnostic patterns. These
are initial test settings, not permanent platform/production capacity guarantees.
Measure actual linked static resource use; physical stack/timing remains separate.

## Concise proposed TDD implementation plan

After approval, use writing-plans for the executable file/commit checklist,
then implement inline with one separately authored portable consumer. This
outline is part of the present human review; no product code exists yet.

1. Focused Host RED: severity/default/change/OFF filtering, bounded literal text
   including `%`, invalid inputs and exact limits, output representation, mutable
   string lifetime, concurrent record integrity, controlled drop and IO failure.
   Implement common policy and private stderr provider; run affected sanitizer,
   format/static analysis and native-free checks. No Crux queue simulation stack.
2. Zephyr RED using actual UART-emulator capture through the native UART logging
   backend: severity/filter output, delayed writable-string mutation, bounded burst
   with actual native drop reporting, and representative concurrent records.
   Implement only the native port and its private composition.
3. Actual negative configuration/build cases for missing/disabled binding,
   unsupported provider/backend/resource/mode, Serial collision and other enabled
   native owner collisions; retain one successful dedicated-resource control.
   Reuse the existing Python/CMake/Zephyr runner style and intended-diagnostic checks.
4. Small public-only consumer example and independently authored C17/C++17
   runtime-shaped consumer. Application source stays unchanged when native
   composition selects providers. Add actual consumer, source/usage boundary
   checks, native_sim integration and one supported EVKB cross-build.
5. Independently review actual implementation/evidence with Reviewer and
   Challenger; correct material findings and rerun affected cases only. Then
   full applicable Host Debug/ASan-UBSan/Zephyr CI on the final PR HEAD.
6. Draft PR referencing #29, adopted contract, criterion map, actual results,
   native selection/resource observations, unsupported features, reviews and a
   minimum separately approved physical scenario. Keep #29 open and do not merge.

Reuse the merged main/PR #58 software baseline rather than replaying unrelated
full suites during design. Preserve real failures and unresolved process-exit
observations. Cross-build is not physical UART or stack/timing acceptance.

## Design check

A fresh independent builder checked the written proposal and constraints and
returned **nothing important left** to resolve before
planning. This checks design completeness, not implementation correctness or
human API approval. The author additionally made the explicit native_sim/EVKB
printk routing distinction above to preserve test-harness observability.

## Human review and remaining boundaries

The user approved the two-function completed-text contract, global filter,
best-effort success/loss semantics, task-only/context/blocking limits and the
initial dedicated native-UART profile plus TDD outline. Implementation and software
qualification may proceed within that scope. Hardware operation, PR merge and Issue #29 closure remain unauthorised.

## File log amendment

A device in the field has no reader on its UART, so the log from before a reset is lost. The file log
(`crux::log_file`) keeps it in files. The [contract](../logging-contract.md#file-log) says what it does; this section
gives the reasons. The rest of this design still holds for `<crux/logging.h>`, which does not change.

| Choice | Reason | Main alternative rejected | Label and source |
| --- | --- | --- | --- |
| A log backend, registered with `LOG_BACKEND_DEFINE` | It gets every message of the image, with level, source and time, and needs no change in the callers | A copy of each `crux_log_write()` text: it misses Zephyr's own messages | Standard: Zephyr v4.5.0 `doc/services/logging/index.rst`, "Logging backends" |
| Its own backend, not Zephyr's file system backend | Zephyr's (`subsys/logging/backends/log_backend_fs.c`) makes file system calls on the log thread, so slow storage stops the UART too, and one error ends it until a restart | `CONFIG_LOG_BACKEND_FS` | Project-specific workaround, on the standard mechanism above |
| A queue and a thread of its own | Only this thread waits for storage. The queue also keeps messages from before the mount | Writes on the log thread | Project-specific workaround |
| A native Zephyr thread | A log backend is Zephyr code anyway, and Crux Thread is frozen for new code | A Crux Thread | Standard: Zephyr `K_THREAD_DEFINE` |
| Drop what is new when the queue is full, and count it | It is the rule of Logging above, and the messages before a fault often explain it | Overwrite the oldest | Documented but optional: the same choice as Zephyr's `CONFIG_LOG_MODE_OVERFLOW=n` |
| One sync for each write, 30 seconds after the first message, at least 10 seconds apart | It limits flash wear in a flood. The cost is up to 30 seconds of messages at a power cut | A sync for each line, as the event store does | Project-specific workaround |
| Numbered files, whose names never change | No rename that a power cut can interrupt, and a reader keeps a stable name. The event store uses the same code | `log.0`, renamed at each rotation | Project-specific workaround |
| No other line is written after a panic; the File operation that is running is finished | A File call needs threads and locks that a fatal error may have stopped, and a damaged volume is worse than missing lines | A last write from the panic hook | Documented: the same Zephyr page has a backend stop using the scheduler and interrupts at a panic. Writing no other line is project-specific |
| The lines that no file holds yet are also in RAM that a reset keeps, and the next start writes them | The lines just before a crash explain it, and the write every 30 seconds loses them | A sync for each line: it wears the flash. A write from the fatal error handler: see the row above | Standard as a pattern: the Linux kernel keeps its console in such RAM (`CONFIG_PSTORE_CONSOLE`). Zephyr v4.5.0 has the memory (`zephyr,retained-ram`) but no log backend for it, so the ring is project-specific |
| Two copies of the ring's head, written in turn, and a checksum for the head and each line | A reset can come between any two bytes | Zephyr's retention area: it has one checksum over all of its bytes, written after the data, so a reset between the two would lose every line | Project-specific workaround |
| `up=` always, `wall=` when the clock is set | The clock can be unset or change, and the time since the start always sorts the lines of one start | Wall time only | Project-specific workaround |
| `wall=` is a UTC date and time with milliseconds, such as `2026-12-23T23:21:21.234Z` | People read these files, also beside the logs of other devices, and RFC 3339 is the usual format there. A security event line keeps its seconds: it is the same number as `wall_s` in the web API, and 14 bytes more would take its bound of 245 past the 256 bytes of a log text | Seconds since 1970: nobody can read them without a tool. A setting for the format: two formats to read and test | Standard: [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339#section-5.6) section 5.6, also within the limits of [RFC 5424](https://www.rfc-editor.org/rfc/rfc5424#section-6.2.3) section 6.2.3. The line around it is not syslog |
| No `wall=` for a time outside the years 2000 to 2099 | Crux Time converts these years only. A replacement such as 1970 would be a false time | The nearest time that can be shown | Documented but optional: RFC 5424 section 6.2.3 has an empty value for a system without a time. Leaving out the field is project-specific |

The target lives in `components/logging/file/`. The decisions are portable code in `src/`, tested on the Host with a
clock that the test sets. The backend, the locks and the thread are in `ports/zephyr/`.

## Remote syslog amendment

A site with many devices reads their logs in one place. The remote syslog output (`crux::syslog`) sends them there. The
[contract](../logging-contract.md#remote-syslog) says what it does; this section gives the reasons. The backend, the
queue, the native thread and the drop rule are those of the [file log](#file-log-amendment), for the same reasons.

| Choice | Reason | Main alternative rejected | Label and source |
| --- | --- | --- | --- |
| RFC 5424 messages over TLS, each behind its length | Any syslog server reads it, and nobody on the network can read or change it | Zephyr's `log_backend_net`: UDP or TCP in clear text, no TLS, and network calls on the log thread (`subsys/logging/backends/log_backend_net.c`, Zephyr v4.5.0) | Standard: [RFC 5424](https://www.rfc-editor.org/rfc/rfc5424), [RFC 5425](https://www.rfc-editor.org/rfc/rfc5425) section 4.3 |
| No UDP | A log with account names must not cross a network in clear text by a wrong setting | A UDP option that is off | Project-specific |
| The server is checked by a fingerprint, or by an authority with its name | A fingerprint needs no authority and no clock, and an authority lets a site change certificates | Accept any certificate at first and keep it: the first connection can be the attacker's | Standard: RFC 5425 sections 4.2.2 and 5.2. Two fingerprints at a time are project-specific, for a change of certificate |
| Server certificates with an RSA key of at least 2048 bits or an ECDSA key. The output checks the key itself | The standards ask for RSA, and many sites have such certificates. wolfSSL alone accepts RSA from 1024 bits | ECDSA only, as Crux's HTTPS server: a site whose authority issues RSA certificates could not use the output | Standard: [RFC 9662](https://www.rfc-editor.org/rfc/rfc9662) section 4, [RFC 8446](https://www.rfc-editor.org/rfc/rfc8446) section 9.1, and for the size [RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.5 |
| In TLS 1.2 only cipher suites with forward secrecy: ECDHE with AES-GCM, `TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256` first | Without it, a stolen server key opens every recorded connection | `TLS_RSA_WITH_AES_128_CBC_SHA` as a last choice, which RFC 9662 makes mandatory to implement and optional to offer | Standard: RFC 9325 sections 4.1, 4.2 and 4.2.1. It departs from RFC 5425 section 4.2 and RFC 9662 section 4, for old servers |
| No client certificate, and fingerprints with SHA-256 only | A client certificate needs a key and its renewal on every device. SHA-1 is broken | Client certificates and SHA-1 fingerprints, which the standards ask for | Project-specific. It departs from RFC 5425 sections 4.2.1 and 4.2.2 |
| wolfSSL directly on a TCP socket | Zephyr v4.5.0 has no TLS sockets over wolfSSL, and the product images with SSH already hold wolfSSL | Zephyr TLS sockets with wolfSSL's patch: it applies to Zephyr v4.4.2 | Project-specific workaround. wolfSSL's I/O callbacks are documented |
| A new wolfSSL context and session for each connection, and no session cache | A certificate that a fingerprint accepted cannot become an authority for the next connection. No keys of an ended connection stay in memory | One context with resumption: faster, but a resumed session brings no certificate to check | Documented but optional: `wolfSSL_CTX_set_session_cache_mode()`. The reasons are in the [review of wolfSSL](../dependency-review-wolfssl-5.9.6.md#7-the-client-role) |
| The TLS connection is behind three private functions: open, send and close | The rest is tested without a TLS library. The build refuses an image without a connection, so that no log leaves in clear text | Calls of one TLS library in the thread itself | Project-specific |
| The numbers count messages when they enter the queue | A server sees that the device dropped messages; for drops in Zephyr's buffer the gap is an upper bound | Counting at the transport, as RFC 5424 section 7.3.1 describes: a full queue would leave no gap | `sequenceId` is documented but optional. The counting point is project-specific |
| The message whose sending failed is sent again | A copy can be recognised by its number, and a loss cannot be undone | Drop it | Project-specific |
| From 5 seconds up to 5 minutes between attempts, with a random part | A server that restarts is not hit by all its devices at once | A fixed time | Standard practice. The values are project-specific |
| Nothing is sent after a panic | The network needs threads and locks that a fatal error may have stopped | A last message from the panic hook | As for the file log |

The target lives in `components/logging/syslog/`. The format and the decisions are portable code in `src/`, tested on
the Host. The backend and the thread are in `ports/zephyr/`. The TLS connection is there too.

## Product log sources amendment

A line that a product writes with `crux_log_write()` prints under `crux_logging` with its tag in the text, so a reader
cannot tell the parts of a product apart by their source. A product can declare its tags as Zephyr log sources. The
[contract](../logging-contract.md#product-log-sources) says how; this section gives the reasons.

The build departs from the first proposal in two points: the macro takes only the tag, not a name and a tag text, and
Crux's own tags are records of the same section, not a table that is searched first.

| Choice | Reason | Main alternative rejected | Label and source |
| --- | --- | --- | --- |
| One Zephyr log instance for each tag, `app.<tag>` | It is how Crux's own tags already print, and every backend shows the source without a change | The tag in the text only | Standard: `LOG_INSTANCE_REGISTER()`, Zephyr v4.5.0 `include/zephyr/logging/log_instance.h` |
| Records in an iterable section | A tag is declared in one place, in constant memory, with no call at start and no lock | A function that registers tags at run time: it needs memory, a lock and an order at start | Standard: Zephyr v4.5.0 `include/zephyr/sys/iterable_sections.h` |
| Crux's own tags are records of the same section | One lookup, and the linker refuses a product's record with the name of a Crux source | A table that is searched first: a product's declaration of a Crux tag would have no effect, without an error | Project-specific |
| The tag is the name in the macro | A second declaration of a tag is a second definition of one symbol, so the build fails | A name and a separate tag text: the build cannot compare texts across files, so a double tag shows only at start | Project-specific, as `CRUX_CLI_MODULE()` |
| The prefix `app` | It keeps a product's sources apart from `crux.` and from Zephyr's modules | A prefix that the product chooses: another name to keep unique | Project-specific |
