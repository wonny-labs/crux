# Security events: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2026-12-10.

Reader: someone who checks how the security event component was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from those pages, as written, with links adjusted. Small wording edits are in Git history.
It is not the home of current rules: those are on the linked pages.

## From [`security-event-contract.md`](security-event-contract.md)

### Opening text

Status: implemented on Host with fakes. The owner's gate #183 has passed. It runs on `native_sim` in the [management composition](native-management-composition.md) and the [services image](native-management-services.md). The decisions and reasoning are in [the accepted proposal](plans/security-events-contract-proposal.md),
with decisions E1 to E6 accepted in the [gate record](https://github.com/wonny-labs/crux/pull/209). This document does not
repeat the reasoning. It states what
was built, what was chosen, and what is not known.

Owner: `components/security_event`. Public header `<crux/security_event.h>`, usage target `crux::security_event`.
Provider of the Access event port: object target `crux_security_event_access_port`. Depends on the
[Access](access-contract.md), [Logging](logging-contract.md), Sync, Thread and Time contracts.

### What exists

| Item | State |
| --- | --- |
| Public contract and identifier table | Implemented as proposed, with the choices below |
| Portable core: ring, admission, sequence numbers, read, counters | Builds and runs on Host |
| Drain to Logging on a low-priority thread | Runs on Host, with the Linux Logging provider |
| Provider of `crux_access_port_event` | Implemented, every port event and result mapped |
| Recording fake of the public contract | `tests/security_event/fake`, for consumers' Host tests |
| Provider of `crux_credential_port_event` | `crux_credential_security_events`, in the store's component, because this component names no storage type |
| Emitters outside Access: web, SSH | Identifiers exist. **No emitter exists** for `web.tls_failed`. The web session module emits `web.csrf_rejected` and `web.origin_rejected` for a refused CSRF token or `Origin`, rate-limited ([Issue #319](https://github.com/wonny-labs/crux/issues/319), [below](security-event-contract.md#from-the-web-session-port)), tested on the Host only. The SSH access adapter emits `ssh.auth_limit` and `ssh.host_key_missing` through its provider ([Issue #317](https://github.com/wonny-labs/crux/issues/317), [below](security-event-contract.md#from-the-ssh-adapter-port)), tested on the Host only: the same code is compiled into images that select `CONFIG_CRUX_SSH`, and, at the time of this record, no run of one had shown a record. A refusal by the SSH provider before a first callback stays **reserved**: it has no identifier and no event. The certificate model emits `web.certificate_*` through its provider. The file service and the command line emit through the providers of the next rows. The credential store, the configuration service, the network settings service and the reboot service emit, through their providers. |
| Providers of the command line's and the file service's ports | `crux_cli_security_events` and `crux_file_service_security_events`, in those components, added by #242: [below](security-event-contract.md#from-the-command-line-and-file-service-ports). Host against the recording fake, and `native_sim` in the [services image](native-management-services.md). |
| Provider of the network settings service's port | `crux_network_settings_security_events`, in that component. It records `network.changed`, `network.save_failed` and `network.saved_ignored`, with no subject: [network settings service](network-settings-service.md#security-events). |
| Providers of the update agent's report ports | `crux_update_agent_security_events` and `crux_update_agent_boot_protection_events`, in that component. They record `update.counter_corrupt`, `update.counter_io_error` and `update.boot_protection`, with no user and no channel: [below](security-event-contract.md#from-the-update-agent-port). Tested on the Host against the recording fake only. On Zephyr the counter check and the boot protection report of the update agent build them beside the security events; `update-image-board-build` builds the counter check with the security events and runs nothing; no check builds the boot protection report with them yet. |
| Provider of the reboot service's port | `crux_reboot_security_events`, in that component. It records `system.reboot_requested`, `system.reboot_refused` and `system.reboot_failed`, with a user and a channel and no subject: [reboot service](reboot-service.md#security-events). It also answers whether recorded events are still waiting for Logging, from the counts of `crux_security_event_get_stats`. |
| `GET /api/v1/events` | `components/web/management/web_management_events.c`, listed in `CRUX_WEB_MANAGEMENT_EVENTS_ROUTES` and composed into the Mbed management image ([Issue #110](https://github.com/wonny-labs/crux/issues/110)). Host tests only (`tests/web/events`); the services image on `native_sim` does not serve it yet. [Rules below](security-event-contract.md#read-over-https). |
| Status items from the counts | `crux_mgmt_status_security_events`, in [the status service](status-configuration-services.md) |
| Zephyr composition on `native_sim` | [For tests](native-management-composition.md), on the Crux Logging provider with an emulated UART, which shows the drain's counts and nothing on a wire |
| Target | Compiled and linked, drained to Crux Logging on LPUART1, in the Mbed management image (`samples/boards/nxp/mimxrt1060_evk/web_management`), which `psa-crypto.yml` cross-builds on each pull request and push to `main` that changes more than documentation, and in the RT1060-EVKB bench image (`tests/zephyr/management_rt1060_compile`, `target.conf`, one local cross-build), which refuses to start. Neither has run on a target; the later [template board run](component-readiness.md#template-board-run) is not recorded here. See [What is not known](security-event-contract.md#what-is-not-known). |
| Persistence | None, by decision E5. A reset loses the ring. |

### Decisions for review

The owner could not be asked about decisions 1 to 20. Each is the narrow choice, and a changed choice is small while nothing depends on it.

Decisions 21 to 24 are details inside an owner decision: [Issue #317](https://github.com/wonny-labs/crux/issues/317) was
decided on 2026-11-14, with option A for `ssh.auth_limit` and `ssh.host_key_missing` and option B for refusals before the first
callback, and that decision did not cover them. They are the narrow choice as well, and a changed choice is small.

| # | Point | Choice | Reason |
| --- | --- | --- | --- |
| 1 | A name for a record | Added `crux_security_event_name(id)`, which is not in the proposal | A read result holds only the value, and HTTPS web management must show a name. The project table is private to the core, so no one else can answer. |
| 2 | Cursor ahead of the numbering | Restarts at the oldest record | A cursor kept across a reset would otherwise read `END` until the numbers caught up. The caller sees the sequence fall. A cursor from before a reset is ahead only until the numbering passes it, and then it reads as an ordinary cursor, so this does not detect every reset. |
| 3 | Sequence wrap | Skips zero | Zero is a cursor's start, so a record numbered zero could not be read after a wrap. |
| 4 | Forging a Crux event | `event.lost` passed to an emit records `event.unknown`, counted. `crux_security_event_init` refuses a project name equal to any Crux name, and a name used twice. Only exact names are refused, so `access.other` and `event.lost.x` are allowed. | `event.lost` is a line only, and only the drain writes it. The proposal reserves no name prefix. |
| 5 | Fields the proposal gives no rule for | A channel above 3 or a source length other than 0, 4 or 8 is omitted and counted. A result out of range becomes `FAILED` and is counted. | They fail closed, in the way the listed fields do. |
| 6 | How much of a subject is checked | The first 256 bytes, so an emit stays bounded. A bad character there omits the field. | Text past that is never recorded. |
| 7 | An empty `user` | Omitted and counted, because the rule is 1 to 31 characters. An empty `subject` is simply no subject. | The table's rules, read literally. The provider passes NULL for an empty name. |
| 8 | Which lines the counts cover | `delivered` and `log_errors` count every line, including `event.lost` | The proposal defines them by what `crux_log_write` returned. So `delivered` can exceed `emitted`. |
| 9 | What counts as `dropped` | Also a NULL event, an ISR call and a call before init, each without a number. The next `event.lost` includes them in `count`. | The failure table says that they count as dropped. |
| 10 | Pacing `event.lost` | At most one in a burst, which spans wakes. A later loss waits for the next burst, and is then reported. A burst must be 2 or more lines, or the build fails. | Otherwise new loss between records could fill every burst and starve the records. |
| 11 | Order of `seq` in the log | An `event.lost` line can carry a number above records still pending, because it takes the next number | The proposal asks for this. A reader sorts by `seq`. |
| 12 | The drain's wake | A binary signal, and a timed wake after 1000 ms with nothing signalled | The proposal's "timeout to keep a clock check" is taken as this. A loss with no ring record sends no signal, so the timed wake bounds how late its report can be. |
| 13 | Read when the ring lock times out, or access control gives an unexpected result | `NOT_READY` | No other result fits, and the output stays unchanged. |
| 14 | Wall time that would be negative, or a valid clock with source `NONE` | `clock=none` | Makes no claim, and keeps a line's bound. |
| 15 | `access.change_failed` subject | The target, if Access named one | The proposal lists only `user`, but the access contract names the target, and `access.change_rejected` carries it. |
| 16 | `role_missing` on the port event | Not carried | No field in the record, and the proposal says that role names stay out. |
| 17 | `get_stats` before init | Answers `OK`, with the counts so far | A failed init is the case a status page most needs to show. |
| 18 | Build settings | `RING`, `RESERVE`, `DRAIN_BURST` and `DRAIN_PAUSE_MS` are CMake cache values. `LOCK_MS`, `DRAIN_WAIT_MS` and the stack size are macros with defaults. | A composition sizes the ring and reserve, and matches the burst and its pause to its log buffer. The rest keep the proposal's defaults. |
| 19 | The fake's rules | Field, identifier and project table rules are the real source. Ring, reserve and drain are not modelled, and a test asks for a drop. | A consumer's tests then hold on the core, and it stays small. |
| 20 | `native_sim` | Covered for tests by the [`native_sim` management composition](native-management-composition.md) and the [services image](native-management-services.md). A target is not attempted. | Gate decision G-B approved contract work with fakes and Host tests here. The compositions came later and show the drain's counts, and nothing on a wire. |
| 21 | `ssh.auth_limit` result and fields | `LIMIT`, with channel 3 and the peer's source, and no user or subject | The limit is a declared bound. The adapter has only a claimed name, which is not a known account, so no user is recorded. |
| 22 | `ssh.host_key_missing` is reported by `crux_ssh_host_key_load()` | It reports a failure of the store to supply a key, and not a key that the provider's `start()` then refuses as unusable | The load is the adapter's own step and the one place that knows the key is missing. A key that `start()` refuses is the provider's result, and the composition already sees it. A follow-up could report it. |
| 23 | An image with no event core | Links `crux_ssh_access_events_none.c`, which drops the SSH reports | The test images of the provider and the settings probe have nothing to record on. An image that selects `CONFIG_CRUX_SSH` links the real provider, so a missing core fails at link time. |
| 24 | The fields of `ssh.host_key_missing` | Channel 3, and no source, user or subject | The proposal's table lists no field for it. The report comes from the adapter's start step, so no connection, peer or account is behind it. Channel 3 is SSH's, as for `ssh.auth_limit`, so a reader that filters by channel finds both. Dropping the channel is a one-line change in `crux_ssh_host_key.c`. |

### What is built, faked and untested

| Kind | Items |
| --- | --- |
| Real in Host tests | Ring, admission, sequence numbers, cursors, line format, identifier table and Sync and Thread. In the suites that join Access: its core and the provider. In `integration` alone: Logging, and Time's authority lock and monotonic clock. |
| Never real | Time's realtime provider, which is the controlled `memory` one even in `integration`. Access's crypto and storage ports in the Host suites, which are `tests/access/fake_ports.c`. The `native_sim` compositions use the PSA ports and the credential store instead. |
| Controlled in every suite but `integration`, `public_fake` and `fake_cases` | Through linker wraps: the monotonic clock, unless a case asks for the real one, the Time snapshot, `crux_log_write`, `crux_is_in_isr`, and failures of Sync and Thread creation. The signal and the pause pass through and are counted, and a case can change what a wait reports. |
| Stubbed in `conformance`, `ring`, `ring_small`, `drain`, `time_cases`, `init`, `concurrency` and `public_core` | `crux_access_check`, from `tests/security_event/access_check_stub.c`, which answers what a case sets. These suites do not link Access. |
| Untested | The wolfSSH provider's report of the limit, and the SSH records in an image that runs: both need `native_sim`, which no workflow runs for SSH. Whether wolfSSH ends the login with the limit's error on a changed user name or a fatal result of `key_verified`, which would report a limit that was not reached, and whether it counts a refusal before a callback as an attempt (the `ssh-rsa` subcase): [decision 29](ssh-wolf-provider.md#decisions-for-review). Anything on a target, and anything on Zephyr or `native_sim` beyond the [test compositions](native-management-composition.md), which show the drain's counts and nothing on a wire. The native log queue dropping after `OK`. Emit time on a real thread, and loss under real management load. Stack use of the drain on Zephyr. Whether a pause of 100 ms after every 4 lines suits a real log buffer. |

### Limits

- The `host-sanitize` preset is ASan and UBSan, which do not detect data races. See the pull request for what ran under
  ThreadSanitizer and its limits.
