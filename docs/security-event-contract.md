# Security event contract

Reader: a developer who emits, reads or composes security events.
Purpose: the reference for `components/security_event`: its interface, identifiers, loss behaviour and limits.

In short:

- Events go into a RAM ring and drain to Logging on a low-priority thread. Emitting never waits on storage or the log.
- An optional [file store](#file-store) also appends each line to a few files of bounded total size, so lines that reached
  it survive a reset. Without it a reset loses the ring. Nothing is tamper-evident.
- The API is Experimental. It runs on the Host and on `native_sim`. Physical verification: no published board record; see the [template board run](component-readiness.md#template-board-run).

Why it is shaped so is in [the accepted proposal](plans/security-events-contract-proposal.md), with decisions E1 to E6 accepted in the [gate record](https://github.com/wonny-labs/crux/pull/209).
Delivery evidence is in the [validation record](security-event-validation.md).

Owner: `components/security_event`. Public header `<crux/security_event.h>`, usage target `crux::security_event`.
Provider of the Access event port: object target `crux_security_event_access_port`. Depends on the
[Access](access-contract.md), [Logging](logging-contract.md), Sync, Thread and Time contracts.

## What exists

| Item | State |
| --- | --- |
| Public contract, identifier table, portable core (ring, admission, sequence numbers, read, counters) | Built |
| Drain to Logging on a low-priority thread | Built |
| Drain sink, and the [file store](#file-store) on it | Built, Experimental. Host tests on the in-memory File fake, the `secrets` suite among them. The suite on LittleFS over a RAM disk has passed on `native_sim`, on both simulator widths. No board evidence. |
| Recording fake of the public contract | `tests/security_event/fake`, for consumers' Host tests |
| Providers of other components' event ports | Access (`crux_security_event_access_port`), credential store (`crux_credential_security_events`, in the store's component, because this component names no storage type), [command line and file service](#from-the-command-line-and-file-service-ports) (`crux_cli_security_events`, `crux_file_service_security_events`), [SSH adapter](#from-the-ssh-adapter-port), [web session](#from-the-web-session-port), [network settings](network-settings-service.md#security-events) (`crux_network_settings_security_events`), [reboot](reboot-service.md#security-events) (`crux_reboot_security_events`), [update agent](#from-the-update-agent-port) (`crux_update_agent_security_events`, `crux_update_agent_boot_protection_events`) and TLS certificate. The credential store's port is `crux_credential_port_event`. |
| Services that emit | Credential store, configuration service, network settings service, reboot service, file service, command line, TLS certificate, web session, the SSH access adapter, the update agent and its commands, and in a framework image the framework: its own `device.factory_reset` (a factory reset was requested), `device.safe_mode` (a boot entered safe mode), `device.time_step` (time synchronisation set the wall time), with the [reset record](framework/design/framework-spec.md#57-reset-record) `device.reset_reported` (how the last factory reset ended, told at the next start), and with [log files](framework/capabilities.md#log-files) `log.setting_changed` and `log.files_cleared`, and update records at a start and in the [health check of a new image](#from-the-update-agent-port). When the storage and Access start of the framework does not finish, no `device.safe_mode` event is emitted and only the serial log reports the safe mode ([framework specification](framework/design/framework-spec.md#55-device-preparation-d11)) |
| No emitter | `web.tls_failed`. An SSH refusal before a first callback is **reserved**: no identifier and no event. |
| Update agent and web session emitters | Tested on the Host. In a framework image with `CONFIG_CRUX_FRAMEWORK_UPDATE` the update agent provider is linked, and the scenario `tests/framework/update` sees `update.outcome`, `update.acknowledged` and `update.confirmed` on `native_sim`. |
| SSH records | Compiled into images that set `CONFIG_CRUX_SSH`. `ssh.auth_limit` was seen in the [template board run](component-readiness.md#template-board-run); no running image has shown `ssh.host_key_missing`. |
| `GET /api/v1/events` | `components/web/management/web_management_events.c`, listed in `CRUX_WEB_MANAGEMENT_EVENTS_ROUTES` and composed into the Mbed management image. Host tests only (`tests/web/events`). The `native_sim` services image does not serve it. [Rules below](#read-over-https). |
| Status items from the counts | `crux_mgmt_status_security_events`, in [the status service](status-configuration-services.md) |
| Zephyr composition | `native_sim` [for tests](native-management-composition.md) and the [services image](native-management-services.md), which show the drain's counts and nothing on a wire. The Mbed management image and the RT1060 bench image compile and link it; the bench image refuses to start. Neither has run. The SSH image of the [template board run](component-readiness.md#template-board-run) ran with security events. |

The reboot service also reads `crux_security_event_get_stats` to see whether recorded events still wait for Logging.

## Structure

```mermaid
flowchart LR
    subgraph callers[Thread context callers]
        access[crux_access core]
        services[File, config, CLI, credential and web services]
        project[Project code]
        readers[Web and CLI adapters]
        status[Status service]
    end
    port[crux_security_event_access_port<br/>object target]
    subgraph component[components/security_event]
        emit[crux_security_event_emit]
        ring[(RAM ring<br/>32 records, about 3.8 KB)]
        read[crux_security_event_read]
        stats[crux_security_event_get_stats]
        drain[Drain thread<br/>low priority]
    end
    logging[crux_log_write]
    time[crux_realtime_get_snapshot<br/>Time authority lock]
    mono[crux_monotonic_now]
    check[crux_access_check]

    access -- crux_access_port_event --> port
    port --> emit
    services --> emit
    project --> emit
    emit -- samples --> mono
    emit -- ring lock, 10 ms at most --> ring
    drain -- ring lock, one copy --> ring
    drain --> time
    drain --> logging
    readers --> read
    read -- before the ring lock --> check
    read -- ring lock, one copy --> ring
    read -- outside the ring lock --> time
    status --> stats
    check -. denial .-> port
```

A final link goes through the provider in both directions: Access calls the port, and the read path calls
`crux_access_check`. `crux_access` does not link this component, so the targets have no cycle. A composition links the
provider as objects, which resolves the link:

```cmake
target_link_libraries(image PRIVATE crux::security_event crux_security_event_access_port)
```

An image that uses `crux::security_event` without a provider does not link, on `crux_access_port_event`. The boundary
script tests both.

A composition starts in this order, from one thread:

1. `crux_security_event_init`, before anything that emits. A failure is a management start failure.
2. `crux_realtime_init`, and `crux_access_init` and the other services. Their events wait in the ring.
3. `crux_security_event_start`. A failure is a management start failure, and the ring still fills and can be read.
4. Keep the Logging threshold at `CRUX_LOG_INFO` or more verbose (decision E6).

The component takes one mutex, one semaphore and one thread from the Sync and Thread pools.

## Public contract

Names and fields follow the proposal. `<crux/security_event.h>` is authoritative. These are the functions, and the ones
later issues build on.

```c
crux_status_t crux_security_event_init(const crux_security_event_project_id_t *project_ids, size_t count);
void crux_security_event_emit(const crux_security_event_t *event);
crux_status_t crux_security_event_start(void);
crux_status_t crux_security_event_get_stats(crux_security_event_stats_t *out);
crux_security_event_read_result_t crux_security_event_read(crux_access_session_t session, uint32_t *cursor,
                                                           crux_security_event_record_t *out);
const char *crux_security_event_name(crux_security_event_id_t id);
crux_status_t crux_security_event_set_sink(const crux_security_event_sink_t *sink); /* Experimental */
```

| Function | Context | Waits | Fails |
| --- | --- | --- | --- |
| `crux_security_event_init` | Thread, once, before anything emits | Sync creation | `INVALID_ARGUMENT` for a bad table, `INVALID_STATE` if repeated, or a Sync error. Can be retried. |
| `crux_security_event_emit` | Thread. An ISR call is refused and counted. | Ring lock, 10 ms by default, and Sync's bookkeeping. Never storage or the log. | Returns nothing. Refusals are counted. |
| `crux_security_event_start` | Thread | Thread creation | `NOT_READY`, `INVALID_STATE`, or a Thread error. Can be retried. |
| `crux_security_event_get_stats` | Any thread, before init too | None: atomic loads | `INVALID_ARGUMENT` for NULL |
| `crux_security_event_read` | Thread | The state lock, through `crux_access_check`. Ring lock, 10 ms by default. The Time authority lock. | See the header |
| `crux_security_event_name` | Any thread | None | Returns `event.unknown` for an unknown value |
| `crux_security_event_set_sink` | Thread, before `crux_security_event_start` | None | `INVALID_ARGUMENT` for NULL or no `write`, `INVALID_STATE` after the start |

For a consumer that only emits, such as the status service or the command line:

| Need | Use |
| --- | --- |
| Counts for `security.events_*` | `crux_security_event_get_stats`. Field names are `emitted`, `dropped`, `delivered`, `log_errors`, `invalid_fields`, `high_water` and `sink_errors`. |
| Record a CLI or config event | `crux_security_event_emit` with `CRUX_SECURITY_EVENT_ID_CLI_LINE_REJECTED`, `_CLI_CONSOLE_ERROR`, `_CONFIG_UPDATED`, `_CONFIG_REJECTED`, `_CONFIG_SAVED` or `_CONFIG_SAVE_FAILED` |
| Its origin | `crux_access_session_origin`, which gives the channel and source in the form the record takes |
| A test without the core | Link `crux_security_event_fake`, include `security_event_fake.h`, and use `security_event_fake_count_of` and `security_event_fake_last`, or set counts with `security_event_fake_stats_set` |

## Emit, drain and read

```mermaid
sequenceDiagram
    participant C as Caller
    participant T as Monotonic clock
    participant R as Ring (lock)
    participant D as Drain thread
    participant W as Time authority
    participant L as Logging

    C->>T: crux_monotonic_now, outside the lock
    C->>C: validate and copy fields
    C->>R: lock, 10 ms at most
    Note over C,R: A timeout counts as dropped, with no number
    R-->>C: number taken, admitted or dropped
    C->>R: unlock
    C->>D: give the signal, if admitted
    D->>R: lock, copy the oldest pending, unlock
    D->>W: snapshot, with no ring lock held
    D->>L: crux_log_write, with no lock held
    Note over D,L: A 100 ms pause after every 4 lines, across wakes
```

Each record in the ring has one of these states. A new record may overwrite only a retained one.

```mermaid
stateDiagram-v2
    [*] --> Pending: admitted
    [*] --> Lost: refused, takes a number
    [*] --> Unnumbered: lock timeout, ISR, NULL, before init, in dropped
    Pending --> Retained: drain handles it
    Retained --> [*]: overwritten
    Lost --> Reported: event.lost line
    Unnumbered --> Reported: event.lost line, in count only
```

### Admission

| Pending records | Routine | Change |
| --- | --- | --- |
| Below 24 | Admitted | Admitted |
| 24 to 31, the reserve | Dropped, with a number | Admitted |
| 32, full | Dropped, with a number | Dropped, with a number |

The class comes from the identifier table. `CRUX_SECURITY_EVENT_RING` and `CRUX_SECURITY_EVENT_RESERVE` are CMake settings, and a
reserve that leaves routine events no room fails to compile. Host suites run with 32 and 8, and again with 8 and 2.

### Log line

```text
evt=access.login_failed seq=184 up=93211 wall=1793750400 clock=rtc chan=ssh src=192.0.2.7 res=denied
evt=access.permission_denied seq=185 up=94002 wall=1793750401 clock=rtc chan=web src=192.0.2.7 user=alice subj=config.save res=denied
evt=event.lost seq=186 up=94100 clock=none first=120 count=64 res=failed
```

Tag `crux.security`. Level `INFO` for a result of `OK`, otherwise `WARN`. Fields are in this order, and an empty field is
omitted. The longest line a test produces is 230 bytes, with a `/64` source of 24 characters. The contract's bound of 245
allows a source of 39. The limit is `CRUX_LOG_TEXT_MAX`, 256. An IPv6 source prints as `2001:db8:0:ab01::/64`. A line is
built without `printf`, so there is no format string, and the drain's stack holds one line of 257 bytes.

### Loss

| Point | Counted by | Visible as |
| --- | --- | --- |
| Ring refused it | `dropped` | `event.lost` with `first` and `count`, a gap in `seq` |
| Lock wait expired, ISR, NULL, before init | `dropped` | `event.lost` in `count`, no gap |
| `crux_log_write` returned an error | `log_errors` | The record stays readable. No retry. |
| Native log queue dropped it after `OK` | Not by Crux | A gap in `seq`, and the native report. Not tested here. |
| Filtered by the Logging threshold | Not by Crux | Missing from the log, still readable, `delivered` overstates. Tested, decision E6. |
| Store write failed | `sink_errors` | Missing from the files, still in the log. The next line tries again. |
| Reset or power loss | Not counted | The sequence restarts. With the store, lines already in the files stay. |
| UART or later transport | Not by Crux | A gap in `seq` |
| No session on a console that [shares its UART with Logging](cli-contract.md#console-and-logging-on-one-uart) | Not counted | A gap in `seq` on that UART. Every other output has the line. |

A gap does not always mean a lost event. Each `event.lost` line takes a number and is not a ring record, so a reader of the ring
sees a gap at that number too, and a reader of the log sees that line instead.

### Pacing

The drain counts lines across wakes, and sleeps `CRUX_SECURITY_EVENT_DRAIN_PAUSE_MS` each time the count reaches
`CRUX_SECURITY_EVENT_DRAIN_BURST`. A timed wake with nothing signalled restarts the count, because the log buffer has had a whole
wait to empty. So a wake never writes more than the burst has left, whether the records arrive together or in small batches. The
burst also holds at most one `event.lost` line. A pause after a failed wait only stops the drain spinning, and the burst goes on.

### Read over HTTPS

`GET /api/v1/events?cursor=N` reads the retained records from sequence `N` on, oldest first, on the web server thread.
`next` is the first sequence that the page did not return. The schema is `SecurityEventPage` in `web/api/openapi.yaml`.

| Rule | Value | Why |
| --- | --- | --- |
| Access class | `events.read`, enforced by the web core before the handler, which records the denial; `crux_security_event_read` checks it again | Same as every permission route; nothing is added to `reviewed-routes.txt` |
| Cursor | None, or `cursor=` and 1 to 10 digits up to 4294967295. Anything else is `400` `bad_request`. | The read function's own cursor rules apply: 0, or a cursor ahead of the numbering, starts at the oldest record |
| Page | As many whole records as fit, after the opening `{"events":[`, in 4,056 bytes: the core's 4,096-byte response (`CRUX_WEB_RESPONSE_MAX`) less 40 bytes kept for the end of the page (`],"next":...,"more":...}`). `next` is the cursor for the next call: the record that did not fit, or the last record returned plus one. An empty page keeps the cursor. `more` is true when a record did not fit. | The core answers one buffer; the client pages with `next` |
| 64-bit values | `uptime_ms` and `wall_s` are decimal strings | A JSON number loses precision above 2^53 in a browser, as for `StatusItemU64` |
| Source | The log line's text: an IPv4 address, or an IPv6 `/64` prefix | One form for both outputs |
| Errors | An ended session `401`; a denial `403`; the ring not started or its lock not taken in 10 ms `503` `not_ready` with `Retry-After`. Any error drops the page. | A partial page could hide a record behind a later cursor |
| Static RAM | About 4.5 KiB: the response and one record | Server thread only; emitters never wait for a reader |

## File store

Experimental. The drain hands each line to an optional sink after `crux_log_write`, whatever that returned. The store is
that sink over Crux File: it appends the line to a file in a root that the composition binds. Crux supplies the mechanism;
the composition chooses the root, its volume and the sizes.

```c
#include <crux/security_event_store.h>  /* usage target crux::security_event_store, or CONFIG_CRUX_SECURITY_EVENT_STORE */
crux_status_t crux_security_event_store_attach(crux_file_root_t root);
```

A composition binds the root, calls `crux_security_event_store_attach` after `crux_security_event_init` and before
`crux_security_event_start`, and starts. Attach makes no File call, so a root that is not bound yet is not an error: the
first line fails, is counted, and the next one tries again.

| Item | Value | Why |
| --- | --- | --- |
| Zephyr options | `CONFIG_CRUX_SECURITY_EVENT_STORE` (off), `CONFIG_CRUX_SECURITY_EVENT_STORE_FILE_BYTES` (16384, 1024 to 1048576), `CONFIG_CRUX_SECURITY_EVENT_STORE_FILES` (4, 2 to 32) | Off leaves an image unchanged. The Host build takes the same names as CMake cache values. |
| Default size | 4 files of 16 KiB, at most 64 KiB | Each file holds 63 lines of the longest kind (256 bytes and a line feed), so the store holds at most 252, and 190 just after a rotation. Of lines of 100 bytes it holds about 640, and about 480 just after a rotation; small next to a volume of megabytes. Not measured against a product's event rate. |
| Files | `events-NNNNNNNNNN.log`, 10 decimal digits, from 1. The highest number is the current file. Any other name in the root is left alone. | Numbered files and no rename, as Zephyr's file-system log backend (`subsys/logging/backends/Kconfig.fs`, v4.5.0) |
| Rotation | A line that would take the current file past the size starts the next number. The store first removes the file that falls out of the window of `FILES`, then creates the new one. | So a cut between the two leaves one file fewer, never one more |
| Bound | At most `FILES` files of at most `FILE_BYTES` each. A file that holds one line only can be smaller. When an image lowers `FILES`, each open removes up to 32 store files outside the window, and keeps a line only when none is left; a line that finds more fails as for a File error. When an image lowers `FILE_BYTES`, files already in the window keep their size until rotation removes them, so the size and total bounds hold only once those files are gone. | `FILES` × `FILE_BYTES` in all. 32 covers any lowering, since `FILES` is at most 32, and bounds the time of one open. |
| Write | One write of the line and its line feed, then a sync, for each line. The file is open only during a drain pass, and closed at its end and when the drain stops. | A line is on the volume when the next one is formed. A reader of the root waits only for the pass. |
| Context | The drain thread only. An emitter never waits on, or fails because of, the store. | The ring is the only thing between them |
| Failure | Root not bound, volume full, a full File handle or listing pool, or any File error: the line is lost from the files, `sink_errors` rises, the log line is still written, and the store closes its handle. The next line opens again, so a newest file that can never be read stops storage until it is removed; only `sink_errors` shows it. A reader that holds a store file open causes the same failure for every line until it closes: see [Readers](#readers-of-the-files). | No retry queue: the ring already bounds memory. Why the store does not step past a reader: see [Readers](#readers-of-the-files). |
| Root limit | A File root limit, if the composition sets one, of at least `FILES` × `FILE_BYTES`, each file rounded up to the root's allocation unit, plus what other files of the root use | Below that, a rotation cannot create the next file, and each line fails as for a full volume. After an image lowers `FILE_BYTES`, the limit must also hold the larger files that are still in the window. Otherwise lines fail as for a full volume until the composition removes those files. |
| File pools | During a drain pass the store holds one File handle. Before it opens the current file it holds one listing, and closes it first. Both come from the image's shared pools (`CONFIG_CRUX_FILE_POOL_SIZE`, `CONFIG_CRUX_FILE_DIR_POOL_SIZE`). | Size the pools, and the file system's own limit of open files, for one more user. A full pool loses that line, and the store can take the last handle from another user for the length of a pass. |
| Drain time | The write and sync of each line, and the open, listing and close of each pass, run on the drain thread between two progress reports of `CRUX_SERVICE_THREAD_SECURITY_EVENT_DRAIN` | A supervisor's period for the drain must cover its wait (`CRUX_SECURITY_EVENT_DRAIN_WAIT_MS`) plus a burst of lines with the store's time on the target volume, which is not measured |

**Framing rule.** A line is an event only if it ends with a line feed and does not start with `#`. When the store opens
the current file and its last byte is not a line feed, it writes `#` over the first byte of that last line, syncs, and
then ends it with a line feed. The partial line is then a comment, and the next event starts on a line of its own. If
the file has no room for the line feed, the store writes only the `#`, and the next event starts the next file, so
closing the line never takes the file past `FILE_BYTES`.

Every line that the store writes starts with `evt=`, so a reader that also requires that prefix takes the same lines.

### Readers of the files

A reader opens a file through the File service, reads it, and skips lines that start with `#` or have no line feed.
`crux_security_event_read` reads the RAM ring only. While a drain pass writes, Crux File refuses other handles on the
current file with `INVALID_STATE`; the reader tries again.

**A reader can stop storage.** Crux File refuses a writer on a name that a reader holds open, and refuses to remove an
open name (`components/file/src/file.c`, `crux_file_open_at` and `crux_file_remove_at`). So:

- A reader that holds the current file open makes the store's next open fail.
- A reader that holds the oldest file open when a rotation is due makes the removal fail, and the store does not create
  the next file, so that the bound holds.
- A reader that holds a stale file open after `FILES` was lowered makes the removal of that file fail, so every line that
  needs it removed fails until the reader closes it.

In each case, every line that needs the held file, or needs a rotation, fails until the reader closes the file: the line
is missing from the files, `sink_errors` rises, and the log line is still written. The next line after the close is
stored. The store does not work around the reader. Creating the next file while the oldest cannot be removed would break
the bound. Stepping past a held current file would keep the bound, but a reader that holds each new file in turn could
then make the store remove older events early. The File service sets no time limit on a transfer. Over SFTP it ends with
the session, but a client that stays active, or connects again, can hold a file for most of the time.

A composition limits this as follows:

- Give the read permission of the area that exposes the root only to the roles that may suppress storage, as they may
  read the events, for example the role that also holds `events.read`. Give no write permission on that area.
- Read a file in one pass: open, copy, close. Prefer files other than the newest: the store writes only the newest.
- Watch `sink_errors`: a rise while the volume has room shows a reader or another File error.

The store tests `SecurityEventStore.path` show the first two cases, the counts, the log line and the resumption. The third has no test.

### Power cuts and tampering

What a power cut can lose:

- Lines still in the ring, as before.
- The line being written: it is torn, and closed as a comment when the store opens again.
- On a file system without atomic metadata, such as FAT, the file being created or removed at the cut. LittleFS commits
  at each sync. The Host tests use an in-memory fake that cuts after every step. The `native_sim` suite on LittleFS
  cuts no power. No real power cut has been made.

The store is not tamper-proof. Anyone who can write the root or its volume can change or remove lines, and the store
shares the volume's free space with the root's other users. Each line takes the next sequence number, so a reader sees a
gap, but not a change within a line.

## Identifiers

Values are stable. A later change adds values and never reuses one. Projects use 0x8000 and above, declared to
`crux_security_event_init`. `Class` is `R` for routine and `C` for change.

| Value | Name | Class | Emitter |
| --- | --- | --- | --- |
| 0x0100 | `access.login_ok` | C | Access |
| 0x0101 | `access.login_failed` | R | Access |
| 0x0102 | `access.key_failed` | R | Access |
| 0x0103 | `access.delayed` | R | Access |
| 0x0104 | `access.login_busy` | R | Access |
| 0x0105 | `access.login_no_session` | R | Access |
| 0x0106 | `access.login_refused` | R | Access |
| 0x0107 | `access.not_ready` | R | Access |
| 0x0108 | `access.permission_denied` | R | Access |
| 0x0109 | `access.session_invalid` | R | Access |
| 0x010A | `access.logout` | R | Access |
| 0x010B | `access.session_expired` | R | Access |
| 0x010C | `access.provisioned` | C | Access |
| 0x010D | `access.provision_refused` | R | Access |
| 0x0110 | `access.account_created` | C | Access |
| 0x0111 | `access.account_removed` | C | Access |
| 0x0112 | `access.account_disabled` | C | Access |
| 0x0113 | `access.account_enabled` | C | Access |
| 0x0114 | `access.role_changed` | C | Access |
| 0x0115 | `access.password_reset` | C | Access |
| 0x0116 | `access.password_changed` | C | Access |
| 0x0117 | `access.key_added` | C | Access |
| 0x0118 | `access.key_removed` | C | Access |
| 0x0119 | `access.change_failed` | C | Access |
| 0x011A | `access.change_rejected` | R | Access |
| 0x0200 | `credential.state` | C | Credential store |
| 0x0201 | `credential.slot_invalid` | C | Credential store |
| 0x0202 | `credential.save_failed` | C | Credential store |
| 0x0203 | `credential.key_generated` | C | Credential store |
| 0x0204 | `credential.key_replaced` | C | Credential store |
| 0x0205 | `credential.erased` | C | Credential store |
| 0x0300 | `file.created` | C | File service |
| 0x0301 | `file.removed` | C | File service |
| 0x0302 | `file.renamed` | C | File service |
| 0x0303 | `file.partial_removed` | C | File service |
| 0x0304 | `file.recovery_needed` | C | File service |
| 0x0305 | `file.name_rejected` | R | File service |
| 0x0306 | `file.commit_failed` | C | File service |
| 0x0307 | `file.storage_failed` | R | File service |
| 0x0400 | `config.updated` | C | Configuration service |
| 0x0401 | `config.rejected` | R | Configuration service |
| 0x0402 | `config.saved` | C | Configuration service |
| 0x0403 | `config.save_failed` | C | Configuration service |
| 0x0500 | `cli.line_rejected` | R | CLI |
| 0x0501 | `cli.console_error` | R | CLI |
| 0x0600 | `web.tls_failed` | R | HTTPS web management |
| 0x0601 | `web.csrf_rejected` | R | Web session module: a request with a session refused for its CSRF token |
| 0x0602 | `web.certificate_replaced` | C | HTTPS web management, the [TLS certificate](tls-certificate.md) |
| 0x0603 | `web.certificate_rejected` | R | The [TLS certificate](tls-certificate.md) |
| 0x0604 | `web.certificate_unusable` | C | The [TLS certificate](tls-certificate.md): the stored certificate refused at start, so nothing is served |
| 0x0605 | `web.origin_rejected` | R | Web session module: a request with a session, or a login, refused for its `Origin`. |
| 0x0700 | `ssh.auth_limit` | R | SSH access adapter: a connection ended at `max_auth_attempts` |
| 0x0701 | `ssh.host_key_missing` | C | SSH access adapter: the credential store could not supply the host key |
| 0x0800 | `network.changed` | C | Network settings service |
| 0x0801 | `network.save_failed` | C | Network settings service |
| 0x0802 | `network.saved_ignored` | C | Network settings service. The three have no subject, or `port2` for a [second interface](network-settings-service.md#second-interface) |
| 0x0900 | `system.reboot_requested` | C | Reboot service: an accepted request, including one made while another was pending |
| 0x0901 | `system.reboot_refused` | R | Reboot service: the policy refused, at the request or at the check before the reset |
| 0x0902 | `system.reboot_failed` | C | Reboot service: the restart did not happen, because the reset returned, because a save stayed in flight for the whole wait, or because the sleep port could not sleep |
| 0x0A00 | `update.counter_corrupt` | C | Update agent, with its security counter check built in: the stored minimum failed its integrity check. Result `FAILED`, subject `recovered` (fell back to the verified running image's counter) or `refused` (no verified running counter, so the update was refused). [Below](#from-the-update-agent-port) |
| 0x0A01 | `update.requested` | C | An image passed every check, was staged, and its test boot was requested. [Below](#from-the-update-commands) |
| 0x0A02 | `update.refused` | R | An update was refused before anything was written, a file that could not be opened included; or a confirm, acknowledge or cancel was refused |
| 0x0A03 | `update.failed` | C | An update failed after its checks, a confirmation could not be written, an acknowledge could not clear the attempt record, a new image was not healthy at its trial deadline, or the image to return to did not verify. [Below](#from-the-update-agent-port) |
| 0x0A04 | `update.cancelled` | C | A cancel of a running update was accepted |
| 0x0A05 | `update.confirmed` | C | The running image was confirmed, by a command or, with no user, by the health check of a framework image |
| 0x0A07 | `update.outcome` | C | At a start, an update is on trial or did not stay. [Below](#from-the-update-agent-port) |
| 0x0A08 | `update.acknowledged` | C | The outcome of an update was cleared |
| 0x0A09 | `update.recovery_request` | C | An operator asked for the bootloader's serial recovery at the next restart |
| 0x0A0A | `update.counter_io_error` | C | Update agent, with its security counter check built in: a copy of the stored minimum could not be read. Result `FAILED`, no subject. [Below](#from-the-update-agent-port) |
| 0x0A0B | `update.boot_protection` | C | Update agent, with its [boot protection report](update-agent-contract.md#boot-protection-report) built in: at a start, the boot partitions are not all protected against writes, or the state could not be read. Result `FAILED`, subject `off` or `unreadable`. [Below](#from-the-update-agent-port) |
| 0x0F00 | `event.unknown` | R | This component |
| 0x0F01 | `event.lost` | R | This component, a line only |

### From the Access port

The provider adds no meaning. A user is what Access named, and an empty field stays empty.

| Port event | Identifier | `user` | `subject` |
| --- | --- | --- | --- |
| `LOGIN_SUCCESS`, `LOGIN_FAILURE`, `KEY_FAILURE`, `LOGIN_REFUSED`, `PROVISIONED` | Its own | `account` | |
| `DELAY_APPLIED`, `LOGIN_BUSY`, `LOGIN_NO_SESSION`, `NOT_READY`, `SESSION_INVALID`, `PROVISION_REFUSED` | Its own | | |
| `PERMISSION_DENIED` | `access.permission_denied` | `actor` | `permission` |
| `LOGOUT`, `SESSION_EXPIRED`, `ACCOUNT_PASSWORD_CHANGED` | Its own | `actor` | |
| `ACCOUNT_CREATED`, `_REMOVED`, `_DISABLED`, `_ENABLED`, `_ROLE_CHANGED`, `_PASSWORD_RESET`, `_KEY_ADDED`, `_KEY_REMOVED` | Its own | `actor` | `account` |
| `CHANGE_FAILED`, `CHANGE_REJECTED` | Its own | `actor` | `account`, if Access named one |

| `crux_access_result_t` | Event result |
| --- | --- |
| `OK` | `OK` |
| `DENIED`, `SESSION_INVALID`, `LAST_ADMINISTRATOR` | `DENIED` |
| `RETRY_LATER` | `DELAYED` |
| `BUSY` | `BUSY` |
| `NO_RESOURCES` | `LIMIT` |
| `INVALID_ARGUMENT`, `NOT_FOUND`, `ALREADY_EXISTS`, `PASSWORD_REJECTED` | `INVALID` |
| `NOT_READY`, `STORE` | `FAILED` |

### From the command line and file service ports

Each provider adds no meaning, as for Access. Neither records client input: the command line's port carries no
line, and the file service's provider leaves out the file names that its port passes.

| Port event | Identifier | Result | `user` | `channel`, `source` | `subject` |
| --- | --- | --- | --- | --- | --- |
| CLI `LINE_REJECTED` | `cli.line_rejected` | From the outcome: `INVALID`, `LIMIT`, `DENIED` | The session's user, or none before login | The CLI's channel, 1 or 3. No source. | None |
| CLI `CONSOLE_ERROR` | `cli.console_error` | From the outcome, `FAILED` | The same | The same | None |
| File `CREATED`, `REMOVED`, `RENAMED`, `PARTIAL_REMOVED` | Its own | `OK` | The session's user, or none | The session's origin, or none | The area |
| File `RECOVERY_NEEDED`, `COMMIT_FAILED` | Its own | `FAILED` | The same | The same | The area |
| File `NAME_REJECTED` | `file.name_rejected` | `INVALID` | The same | The same | The area |
| File `STORAGE_FAILED` | `file.storage_failed` | `LIMIT` for a full medium, otherwise `FAILED` | The same | The same | The area |

### From the SSH adapter port

The owner decided the two identifiers and the reserved case ([Issue #317](https://github.com/wonny-labs/crux/issues/317)).
The provider is `components/ssh/access/crux_ssh_security_events.c`, a thin translation as for the ports above. It records no
user, because the adapter knows only what a client claimed, and no subject.

| Port event | Identifier | Result | `user` | `channel`, `source` | `subject` | When |
| --- | --- | --- | --- | --- | --- | --- |
| `AUTH_LIMIT` | `ssh.auth_limit` | `LIMIT` | None | 3, and the peer as Access keys it: an IPv4 address or an IPv6 /64. No source if the address cannot be read. | None | Once, when a connection ends because it used `max_auth_attempts`, after the attempt that reached the limit. Not for a client that leaves, a login, the login timer or a stop. |
| `HOST_KEY_MISSING` | `ssh.host_key_missing` | `FAILED` | None | 3, no source | None | `crux_ssh_host_key_load()` returned `CRUX_ERR_NOT_READY`: the store is not ready, or could not generate, save or parse the key. Not for a bad argument. |

`ssh.host_key_missing` is a class-C record, so it is admitted when the ring is nearly full, and the adapter does not limit it:
every failed call of `crux_ssh_host_key_load()` records one. The compositions in this repository call it once at start and give up
when it fails (`crux_native_management_ssh_start()`, `crux_mgmt_rt1060_ssh_start()`, and the provider test image), so each boot
records at most one. A composition that retried the load in a loop would repeat the record on every attempt and could use up the
change-class reserve, so it should pause or cap its attempts. A report of a type that the provider does not know is recorded as
`event.unknown` with the result `FAILED`.

**How much one client can record.** `ssh.auth_limit` is reported at most once per connection, so the number of records is the
number of connections that reach `max_auth_attempts`. `max_connections` (`CRUX_SSH_MAX_CONNECTIONS`, 1 to 4) limits how many are
in the login at once, and `auth_timeout_ms` (30000 ms by default) ends one that has not logged in. Neither limits how often a
client reconnects, so the rate has no bound of its own. The bound is in the ring. `ssh.auth_limit` is class R, so [admission](#admission)
drops it, counted in `dropped` and reported by `event.lost`, once 24 records are pending (the defaults of `CRUX_SECURITY_EVENT_RING`
and `_RESERVE` are 32 and 8, and the drain writes 4 lines and then pauses 100 ms). That keeps the last 8 places for class C
records, such as `ssh.host_key_missing`, so a flood of limits can cost other class R records and not a change record.

**Reserved: refusals before a first callback.** The provider refuses RSA, DSA, other curves, security keys, certificates, an
empty, overlong or NUL-holding name, and a malformed key blob before any callback ([the SSH provider record](ssh-wolf-provider.md#decision-22-the-trade-off)).
Each one stays unemitted, and no identifier is assigned, until the provider can report it. Only one case leaves a trace
meanwhile: such a refusal counts as an attempt, so when one of them is the attempt that reaches `max_auth_attempts`, the end of
the connection is reported as `ssh.auth_limit`. The conformance case `auth_limit_is_reported_at_the_limit` shows this on the
fake provider only, with an `ssh-rsa` key. On wolfSSH it holds only if wolfSSH counts such a refusal as an attempt, which nothing
has shown. A provider's refusal of a connection past `max_connections` reaches no callback and leaves no event at all.

### From the web session port

The owner decided on rate-limited reports ([Issue #319](https://github.com/wonny-labs/crux/issues/319)). The provider is `components/web/session/web_session_security_events.c`, a thin translation as for the ports above. `web.origin_rejected` is class R and, with the rest of this component, Experimental (ADR-0001 decision 4).

| Report | Identifier | Result | `user` | `channel`, `source` | `subject` | When |
| --- | --- | --- | --- | --- | --- | --- |
| `CSRF_REJECTED` | `web.csrf_rejected` | `DENIED` | The session's account | 2, and the peer: an IPv4 address or an IPv6 /64. No source if the adapter could not tell. | None | A request with a session and an accepted `Origin`, on any method but `GET`, whose `X-XSRF-TOKEN` is missing or wrong |
| `ORIGIN_REJECTED` | `web.origin_rejected` | `DENIED` | The session's account, and none for a login | The same | None | A request with a session, on any method but `GET`, whose `Origin` is missing or not accepted, and a login whose `Origin` is not accepted |

Neither record has a subject, and none carries a header, a token or any text from the request. A request with no session, which answers `401`, and a poll without `X-Crux-Request` are not reported.

**The bound.** Class R admission alone lets a flood of refused requests hold the ring at its 24 pending records for as long as it lasts, and so drop every other routine record. The module therefore reports at most `CRUX_WEB_SESSION_FORGERY_EVENTS` (3) refusals of each kind in a fixed window of `CRUX_WEB_SESSION_FORGERY_WINDOW_MS` (60 s), and counts the rest in `crux_web_session_stats_t.forgery_suppressed`. That is 6 records in a window, 12 across the edge of two, against the 24 that the default ring admits as routine. The window is the web module's, not a rule of this contract, and a product with a smaller ring sets the macros lower. The details and the other decisions are in [web session](web-session.md#security-events-for-a-refused-csrf-token-or-origin).

### From the update agent port

`update.counter_corrupt` was added as recommended, on the owner's decision of 2026-12-09, with the update agent's experimental security counter check (gate G8). `update.counter_io_error` and `update.boot_protection` were added later. The provider is `components/update_agent/src/update_agent_security_events.c`, a thin translation as for the ports above, over the private ports `crux_update_port_counter_corrupt()` and `crux_update_port_counter_unreadable()`. The agent calls each port at most once per boot, during an update or after a confirm: the first when no copy of the stored minimum is valid and one failed its integrity check, the second when a copy cannot be read ([update agent contract](update-agent-contract.md#security-counter-check-g8)).

| Report | Identifier | Result | `user` | `channel`, `source` | `subject` | When |
| --- | --- | --- | --- | --- | --- | --- |
| `recovered = true` | `update.counter_corrupt` | `FAILED` | None | None | `recovered` | The comparison value fell back to the verified running image's counter |
| `recovered = false` | `update.counter_corrupt` | `FAILED` | None | None | `refused` | No verified running counter exists, and the update was refused |
| Unreadable | `update.counter_io_error` | `FAILED` | None | None | None | A copy could not be read: the update was refused, or the raise after a confirm did not happen. What the store holds is not known |
| Boot protection, `readable = true` | `update.boot_protection` | `FAILED` | None | None | `off` | The state was read, and at least one boot partition is not protected against writes |
| Boot protection, `readable = false` | `update.boot_protection` | `FAILED` | None | None | `unreadable` | The state could not be read or is not one that the reader knows. Never reported as protected |

The two boot protection rows come from a provider of their own, `update_agent_boot_protection_event.c` in the same directory, over the private port `crux_update_port_boot_protection_missing()`. The first `crux_update_start()` of a boot reports, so the security events must be initialised before it. Protected boot partitions leave no record.

The agent acts for no session, so the record names nobody. The counter value is not recorded. On Zephyr the counter check and the boot protection report each build their provider in an image with `CONFIG_CRUX_SECURITY_EVENT`; without the events, a log line takes its place ([Zephyr providers](update-agent-contract.md#zephyr-providers)).

**`update.outcome`** is for the code that starts the agent, which records it after `crux_update_start()` when `crux_update_status_get()` gives one of the outcomes below. In a framework image with `CONFIG_CRUX_FRAMEWORK_UPDATE` the framework records it (`framework/src/update_start.c`); any other composition records it itself.

| Outcome | Result | `user`, `channel`, `source` | `subject` |
| --- | --- | --- | --- |
| The new image runs on trial | `OK` | None | `testing` |
| The test boot is still pending or was never requested | `FAILED` | None | `not_booted` |
| The new image is gone or refused, and the previous one runs | `FAILED` | None | `reverted` |

The record repeats at each boot until the image is confirmed or `update acknowledge` clears the outcome.

**The health check of a new image** in a framework image ([capabilities](framework/capabilities.md#health-check-of-a-new-image), `framework/src/update_trial.c`) also acts for no session, so its records name nobody: `update.confirmed` with `OK` and no subject when it confirms the image; `update.failed` with `FAILED` and `confirm` when the confirmation could not be written, once in a boot; and `update.failed` with `FAILED` and `not_healthy` when the image is not healthy at the trial deadline, once in a boot; and `update.failed` with `FAILED` and `previous_image` when two checks of the previous image find that it cannot be read or does not verify, so that no reset follows, once in a boot. A reset normally follows `not_healthy`, and the next start records `update.outcome` with `reverted`. The image can still be kept after `not_healthy`: when a hung `update confirm` ends just before that reset, or when no confirmed previous image that verifies exists. No `reverted` follows then.

### From the update commands

Experimental, with the [update commands](update-agent-contract.md#update-commands). The provider is `components/update_agent/management/src/update_agent_management_events.c`, a thin translation as for the ports above, over the private port `crux_update_management_port_event()`. The commands call it; a product's own code may call it too, for example to report its own confirmation after a self-test. Each command copies the account, channel and source from its session right after its permission check, before it opens a file or calls the agent, and every record of that command names them, so a session that ends while an apply runs still leaves a named record. The copy is optional: a call without one names nobody.

| Report | Identifier | Result | `subject` | When |
| --- | --- | --- | --- | --- |
| `REQUESTED` | `update.requested` | `OK` | Where the image came from: for `update apply`, the File service area | Every check passed, the image is staged, and the test boot is requested |
| `REFUSED` | `update.refused` | `INVALID` for the image (`format`, `load_address`, `length`, `too_large`, `not_newer`, `hash`, `signature`, `counter`); `BUSY` for the agent's state (`busy`, `not_confirmed`, `state`); `FAILED` for what could not be read or opened (`source`, `counter_io`, `not_ready`) | The reason word | Refused before any write: the staging slot and the attempt record are unchanged. Also a refused `update confirm`, `update acknowledge` or `update cancel` (`state`, `busy`, `not_ready`) |
| `FAILED` | `update.failed` | `FAILED` | `record`, `erase`, `write`, `verify`, `request`, `cancelled`, `source`, `counter_io`, or `confirm` | Failed after the checks, so the staging slot may have changed; or a confirmation could not be written (`confirm`); or `update acknowledge` could not clear the attempt record (`record`) |
| `CANCELLED` | `update.cancelled` | `OK` | None | A cancel was accepted while an update ran. How that update ended is its own record. |
| `CONFIRMED` | `update.confirmed` | `OK` | None | The running image was confirmed |
| `ACKNOWLEDGED` | `update.acknowledged` | `OK` | None | `update acknowledge` cleared the outcome |
| `RECOVERY_REQUESTED` | `update.recovery_request` | `OK`, or `FAILED` when the request could not be stored | None | A confirmed `update recovery`, which [an option](update-agent-contract.md#request-for-serial-recovery) adds |

No record carries a file name, a path, an image byte, a key, a digest or a version.

A missing command permission (`update.install` or `update.read`) is recorded by Access as `access.permission_denied` and adds no `update.*` record. Every `update apply`, `update confirm`, `update acknowledge` and `update cancel` that passes its permission check leaves one `update.*` record. The record of a successful `update acknowledge` matters because the command clears the attempt record, the only stored trace of a revert (*standard*: NIST SP 800-53 CM-5(1), records of enforcement actions on changes; read as a summary in a third-party copy, csf.tools). It is emitted after the attempt record is cleared and can be [lost](#loss) like any other event. The subject is the reason, not the command, so a refusal with `state`, `busy` or `not_ready` may come from any of these commands. A file that cannot be opened gives `update.refused` with `source`: a missing file, an undeclared area, a rejected name, an area the session may not read, or a storage failure. Three of these leave a second record from the File service: an area the session may not read also gives `access.permission_denied` (through Access), a rejected name `file.name_rejected`, and a storage failure `file.storage_failed`.

**`update.counter_corrupt` or `update.counter_io_error`, and `update.refused` together.** With the counter check built in, a damaged counter store can make an update refuse with `counter` or `counter_io`, and one that cannot be read with `counter_io`. The agent then records `update.counter_corrupt` or `update.counter_io_error` once per boot: a fact about the store, with no session. Each refused command records `update.refused`: a fact about that command, with its account. Both are kept, because the first tells an auditor the store needs service, and the second tells who tried to update and when; a second attempt in the same boot gives only `update.refused`.

## Decisions for review

These choices are details that the proposal or the owner's decisions did not cover.
They were taken without the owner, and apply until the owner changes them. Their reasons are in the [record](security-event-validation.md).

| # | Point | Choice |
| --- | --- | --- |
| 1 | A name for a record | `crux_security_event_name(id)` gives a record's name, which a read result does not hold |
| 2 | Cursor ahead of the numbering | Restarts at the oldest record. This does not detect every reset. |
| 3 | Sequence wrap | Skips zero |
| 4 | Forging a Crux event | `event.lost` passed to an emit records `event.unknown`, counted. `crux_security_event_init` refuses a project name equal to any Crux name, and a name used twice. Only exact names are refused, so `access.other` and `event.lost.x` are allowed. |
| 5 | Fields the proposal gives no rule for | A channel above 3 or a source length other than 0, 4 or 8 is omitted and counted. A result out of range becomes `FAILED` and is counted. |
| 6 | How much of a subject is checked | The first 256 bytes, so an emit stays bounded. A bad character there omits the field. |
| 7 | An empty `user` | Omitted and counted, because the rule is 1 to 31 characters. An empty `subject` is simply no subject. |
| 8 | Which lines the counts cover | `delivered` and `log_errors` count every line, including `event.lost` |
| 9 | What counts as `dropped` | Also a NULL event, an ISR call and a call before init, each without a number. The next `event.lost` includes them in `count`. |
| 10 | Pacing `event.lost` | At most one in a burst, which spans wakes. A later loss waits for the next burst, and is then reported. A burst must be 2 or more lines, or the build fails. |
| 11 | Order of `seq` in the log | An `event.lost` line can carry a number above records still pending, because it takes the next number. A reader sorts by `seq`. |
| 12 | The drain's wake | A binary signal, and a timed wake after 1000 ms with nothing signalled |
| 13 | Read when the ring lock times out, or access control gives an unexpected result | `NOT_READY` |
| 14 | Wall time that would be negative, or a valid clock with source `NONE` | `clock=none` |
| 15 | `access.change_failed` subject | The target, if Access named one |
| 16 | `role_missing` on the port event | Not carried |
| 17 | `get_stats` before init | Answers `OK`, with the counts so far |
| 18 | Build settings | `RING`, `RESERVE`, `DRAIN_BURST` and `DRAIN_PAUSE_MS` are CMake cache values. `LOCK_MS`, `DRAIN_WAIT_MS` and the stack size are macros with defaults. |
| 19 | The fake's rules | Field, identifier and project table rules are the real source. Ring, reserve and drain are not modelled, and a test asks for a drop. |
| 20 | `native_sim` | Covered for tests by the [`native_sim` management composition](native-management-composition.md) and the [services image](native-management-services.md). A target run is not covered. |
| 21 | `ssh.auth_limit` result and fields | `LIMIT`, with channel 3 and the peer's source, and no user or subject |
| 22 | `ssh.host_key_missing` is reported by `crux_ssh_host_key_load()` | It reports a failure of the store to supply a key, and not a key that the provider's `start()` then refuses as unusable |
| 23 | An image with no event core | Links `crux_ssh_access_events_none.c`, which drops the SSH reports |
| 24 | The fields of `ssh.host_key_missing` | Channel 3, and no source, user or subject |
| 25 | When the sink sees a line, and the counts | After `crux_log_write`, whatever it returned, and before `delivered` or `log_errors` counts it, so the reboot service's wait also covers the store. A sink failure counts in `sink_errors` only. |
| 26 | `sink_errors` in the stats | Appended as the last field, so existing field names, their order and every initialiser in source stay valid. The size of `crux_security_event_stats_t` grows by 4 bytes. Crux supports source consumers without a stable binary ABI ([coding guidelines](coding-guidelines.md#public-api-design), "Compatibility"), so code built against the earlier header is rebuilt with this one. A separate getter was not added: it would be a compatibility wrapper with no binary consumer to serve. |
| 27 | Store file names after 4294967295 | The number wraps to 0 and on; the newest is found by serial comparison |
| 28 | No production stop path for the store | The drain's end closes it. A composition that resets keeps what was synced. |

## What is real and faked in the tests

| Kind | Items |
| --- | --- |
| Real in Host tests | Ring, admission, sequence numbers, cursors, line format, identifier table and Sync and Thread. In the suites that join Access: its core and the provider. In `integration` alone: Logging, and Time's authority lock and monotonic clock. |
| Never real | Time's realtime provider, which is the controlled `memory` one even in `integration`. Access's crypto and storage ports in the Host suites, which are `tests/access/fake_ports.c`. The `native_sim` compositions use the PSA ports and the credential store instead. |
| Controlled in every suite but `integration`, `public_fake` and `fake_cases` | Through linker wraps: the monotonic clock, unless a case asks for the real one, the Time snapshot, `crux_log_write`, `crux_is_in_isr`, and failures of Sync and Thread creation. The signal and the pause pass through and are counted, and a case can change what a wait reports. |
| Stubbed in `conformance`, `ring`, `ring_small`, `drain`, `time_cases`, `init`, `concurrency` and `public_core` | `crux_access_check`, from `tests/security_event/access_check_stub.c`, which answers what a case sets. These suites do not link Access. |

## What is not known

- **Not shown:** `ssh.host_key_missing` in a running image; the open cases of the attempt limit report on wolfSSH ([details](ssh-wolf-provider.md#open-cases-of-the-attempt-limit-report-on-wolfssh)); anything on a target beyond the [template board run](component-readiness.md#template-board-run); the native log queue dropping after `OK`; emit time on a real thread and loss under real management load; the drain's stack on Zephyr; and whether a pause of 100 ms after every 4 lines suits a real log buffer.
- **Emit time.** The ring lock wait is bounded and the rest is a memory copy, but Sync's unlock and give have no time bound.
  Nothing here measures it, so the HTTP thread's wait is unproven until target tests.
- **Log buffer.** A full ring can come to about 8 KB of text, and configurations here use a log buffer of 1 or 4 KB. The default
  burst and pause are the proposal's, and no composition has been checked against them.
- **Resources.** The gate record already notes that the integrated image exceeds the default Thread pool, and that the 4 KB stack is
  unmeasured.
- **Time and order.** The clock on a line is the clock at drain, computed backwards, with no accuracy claim. Concurrent emitters
  are ordered by the ring lock, so a record's `seq` order and its `up` order can differ slightly.

## Limits

- Persistence only through the optional [file store](#file-store), and only for lines that reached it. Nothing is
  tamper-evident.
- The store syncs each line. The flash wear this causes, and how long a sync takes on a target volume, are not measured.
- The drain's stack with the store is not measured, on a target or on `native_sim`.
- A reader that holds a store file open stops storage until it closes ([Readers](#readers-of-the-files)).
- The `host-sanitize` preset is ASan and UBSan, which do not detect data races.
- Loss after `crux_log_write` returns `OK` is only visible as a gap, or through the native report.
- A long subject is truncated, with a mark, so two long file names can look alike in a line.
- A caller that passes a secret of allowed characters as a user or subject would record it. Field rules cannot tell, so emitters must follow
  the rule that client input failing validation is never a field. Tests use known values against the real Access emitters only.
- A composition must keep the Logging threshold at `CRUX_LOG_INFO` or more verbose (decision E6). Nothing enforces this, and
  Logging offers no getter.

## Boundary

- `crux::security_event` exposes only its public header, Base and the public Access header. Logging, Sync, Thread and Time are private.
- `scripts/check-security-event-boundary.py` builds `tests/security_event_consumer` in both directions, and also checks that:
  - the header holds no native types;
  - private headers and the Access adapter header are out of reach;
  - a link needs the provider, and works with it;
  - the fake and the test core do not exist outside Crux's own tests;
  - no source names a storage component, and only the drain calls `crux_log_write`.
- A build that sets `CRUX_BUILD_TESTS=ON` creates `crux_security_event_fake` and `security_event_test_core`, which a superproject
  could still link by name, so it must not use that build for a product image.

## Tests

`scripts/test-security-event.sh` runs the suites under the `host-debug` and `host-sanitize` presets, clang-tidy on the sources and
tests, and the boundary check. The root build also runs them as `SecurityEvent.*` under `scripts/check-host.sh`.

| Suite | Composition | Covers |
| --- | --- | --- |
| `conformance` | Core, controlled time and log | Every identifier's value, name, class and length, and that no other exists. Field rules, truncation and omission, every byte value in a user and a subject, and the bounded subject scan. Line format, levels, and the worst-case line. |
| `ring`, `ring_small` | The same, with a 32/8 and an 8/2 ring | Overflow, the reserve, change admitted while routine is dropped, a gap per drop, `event.lost` content, burst bound, lock timeout with a really held lock, log errors, cursors, gaps, overwriting, the wrap, no lock across time or log, high water from pending only |
| `drain` | The same, with real threads and no timed wake in a run | A signal for each admitted record and none for a refused one, a wake by the signal alone, a bounded wait, a signal again after a burst, a pause counted across wakes, one report in a burst across wakes, an idle wake restarting the burst, and a pause after a failed wait that keeps the count |
| `time_cases` | The same | Clock unset, each source, age, snapshot errors, `no_uptime`, set and invalidated between emit and drain, for lines and read results. The `event.lost` line's time and counts. An emit reads no authority. |
| `init` | The same | Before init, failed init and retry, no leak on a failed init, repeated init, project identifiers and their classes, project names that repeat or forge a Crux name, near names that stay allowed, ISR and NULL, thread failure and retry |
| `concurrency` | Core with real threads | Six paced emitters, two readers and the drain, with every event accounted for, for the sanitizers |
| `rejections` | Real Access, real provider, core | Each rejection path and each row of the result table, including `BUSY` on a login and on an own password change, in the record and in the line. Every port event and every result, one by one. |
| `read` | The same | No session, ended, expired, without `events.read`, forced change, permitted. The denial's own record. The check runs before the ring lock. No effect on the idle timer. |
| `secrets` | The same | Runs Access's own `tests/access/secrets.c` through the real path, and inspects each record and line for known passwords, typed names, keys, salts and verifiers |
| `waits` | The same, with real threads | With the storage fake and the log fake both blocked, a denial and a flood past the ring's size all return. A check still answers. Emit under the state lock returns. |
| `integration` | Product cores, provider as objects, real Logging, Thread and Sync, and Time's real authority lock and monotonic clock over its controlled `memory` provider | Lines on the real provider's stderr. Real read. An emit with the Time authority lock held on another thread. Pacing of 12 lines together and of 36 lines in batches of 3. The threshold limit of E6. |
| `public_core`, `public_fake` | Core, and fake | One suite on the public header alone, on both, so a consumer's test on the fake holds on the core |
| `fake_cases` | Fake | The controls consumers use |

The store's own suites run as `SecurityEventStore.*` under `scripts/check-host.sh`, and on `native_sim` through
`scripts/test-security-event-store.sh`.

| Suite | Composition | Covers |
| --- | --- | --- |
| `sink` | Core, controlled time and log | Sink refusals, order of log and sink, counts, release after each pass and at the drain's end |
| `file`, `file_default` | Store over the File fake, 1 KiB × 3 and the default sizes | Append order, restart, rotation bounds, the framing rule, each File error and its recovery, a full volume, foreign files, a lowered file count, a torn line in a full file, the number wrap, and a cut after every File step with the bounds and framing checked after it |
| `path` | Core, store and File fake, with real threads | An event of each field kind as one line in the file and in the log, a wall time, an IPv6 source and an `event.lost` line stored as logged, an unbound root, a full volume, a file error, a reader that holds the current or the oldest file, the drain stop, and six emitters across rotations with every admitted line in the files |
| `secrets` | Real Access, provider, core, store and File fake | Access's `tests/access/secrets.c` through the store, and every file scanned for known secrets |
| `native_sim` `security_event_store` | Core, store, Zephyr Thread, Sync, Time and File over LittleFS on a RAM disk | Lines found after an unmount and mount, and the next ones after them; a torn last line closed before the next |
| `tests/native/management_module` | The module image with `CONFIG_CRUX_SECURITY_EVENT_STORE` on FatFs | The option builds and links in an image, and the provisioning event reaches an event file. Passes on `native_sim` in the CI check `management-module-mbed` at `70afcd59`. |
