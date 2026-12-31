# SSH provider contract

Reader: a developer who writes or changes an SSH provider, or an entry point on one.
Purpose: fix what the SSH, command line and SFTP session channels share.

In short:

- The interface is private, in `components/ssh/src/crux_ssh_provider.h`, and names no SSH library, Zephyr or access control type.
- The provider owns every thread and all wolfSSH state. A connection carries one session.
- [The wolfSSH provider](ssh-wolf-provider.md), [the command line over SSH](cli-over-ssh.md) and [SFTP](sftp-design.md) implement it.
- wolfSSL keeps its module settings, and wolfSSH gets its own through `CONFIG_WOLFSSH_SETTINGS_FILE`.
- Physical verification: the provider ran in the [template board run](component-readiness.md#template-board-run) (login, `help`, SFTP). Stack, handshake time and timing were not measured. This page authorises no hardware operation.

The Host tests run a fake provider and the conformance cases. Statements about wolfSSH behaviour are read from its source at v1.6.0 (`8221e4e`).
Build results are in the [SSH validation record](ssh-validation.md).

## The interface

[`components/ssh/src/crux_ssh_provider.h`](../components/ssh/src/crux_ssh_provider.h) is the private interface. A
provider offers `start`, `stop` and channel `read`, `write` and `close`. Crux supplies credential, `shell`, `exec`, SFTP and
`session_alive` callbacks. The provider also accepts `pty-req` and `window-change` with no callback, and refuses every other
request and channel type with no callback. The header documents each result and the rules for names and attempts.

It is private: there is no `components/ssh/include`, no `crux::ssh` target, and the `crux_ssh_provider` and `crux_ssh_adapter`
targets are linked PRIVATE by Crux adapters only. It names no SSH library type, Zephyr header or access control type, so the CLI and SFTP
pieces can build and test on the Host with no SSH library. `scripts/check-ssh-boundaries.py` checks all of this, and runs
in the Host CTest as `Ssh.Boundaries`.

SSH user keys are Ed25519 and ECDSA, by owner decision, and the design's algorithm table fixes the ECDSA curve to P-256. The key
type enum has no RSA value, the provider refuses any other key, and a blob that is not exactly its type's form, before a callback, and `crux_wolfssh_settings.h` removes RSA from wolfSSH. wolfSSL keeps RSA for TLS.

## Ownership

### Threads and the wolfSSH loop

The provider owns every thread and all of the wolfSSH state. No other code calls wolfSSH.

| Item | Owner | Rule |
| --- | --- | --- |
| Listening socket and accept | Provider | With `max_connections` in use, a provider refuses a new client without a callback, or first ends a connection that has not logged in. It never ends one that has logged in for this. The conformance case `a_new_client_never_ends_a_login` holds that, and [Room for a new client](ssh-wolf-provider.md#room-for-a-new-client) has the wolfSSH provider's rule. The listener binds every IPv4 address, or the one address in `crux_ssh_config_t.bind_address` when it is set. A text that is not an IPv4 address makes `start()` fail. |
| One worker thread per connection | Provider | At most `max_connections` workers and one listener. Stack sizes: see [the provider's settings](ssh-wolf-provider.md#settings-of-the-provider). |
| `WOLFSSH_CTX`, `WOLFSSH`, socket callbacks | Provider | Each `WOLFSSH` is used by its own worker only. |
| `wolfSSH_accept`, `wolfSSH_worker`, stream calls, the SFTP loop | Provider | They run on the worker. |
| Attempt and unauthenticated time limits | Provider | From `crux_ssh_config_t`. |
| Algorithm lists, strict key exchange, host key loading | Provider | The host key bytes arrive through the configuration, borrowed for the `start` call only: the provider copies them before `start` returns and wipes its copy at `stop`, so the caller wipes its own at once. The conformance case `start_copies_the_host_key` holds every provider to this. |
| Password verification and sessions | Access adapter calling `crux_access` | Runs on the worker of its connection, so it stalls no other connection. |
| Line handling, command execution, exit status | Command line | Runs inside the `shell` or `exec` callback, on the worker. It creates no thread. `shell` says whether a terminal exists, which sets the CLI's echo. |
| File operations | SFTP port | Run on the worker, called by wolfSSH with the session's file handle. |
| Ending an SFTP session that is over | Provider polls, access adapter answers | SFTP has no session callback of its own, so the worker calls `session_alive` every `io_timeout_ms`, whatever the client sends or does not read, and ends the connection on false. |

Every Crux callback runs on the thread of its connection, with no provider lock held, and can block that thread only. So a
slow client or a slow verification holds one connection and no other. A callback must not call `stop`, and a channel must
not be used after its session callback returns. The wolfSSH provider uses native threads, because the gate decisions record notes that the Crux thread
default of four is too low for the integrated composition.

The wolfSSH channel callbacks run while a packet is being parsed, and `wolfssh/ssh.h` warns against re-entering the receive
side from such a callback. So the provider's wolfSSH channel callbacks only record a request. The worker calls the Crux `shell`,
`exec` or `sftp_open` callback after `wolfSSH_accept` has returned, so the request is already granted by then and a failure of
those callbacks reaches the client only as the connection ending. `wolfSSH_SetUserAuth` and `wolfSSH_SetUserAuthResult`
do call Crux, because the login decision belongs there, and they have no channel to use. wolfSSH's success value is zero,
so a provider maps `CRUX_SSH_AUTH_ACCEPTED` explicitly and every other value to failure.

The provider's `io_timeout_ms` is one value for the server. `crux_cli_io_t` in `components/cli/adapter/crux_cli_adapter.h` takes a `timeout_ms` for each call, and an adapter on this interface cannot shorten the wait below `io_timeout_ms`. So a composition sets
`io_timeout_ms` to at most the CLI's shortest bound, and the adapter returns 0 after that wait. A conformance case proves that
`read`, `write` and `terminal` can carry that shape, including a line of the CLI's default limit of 320 bytes.

### One session per connection

A connection carries one session channel, and the first `shell`, `exec` or SFTP request starts its session. The provider
refuses a second channel and ends the connection when the session ends. This matches the flow of `wolfSSH_accept` and is
the simplest bound on memory. It rules out OpenSSH connection sharing (`ControlMaster`): each `ssh` or `sftp` client process
then needs its own connection and slot. Relaxing this would be a contract change.

### User names and attempts

These come from `src/internal.c` in wolfSSH, and the header records them as the rule for any provider. The first authentication
request binds the name to the connection (`src/internal.c:11859`). An empty name, or a later request with another name, ends the
connection with no callback (`src/ssh.c:2143`), so a client that wants another user reconnects. An authentication request after a
successful login also ends the connection before any hook (`src/internal.c:879` and `:14036`). Every refused attempt counts, and the
opening `none` request does not (`src/internal.c:11921`).

### From a connection to Crux

The provider's header names two opaque types and defines neither. Each is an incomplete type that its owner defines in its own
source, so nothing in that header depends on `crux_access`.

| Type | Defined by | Provider's part | Life |
| --- | --- | --- | --- |
| `crux_ssh_attachment_t` | Access adapter | Stores the pointer and passes it to each session callback and to `connection_closed` | From an accepted credential to `connection_closed`, which runs exactly once and last |
| `crux_ssh_file_handle_t` | SFTP port | Passes the pointer to `wolfSSH_SetFilesystemHandle` | From `sftp_open` to `sftp_close` |
| `crux_ssh_channel_t` | Each provider | Its own | During one session callback |

This is how a connection reaches Crux, and how an attachment reaches a file handle. Everything inside the box runs on one worker
thread, and the wolfSSH calls belong to the provider alone.

```mermaid
flowchart TB
    listener["Listener thread: accept, make room, or refuse"] -->|socket| accept
    subgraph worker["One worker thread per connection, owned by the provider"]
        accept["wolfSSH_accept"]
        session{"Which session?"}
        loop["wolfSSH_SFTP_read loop"]
        accept -->|"request recorded, then accept returns"| session
        session -->|"pty-req sets terminal"| shellrun["shell(attachment, channel, terminal)<br/>exec(attachment, channel, command, length)"]
        session --> open["sftp_open(attachment, &handle)"]
        open -->|"wolfSSH_SetFilesystemHandle(handle)"| loop
    end
    accept -->|"password, key_check,<br/>key_verified, key_failed"| access["Access adapter"]
    access -->|"crux_access login"| attachment["crux_ssh_attachment_t<br/>holds the access session"]
    attachment -.->|"crux_ssh_attachment_session()"| cli["CLI adapter"]
    attachment -.->|"crux_ssh_attachment_session()"| sftp["SFTP adapter"]
    shellrun --> cli
    cli -->|"read, write, close on the channel"| shellrun
    open --> sftp
    sftp -->|"returns"| handle["crux_ssh_file_handle_t<br/>holds the access session"]
    handle --> open
    loop -->|"fs argument of each port macro"| port["myFilesystem.h port"]
    port -->|"session from fs, no thread-local state"| files["File service"]
    loop -->|"session_alive every io_timeout_ms"| access
    worker -->|"when SFTP ends: sftp_close"| sftp
    worker -->|"last, once: connection_closed"| access
```

<a id="how-192-connects-this-to-crux_access"></a>

### How the access adapter connects this to `crux_access`

The adapter defines `struct crux_ssh_attachment` to hold a `crux_access_session_t`, in a static pool of
`CRUX_SSH_ACCESS_ATTACHMENT_MAX`, which is no smaller than `max_connections`. It works out the origin for each call. It is a small mapping onto `components/access/adapter/crux_access_adapter.h`:

| Provider callback | Adapter call | Accepted when |
| --- | --- | --- |
| `password` | `crux_access_login_password` | It returns `CRUX_ACCESS_OK`. A slot is taken, and the session goes into the attachment. |
| `key_check` | `crux_access_key_is_authorised`, passing `signed_request` | It returns `CRUX_ACCESS_OK`. It creates nothing. |
| `key_verified` | `crux_access_login_verified` | It returns `CRUX_ACCESS_OK`, as for `password`. |
| `key_failed` | `crux_access_report_key_failure` | Not applicable |
| `session_alive` | `crux_access_session_user`, which does not refresh the idle timer | It returns `CRUX_ACCESS_OK` |
| `connection_closed` | `crux_access_logout`, then the slot is freed | Not applicable |
| `auth_limit` (optional) | The event port: `ssh.auth_limit`, with the peer as its source. It touches no session, delay entry or access event. | Not applicable |

The origin uses `CRUX_ACCESS_CHANNEL_SSH`, with the peer address as its source. For IPv6 the adapter passes the /64 prefix,
as the access contract says. Every access result other than success is a denial on the wire, including
`CRUX_ACCESS_ERR_RETRY_LATER` and `CRUX_ACCESS_ERR_BUSY`. The user name reaches `crux_access` already checked for length and
embedded NUL, and `crux_access` checks its character set.

The CLI and SFTP pieces get the session from the attachment with `crux_ssh_attachment_session()`, declared in
[`components/ssh/adapter/crux_ssh_attachment.h`](../components/ssh/adapter/crux_ssh_attachment.h). It is defined in
`components/ssh/access/`. On the Host, `tests/ssh/fake_attachment.h` is a double
that holds any session a test gives it. Linking both the table and the double fails with `multiple definition of
crux_ssh_attachment_session`, so a CLI or SFTP test links the double and its own entry points, not the table.

A session belongs to one SSH connection. `crux_access_touch` is the caller's job, so the command line and SFTP call it on user activity.

### Security events from the access adapter

The adapter emits `ssh.auth_limit` and `ssh.host_key_missing`. Refusals before a first callback stay unemitted and **reserved** (owner decision, [Issue #317](https://github.com/wonny-labs/crux/issues/317)).
The adapter does not name the Security event component. It reports to a port, `crux_ssh_access_port_event()`
in [`crux_ssh_access_port.h`](../components/ssh/access/crux_ssh_access_port.h), and an image links one provider of it. The
[event contract](security-event-contract.md#from-the-ssh-adapter-port) has the record of each report.

```mermaid
flowchart LR
    subgraph provider["Provider, on the connection's worker"]
        accept["wolfSSH_accept ends at max_auth_attempts<br/>(WS_USER_AUTH_E, no login, not stopping)"]
    end
    subgraph adapter["Access adapter, components/ssh/access/"]
        limit["crux_ssh_access_auth_limit(peer)"]
        key["crux_ssh_host_key_load()<br/>store gave no key"]
        port["crux_ssh_access_port_event(report)"]
    end
    accept -->|"optional callback auth_limit"| limit
    limit -->|"AUTH_LIMIT, peer as Access keys it"| port
    key -->|"HOST_KEY_MISSING, no source"| port
    port -->|"crux_ssh_security_events.c"| emit["crux_security_event_emit<br/>ssh.auth_limit, ssh.host_key_missing"]
    port -.->|"crux_ssh_access_events_none.c, image with no event core"| drop["dropped"]
```

- **Why a callback, not a count in the adapter:** the adapter sees only a peer and a name per attempt. The provider is where a connection ends.
- **The callback is optional:** a table without `auth_limit` still works, and the connection ends all the same. The shared table always sets it.
- **Which provider of the port:** `CONFIG_CRUX_SSH` selects `crux_ssh_security_events.c`, which needs the event core, so a missing core fails at link time. A test image that sets the variables itself links `crux_ssh_access_events_none.c`. Neither is in the Host library.
- **Bound:** one `ssh.auth_limit` per connection. Reconnecting is not limited, so the bound is the ring's admission of class R records.
- **Not shown:** `ssh.host_key_missing` in a running image, and the open cases of the limit's detection on wolfSSH: see [the unverified parts](ssh-wolf-provider.md#open-cases-of-the-attempt-limit-report-on-wolfssh). `ssh.auth_limit` was seen in the [template board run](component-readiness.md#template-board-run).
- **Open, each needs an owner-approved change to a protected script:** `scripts/analyze-host.sh` does not list the event port sources, so `clang-tidy` does not cover them in CI. `scripts/check-composition-image.py` does not catch an SSH image that links the dropping provider; its `PORTS` table applies to every management image, so the check needs an SSH-only table.

### Which files a change touches

A change to `components/ssh/CMakeLists.txt`, `components/ssh/src/`, `components/ssh/adapter/`, `components/ssh/ports/zephyr/crux_wolfssh_settings.h`, `wolf-ssh.conf`, `wolf_ssh_settings.cmake`, `tests/ssh/CMakeLists.txt` or the files directly in `tests/ssh/` is one reviewed change, because every channel's build and tests read them. The access mapping, the CLI entry points and the SFTP entry points each live in their own directory (`components/ssh/access/`, `cli/`, `sftp/`) with their own `sources.cmake`.

The refusing entry points remain for an image that selects no command line or no SFTP, and `tests/ssh/{cli,sftp}/stub_test.c` show that they fail closed. `wolfssh/port.h` includes `myFilesystem.h` whenever SFTP is on, so wolfSSH cannot compile without a file port. `components/ssh/sftp/port/` holds the real macros, and they reach refusing operations unless a composition sets `CRUX_SSH_SFTP_FILE_SERVICE`, as [the SFTP design](sftp-design.md) says.

## wolfSSL and wolfSSH settings

### Decision

Keep wolfSSL on its Kconfig-driven module settings, and give wolfSSH its own settings through the module's own hook. No
vendor file is edited, and the include path plays no part.

| Setting | Where | Reaches |
| --- | --- | --- |
| `#undef NO_FILESYSTEM`, `WOLFSSH_USER_FILESYSTEM`, `WOLFSSH_SFTP`, `#undef WOLFSSH_ZEPHYR`, `WOLFSSH_USER_IO`, `WOLFSSH_NO_RSA`, `WOLFSSH_NO_SHA1`, `WOLFSSH_NO_AES_CBC` | [`crux_wolfssh_settings.h`](../components/ssh/ports/zephyr/crux_wolfssh_settings.h), through `CONFIG_WOLFSSH_SETTINGS_FILE` | wolfSSH only |
| `CONFIG_WOLFSSH`, `CONFIG_WOLFSSL_CURVE25519` | [`wolf-ssh.conf`](../components/ssh/ports/zephyr/wolf-ssh.conf) | The whole image |
| `WOLFSSL_WOLFSSH`, `WOLFSSL_AES_COUNTER`, `WOLFSSL_KEY_GEN`, `WOLFSSL_ED25519_STREAMING_VERIFY` | [`wolf_ssh_settings.cmake`](../components/ssh/ports/zephyr/wolf_ssh_settings.cmake), on the module's `wolfSSL` interface target | Every translation unit |
| Beside Mbed TLS only ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)): `CUSTOM_RAND_GENERATE_BLOCK=wc_psa_get_random`, `WOLFSSL_PSA_NO_AES`, `WOLFSSL_PSA_NO_HASH` | The same file and target | Every translation unit |
| Beside Mbed TLS only: `CONFIG_PSA_CRYPTO`, `CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS`, `CONFIG_WOLFSSL_CRYPTO_ONLY`, `CONFIG_WOLFSSL_AES_CONSTANT_TIME`, `CONFIG_CRUX_PSA_THREADING` | [`wolf-ssh-mbedtls.conf`](../components/ssh/ports/zephyr/wolf-ssh-mbedtls.conf), on top of `wolf-ssh.conf` | The whole image |

`wolfssh/settings.h` includes `CONFIG_WOLFSSH_SETTINGS_FILE` after the wolfSSL `user_settings.h`, so a `#undef` there holds
for the rest of a wolfSSH translation unit. That module hook is why no wrapper is needed.

### Why

- **wolfSSL keeps `NO_FILESYSTEM`.** Removing it for the whole image, as the first probe and the wrapper below do, gives the
  TLS layer its own direct file code. Here TLS sees exactly the settings it
  sees in an HTTPS-only image, and wolfSSH reaches files only through the port.
- **`WOLFSSH_ZEPHYR` has to go as well.** The module always defines it. With `NO_FILESYSTEM` undefined, it compiles wolfSSH's
  direct Zephyr file code in `port.c` and `ssh.c`, even with `WOLFSSH_USER_FILESYSTEM`, and it compiles the `SETSTAT` and
  `FSETSTAT` handlers out of `wolfsftp.c`. Without the removal, `SETSTAT` could not be "accepted without effect". Its other effects are:
  - The socket code, which `WOLFSSH_USER_IO` replaces with provider callbacks using `zsock_recv` and `zsock_send`.
  - The Zephyr default directory, which the port supplies through `WGETCWD`.
  - A `/RAM:` path rule for the FAT layout, which the virtual root does not use.
  - `WLOCALTIME` becomes `localtime_r` in place of `gmtime_r` (`wolfssh/port.h:737`). SFTP long names call it (`src/wolfsftp.c:3252`), because
    `WOLFSSH_NO_TIMESTAMP` guards only `src/log.c:145`. Zephyr's minimal C library provides it and gives UTC on `native_sim`
    (`lib/libc/common/source/time/localtime_r_utc.c`), and on the target it comes from Picolibc. SFTP has nothing to redefine.
  - `wolfssh/port.h:682` includes `<stdio.h>` in place of `<strings.h>`.
- **`WOLFSSL_ED25519_STREAMING_VERIFY` matters.** wolfSSH defines `WOLFSSH_NO_ED25519` without it. It also needs
  `CONFIG_WOLFSSL_CURVE25519`. The probe fails to compile if a
  required algorithm is missing, or if RSA, SHA-1 or CBC is present.

A wolfSSH translation unit and wolfSSL now disagree about `NO_FILESYSTEM`, which is safe only if nothing they share depends on it.
`scripts/check-ssh-wolf-headers.py` preprocesses each of the 13 wolfSSH sources for the target with its real flags, as built and with a
copy of the settings file that lacks the `#undef`, and compares the text of each wolfSSL header. Most sources read `wolfcrypt/wc_port.h`
through `wolfcrypt/types.h` before the `#undef` takes effect, so it cannot differ for them. `port.c`, `ossh.c` and `wolfscp.c` read it
after, and there it differs by 16 lines: the declarations of `z_fs_open`, `wc_FileLoad` and similar, and the type `ReadDirCtx` that only
those functions take. wolfSSH calls none of them, as the images link, and no structure that the two share mentions them. The check requires
exactly those lines in that order, and fails on any other difference, or on no difference at all. A stack upgrade could change this, so the recipe runs it.

### Rules for Crux code that includes wolfSSH headers

The module adds the wolfSSH sources and its definitions to the `app` target, and `-Wall -Wextra -Werror` must not reach them.
So the provider and the port go in their own libraries, which `crux_ssh_wolf_settings()` creates with `crux_ssh_wolfssh_client(<target>)`.
That gives them the same definitions and settings as wolfSSH. A translation unit without `WOLFSSH_ZEPHYR` defined would skip
`crux_wolfssh_settings.h` and see different settings, without any error.

### Alternatives not used

- A Crux `user_settings.h` earlier on the include path (`#include_next` and `#undef NO_FILESYSTEM`) works, but compiles wolfSSL's file functions into the TLS layer, changes the whole image and depends on include order.
- `CONFIG_WOLFSSL_SETTINGS_FILE` is rejected at configuration with the socket backend.
- Editing a copy of the module is rejected as an edited vendor file.
- wolfSSH's own Zephyr mount code is not used: [the SFTP design](sftp-design.md) chose the file port.

Build sizes of these alternatives are in the [record](ssh-validation.md).

### Recipe

`scripts/test-ssh-wolf-settings.sh` builds all of this, and never flashes or runs an image. It needs a workspace with the
optional stacks: `west config manifest.group-filter -- +crux-secure-management`, then `west update`. It fetches the wolfSSL
socket patch by revision, checks its SHA-256, merges it into a separate sparse copy of Zephyr v4.4.2, and checks the merged tree
against a recorded Git tree ID. Builds on that copy use the HAL modules that its own `west.yml` pins, as
[the patch notes](../patches/zephyr/README.md#wolfssl-tls-socket-backend) describe; the native image on the workspace Zephyr
uses the workspace's. No default workflow runs it. How a composition applies the patch is part of [HTTPS composition](https-composition.md).

The script fails unless the image holds the wolfSSH SFTP path and the required algorithms, holds none of wolfSSL's file
functions, wolfSSH's Zephyr file code or a Zephyr file system, the shared headers agree, and the two modules are unedited at their pins. Two controls
must fail for the expected reason: `CONFIG_WOLFSSL_SETTINGS_FILE` with the socket backend, and the probe with no wolfSSH
settings file.

## Testing on native_sim

### Decision

SSH is tested on `native_sim` without the TLS socket backend, on an unpatched Zephyr. [`native_sim.conf`](../tests/zephyr/ssh_wolf_probe/native_sim.conf)
holds the settings: `CONFIG_POSIX_API=n`, `CONFIG_POSIX_SYSTEM_INTERFACES=y`, no TLS sockets, and the native socket offload, which is
how OpenSSH on the host is meant to reach the image, with `CONFIG_ETH_NATIVE_TAP=n` as upstream's `overlay-nsos.conf` sets it. It uses
Zephyr's minimal C library, and has no file system.

This builds for `native_sim/native/64` on Zephyr v4.4.2. An SSH test has no use for TLS, so these tests do not depend on a patch
that is not stored in this repository. The wolfSSH provider's OpenSSH cases run over the offload.

### The combined image also builds

wolfSSH and the socket backend build together on `native_sim`, with the settings in
[`native_sim_combined.conf`](../tests/zephyr/ssh_wolf_probe/native_sim_combined.conf), on a patched Zephyr.
`CONFIG_POSIX_REALTIME_SIGNALS=y` supplies the `union sigval` that `CONFIG_POSIX_TIMERS` needs.
This probe keeps the board's default TAP Ethernet, whose path to the host needs host privileges, and it is not run.
[The integrated image](ssh-integrated-image.md) runs both over the socket offload.

`CONFIG_POSIX_API=y` is not shown to work.

### A compiler warning with the offload

Zephyr warns of an implicit declaration of `strdup` at `drivers/net/nsos_sockets.c:1556`, with the minimal C library.
On 64-bit `native_sim` that call returns a truncated pointer if a host name lookup returns a canonical name.
The SSH server does not look up names. It is Zephyr's source, so it stays, and a test that resolves names has to allow for it.

## Host tests

| Test | What it holds |
| --- | --- |
| `Ssh.ProviderConformance` | The cases in [`tests/ssh/conformance.c`](../tests/ssh/conformance.c), on the fake provider |
| `Ssh.ConformanceCatchesDefects` | Each of the fake's deliberate defects must fail its named case |
| `Ssh.FakeProvider` | What the fake promises to other tests: a buffer of at least 1 KiB, a failed `send` reported, and key blobs of real size |
| `Ssh.AttachmentDouble` | `crux_ssh_attachment_session()` on the Host double. A test links the double or the table, not both, because each brings a definition of it. |
| `Ssh.CallbackTable` | Every member of the shared table is the named entry point, and a provider accepts it |
| `Ssh.server` | The start and stop behind `<crux/ssh_zephyr.h>` (`src/crux_ssh_server.c`) on the fake provider: each result of the start, the stop and the fingerprint read, and the host key buffer wiped on every path once the provider holds its own copy |
| `Ssh.wait` | The rule that ends each wait of the provider on the clock, against clients that send nothing, never stop sending, or do both |
| `Ssh.cli_stub`, `Ssh.sftp_stub` | The refusing entry points of an image with no command line or no SFTP fail closed |
| `Ssh.access_adapter`, `Ssh.host_key` | The access mapping on the real `crux_access` core, and the host key's way from the credential store, with fake ports. Both also read the reports that the adapter makes to its event port. |
| `Ssh.security_events` | The real provider of the event port on the recording fake of the event contract |
| `Ssh.ProviderTypes` | SSH library names stay in the provider and the file port |
| `Ssh.Boundaries` | `scripts/check-ssh-boundaries.py` |

The cases go through a scripted client (`ssh_test_client.h`), which also supplies the key and address material, because a real library parses what the
fake does not. They are written so that a provider can run them with its own client, following wolfSSH's rules on names and granted requests.

The cases fix the order and content of the calls that the defects cover: password bytes and length, the peer and key on each credential callback with two
connections at once, which refusals count, the handle and attachment each SFTP call receives, and what happens when `stop` or a drop comes during a session.
They do not cover everything a mutation could break. The fake runs every callback on the calling thread, a session callback runs inside `channel_request`,
and it models a signature check by being told the outcome. So they cannot show concurrency, timing, a real signature check or any real protocol behaviour.
[The wolfSSH provider](ssh-wolf-provider.md#results) shows those on `native_sim`, with its own client.

## Evidence and limits

The Host tests above show the contract. Probe images compile and link; they are not run, and sizes are in the [record](ssh-validation.md).
Run time on `native_sim` is in [the wolfSSH provider](ssh-wolf-provider.md#results).
Not shown: stack use, timing, or any behaviour on a board beyond the [template board run](component-readiness.md#template-board-run).

Compiling wolfSSH gives two warnings in `wolfsftp.c` from the vendor source (`maybe-uninitialized` and `unused-variable`).
They do not stop the build, because the module's sources are not under the warning policy for owned code.
