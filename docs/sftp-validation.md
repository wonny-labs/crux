# SFTP: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2026-12-10.

Reader: someone who checks how SFTP over the file service was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from those pages, as written, with links adjusted. Small wording edits are in Git history.
It is not the home of current rules: those are on the linked pages.

## From [`sftp-design.md`](sftp-design.md)

### Opening text

Status: implemented. It runs on Host, on `native_sim` against the provider of #192, and in [the integrated image](ssh-integrated-image.md). The owner approved this work in advance under [gate #183](https://github.com/wonny-labs/crux/issues/183#issuecomment-6617722497). It authorises no hardware operation.

This document says what is built, what is faked, what is untested, and which decisions were taken for lack of an answer. The evidence is of six kinds, and none implies another.

| Kind | What ran | What it shows |
| --- | --- | --- |
| Host, fake provider | `Ssh.sftp`, on the real file service and Access core, with fake File and crypto | What the port owes the file service |
| Host, real wolfSSH | `scripts/test-ssh-sftp-openssh.sh`: OpenSSH 9.6 against the unedited wolfSSH handlers on Linux, through the real port and file service, on the Linux File provider | That the port works with the real handlers and a real client. **The server stands in for the provider** |
| `native_sim`, real provider | `scripts/test-ssh-sftp-native.sh`: OpenSSH 9.6 against the provider of #192, merged in #265, the real access adapter, the port, the file service, and real FatFs over a RAM disk | The acceptance path of #194. **Run on this branch with `main` merged**: 28 cases and the idle case pass. Access ports and the host key are test ones |
| Target compile | `scripts/test-ssh-wolf-settings.sh` and `scripts/test-ssh-sftp-compile.sh` | That it compiles for RT1060 and `native_sim`. Nothing ran |
| Read from source | wolfSSH v1.6.0 `8221e4e`, WinSCP `246bbd4` | What each of them should do. Each statement says so |
| A recorded WinSCP run | WinSCP 6.7 on Windows 11, over a network, against the `native_sim` image of `main` (`f15f69a`), test accounts, a RAM disk and test Access ports. Evidence: three WinSCP 6.7 Debug 1 logs of the run of 7 November 2026, the tester's report with screenshots, server-side records, and the author's investigation, kept as unpublished notes. **None of it is published**; the comments on #194 summarise the tester's report | What WinSCP sent and showed in that run, **as the author read it**. A second short run with keepalive on is recorded without a WinSCP log. One client version, no board. See [the first run](#the-first-run) |

**OpenSSH on `native_sim` passes on `main`**, through the provider of #192 as merged in #265 (`af4c9e6`): 28 cases and the idle case. See [Acceptance](#acceptance).

### The decision for the refusals with no event (#270)

Note: the owner's decision of 2026-12-01 supersedes the "not yet met" text below. The table is accepted row by row, and the remaining criteria of [Issue #270](https://github.com/wonny-labs/crux/issues/270) stay open.

