# SSH provider, command line over SSH and integrated image: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2026-12-10.

Reader: someone who checks how SSH was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from those pages, as written, with links adjusted. Small wording edits are in Git history.
It is not the home of current rules: those are on the linked pages.

## From [`ssh-wolf-provider.md`](ssh-wolf-provider.md)

### Opening text

Status: It implements [the SSH provider contract](ssh-provider-contract.md) and the
[CLI and file transfer design](plans/secure-management-cli-sftp-design.md), and does not repeat them. It authorises no
hardware operation. Every run recorded here is on `native_sim` or is a compile for RT1060-EVKB. SSH login and SFTP also ran in the [template board run](component-readiness.md#template-board-run), which this page does not record.
The real command line and SFTP entry points run on this provider in [the integrated image](ssh-integrated-image.md), which is the image to read for a product's composition.

A second change under #192 closes what the first left open: the checks on what a client sends moved into a module that the
Host tests, with fuzzing and mutants, and the host key now comes from the credential store on its PSA ports in a `native_sim`
image, across restarts. See [Wire checks](ssh-wolf-provider.md#wire-checks), [Host key from the store](ssh-wolf-provider.md#host-key-from-the-store) and
[Login limits beside the web](ssh-wolf-provider.md#login-limits-beside-the-web).

### Results

Revision, tools and commands are in the pull request. `scripts/test-ssh-provider.sh` repeats all of this except the OpenSSH 9.9 run, which was by hand: its client is outside the container, and the script needs none. No workflow runs the script: see decision 15.

| Kind | What | Result |
| --- | --- | --- |
| Host | `Ssh.*` CTest, including the access adapter on the real `crux_access` core | All pass |
| `native_sim`, run | The 51 conformance cases of `tests/ssh` on this provider, over real sockets, with the scripted client | 51 pass, and the provider's own host key rules. The earlier failures are [below](#how-the-cases-went-from-red-to-green). |
| `native_sim`, run | `openssh_test.py`, with OpenSSH 9.6 | All cases pass. See the table below. |
| `native_sim`, run | OpenSSH 9.9 on the development machine, through a relay into the container | `mlkem768x25519-sha256`, `curve25519-sha256` and `ecdh-sha2-nistp256` each log in by key |
| RT1060-EVKB, compile only | The test image, without the TLS socket backend | Links: 298,848 B Flash, 703,884 B RAM, of which the test configures a 512 KiB arena |
| Control | `CONFIG_MBEDTLS=y` | Stops at configuration, with the message in `provider_sources.cmake` |

What each OpenSSH case shows, on a real socket:

| Case | Shown |
| --- | --- |
| `host_key_fingerprint_matches_openssh` | The printed fingerprint is what `ssh-keyscan` and `ssh-keygen -l` report, for Ed25519 and ECDSA P-256 host keys |
| `password_login`, `key_login` | Each logs in, the session reports user and role through the attachment, on channel 3, and logs out. Ed25519 and ECDSA keys run no password verifier. |
| `wrong_password`, `wrong_user`, `wrong_key` | Refused, with the same words for a wrong password and an unknown name and the same verifier cost. An RSA key is refused. |
| `attempts_on_a_connection_are_bounded` | Three failures end the connection, of six that the client would have tried |
| `refused_attempts_meet_the_delay` | Six failures, then the **right** password is refused inside the window, with no verification and a delay event. It works once the window passes. |
| `algorithm_list` | The server's `KEXINIT`, read directly, holds exactly the design's lists. No SHA-1, CBC, DES, RC4 or RSA. |
| `each_algorithm_negotiates`, `refused_algorithms_do_not_negotiate` | OpenSSH chooses each listed algorithm when told to, and fails on `aes128-cbc`, `aes256-cbc`, `3des-cbc`, `hmac-sha1`, two `diffie-hellman` groups, `ssh-rsa` and `rsa-sha2-256` |
| `strict_key_exchange` | OpenSSH reports strict ordering. A stray message from a strict client ends the exchange, and the same message from a client without the marker does not, as a control. |
| `connection_limit` | A third client reads "too many connections", no access event runs, held connections stay, and a freed slot works |
| `unauthenticated_time_limit` | A silent client closes about 20 ms after a limit of 1.50 s, and a session may outlast the limit |
| `concurrent_logins_do_not_stall_others` | During a 3 s verification, a key login and its session finish in about 0.2 s and a second password login is refused as busy in under 0.5 s. The first login then succeeds at about 3.1 s. |
| `flood_before_keys_meets_the_login_limit` | A client sending `SSH_MSG_IGNORE` as fast as it can from before the keys ends about 10 ms after a limit of 1.50 s, and another client logs in and finishes in about 0.2 s meanwhile |
| `stop_ends_a_flood` | `stop` returns in about 0.2 s with the flood running |
| `rekey_during_a_transfer` | `RekeyLimit=32K` gives over 20 rekeys while 200 kB goes each way, and the data and exit status arrive |
| `rekey_while_a_shell_waits`, `rekey_while_sftp_waits` | A rekey on a timer does not end a session waiting in `read`, or SFTP waiting for a request |
| `exit_status_survives_back_pressure` | With every third send reporting that it would block, each exit status arrives, and logins, 100 kB out and a 30 kB round trip work |
| `clean_close` | Exit statuses 0, 1, 7 and 255 arrive. 200 kB out, five times, arrives intact and with its status. 50 kB round trip. A terminal is reported with `-tt` and not without. |
| `nothing_is_left_behind` | The heap is the same before and after repeated logins, refusals and dropped connections. After `stop`, 128 B stays allocated. |
| `forwarding_is_refused` | `-R` fails, and `-L` is refused when used |
| `sftp_reaches_the_stand_in` | `sftp_open` and `sftp_close` run once each, and the client stops at the refusing port's first operation |
| `repository_stand_ins_refuse` | With the table as it is in the repository, `exec` and `shell` exit 255, and SFTP ends the connection |

#### How the cases went from red to green

| Step | Observed | Change |
| --- | --- | --- |
| Adapter test on the stand-in | 55 failures | The real mapping |
| Review of `383f0bf`, the cases below added first | Flood: another client timed out, `stop` never returned, a read ran past its timeout through 2,000 packets. Rekey: `cat` and an idle shell ended with status 255. Back-pressure: `exit 7` gave 255. | A receive budget, a worker's success kept as success, and a bounded wait around the end of a session. See decisions 17 and 18. |
| First connection | `socket error` at once | Set the I/O contexts after `wolfSSH_set_fd()` |
| 51 cases, first run | 46 pass | Below |
| Data sent before a session | Connection ended | wolfSSH's rule, so the client holds it. See [Findings](#findings). |
| `sftp_handles_are_per_session` | First connection gone | `session_alive` answered false by default during a slow case |
| `session_alive_belongs_to_its_connection` | First connection gone | The client's keep-busy request had no body |

**What the change narrows.** A malformed blob of an accepted type now counts as a refused attempt with no callback, as an RSA
key does, where before it reached `key_check` and `crux_access` refused it as an unlisted key. A *signed* request with such a
blob therefore no longer writes a delay entry or an access event: [decision 22](#decisions-for-review) lists which event it
was and what that costs. The interface header says so, and the fake provider makes the same check so that the conformance
case holds both.

#### Results of the second change

Revision, tools and commands are in the pull request. Host results ran in the Dev Container image, and `native_sim` results in
the same container on Zephyr v4.4.2 with OpenSSH 9.6p1. CI runs the Host suites. No workflow runs the `native_sim` ones:
decision 15.

| Kind | What | Result |
| --- | --- | --- |
| Host | `Ssh.*` CTest, 22 tests, with `Ssh.wire` and `Ssh.wire_mutations` new | All pass. 22 of 22 mutants killed. |
| Host | `clang-tidy-18` on the wire module, its suite, the fake, the cases and the fault test. `scripts/check-format.sh` with clang-format 18.1.8. | Clean |
| `native_sim`, run | The conformance cases of `tests/ssh` on this provider, now 52 | 52 pass |
| `native_sim`, run | `openssh_test.py`, 27 cases | All pass |
| `native_sim`, run | `openssh_test.py --stored-host-key`, 3 cases on the stored host key image | All pass, three runs |
| `native_sim`, run | `tests/ssh/cli/test-openssh.sh`: the command line of #193 on this provider, and the shell rule | 15 cases pass, and the rule |
| `native_sim`, run | `scripts/test-ssh-sftp-native.sh`: SFTP of #194 on this provider | 28 cases and the idle case pass |
| Control | `scripts/test-ssh-provider.sh --controls`: the Mbed profile | Stops at configuration, as before |

| Step | Observed | Change |
| --- | --- | --- |
| `Ssh.wire` on a module whose every check refused | 102,326 failed checks | The checks |
| `Ssh.wire_mutations`, first run | The original did not link: the Dev Container's Clang 18 has no sanitizer runtimes | GCC when the build's compiler cannot: decision 27 |
| `malformed_key_blobs_are_refused` on the unchanged provider in a `native_sim` image | A trailing byte and a compressed point reached `key_check`. The cross-name cases already stopped. | `crux_ssh_wire_user_key` in the provider |
| The same case, and all others, on the changed provider | 52 of 52 pass, and the 27 OpenSSH cases | |
| `generated_once_then_kept`, control first written with one seed | "two blank disks gave one key" | Another seed for the control: see [Findings](#findings) |

### Wire checks

| Check | Accepts | Refuses, before any Crux callback | Was |
| --- | --- | --- | --- |
| `crux_ssh_wire_user_name` | 1 to 31 bytes with no NUL | Empty, 32 or more, an embedded NUL | The same, inline |
| `crux_ssh_wire_user_key` | `ssh-ed25519` with exactly `string name, string(32)`, or `ecdsa-sha2-nistp256` with exactly `string name, string "nistp256", string(65)` starting `0x04` | Any other name: RSA in all three names, DSA, P-384, P-521, Ed448, security keys, certificates. A blob for another type, another curve, another point length, a compressed point, a byte after the key, a length past the end. | **Narrower.** Only the name and the blob's first string were compared, so a trailing byte or a compressed point reached `key_check`, and `crux_access` then refused it as an unknown key |
| `crux_ssh_wire_exec_command` | One string that fills the request, of at most `CRUX_SSH_WOLF_COMMAND_MAX` bytes, with no NUL | A string that does not fill it, runs past it, is too long or holds a NUL | The same, inline |
| `crux_ssh_wire_subsystem_is_sftp` | Exactly the string `sftp` filling the request | Anything else | The same, inline |
| `crux_ssh_wire_host_key_form` | 64 bytes for Ed25519, 97 bytes for P-256 with the public part starting `0x04` | Another length or type, or a P-256 public part that is not an uncompressed point | Length only. The point's prefix was caught later, when the parts did not agree. |
| `crux_ssh_wire_host_key_blob`, `crux_ssh_wire_fingerprint_text` | The public part alone, as OpenSSH shows it | A buffer too small | The same, inline, with SHA-256 still in the provider |

### Resource use

These are **simulation results only**: a 64-bit image, where each thread runs on a host stack and CPU work takes no simulated time. They rank
choices. They are not figures for a Cortex-M7, whose frames, alignment and crypto paths differ. The provider paints each thread's host stack and
finds the deepest change, because `k_thread_stack_space_get` says nothing on `native_sim`.

Each figure comes from the image's heap statistics and the stack probe, with OpenSSH as the client. Host stack: **13,808 B** at most on a worker, with `exec`, password and both key types, and about the same at every window size. 2,344 B on the listener.

| Window | One idle session | Peak after 300 kB down and 100 kB up | Four sessions at once | One client before keys |
| --- | --- | --- | --- | --- |
| 8 KiB | 12,616 B | 20,872 B | 48,304 B | 44,688 B |
| **16 KiB, the default** | **20,808 B** | **37,256 B** | **81,072 B** | **44,688 B** |
| 32 KiB | 37,192 B | 53,640 B | 146,608 B | 44,688 B |
| 128 KiB, wolfSSH's default | 135,496 B | 151,944 B | 539,824 B | 44,688 B |

So, as the contract's note expected, the window decides the heap of a logged-in session: about one window and 4.4 KiB, and one direction of a transfer about one more window. A 512 KiB arena served four sessions at 16 KiB, and **failed the fourth at 128 KiB**.

**A client that has not logged in can cost more.** It announces a packet of up to 34,988 B before any key exchange, and wolfSSH's input buffer grows to fit, whatever the window. That is more than a logged-in session at the default, and it costs the client nothing. Decision 19 says why the limit stays.

**The rule on these figures is `max_connections` × max(45 KiB, two windows + 5 KiB)**, which is 180 KiB for four connections at the default window. In a 151,552 B arena, three clients before keys made a valid login fail, closed, until they left.

The kernel's report on these stacks would have read 16,344 B free of 16,384 B, because a thread's Zephyr stack sees almost nothing on `native_sim`. The target's stack is the open question, and a CLI or file service adds its own use on top: issue #197 measures it. A worker's 16 KiB default leaves little margin even if a Cortex-M7 build needs only what this 64-bit build does.

### Cost of `mlkem768x25519-sha256`

Measured with `CONFIG_WOLFSSL_MLKEM=y` and `CRUX_SSH_WOLF_OFFER_MLKEM`, on the module's small-memory settings. OpenSSH 9.6 in the container cannot choose it, so OpenSSH 9.9 on the development machine did.

| Measure | `curve25519-sha256` in the same image | `mlkem768x25519-sha256` | Difference |
| --- | --- | --- | --- |
| RT1060 Flash, compile only | 298,848 B (image without ML-KEM) | 306,584 B | +7,736 B |
| RT1060 static RAM, compile only | 703,884 B | 703,884 B | None |
| `native_sim` heap peak, one login | 22,320 B | 25,456 B | +3,136 B during the exchange |
| `native_sim` heap in a session | 22,160 B | 22,160 B | None, though the build adds 1,352 B per session over one without ML-KEM |
| `native_sim` worker stack | 13,152 B | 13,152 B | None seen. `ecdh-sha2-nistp256` was the deepest at 13,600 B. |
| Handshake time | Not measured | Not measured | CPU work takes no simulated time, so it needs a target |

The memory cost looks small. **Time is the unknown**, so it stays off until a target run: decision 12. OpenSSH 10.1's warning stays a known limitation until then.

### Decisions for review

Each was taken without the owner, and the narrower choice was taken where there was one.

| # | Decision | Why | Impact if changed |
| --- | --- | --- | --- |
| 1 | Native Zephyr threads and static stacks in the provider, and no `crux::thread` | The gate record notes that its default of four is too low, and the provider is a port already | A wrapper around `k_thread_create` |
| 2 | Non-blocking socket calls and a poll of at most 50 ms | A worker sees `auth_timeout_ms`, `session_alive` and a stop however quiet the client is. It costs up to 20 wake-ups a second per idle connection. | Socket wake-ups would need a primitive that both the offload and the target stack support |
| 3 | `wolfSSH_CTX_SetChannelReqAnyCb` decides every channel request | It sees the raw request, so an embedded NUL and a subsystem name are refused before wolfSSH keeps them. `pty-req` and `window-change` are accepted with `WOLFSSH_TERM` off, which keeps its terminal code out. | The typed callbacks cannot see a NUL |
| 4 | `sftp_open` runs as soon as the request is granted, before the client's `SSH_FXP_INIT` | A client that never sends it still gets the idle poll and the close. No file operation can come before `INIT`. | It could wait, and a silent client would then hold no file handle |
| 5 | Refusal past the limit is the version line and a plain `SSH_MSG_DISCONNECT` with reason 12, in one non-blocking send from the listener, and the socket stays open for 500 ms, for at most two refusals at a time | The design asks for a disconnect message, and the listener must not wait on a client. A prompt close raced the client's own write, which reset the connection and lost the message in one run. OpenSSH prints "too many connections". A composition counts three more sockets: those two, and a new client that waits for room. | A bare close |
| 6 | A logged-in connection with no session polls `session_alive` every 30 s | The interface names SFTP only, and otherwise an expired session could hold a slot until the client left. The case for `auth_timeout_ms` forbids applying that limit here. | The slot stays held until the client leaves |
| 7 | Only a finished SFTP request resets the SFTP idle timer, and `SSH_MSG_IGNORE` does not, by the loop's construction and with no test of its own | A client cannot defer the poll with traffic that does nothing | None for a normal client |
| 8 | An IPv4-mapped IPv6 address is that IPv4 source for the delay key | Passing its /64 would put every IPv4 client in one bucket | One test |
| 9 | The attachment is taken before the login, and a full pool is a denial with no verification | Nothing is verified that cannot be kept | One line |
| 10 | IPv4 listener only | The test image and the current networking profile have no IPv6. The address and delay code handle it, on the Host only. | A second listener, and tests |
| 11 | The window defaults to 16 KiB | See [Resource use](#resource-use). Transfer speed is for #194 to measure against it. | One setting |
| 12 | `mlkem768x25519-sha256` is off by default | See [its cost](#cost-of-mlkem768x25519-sha256). The design says to declare the OpenSSH 10.1 warning if it is too expensive, and that judgement needs a target measurement. | One setting and one Kconfig option |
| 13 | The server's version string is `SSH-2.0-Crux`, with no library version | It tells a scanner less | One string |
| 14 | `tests/zephyr/ssh_wolf_probe` gains `src/access_refused.c` and three lines of CMake, outside the contract's list for #192 | The entry points now call `crux_access`, so the probe would not link. #193 will meet the same with `crux_cli`. | The probe could link the core and ports instead |
| 15 | wolfSSH stays out of default CI, and no workflow runs `scripts/test-ssh-provider.sh` | `scripts/check-ssh-boundaries.py` forbids a default workflow to select the stack, and #247 owns that rule. Naming the script differently to pass the check would defeat it. | #247 can add this script to its workflow |
| 16 | `tests/ssh/conformance.c` gains two lines beyond the follow-up, so that `session_alive` answers true unless a case says otherwise | A real provider polls during a case that takes its time, and a fake never does. No check changed. | Each SFTP case would set it |
| 17 | `io_receive` hands back after 16 KiB with a 1 ms sleep, as if the socket were empty | wolfSSH loops while the socket has data, so with no budget a sender held off every limit, and every other connection in simulated time. It bounds a connection to about 16 MB/s, more than the target's link. | A bigger budget |
| 18 | While `wolfSSH_stream_exit` runs, a send that would block waits for room, for up to 2 s. It is not retried from the worker loop. | That call stops at the first message that would block, and repeating it would send the status twice. A stop cuts the wait short. A very slow client can hold its own worker for that long, and no other. | None |
| 19 | wolfSSH's `MAX_PACKET_SZ` stays, and the memory rule below allows for it | RFC 4253 section 6.1 requires packets up to 35,000 bytes, and a client announces the size before keys | A lower limit would be a shared setting that refuses a conforming client |
| 20 | **Pre-auth connection exhaustion (CWE-400) is bounded by source, not removed.** With no free slot, a connection that has not logged in makes room for a new client. | [Why this rule](ssh-wolf-provider.md#why-this-rule) | Without it, `max_connections` silent clients refuse every user for `auth_timeout_ms` at a time |
| 21 | The checks on client input move into `crux_ssh_wire.c`, a module with no library type that the provider compiles, and the provider keeps only the calls | The Host can then fuzz the very source the provider runs, under sanitizers and in CI, which a `native_sim` image cannot | The checks stay inline, tested only through a socket |
| 22 | **A user key whose blob is not its type's exact form is refused before `key_check`**, and counts as an attempt on the connection, as an RSA key does | Such a blob can never match a stored key, because `crux_access_key_acceptable` refuses one at `add_key`, so no login is lost, and less unparsed data reaches Crux. **What it costs:** a signed request with such a blob no longer records an event or a delay entry, as one for an RSA key does not: see [the trade-off](#decision-22-the-trade-off). | Pass such blobs to `crux_access` again, for the event and the delay entry, and keep only the type-name check before the callback |
| 23 | The fake provider makes the same check, and its two keys became well-formed blobs with key bytes of zero | The new conformance case must hold for both, and a new fault in the fake shows the case can fail | The case would run on the real provider only |
| 24 | **Replacing the host key is not built.** No command or route calls `crux_credential_key_replace()`. | The design makes it a deliberate, recorded operation, and its permission, confirmation and user guidance belong with the command line and management APIs, not the provider | A command under `access.manage` that calls it and restarts the server |
| 25 | The stored host key runs in the existing test image behind `CRUX_SSH_TEST_STORED_HOST_KEY`, not in the management composition | No TLS socket backend, so no patched Zephyr, and #197 owns the integrated image. The Access ports there stay fakes. | **Since #197:** the provider beside the socket backend and wolfPSA is built on `native_sim`, in [the integrated image](ssh-integrated-image.md), with the host key from the store and the Access ports real. This test image is unchanged. |
| 26 | That image formats a blank disk only when the test passes `format` | So a test can show the store refusing, and no key generated, on a disk that does not mount. A product composition sets its own medium policy. | Always format, as the management composition does |
| 27 | `Ssh.wire_mutations` uses the build's compiler, and GCC where that compiler lacks the sanitizer runtimes, and fails if neither has them | One mutant reads past a buffer without changing a result, so only a sanitizer kills it. The Dev Container's Clang 18 lacks the runtimes, and its GCC 13 has them. | Drop that mutant, or skip the test |
| 28 | `scripts/analyze-host.sh` gains the two new Host sources, add-only | So `clang-tidy` covers them in CI, as it covers the rest of `components/ssh` | They go unanalysed in CI |
| 29 | **The provider reports the limit** through a new optional callback, `auth_limit(context, peer)`, which runs once on the worker when `wolfSSH_accept()` fails with `WS_USER_AUTH_E` before a login and the provider is not stopping (#317) | wolfSSH ends a connection at the limit inside `accept`, in `CountUserAuthFailure` of v1.6.0, and offers no hook. This provider's callbacks never return the hard rejection, and offers no other method, so that error at that point is taken as the limit, except on the two paths named under **Not run**. The callback is optional so that a table without it, and every test table, is unchanged. | The provider counts refusals itself, which would have to match wolfSSH's own count. **Not run:** this path is read from the wolfSSH source and not shown on `native_sim`, which no workflow runs for SSH. It would report a false limit if keyboard-interactive or `WOLFSSH_ALLOW_USERAUTH_NONE` were ever enabled and a callback returned the hard rejection, so a change to those settings must revisit it. **Two more paths could report a false limit, and have not run:** a changed user name, and `user_auth_result` returning `WS_FATAL_ERROR` (as it does when `key_verified` refuses), also end a connection inside `wolfSSH_accept()` before a login. Which error wolfSSH returns on them is not known, and if it is `WS_USER_AUTH_E` the provider reports a limit that was not reached. The case `auth_limit_is_not_reported_for_other_ends` holds both on the fake, and two deliberate defects of the fake (`AUTH_LIMIT_ON_NAME_CHANGE`, `AUTH_LIMIT_ON_VERIFIED_REFUSAL`) show that it can fail. The behaviour of wolfSSH on those two paths stays **unverified** until a `native_sim` image or `scripts/test-ssh-provider.sh` runs it. **The `ssh-rsa` subcase is unverified too:** the case `auth_limit_is_reported_at_the_limit` has a `key_probe` for `ssh-rsa` that reaches the limit through refusals before any callback. It holds only if wolfSSH counts such a refusal as an attempt, which nothing has shown, so a failure there on wolfSSH may be wolfSSH's count and not the report. The conformance cases `auth_limit_*` hold the contract on the fake, and run on this provider with `scripts/test-ssh-provider.sh` when someone runs it. |

> Note, 22 December 2026: decision 7 has changed since. The current rule is in [Waiting for a client](ssh-wolf-provider.md#waiting-for-a-client).

#### Decision 22: the trade-off

For the owner to judge. Each line was checked against the source at this revision.

**What it costs, in detail.** A *signed* request with such a blob, and a name that meets the account rule, used to reach `crux_access_key_is_authorised` as an unlisted key. That wrote a delay entry and emitted `KEY_FAILURE` (`access.key_failed`), or `LOGIN_REFUSED` for an account whose role is missing or that must change its password, or `DELAY_APPLIED` inside a delay window (`components/access/src/access_login.c`, and `adapter_test.c` expects one `KEY_FAILURE` for a signed unlisted key). A name outside the account rule gave `LOGIN_FAILURE` and no delay entry. Now, as for an RSA key, it gives none of these.

| Question | Answer |
| --- | --- |
| Who loses an event? | Only a crafted client. OpenSSH sends the blob of a key it holds, which is always well formed, so it never reaches this refusal. |
| Is the audit gap new? | The class is new, the gap is not. Since #265 the provider refuses RSA, DSA, other curves, security keys, certificates, and an empty, overlong or NUL-holding name before any callback and with no event. At `max_auth_attempts`, a refused attempt that has a callback gets it and its event as usual, and one of these refusals gets neither. #317 changed only how the connection ends: the end now gets `ssh.auth_limit`, also when the attempt that reached the limit was one of these refusals, and any attempt after the limit gets none. That is shown on the fake provider only, and has not run on wolfSSH ([decision 29](#decisions-for-review)). Decision 22, from #192 (PR #292) and before #317, added malformed blobs of the accepted types to that list. |
| Does it open a guessing channel? | No. A malformed blob can never match a stored key, and `max_auth_attempts`, `auth_timeout_ms` and `max_connections` still bound the attempts of one client. What it loses is the shared delay entry, which counts across connections. |
| Does it open an enumeration or timing channel? | No. The refusal comes before any account lookup, whatever the name. |
| How does the web compare? | Its login answers a malformed body with `400 bad_request` and no event. It turns a name that does not fit or holds a NUL into the empty name, which `crux_access` refuses with `LOGIN_FAILURE`, where SSH refuses such a name at the wire with no event. That asymmetry predates this change. |

**Deliberately not built (decided):** a counter or event for refusals before a callback stays unemitted, and the
[event contract](security-event-contract.md#from-the-ssh-adapter-port) marks the case as reserved until the provider can report it. This is the owner's
decision of 2026-11-14 on [Issue #317](https://github.com/wonny-labs/crux/issues/317), option B, and it is not a gap left open. Until then the only trace of a crafted client is
`ssh.auth_limit`, when its refusals reach the limit.

### Findings

From running wolfSSH v1.6.0, for whoever works on this next.

| Finding | Effect |
| --- | --- |
| Channel data before a session request makes `wolfSSH_accept()` fail, because `WS_CHAN_RXD` is not a retry there | The connection ends. OpenSSH does not do this. The conformance client holds such data until the grant, and says so. |
| `wolfSSH_set_fd()` points the I/O contexts at wolfSSH's copy of the socket | Set the contexts after it, or the callbacks read an `int` as a connection |
| An SFTP request with no body ends the session (`SFTP_CheckRecvSz`) | Not a client's normal behaviour. #194's traces should show it if it matters. |
| The key exchange list also holds `ext-info-s`, `kex-strict-s` and `kex-strict-s-v00@openssh.com` | Markers added by wolfSSH. They name nothing that can be negotiated. |
| One run of `openssh_test.py` under the script stopped silently before its first case, and did not recur in nine later runs. The cause is unknown, and fork under emulation on a loaded machine is only a guess | The harness now dumps its stacks and exits after 10 minutes, and runs unbuffered, so that another will say where it was |
| A concurrent password login gets `CRUX_ACCESS_ERR_BUSY`, which is a denial on the wire and counts as an attempt | The contract asks for this. A user can see a refused password while another login is verifying. |
| With one `-seed`, every blank disk of the stored host key image generates the same host key | `native_sim`'s test generator repeats its numbers, as declared. The control in `generated_once_then_kept` uses another seed for that reason. |
| Zephyr's `PSA_CRYPTO` options live in its Mbed TLS module glue, so a workspace without the `mbedtls` module cannot enable wolfPSA, even with `CONFIG_MBEDTLS=n` | The stored host key image needs `west update mbedtls`, which fetches source and builds none of it. `scripts/test-ssh-provider.sh` says so. |
| Before this change, a key blob with a trailing byte or a compressed P-256 point reached `key_check` | Seen as the red run of `malformed_key_blobs_are_refused` on the unchanged provider. `crux_access` refused both, so no login followed. |

The provider wipes a password from wolfSSH's input buffer once the callback returns. That covers the plain text in that one buffer, and no copy that the TCP path or the client keeps.

### What was not verified

| Item | Why |
| --- | --- |
| Anything on a board, stack use on Cortex-M7, handshake time, timing of the verifier | Hardware is excluded |
| Time slicing between workers of equal priority on a target | CPU work takes no simulated time on `native_sim`, so a verifier was modelled with a sleep. The provider refuses to compile without `CONFIG_TIMESLICING` and a `CONFIG_TIMESLICE_SIZE` above zero. Zephyr's default is on, at 20 ms, and a composition should check that it suits. |
| Rekey | **Shown on `native_sim`** with OpenSSH on bytes and on time, for `exec`, a shell and SFTP waiting. Not during an SFTP transfer, not started by the server, and not with PuTTY or WinSCP. |
| Back-pressure on send | **Shown by injection** at every third send, for logins, `exec`, shell input and output, and the end of a session. Not with a real full socket and a client that stops reading, and not in SFTP. |
| Floods | **Shown on `native_sim`** for a sender before keys, against the login limit, another client and `stop`, and for a read's timeout after login. On a target, the budget's effect on throughput and on control work is not known. |
| Arena exhaustion | **Shown on `native_sim`** in a 151,552 B arena: clients before keys can use it up, a login then fails closed, and it works once they leave. wolfSSL's behaviour at each allocation failure was not walked. |
| Room for a new client (decision 20) on wolfSSH | The Host tests run the rule. The `openssh_test.py` cases for it are not in the results above. |
| Real PSA ports, a host key generated and stored through the credential store in an image | **Shown on `native_sim`** for the store's ports on wolfPSA, in the stored host key image. The Access ports there are still fakes, and nothing ran on TF-PSA-Crypto, which has no Ed25519. |
| The provider beside the TLS socket backend and wolfPSA in one image | **Built on `native_sim` under #197**, on a patched Zephyr: [the integrated image](ssh-integrated-image.md). Not built for a board. |
| Replacing the host key, and reading its fingerprint under `access.manage` | Decision 24, and the `device fingerprint` command of the CLI contract |
| How a product composition holds the host key | **Test only here.** `tests/zephyr/ssh_provider/src/main.c` keeps the private key in a static `test_key_t` for the life of the process and never wipes it, because `start()` borrows the bytes until `stop()`. The stored host key path clears its own copy from the store. A product composition, #197, must hold the borrowed key under rules like those for the TLS key's PKCS #8 hand-off of #284, which is still a question for the owner: decision B of [the TLS certificate model](tls-certificate.md). |
| A conformance run that runs no case | Closed: `scripts/test-ssh-provider.sh` accepted `0 cases, 0 failed`, and now requires at least one case. It does not check the count, so a run that lost some cases would still pass. |
| The second change on RT1060-EVKB | **Not compiled.** This workspace has no `hal_nxp`, and fetching it was not worth the disk. The wire module is plain C17 with no platform header. The compile figures above are the first change's. |
| `--measure` after the second change | Not rerun. The wire module allocates nothing. Its object is 1,512 B of text and 64 B of data on `native_sim/native/64`, of which the provider lost the inline checks it replaces. No target size was measured. |
| SFTP file transfer, and the window-full path in the SFTP loop | #194. The port refuses every operation. |
| WinSCP | Needs a Windows host, and belongs to #194's acceptance. Two runs are recorded in [the WinSCP evidence record](evidence/sftp-winscp-runs.md), summarised in [the SFTP design](sftp-design.md#the-first-run). |
| `ssh-audit` | Not installed, and not fetched. The OpenSSH cases read the server's `KEXINIT` directly and test strict key exchange with a control. |
| IPv6 through the provider | Decision 10 |
| `scripts/test-ssh-wolf-settings.sh`, and with it the provider beside the TLS socket backend | This author's workspace is a shallow clone, and the recipe's patch needs blobs it lacks. The probe was built without the backend instead. The independent review measured the probe with a reference to the provider at 426,196 B Flash and 291,028 B RAM. |
| wolfSSH in CI | Decision 15. Host suites run in CI, and the `native_sim` results here are from local runs. |
| OpenSSH 10.1's warning | No such client here. 9.9 was the newest available. |

## From [`ssh-provider-contract.md`](ssh-provider-contract.md)

### Opening text

Status: part of the owner's gate #183, which has passed. It fixes what the SSH, CLI and SFTP session channels share, and [the wolfSSH provider](ssh-wolf-provider.md), the
[command line over SSH](cli-over-ssh.md) and [SFTP](sftp-design.md) now implement it. It authorises no hardware operation.

The evidence is of three different kinds. Host tests run the fake provider and the conformance cases. Build results come
from compiling and linking probe images, which the work of #239 never ran. Statements about wolfSSH behaviour come from reading its
source at v1.6.0 (`8221e4e`). See [Evidence and limits](#evidence-and-limits).

The provider is recorded in [the wolfSSH provider](ssh-wolf-provider.md): what it chose and what ran.

[Issue #317](https://github.com/wonny-labs/crux/issues/317) gives the SSH identifiers an emitter, on the owner's decision of
2026-11-14: option A for `ssh.auth_limit` and `ssh.host_key_missing`, and option B for refusals before a first callback, which stay
unemitted and **reserved**. The adapter does not name the Security event component. It reports to a port, `crux_ssh_access_port_event()`
in [`crux_ssh_access_port.h`](../components/ssh/access/crux_ssh_access_port.h), and an image links one provider of it. The
[event contract](security-event-contract.md#from-the-ssh-adapter-port) has the record of each report.

| Question | Answer |
| --- | --- |
| What is built | The `auth_limit` callback and its entry point, the port and its two providers, the report from the host key load, the fake provider's report of the limit with six deliberate defects, three conformance cases, a Host build of the dropping provider, and the wolfSSH provider's detection |
| What is faked | The Host tests use a recording provider of the port (`tests/ssh/access/ssh_port_fake.c`) and, for the mapping, the recording fake of the event contract. The fake SSH provider decides when the limit is reached. |
| What is untested | The wolfSSH provider's detection of the limit, which `native_sim` would show and no workflow runs ([decision 29](ssh-wolf-provider.md#decisions-for-review)). That includes whether wolfSSH reports a limit that was not reached when a user name changes or `key_verified` refuses, which the case `auth_limit_is_not_reported_for_other_ends` holds on the fake only, and whether it counts a refusal before any callback as an attempt, which the `ssh-rsa` subcase of `auth_limit_is_reported_at_the_limit` needs on wolfSSH. The records in a running image. Anything on a board. |
| Why a callback and not a count in the adapter | The adapter sees only a peer and a name per attempt, with no connection to hang a count on. The provider is where a connection ends. |
| Why optional | A table without `auth_limit` still works, and the connection ends all the same, so a test table and an image with no event core need nothing. The shared table always sets it. |
| Which image gets which provider | `CONFIG_CRUX_SSH` selects `crux_ssh_security_events.c`, and it needs the event core, so a missing core fails at link time. A test image that sets the variables itself links `crux_ssh_access_events_none.c`. Neither is linked into the Host library, so a Host test links its own: `Ssh.events_none` builds the dropping one with no event library, and shows only that it links and returns, since nothing records what it drops. |
| How much one client can record | One `ssh.auth_limit` per connection. A client's reconnecting is not limited, so the bound is the ring's admission of class R records: [the event contract](security-event-contract.md#from-the-ssh-adapter-port). |
| Open | Two gaps need the owner's words, because each is a change to a protected script. (1) `scripts/analyze-host.sh` does not list the new sources, so `clang-tidy` does not cover them in CI. (2) `scripts/check-composition-image.py` does not catch an SSH image that links the dropping provider. Adding the port to its `PORTS` table would be wrong, because `PORTS` is checked against every management image, including those with no SSH. The follow-up needs an SSH-only table, which is new behaviour in a protected script. |

#### Alternatives tested or considered

| Option | Result | Decision |
| --- | --- | --- |
| `CONFIG_WOLFSSH_SETTINGS_FILE`, with wolfSSL unchanged | RT1060 combined image builds: 418,016 B Flash, 219,924 B RAM, when compared with the wrapper. With the callback table added since, 418,116 B Flash. | **Chosen** |
| A Crux `user_settings.h` earlier on the include path, with `#include_next` and `#undef NO_FILESYSTEM` | RT1060 combined image builds: 418,040 B Flash, 219,924 B RAM | Not chosen. See below. |
| `CONFIG_WOLFSSL_SETTINGS_FILE` | Rejected at configuration with the socket backend: a control in the recipe | Not possible |
| Deleting the line in a copy of the module | Built in the first probe | An edited vendor file. Rejected. |

The wrapper was the candidate to test first, and it works. It costs only 24 B of Flash after linking, because the linker drops
what no one calls. It was not chosen for four reasons. The wolfSSL library then compiles its file functions (5 of the 5 checked
names, against none here), so the TLS layer holds direct file code that a later call could reach past the file service. It has
to change the whole image, TLS included, to serve wolfSSH. It depends on include order, and took `BEFORE` on `zephyr_interface` to
take effect. And it removes no step, as `WOLFSSH_ZEPHYR` still needs `CONFIG_WOLFSSH_SETTINGS_FILE` to undefine it.

Flash is higher than the 369,152 B of the first probe. That probe had no Ed25519 or Curve25519, so it could not offer the design's
preferred algorithms, and it also lacked the SFTP `SETSTAT` handlers. RAM includes the same configured 32 KB main stack and 128 KB
allocation arena, so it is not measured use.

#### The mount fallback is not used

[The SFTP design](sftp-design.md) chose the file port and not wolfSSH's own Zephyr mount code (its decision 2), so the wrapper that the mount code would need is not built. It was built once for the target in a scratch copy: 415,384 B Flash, 219,988 B RAM, with `SETSTAT` and `FSETSTAT` compiled out.

#### The combined image also builds

wolfSSH and the socket backend together do build on `native_sim`, with the settings in
[`native_sim_combined.conf`](../tests/zephyr/ssh_wolf_probe/native_sim_combined.conf), on a patched Zephyr. The fix is
`CONFIG_POSIX_REALTIME_SIGNALS=y`, which supplies the `union sigval` that `CONFIG_POSIX_TIMERS` needs. This confirms the Kconfig gap
suspected in #176. It was not run. This configuration keeps the board's default TAP Ethernet, so its path to the host needs a TAP
interface, which needs host privileges. #197 has that still to settle.

`CONFIG_POSIX_API=y` was not made to work. An attempt with `CONFIG_PICOLIBC=y`, the libc the networking tests use, was stopped before
it finished because the settings above made it unnecessary, so that attempt has no result.

#### What is still open

#239 had no evidence that wolfSSH's socket callbacks work over the native socket offload. Its independent review reported that
a review-only server on these settings ran OpenSSH 9.6 through a handshake, password login, key login, `exec` and a shell over the offload. #192 now
shows this with [the design's OpenSSH cases](ssh-wolf-provider.md#results), so the TAP fallback was not needed.

Building with the offload gives a compiler warning from Zephyr: an implicit declaration of `strdup` at `drivers/net/nsos_sockets.c:1556`, with
the minimal C library. On 64-bit `native_sim` that call returns a truncated pointer if a host name lookup returns a canonical name. The SSH
server does not look up names. It is Zephyr's source, so it stays as it is, and a test that resolves names has to allow for it.

### Findings for the provider session

Superseded by [the wolfSSH provider](ssh-wolf-provider.md): the heap and window are in [resource use](ssh-wolf-provider.md#resource-use), the wait while `wolfSSH_stream_exit` runs is its decision 18.

### Host tests

| Test | What it holds |
| --- | --- |
| `Ssh.ProviderConformance` | The cases in [`tests/ssh/conformance.c`](../tests/ssh/conformance.c), on the fake provider: 55 now, and 51 when #239 recorded its results below |
| `Ssh.ConformanceCatchesDefects` | Each of the fake's deliberate defects must fail its named case: 65 now, 60 at #239 |

### Findings for the SFTP session

Superseded by [the SFTP design](sftp-design.md), which settles how a refused `OPEN` reaches the client, what the port must supply (`myFilesystem.h`, `SFTP_GetAttributes`, `SFTP_Name_readdir`) and what `SETSTAT` does.

### Evidence and limits

Recorded on 4 November 2026 at the revision of #239 that added this document, with Zephyr v4.4.2 `dccb095`, `hal_nxp` `7554bc0`, wolfSSL
`3c5eead`, wolfSSH `8221e4e` and Zephyr SDK 1.0.1, in the Dev Container image. Size figures are from the linker memory report.

| Kind | What | Result |
| --- | --- | --- |
| Host | The `Ssh.*` CTest cases, Clang 18 | 9 of 9 pass. 51 cases on the fake, and all 60 deliberate defects caught. |
| Host | The same with ASan and UBSan, GCC 13, because the image lacks the Clang sanitizer runtime | 9 of 9 pass |
| Target compile, not flashed | Combined image for `mimxrt1060_evk@B//qspi`: wolfSSH, SFTP through the refusing port, the callback table and the TLS socket backend | Links: 418,116 B Flash, 219,924 B RAM, of which the probe configures a 32 KB main stack and a 128 KB arena |
| `native_sim` build, not run | `native_sim/native/64`, wolfSSH without the socket backend, on an unpatched Zephyr, with TAP off | Links |
| `native_sim` build, not run | `native_sim/native/64`, wolfSSH with the socket backend, on a patched Zephyr | Links |
| Target build, source check | `scripts/check-ssh-wolf-headers.py` on the target build | 13 wolfSSH sources and 56 wolfSSL headers compared. Only `wolfcrypt/wc_port.h` differs, in `port.c`, `ossh.c` and `wolfscp.c`, by the 16 listed lines |
| Control | `CONFIG_WOLFSSL_SETTINGS_FILE` with the socket backend | Refused at configuration, as Kconfig warnings stop the build |
| Control | The probe with no wolfSSH settings file | Stops at the probe's check that wolfSSH sees `NO_FILESYSTEM` |
| One-off, in a scratch copy, on an earlier revision | The `#include_next` wrapper, and the mount fallback with it, both for the target | Link. Figures above. These are not in the recipe. |

Compiling wolfSSH gives two warnings in `wolfsftp.c` from the vendor source (`maybe-uninitialized` and `unused-variable`). They do not stop the
build, because the module's sources are not under the warning policy for owned code.

Not shown by any of this: that wolfSSH works with these settings at run time, a handshake, a login, a transfer, stack use,
timing, or any behaviour on a board. The review's server run, noted above, is the review's evidence, not #239's. [#192's own results](ssh-wolf-provider.md#results) cover the run time on `native_sim`.

## From [`cli-over-ssh.md`](cli-over-ssh.md)

### Opening text

Status: implemented. The owner approved it in advance under gate #183. It runs with the wolfSSH provider and the real Access core in [the integrated image](ssh-integrated-image.md). It connects the provider interface of [the SSH provider contract](ssh-provider-contract.md) to the session entry points of [the command line contract](cli-contract.md). No board was operated, and nothing here is evidence about one. The later [template board run](component-readiness.md#template-board-run) exercised login and `help`; this page does not record it.

### What is built, faked and untested

| Part | State | Where |
| --- | --- | --- |
| `crux_ssh_cli_shell` and `crux_ssh_cli_exec`, on `crux_cli_run` and `crux_cli_exec` | **Built** | `components/ssh/cli/crux_ssh_cli.c` |
| `crux_ssh_cli_set_provider` | **Built**, and new. See [decision 1](#decisions-for-review-1). | `components/ssh/cli/crux_ssh_cli.h` |
| Refusing entry points, for an image with no command line | **Built** | `components/ssh/cli/crux_ssh_cli_refuse.c` |
| SSH provider on the Host | **Fake**: `tests/ssh/fake_provider.c`, on the calling thread, behind a counting shim | `tests/ssh/cli/ssh_cli_harness.c` |
| Provider for the threaded Host suite | **Double**, with a bounded wait | `tests/ssh/cli/concurrency_test.c` |
| Serial console in the comparison | **Real**, on a scripted Serial | `Ssh.cli_session` |
| Access control | **Scripted** in `Ssh.cli_session`. **Real core with fake ports** in the other suites and in the `native_sim` image. | `tests/cli/fake_access.c`, `tests/access/fake_ports.c`, #192's `test_access_ports.c` |
| wolfSSH provider and OpenSSH | **Real** on `native_sim`, from #265, which is on `main` | `tests/ssh/cli/openssh/` |
| Commands in the `native_sim` image | **Test commands**. No product has `probe-read` or `flood`. | `tests/ssh/cli/openssh/src/main.c` |
| Security event provider | **Connected in the [services image](native-management-services.md) and the [integrated image](ssh-integrated-image.md)**, where `crux_cli_security_events` records. In the image of #267 it only printed, and on the Host it records on a fake. | [The contract](cli-contract.md#connecting-the-real-security-events) |
| A composition that selects SSH | **Built, on `native_sim` only.** `CONFIG_CRUX_SSH` and `CONFIG_CRUX_SSH_CLI` select the entry points with the wolfSSH provider, and [one image](ssh-integrated-image.md) runs this command line over SSH beside the HTTPS web, on the real Access core and the real PSA providers. A product composition and its host key handling are not built. | `zephyr/Kconfig`, `tests/native/management_ssh/`, [the integrated image](ssh-integrated-image.md) |
| Stack use on a Cortex-M7, and anything on a board beyond login and `help` | **Untested.** Login and `help` as an exec command ran in the [template board run](component-readiness.md#template-board-run). | |

### Why the Zephyr shell is not reachable

| Check | What it shows | Result |
| --- | --- | --- |
| `Ssh.cli_session`: 180 generated lines, on a shell with and without a terminal and on exec. Every root command registered under Zephyr's own directories at the pin, every `kernel` and `kernel thread` subcommand, and some lines of the shell's syntax. | `unknown command`, status 127, no handler, an event for each rejected line | Pass |
| `check_zephyr_shell_lines.py`, in `test-compile.sh` | That list equals what the pinned Zephyr registers, so an upgrade has to bring it along | Pass, and an edited list fails |
| The same suite: `help` | Exactly the registry's list, in its order, and Tab and the history keys do nothing | Pass |
| `Ssh.cli_entry_symbols`: `nm` on the entry points' object | They reach only `crux_cli_run`, `crux_cli_exec`, `crux_cli_write_terminal` and `crux_ssh_attachment_session` | Pass |
| `the_zephyr_shell_is_not_reachable` with OpenSSH | 23 of those lines through exec, all 180 through one terminal shell, and no `uart:~$` prompt | Pass |
| `scripts/check-management-shell.py --config --elf` on the running image | `CONFIG_SHELL=n`, no shell symbol, and its sections empty | Pass |

Rule L5 of the command line contract applies to an image that sets `CONFIG_CRUX_SSH`, which now exists, and to one that sets `CONFIG_CRUX_CLI`, as the image here does.

### Results

Recorded in the Dev Container image under emulation, with OpenSSH 9.6p1, Zephyr v4.4.2 `dccb095`, wolfSSL `3c5eead` and wolfSSH `8221e4e`. These are the revisions of this run.

| Kind | Command | Result |
| --- | --- | --- |
| Host, Clang 18 | `ctest --preset host-debug -R '^Ssh\.cli'` | 7 of 7. `Ssh.cli_session` makes 9,367 checks. |
| Host, ASan and UBSan, GCC 13 | The same on a local build with `CC=gcc`, because the image lacks Clang's sanitizer runtime | 7 of 7, and `Ssh.CallbackTable` |
| Host, clang-tidy 18 | The entry points and `tests/ssh/cli/*.c` | No finding |
| Host, ThreadSanitizer | `tests/ssh/cli/test-thread-sanitizer.sh` | Passes in the Host CI job. It cannot run locally, because it cannot map its shadow memory under emulation. |
| CI, at `91439b1` | `host`, `links`, `psa-crypto` and the four Zephyr shards | All pass, including Clang's ASan and UBSan on `Ssh.cli_*`, and `test-compile.sh` with the list check in the `io` shard. CI does not run the OpenSSH script. |
| `native_sim`, real OpenSSH, real provider from #265 | `tests/ssh/cli/test-openssh.sh --all`, on `ea24a94`, which merges `main` at `af4c9e6` | 15 of 15 cases |
| RT1060-EVKB, compile and link only, not flashed or run | `tests/ssh/cli/test-openssh.sh --all`, on `ea24a94`, the same image with #192's `rt1060.conf` | Links: 307,000 B Flash, 703,884 B RAM, which includes the test's 512 KiB arena and 32 KiB main stack. The shell rule passes on the image. |
| `native_sim` and RT1060-EVKB, compile only, no wolfSSH | `tests/ssh/cli/test-compile.sh`, also in the Zephyr CI job | Both build, with the limits' flags on the source, and the shell rule passes on `.config` |

`native_sim` resource use, simulation only and on a 64-bit image: **8,768 B** at most on a worker with a password login, Ed25519 host key, `account list`, `passwd` and 64 KiB of output, and a heap peak of 21,408 B. The figure is for the whole worker, handshake included, and is below #192's 13,808 B, which covers ECDSA too. It does not separate the CLI's part, and it says nothing about a Cortex-M7. The context alone is about 800 B.

#### What the tests can catch

The Host suites first ran against a stand-in that refuses everything: `Ssh.cli_session` reported 1,084 failures of 6,286 checks. Each change below was then made to `crux_ssh_cli.c`, and one or more suites failed.

| Change | Caught by |
| --- | --- |
| Line ends ignore `terminal`, or are always mapped | All three |
| Echo never, or always | All three |
| The shell or exec names the serial channel | All three |
| Exec returns 0 always. The shell returns 0 always, or 1 always. | `session`, `real_access`, and `concurrency` for the shell |
| No `close` on the shell or on exec | `session` |
| Zero session, no channel, no provider or a NULL command accepted | `session` |
| `CRUX_OK` with no byte accepted | `session`, as a hang that the CTest limit ends |
| A timeout read as a failure, or a failure as a timeout | All three |
| A provider with no `read` or no `close` accepted, or a bad one leaving the last in place | `session` |
| A lock held around each session | `session` and `concurrency` |
| One context, or one line-end state, for every shell | `concurrency` |
| The first attachment's session used for all | `session`, `real_access` |

Starting the exec status at 0 did not fail, and is equivalent, because `crux_cli_exec` always sets it. Accepting an over-claimed count survived at first, because the CLI checks most counts too. That led to the case for the CR of a line end, which then caught it.

### Found with #192

Two findings from running the CLI on the provider are fixed in #265, at `800d0af`, so the OpenSSH run of #267 needs that revision or later: a global `worker_stacks` defined by both `crux_ssh_wolf_provider.c` and `thread_native.c`, which stopped an image with `crux::thread` from linking (now `static`), and a `CRUX_ERR_IO` from the provider's `read` when OpenSSH rekeyed during shell input, seen at `383f0bf`, which ended the session (fixed in the provider's rekey handling, and the case `a_rekey_during_input` passes).

### Decisions for review

No owner answer was available for these, so each is the narrow choice.

| # | Point | Choice | Reason | Alternative |
| --- | --- | --- | --- | --- |
| 1 | How the entry points reach the provider's `read`, `write` and `close`. The shared table has `.context = NULL`, and the contract does not say. | `crux_ssh_cli_set_provider()`, a private call that a composition makes before `start()`. Until it succeeds, every session gets 255. | Stays in #193's files, and adds nothing to the shared table | Set `.context` in the table, which is a shared file and would bind the table to one provider |
| 2 | An image with no command line, such as the settings probe, links the table and so the entry points | A composition selects the real ones with `CRUX_SSH_CLI_COMMAND_LINE`. Without it `crux_ssh_cli_refuse.c` links, so `Ssh.cli_stub` and #192's images are unchanged. | The same arrangement as #194's `CRUX_SSH_SFTP_FILE_SERVICE`. It fails closed. | Every image links a CLI core, access and an event port |
| 3 | The Host's `crux_ssh_cli` target, which `Ssh.CallbackTable` links | The refusing sources. The real ones are `crux_ssh_cli_sessions`. | The real ones need a CLI core and access core, and the shared test file cannot be changed to add them | Link them from `tests/ssh/cli` into the table's test |
| 4 | Where a session's `crux_cli_context_t` lives | On the worker's stack | No pool, no lock and no second limit to keep equal to `max_connections`. The CLI owns its clearing. Stack cost is above. | A static pool |
| 5 | Keeping the context the size that the core was built with, on Zephyr, where the composition compiles this source with no `crux_cli_adapter` target | `sources.cmake` copies `CONFIG_CRUX_CLI_LINE_MAX` and `CONFIG_CRUX_CLI_TOKENS_MAX` onto the source. `test-compile.sh` checks the flags, and the image raises the limit to 400 and runs a line of that length. | A mismatch overruns memory with no error | The composition's own definitions, which are a shared file |
| 6 | A session that cannot start | 255, and the channel is not touched, not even `close` | The provider ends the connection in any case, and the contract gives 255 to anything out of range | Status 1 with `session ended` |
| 7 | Shell exit status at client EOF | 1, as the contract's snippet has it | Only a logout is clean. `printf 'status\n' \| ssh -T host` therefore reports 1, so scripts should use exec. | 0 |
| 8 | `close` | Called once before returning on every session that started | The contract says that #193 uses it, and EOF then precedes the exit status | Leave it to the provider's end of connection |
| 9 | History, which the issue names | None, as accepted rule L6 says | It cannot hold a secret if it does not exist | |
| 10 | Where the list of Zephyr shell commands comes from | Generated lexically from the pinned Zephyr by `check_zephyr_shell_lines.py`, and checked in the Zephyr job. It covers `subsys`, `drivers`, `kernel`, `lib`, `arch` and `soc`, and not modules outside the Zephyr tree. | A list from memory missed `rem`, `app`, `zyclictest` and most of `kernel`. A macro of another name is still missed, and `Ssh.cli_entry_symbols` and the image check do not depend on the list. | Asking a shell-enabled build, which needs that build in the check |
| 11 | Echo of a byte above 0x7F, including 0x9B, the first of the #181 follow-ups | Declared and pinned as the same as serial. `components/cli` is not in this issue's files. | The bytes are the client's own, and go back to it alone | Refuse them in `cli_input.c`, for both channels, in #181's follow-up |
| 12 | Files outside the contract's list for #193 | This document, the #193 passages of `docs/cli-contract.md`, one row of `docs/ssh-provider-contract.md`, a paragraph in `tests/README.md`, one step each in `zephyr.yml` and `host.yml` | A design document is required. Scripts live under `tests/ssh/cli/`, because `scripts/test-ssh*.sh` belong to #192. | |
| 13 | `tests/cli/ssh_shape.c` and its stand-in | Left alone | Not in this issue's files, and it still tests the transport's shape | Remove it in a later clean-up |
| 14 | OpenSSH case in CI | None. `test-openssh.sh` is local, as #192's script is. | `scripts/check-ssh-boundaries.py` keeps the optional stacks out of default workflows. `test-compile.sh` runs in CI because it needs no wolfSSH. | #247 can add it |
| 15 | `CONFIG_CRUX_CLI_LINE_MAX`, which can reach 4096, and grows a context on a fixed worker stack | `crux_ssh_cli.c` refuses to compile above `CRUX_SSH_CLI_LINE_MAX_ON_STACK`, 1024 by default. A composition raises the worker's stack first, then this. `Ssh.cli_line_at_the_stack_bound` and `Ssh.cli_line_over_the_stack_bound` hold it. | A stack overflow on a target can be silent. The value of 1024 is a judgement, not a measurement, because Cortex-M7 stack use is unmeasured. | Only stating it |
| 16 | A build with the command line that lacks a target these suites need | `tests/ssh/cli/CMakeLists.txt` stops at configuration. A build that deselects the CLI, Serial or Thread says so and carries on. Only the second path has run, with `CRUX_BUILD_CLI=OFF`. | A silent skip would pass having shown nothing, and a deselected build is a supported configuration | Failing both |

### Not verified

- Anything on a board, timing, or the worker's stack on a Cortex-M7.
- WinSCP, or any SSH client other than OpenSSH 9.6.
- A key login through the CLI at the time of #267: its cases use passwords. The integrated image of #313 later ran an Ed25519 key login of `admin` through the CLI (`case_ssh_cli`, [results](ssh-integrated-image.md#results)). The SSH provider has no route that registers a user key; the `account key` commands do ([contract](cli-contract.md#account-commands), [Issue #318](https://github.com/wonny-labs/crux/issues/318)).
- A rekey started by the server, or with any client but OpenSSH. Rekeys that OpenSSH starts pass, both during output and while a shell reads, in `a_rekey_during_output` and `a_rekey_during_input`. The independent review measured stack peaks with a rekey of 10,152 B with an Ed25519 host key and 11,232 B with an ECDSA one. Those are its figures, and #267 did not repeat them.
- `window-change` over the wire: the Host covers it through the fake, and it has no effect by contract.
- The `ssh.*` security events: the CLI's own events run on the real provider in the [services image](native-management-services.md) and the integrated image. `ssh.auth_limit` and `ssh.host_key_missing` are emitted by the access adapter ([Issue #317](https://github.com/wonny-labs/crux/issues/317), [contract](security-event-contract.md#from-the-ssh-adapter-port)) and tested on the Host and on the fake provider. The wolfSSH provider's report of the limit and the records in a running image have not run. A refusal before a callback stays reserved, with no event.
- The OpenSSH and target results on any revision after `ea24a94`, where they last ran. CI does not run that script.

## From [`ssh-integrated-image.md`](ssh-integrated-image.md)

### Opening text

Status: The integration that [the wolfSSH provider](ssh-wolf-provider.md#decisions-for-review) (decision 25) and
[the command line over SSH](cli-over-ssh.md) left open: the provider beside the TLS socket backend and wolfPSA in one image, selected by a
Kconfig symbol, on the real Access core and the real PSA providers. It authorises no hardware operation, and **nothing here ran on a
board**. Every result is from `native_sim`, which uses the host's TCP stack through the socket offload and the simulator's clock.
[Real here means](psa-crypto-design.md#what-real-means-on-native_sim) that the protocols and algorithms run for real, and not that any
secret is safe.

#197 stays open. Control jitter, the sizing of the web defaults of #184 and physical evidence are still to do: see
[What was not verified](ssh-integrated-image.md#what-was-not-verified).

The guards were each broken on purpose: turning the C `#error` into a warning, and removing the CMake test-image check, failed
`check_ssh_guard.py` with "not refused", and the restored files pass. The script needs only `cmake` and `cc`, so it runs on any host.

### Results

Host: Apple silicon, Docker with an `amd64` Dev Container image under emulation, Zephyr v4.4.2 with the TLS socket patch,
OpenSSH 9.6p1, curl 8.5 and OpenSSL 3.0.13. **The wall times below are not a target's.** `native_sim` gives CPU work no simulated time, and the
container is emulated and shared, so they only compare one run with another, and they moved by up to a factor of two between runs of the same revision (the idle HTTPS call read 0.18 s in one run of #313 and 0.26 s in the run below). The figures and the revision: one run of `scripts/test-ssh-integrated.sh all` at `22dafed`, 86 checks. Sizes belong to the revision. The heap peak read 97,496 B in two runs of #313 and 100,448 B in a third, so read it as a size class.

| Kind | What | Result |
| --- | --- | --- |
| Baseline | `management_services`, Wolf profile, built and run unchanged before this work | 0 failures, 72 checks |
| `native_sim`, run | `tests/native/management_ssh/driver.py` | 0 failures, 86 checks, over 11 cases: [below](ssh-integrated-image.md#what-the-tests-run) |
| `native_sim`, image check | `scripts/check-composition-image.py --services --profile wolf` on the integrated image | 50 symbols from their real sources, no test double, 12 routes and no other, one HTTP service |
| Host | `check_ssh_guard.py` | Passes. Two mutants of the guards fail it. |
| Host | `scripts/check-ssh-boundaries.py`, `scripts/check-format.sh` with clang-format 18 | Pass |
| Control | `scripts/test-ssh-integrated.sh build`: `CONFIG_MBEDTLS=y`, and `CONFIG_CRUX_SSH=n` | Each stops at configuration, for its reason |
| Kconfig | `tests/native/web_http`, no wolfSSH in the workspace | Configures with no warning and no `CRUX_SSH` in `.config` |
| Try it yourself | Every command block of the section, run as written by a script that reads them from this file, except the build block, which `scripts/test-ssh-integrated.sh build` had run, and the browser step | Pass: the shell, a command, the viewer's 127, SFTP put and get with `diff`, and the `curl` login and calls |
| Not run | This image on a board or RT1060-EVKB, a browser, WinSCP, PuTTY. SSH login and SFTP ran in the [template board run](component-readiness.md#template-board-run). | |

#### Flash, RAM, stacks, sockets and heap

These are `native_sim` 64-bit figures, which rank choices and are not a Cortex-M7's.

| Measure | `management_services`, Wolf | Integrated image | Note |
| --- | --- | --- | --- |
| Text | 719,118 B | 814,046 B | +94,928 B: wolfSSH, the provider, the entries, the file port |
| Data | 21,698 B | 22,402 B | |
| Bss | 561,384 B | 1,432,416 B | +871,032 B, of which 786,432 B is the arena going from 256 KiB to 1 MiB, so that the run shows use and not a limit |
| Heap peak, all of it | Not recorded | 97,496 B | The whole run, TLS and SSH together, with every load below. After the load, 616 B stay allocated. |
| SSH worker stack, used | | 9,216 B of 16,384 B | Deepest on a worker, with `ecdh-sha2-nistp256`, Ed25519, SFTP and the CLI. [#192's probe image](ssh-wolf-provider.md#resource-use) measured 13,808 B with `exec` and every key type, so **the stack stays an open question for a target** |
| SSH listener stack | | Not read | The probe reads a finished listener only |
| Configured stacks | | HTTP server 4,096 B, SSH workers 4 × 16,384 B, SSH listener 4,096 B, Crux threads 8 × 8,192 B | `native_sim` cannot report a Zephyr stack's use |
| Sockets at rest | 1 listener | 2 listeners | The process holds exactly ports 2222 and 18242 |
| Sockets, four SSH shells | | 6 | Two listeners and four connections. `CONFIG_ZVFS_OPEN_MAX` is 48. |
| Sockets, peak under load | | 5 | |
| Host threads | | 13 at rest, 17 with four SSH shells, 15 at peak under load | |

RT1060-EVKB Flash and RAM for this image are **not measured**: it is a `native_sim` test image by construction. #192 compiled its own test
image, without the socket backend, at 298,848 B Flash and 703,884 B RAM, and #194 and #193 add to it.

#### Interference between the listeners

| Situation | Observed | Verdict |
| --- | --- | --- |
| Load on every listener at once: 12 HTTPS calls, 8 CLI commands, 4 SFTP put, get and remove of 48 kB | Every operation succeeded. HTTPS median 0.32 s loaded and 0.26 s idle, CLI 0.39 s and 0.37 s, SFTP 0.80 s and 0.72 s. The sockets returned to 2, and 616 B of the heap stayed allocated at rest after the load. No baseline was taken before it. | **No interference seen.** Simulated CPU work takes no time, so this shows no failure and no starvation of a thread, and says nothing about a CPU's contention. |
| Four silent clients hold every SSH slot | HTTPS login and call 0.62 s. A real SSH user is refused until the clients leave (`auth_timeout_ms`). | **HTTPS is not affected.** The SSH refusal was measured before [decision 20](ssh-wolf-provider.md#room-for-a-new-client) made room for a new client. |
| Three silent clients on the HTTPS port | An SSH command 0.21 s. An HTTPS request answered after 5.5 s. | **The web's own limit**: each silent TLS client costs the server thread its handshake limit, 2 s. **SSH is not affected.** |
| Failed SSH logins, then a web login from the same address | The web login succeeded each time | No interference seen, though both use one delay table |
| A web login when the table is full | 503 busy | **Shared slots**: see above |
| A web login with three SSH shells of the account open | The oldest SSH shell ended | **Shared account cap**: a user can lose an SSH session by logging in on the web |

### Decisions for review

Each was taken without the owner, and the narrower choice was taken where there was one.

| # | Decision | Why | Impact if changed |
| --- | --- | --- | --- |
| 1 | The symbols of [the table above](ssh-integrated-image.md#selecting-ssh-the-kconfig-symbols), and `CONFIG_CRUX_SSH` as the selector, with no `crux::ssh` target | The web adapter's pattern, and `check-ssh-boundaries.py` holds SSH private. They are new public configuration names, which `CONTRIBUTING.md` says to review. | Renames before any consumer uses them are free |
| 2 | `CONFIG_CRUX_SSH` depends on `NET_SOCKETS`, not `NET_TCP`, and the composition stops when the symbol dropped out | An image on offloaded sockets has no `NET_TCP`, and Zephyr only warns about an unsatisfied dependency | A target image keeps `NET_TCP` through its sockets anyway |
| 3 | The wolfSSH sources keep their own warnings, with `-Wno-error` on those files only, set by `crux_ssh_wolf_settings()` when `CONFIG_CRUX_SSH` is on | An application that builds `app` with `-Werror` would otherwise stop on wolfSSH's own unused parameters, as this image's first build did. wolfSSH 1.6.0 is unedited, and Crux's own sources, built apart, keep `-Werror`. | A separate library for wolfSSH, which the module would have to provide |
| 4 | The image is a declared test image, and the host key is in test form with three guards | See [the declaration](ssh-integrated-image.md#the-test-image-declaration) | |
| 5 | The session capacity of the shared Access table, 7 network slots, is not changed | It is the Access contract's default, and the right numbers depend on how many web users and SSH sessions a product expects. **Owner decision**: `CRUX_ACCESS_SESSION_MAX`, `CONFIG_CRUX_SSH_MAX_CONNECTIONS` and the idle limit, and whether an abandoned web session should end sooner than 15 minutes. | One setting each |
| 6 | The file service's area in this image allows managed and direct writes, 64 KiB a file, 256 KiB an area, 16 entries and `.filepart` | A managed-only area refuses every SFTP write. The partition is 512 KiB. | The services image keeps its own area: the change is behind `CRUX_NATIVE_MANAGEMENT_SSH` |
| 7 | The image ends the cases' three test sessions before it reports ready | They would take three of the seven slots for ever. The services image is unchanged. | The first run's 503 would return |
| 8 | **The Wolf profile only.** The Mbed profile cannot carry SSH. [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md) later changed this. | wolfSSH needs wolfSSL, and two TLS stacks in one image are not a supported composition. `provider_sources.cmake`, `zephyr/CMakeLists.txt` and `ssh.cmake` refuse it, and the control shows the message. | A wolfSSH on Mbed TLS would be a new provider |
| 9 | `scripts/test-ssh-integrated.sh` is a new file in the protected `scripts/`, and no workflow runs it | A new check script is allowed within the task. Naming it in a workflow would break `check-ssh-boundaries.py`, which keeps wolfSSH out of default CI (decision 15 of the provider). **Owner decision**: whether and how to wire it into a workflow that already has the secure management group. | |

**Owner decisions that this work lists and does not take:**

| Decision | Why it is open |
| --- | --- |
| How a product holds the host key for the provider, and wipes it | `start()` borrows the bytes until `stop()`. This image keeps them in a static buffer. A product needs a rule like the TLS key's hand-off of #284. |
| Showing the host key fingerprint to a user with `access.manage`, and replacing the key | The `device fingerprint` command of the CLI contract is not built, and nothing calls `crux_credential_key_replace()` ([decision 24](ssh-wolf-provider.md#decisions-for-review)) |
| The slot numbers and the abandoned session rule | Decision 5 |
| Whether this script runs in a workflow | Decision 9, and `.github` is protected |
