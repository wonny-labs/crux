# Logging design

For contributors who change Logging: why `crux::logging` and its outputs are built as they are.
The [Logging contract](../logging-contract.md) holds what they do.

## Completed-text interface

1. Expose Zephyr `LOG_*` plus a Linux compatibility header: reuses its features,
   but puts native macros/configuration in portable application sources and fails
   the required independently consumable native-free contract. Rejected.
2. Small Crux completed-text interface with native providers: common validation
   and level filtering, native Linux output and actual Zephyr logging backend.
   Narrow format/lifetime semantics and no second formatting engine. **Selected.**
3. Crux printf-style submission: convenient, but introduces format/variadic and
   truncation/error portability into this first capability. Deferred; applications
   can use suitable ISO C formatting and check their own formatting results.

## Scope

Logging adds no second logging framework, Crux queue or worker, backend registry, instances,
dynamic backend switching, file or network persistence, panic or fatal logging, hexdump, public
flush or drain, per-module filter registry or timestamps.
The [file log](#file-log) lifts this for one output: persistence in files, with its own queue,
thread, times and sync.
The [remote syslog output](#remote-syslog) lifts it for a second output, to a server over the network.
The native logging worker and buffer remain owned by Zephyr.
Logging depends on none of `crux::serial`, `crux::thread`, `crux::sync` or `crux::queue`.

A `CRUX_OK` that does not mean delivery is intentional: Zephyr's standard `LOG_*` macros return no
per-record admission result, so native capacity loss can follow an accepted submission.

## File log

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

The target lives in `components/logging/file/`. The decisions are portable code in `src/`, tested on Linux with a
clock that the test sets. The backend, the locks and the thread are in `ports/zephyr/`.

## Remote syslog

A site with many devices reads their logs in one place. The remote syslog output (`crux::syslog`) sends them there. The
[contract](../logging-contract.md#remote-syslog) says what it does; this section gives the reasons. The backend, the
queue, the native thread and the drop rule are those of the [file log](#file-log), for the same reasons.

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
Linux. The backend and the thread are in `ports/zephyr/`. The TLS connection is there too.

## Product log sources

A line that a product writes with `crux_log_write()` prints under `app.other` with its tag in the text, so a reader
cannot tell the parts of a product apart by their source. A product can declare its tags as Zephyr log sources. The
[contract](../logging-contract.md#product-log-sources) says how; this section gives the reasons.

| Choice | Reason | Main alternative rejected | Label and source |
| --- | --- | --- | --- |
| One Zephyr log instance for each tag, `app.<tag>` | It is how Crux's own tags already print, and every backend shows the source without a change | The tag in the text only | Standard: `LOG_INSTANCE_REGISTER()`, Zephyr v4.5.0 `include/zephyr/logging/log_instance.h` |
| Records in an iterable section | A tag is declared in one place, in constant memory, with no call at start and no lock | A function that registers tags at run time: it needs memory, a lock and an order at start | Standard: Zephyr v4.5.0 `include/zephyr/sys/iterable_sections.h` |
| Crux's own tags are records of the same section | One lookup, and the linker refuses a product's record with the name of a Crux source | A table that is searched first: a product's declaration of a Crux tag would have no effect, without an error | Project-specific |
| The tag is the name in the macro | A second declaration of a tag is a second definition of one symbol, so the build fails | A name and a separate tag text: the build cannot compare texts across files, so a double tag shows only at start | Project-specific, as `CRUX_CLI_MODULE()` |
| The prefix `app` | It keeps a product's sources apart from `crux.` and from Zephyr's modules | A prefix that the product chooses: another name to keep unique | Project-specific |
| A tag without a declaration prints as `app.other: <tag>: text` | The line still prints, and the reader sees that it comes from the application and from which part. Every output reads the name of a source from a constant table of the build, so a tag that is known only at run time cannot be a name there | `app.<tag>` for it too: it needs a custom formatter in every output, or records that are added to Zephyr's section at run time, which Zephyr does not support. The name `app`: it clashes with the common `LOG_MODULE_REGISTER(app)` | Standard: an instance with `LOG_LEVEL_SET()`, Zephyr v4.5.0 "Logging in a module instance"; the names come from `log_source_name_get()` in `subsys/logging/log_mgmt.c`. The name `other` is project-specific |