On 2026-11-14 the project owner accepted a direction as recommended (the recommendation: no event with a recorded reason for a refusal that is an ordinary client's behaviour or that stops before the port, and one new rate-limited event for a session's bound of open files or listings). The table below applies that direction to each row of the issue. **It is a proposal that was reviewed independently, row by row (#411); the owner accepted the direction, not each row.** It changes no code and adds no identifier; the identifier of row 6, its class and its rate behaviour are decided in the pull request that implements it, together with the security event contract.

| # | Refusal (the issue's row) | Decision | Reason recorded |
| --- | --- | --- | --- |
| 1 | A path in an area that does not exist, including a refused name there | No event | No area exists to record it against, and the contract gives the same result as for a hidden area |
| 2 | `REMOVE`, `RENAME` or `OPEN` of the root | No event | No area to record it against; the root is not an area, and no rule of an area was broken |
| 3 | `RENAME` across areas the session can see | No event | An ordinary client's request, and `crux_file_service_rename` takes one area. No permission was crossed |
| 4 | `OPEN` with flags that have no service mode, in an area the session can see | No event | An ordinary client's request, not a permission |
| 5 | `OPEN` of an area the session can see, and `OPENDIR` of a file | No event | wolfSSH stops the first before the port, and no rule was broken in either |
| 6 | Past a session's bound of open files or listings (`CRUX_SSH_SFTP_FILES_MAX`, `DIRS_MAX`), in an area the session can see | **One new rate-limited event** | The bound is per session, but a handle that a session holds keeps its listing, its reservation or its busy name from other clients, so the operator needs to see it. Rate limiting keeps one client from filling the event ring. Class, rate and name are set with the contract |
| 7 | The service's pools, reservations and a busy name or listing (`ERR_NO_RESOURCES`, `ERR_BUSY`) | No event | A transient resource condition and not a refusal of a right. The contract gives it no event, and an event for each one could fill the ring. Row 6 only partly covers it: it fires at a session's own slot bound, and a session below that bound can still use up a small pool |
| 8 | A limit or a sparse write (`ERR_LIMIT`, `ERR_OUT_OF_RANGE`) | No event | An ordinary client's request against a declared limit. The contract gives it no event |
| 9 | A write to a read-only area, or a write mode the area does not offer | No event | The file service contract: the session holds what was checked, and the area's declaration is not a refusal of the session |
| 10 | `MKDIR` and `RMDIR` in an area the session can see, with a name the rule accepts | No event | The operation does not exist, and a name the rule refuses already records `file.name_rejected` |
| 11 | `SETSTAT` with a size or an owner | No event | wolfSSH stops it before the port. An event would need a wolfSSH patch, which is a separate decision that was not taken |
| 12 | `SYMLINK`, `READLINK` and other requests with no handler | No event | No port call exists. The same separate decision |
| 13 | A path of 256 bytes or more | No event | wolfSSH stops it before the port. The same separate decision |

What the table leaves open: a wolfSSH patch for rows 11 to 13 (not decided), and whether the web adapter, which has no file routes yet ([#188](https://github.com/wonny-labs/crux/issues/188)), must follow the same decisions when it gets them (it must: the issue asks the two adapters to behave the same for what they share). The criterion of #270 "each row has a recorded decision" is **not yet met**: the owner accepted the direction, not each row, so it needs the owner's decision on this table row by row, or a follow-up that records it. The criteria about a new identifier, its test and the adapters belong to the implementation of row 6.

### How this fits the provider of #192

Read from `crux_ssh_wolf_provider.c` as merged in #265 (`af4c9e6`), and run through it on `native_sim`. Nothing here asks for a change to it.

| Item | What the provider does | Why it matters here |
| --- | --- | --- |
| When `sftp_open` runs | As soon as `wolfSSH_accept` has recorded the request, and before `INIT` is answered | The handle is set before the loop, so that no request reaches the port without it. The Linux proof server opens after `accept` returns, which also works, as `wolfSSH_accept` answers `INIT` itself and a second `wolfSSH_SFTP_accept` would return `WS_FATAL_ERROR` with no error set |
| Order at the end | `wolfSSH_SFTP_free`, then `wolfSSH_SetFilesystemHandle(NULL)`, then `sftp_close`, then later `wolfSSH_free` | wolfSSH closes what the client left through the port, with a good handle, and the header's rule holds |
| Channel window and packet | 16 KiB each, by default | Below `WOLFSSH_MAX_SFTP_RW`. WinSCP sizes a read by throughput up to the channel's packet (`SftpFileSystem.cpp:2243`), and a `READ` above 32768 makes wolfSSH return with no status (`wolfsftp.c:4650`), which ends the session. **A composition must not raise the packet above 32768** |
| A window smaller than a reply | OpenSSH asks for 32 KiB blocks, and a 1 MiB transfer passes both ways | So the `WS_WINDOW_FULL` path in `serve_sftp`, which #192's document says had never run, must have run in these cases. No counter shows it |
| `wolfSSH_SFTP_read` failing with nothing to send | Ends the connection | Some requests with a long path come back this way: see [long paths](sftp-design.md#long-paths) |
| Receive budget | A receive returns would-block after 16 KiB while data waits, and sleeps 1 ms. At `native_sim`'s 100 Hz that is a 10 ms tick, about 1.6 MB/s of what the server receives | A 1 MiB upload ran at 0.62 to 0.77 MB/s, under the budget, and a download at 4.0 to 6.6 MB/s, above it, because the server then receives only requests. Simulation figures only. Why uploads reach about half the budget was not isolated |
| `session_alive` | Polled each `io_timeout_ms` with no request | `idle_session_ends_and_activity_does_not`, with a 4 s limit |
| `max_connections` | The image uses 4 | `CRUX_SSH_SFTP_SESSIONS_MAX` is 4, and a composition keeps it at least as large |
| `CRUX_SSH_SFTP_FILE_SERVICE` | The composition sets it before including `wolf_ssh_settings.cmake` | Without it SFTP is refused, and #192's own image, with its stand-ins, is unaffected: its `sftp_reaches_the_stand_in` and `repository_stand_ins_refuse` still pass with this branch merged |

> Note, 22 December 2026: the rule for `session_alive` has changed since. The current one is in [How this fits the wolfSSH provider](sftp-design.md#how-this-fits-the-wolfssh-provider). The case `limits_hold_whatever_the_client_does` for it passed on Linux at `5d113305`, through `scripts/test-ssh-sftp-native.sh` and `scripts/test-ssh-sftp-openssh.sh`.

#### Simulation figures

From the image's heap statistics and #192's stack probe, over the 28 cases on `main`, the same as before #265 merged. **`native_sim` only: a 64-bit image, with a host stack under each thread.** They say nothing about a Cortex-M7, and FatFs with `CONFIG_FS_FATFS_LFN_MODE_STACK` adds its own use there.

| Measure | Result |
| --- | --- |
| Host stack, deepest on a worker | 8,768 B, with key login and every SFTP path above |
| Heap peak, with up to four connections | 92,560 B, in a 512 KiB arena, at a 16 KiB window |
| Heap with no client, before and after | 728 B both times, which the script checks |

### WinSCP

**A first run of WinSCP 6.7 is recorded**: see [the first run](#the-first-run), and [predicted and observed](evidence/sftp-winscp-runs.md#predicted-and-observed) for what matched and what did not. It is one run of one client version on `native_sim`, and several things were not run. The table below was read from WinSCP's source at `246bbd4` before the run (`source/core/SftpFileSystem.cpp` unless named), and each request sequence in it is replayed over real OpenSSH in `tests/ssh/sftp/openssh/cases.py`, on Linux and on `native_sim`. A replay shows that the server answers those requests as expected, and it cannot show what WinSCP then does. The run could, for the cases it covered.

#### The first run

Two runs of WinSCP 6.7 (build 17845) on Windows 11 are recorded, on 7 November 2026, against the `native_sim` SFTP image of `main` (`f15f69a`) over a network, with test accounts, a RAM disk and test Access ports. Nothing ran on a board. **The record, with every table and the predicted-and-observed comparison, is [the WinSCP evidence record](evidence/sftp-winscp-runs.md).** No log or screenshot is published, because they hold the tester's account, host and path names, so a reader cannot check these statements against them.

| Run | What it showed | Where |
| --- | --- | --- |
| First, keepalive off, idle limit 900 s | As the administrator: connect, list, upload, download (content identical), rename, delete all work. A name outside the rule and every read-only refusal show WinSCP's generic error dialog with code 4. A write-only role cannot list, and WinSCP shows `Error listing directory` after a successful upload. Dates show as `30/12/1899`. An upload past the per-file limit drops the session. | [First run](evidence/sftp-winscp-runs.md#the-first-run), [predicted and observed](evidence/sftp-winscp-runs.md#predicted-and-observed) |
| Second, keepalive on, idle limit 120 s | An idle connection still ended at the idle limit. For the first connection the tester reported a lost-connection message and a reconnection a few seconds later. No WinSCP log was captured. | [Second run](evidence/sftp-winscp-runs.md#a-second-run-with-keepalive-on) |
| Write-only role | After a successful upload the error comes after `Transfer done`, so the upload succeeded. | [Write permission alone](evidence/sftp-winscp-runs.md#a-session-with-write-permission-alone) |
| A name outside the rule (F4) | A name with a space and a Korean name were refused with code 4 and the generic dialog. | [F4](evidence/sftp-winscp-runs.md#a-file-name-outside-the-rule-f4) |

**Not run:** download and delete as the write-only role, an upload of 100 KiB or more by that role, a rekey, two clients at once, any other WinSCP version or Windows client. The limit that ends a session is in [the next sections](sftp-design.md#an-upload-past-the-per-file-limit-with-winscp).

### What is faked and what is untested

| Item | State |
| --- | --- |
| The provider | Faked on Host. On Linux, the proof server has its own loop. On `native_sim`, the real one, as merged in #265 |
| Authentication | Real key login on `native_sim`, through the real adapter and `crux_access`, on #192's test ports: a RAM store, a test random generator, and no PSA. On Linux, the proof server accepts every key and takes a session from the user name, with fake crypto |
| Host key | A test key generated at each boot, on `native_sim`. A file on Linux |
| Medium | Fake File in `Ssh.sftp`, the Linux File provider in the Linux run, and real FatFs over a RAM disk on `native_sim`. No card |
| What the cases see of the medium | On Linux, the directory itself. On `native_sim`, the same server's answers, to an account that may read each area |
| WinSCP | One run of 6.7 on Windows 11, and a second short run with keepalive on: see [the first run](#the-first-run) and [the second](evidence/sftp-winscp-runs.md#a-second-run-with-keepalive-on). Not run: download and delete as the write-only role, an upload of 100 KiB or more by that role, a rekey, two clients at once, any other WinSCP version or any other Windows client. Keepalive on was run once, without a WinSCP log and without decoding its packets. The cause of the drop past the per-file limit is open |
| Composition | The acceptance image of #194 is a test one that does not use #242's composition. [The integrated image](ssh-integrated-image.md) of #313 composes SFTP with HTTPS on real PSA providers on `native_sim`. No product composition holds this yet |
| The target | In the [template board run](component-readiness.md#template-board-run): put, list, get, read-only logs and a refused write. Stack and heap are not measured (see that row) |
| Concurrency | Two sessions at once were held open in the cases, but nothing stresses a race |
| Stack and heap on a target | Not measured. See [the simulation figures](#simulation-figures) |
| Throughput | On `native_sim` only: see [the receive budget](#how-this-fits-the-provider-of-192). Not on a target |
| Power loss | Not measured. Direct writes promise nothing across power loss, as the file service says |
| Leaks | ASan and UBSan ran during the Linux cases, but that server is killed, so no leak check runs at its end. On `native_sim` the heap comes back to its baseline |
| The `crux_ssh_callbacks` table on the real operations | Not linked on Host, as it needs a composition. `Ssh.CallbackTable` links the refusing ones |

What the log shows (WinSCP 6.7 Debug 1 log, run of 7 November 2026, log B):

| Observation | Value |
| --- | --- |
| File | 2,077,166 bytes, uploaded to a `.filepart` name, which is the path for 100 KiB or more |
| Limits | 1 MiB per file, 3 MiB per area, 16 entries per area. The `data` area declares `.filepart` as its partial suffix |
| WinSCP's writes | `SSH_FXP_WRITE` of 16,336 bytes each, up to 5 outstanding |
| Accepted | 64 writes, each answered with status 0: 64 x 16,336 = 1,045,504 bytes, which is the size of the partial file |
| Refused | The 65th write, at offset 1,045,504, got status 4, "Write File Error". It is refused whole because it would cross 1,048,576, as the file service contract says. OpenSSH with 32 KiB writes stopped at exactly 1,048,576 |
| After the refusal | Four more writes were already sent (the last at offset 1,110,848). About 18 ms after the status, WinSCP logged `Received SSH2_MSG_CHANNEL_DATA for nonexistent channel 0`, an SSH-level error that it treats as fatal, and closed the connection |

**What the investigation found.** This is the author's investigation of 7 November 2026, kept as unpublished notes and summarised here, so it cannot be checked from this repository. It could not reproduce the drop, and no code that it read explains it:

| Question | Answer |
| --- | --- |
| Reproduced without WinSCP? | **No.** About 40 runs, on the image and on the Linux proof server, with a client that uses channel id 256 as WinSCP does and keeps reading after the first error, with delays and chunking, and with PuTTY 0.81 `psftp`, whose SSH layer WinSCP derives from. **In every paramiko run** the refusal got status 4, later writes got status 4, every server message named the client's channel, and the session went on. `psftp` stops at the first error, so channel messages are not applicable to it. The runs with a read-only account and a closed handle tested other error paths, not the limit |
| What does the message mean? | WinSCP prints the first 32-bit field of the packet. Its first channel id is 256. PuTTY's reader returns 0 for a packet shorter than 4 bytes. So the packet had recipient 0 **or** a body shorter than 4 bytes |
| Is the packet the server's? | Probably, as an inference with no capture: with the cipher and MAC of the run (aes128-ctr, HMAC-SHA-256) a packet changed on the way would have failed the MAC first |
| Does the code send one? | None that it read. The refused write takes the same path as an accepted one, except for the status text, and every data packet is addressed to the channel's peer id, which is set once when the channel opens |
| Where is it then? | **Not located.** The candidates are memory damage in the server that zeroes a field, a path that only WinSCP's traffic reaches, and the network path of the test. Each is a hypothesis, not a finding |

### Decisions for review

Each was taken without asking, as the narrow and safer choice.

| # | Decision | Why | Alternative |
| --- | --- | --- | --- |
| 1 | A refused `OPEN` is a general failure | No other path without a patch, and it hides denial from absence | Ask the owner to approve a wolfSSH patch |
| 2 | The port is selected, not the mount fallback | It works | None needed |
| 3 | A composition opts in with `CRUX_SSH_SFTP_FILE_SERVICE`, and without it SFTP is refused | So the settings probe and #192 keep linking with no file system, and an image that forgets is closed. No shared file changes | Default on, and the probe opts out, one line in a shared file |
| 4 | 2 files and 2 listings per session, 4 sessions | Each tested client holds one at a time | Larger, at the cost of one session starving others |
| 5 | A listing holds its service handle from `OPENDIR`, not from the first read | wolfSSH turns a read failure into an empty list, so a busy service would look like an empty area, and a sync tool could act on that. A wrong listing is worse than a stalled one. **The cost is that a viewer can stop an administrator listing, up to the session's absolute limit** | Take it at the first read, with a chance of false empty lists. Or a composition raises `CRUX_FILE_SERVICE_DIR_MAX`, which only helps with `CRUX_FILE_DIR_POOL_SIZE` raised too: File's pool is 2, and without that a second listing takes the handle that the stale rule needs. Neither removes the risk, as each session can hold two |
| 6 | `wolfSSH_SFTP_SetConfinePath` is not used | At `/` it has no effect, and the second defence is `resolve` | Put the areas under a prefix, which changes what clients see |
| 7 | Flag sets the service states no meaning for are refused | Narrow | Follow POSIX for each |
| 8 | `SETSTAT` is accepted with no effect for an area the session can see, with no file check | A write-only client must finish an upload, and it costs no storage | Check the file, which breaks write-only uploads |
| 9 | Size and owner in `SETSTAT` are `OP_UNSUPPORTED` | Silently ignoring a truncate would be a false success | Accept them |
| 10 | `WOLFSSH_MAX_FILENAME` is 256, up from the refusing port's 64 | 64 could not hold the 80 bytes the service accepts, and more room means more long names get a refusal and not a disconnect | Lower, for the stack |
| 11 | A refused name reaches the service by cutting the first component, only to record the event, with a `stat` if the session may read and a rename of the text onto itself if it may only write | `resolve` is the only parser and emits nothing, and the contract wants the event. The text goes only to the rule that refuses it, and the path is refused whatever the answer | Skip the event |
| 12 | Every request that reaches the port counts as activity, refused ones included | It is a client that is there, and the absolute limit still applies | Count only those that succeed |
| 13 | Rights: file `0644`, `0444` or `0200`, area `0755`, `0555` or `0300`, root `0555` | The design derives them from the session, and these are never all set, which WinSCP would read as a link | Other values |
| 14 | A Linux proof server and its cases live in `tests/ssh/sftp/openssh` | The issue asks for proof first, and #192 did not exist when this began. It builds only from its script. It stays because a run takes seconds, and because only it can look at the medium itself | Remove it now that the image runs |
| 15 | The `native_sim` image is in `tests/ssh/sftp/native_sim`, and reuses #192's test Access ports and keys by path | So that it stays within the files of #194, and adds no copy of them. It needs the provider, which `main` holds since #265, and on a tree without it the script says so | Add cases to `tests/zephyr/ssh_provider`, as #192's document suggests, which changes #192's files |
| 16 | The port records direct use of a hidden area with a service `stat` that stops at the permission, and sends `REMOVE` and `RENAME` of an area to the service with an empty name | So that Hiding holds with no new interface, and the one rule that decides stays in the service | A new service call for each |
| 17 | No new event identifier for the refusals with none, and a rule outside the file service does not emit one | The event port is the service's, and a new identifier changes the service and #182, outside the files of #194 | Add identifiers in [#270](https://github.com/wonny-labs/crux/issues/270), as a shared change under G-A and #182 |
| 18 | The upload past the per-file limit is documented as a limit, and no code changes for it | No cause was found, so a change would be a guess. A debug build with wolfSSH logging needs no wolfSSH edit. Only a diagnostic patch inside wolfSSH would, and that needs the owner's approval | A diagnostic wolfSSH build, or a composition change (a larger window, which costs heap per connection), neither with evidence that it helps |

### Follow-ups on #179

They are in the file service, outside the files of #194, and none blocks this.

| Item | Effect here |
| --- | --- |
| A STAT hook test for `rename` during the stale rule | None. It is a test of the service |
| `scripts/test-file-service.sh` was not in CI | Done: the host job runs it since 2026-11-18 |
| A client removal during the stale rule gives one false `ERR_LIMIT`, and a retry succeeds | One write can fail with "Write File Error". An SFTP client stops that transfer, and a retry resumes it. The service's rule stands |

### Acceptance

| Criterion of #194 | State |
| --- | --- |
| Prove the port first | **Met**, with the unedited wolfSSH handlers |
| Attributes, directory reads and permission errors | **Met**. `WOLFSSH_SFTP_ERRNO` does not exist, and permission errors are as above |
| Virtual root and direct write mode | **Met** |
| Confinement as a second defence | **Not as written**: [decision 6](#decisions-for-review) |
| Traversal, permission, capacity and disconnect with OpenSSH on `native_sim` | **Met** on `main`, with the provider as merged in #265: 28 cases and the idle case |
| Rename and partial files follow the file service | **Met** on Host, on Linux and on `native_sim`. The stale rule's removal is Host only |
| A recorded decision if the port cannot do this | **Recorded**: it can, and the fallback is not selected |
| WinSCP | **A first run and a second, short run are recorded, and two things stay open.** WinSCP 6.7 on Windows 11 ran against the `native_sim` image of `main` on 7 November 2026 (see [the first run](#the-first-run), [predicted and observed](evidence/sftp-winscp-runs.md#predicted-and-observed) and [a second run](evidence/sftp-winscp-runs.md#a-second-run-with-keepalive-on)). Rows 1 to 7 and 10 to 12 matched, and row 13 is consistent as an outcome only (server side, mechanism not shown by the run). **Open:** an upload past the per-file limit drops the session, cause not understood ([the limit](sftp-design.md#an-upload-past-the-per-file-limit-with-winscp)); and download and delete as the write-only role were not run. **Run once:** keepalive on, with no WinSCP log and no decoded packets. Why a write-only upload to an existing name is refused is consistent with an exclusive create and is not recorded as a decision |

### How to run

| Command | Needs | Result here |
| --- | --- | --- |
| `ctest -R '^Ssh\.sftp'` in the Host build | Nothing more | In the PR |
| `scripts/test-ssh-sftp-openssh.sh` | `wolfssl` and `wolfssh` at their pins, `ssh`, `sftp`, `openssl` | In the PR |
| `scripts/test-ssh-sftp-native.sh` | That, and `fatfs`. The provider is in `main` since #265 | In the PR |
| `scripts/test-ssh-wolf-settings.sh --target --native`, then `scripts/test-ssh-sftp-compile.sh` | The `crux-secure-management` west group | In the PR |
