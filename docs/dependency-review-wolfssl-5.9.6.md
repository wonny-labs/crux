# Dependency review: wolfSSL 5.9.6 security release

Status: **review record, decision take**, 21 December 2026. Owner: the repository owner. For a product engineer and a
security reviewer of Crux's crypto pins, under the [dependency review procedure](dependency-review.md) and
[ADR-0006](decisions/0006-cryptographic-dependency-policy.md).

**Decision: take.** `west.yml` moves wolfSSL from 5.9.4 to 5.9.6 (owner approval, 21 December 2026,
[Issue #811](https://github.com/wonny-labs/crux/issues/811)). wolfSSH stays at 1.6.0 and wolfPSA at 5.9.4: neither has a
newer tag.

- **No CVE of the release reaches a management image that Crux composes**: 18 of the 19 need a feature or a use that
  Crux does not have. The one that concerns every software AES user, CVE-2026-118098, is covered by the constant-time
  AES core that wolfPSA selects.
- **One requirement for other images:** a product image that uses wolfSSL without wolfPSA sets
  `CONFIG_WOLFSSL_AES_CONSTANT_TIME=y`. 5.9.6 does not change that default. Five test images do not set it and use the
  table core with test keys: see CVE-2026-118098 in section 2.
- **Linux results at `b3a1934b`.** Steps 1 to 11 of section 5 pass at this head, which includes
  [PR #814](https://github.com/wonny-labs/crux/pull/814) (merged). `scripts/test-web.sh https wolfssl` was not run, and
  `scripts/test-ssh-integrated.sh` fails, on `main` as well. The owner accepted both as exceptions for this merge only
  (section 5). Neither wolfSSL HTTPS nor the combined SSH, SFTP and HTTPS image is claimed as supported until
  [#815](https://github.com/wonny-labs/crux/issues/815) closes.

**Labels.** **Verified** means read on 21 or 22 December 2026 in the cited file: wolfSSL paths are in the 5.9.4 or 5.9.6
source at the pins of section 1, the others in this repository. **Inference** is the author's reading. **Not verified**
means no read or run exists.

## 1. Subject

| Item | Value |
| --- | --- |
| Before | `3c5eead44904df64e6a5a1f4ebdce377d35a849a`, `v5.9.4-stable` |
| After | `e45c9bb894c69176b7c1b8c45aa04fbe258a3370`, the commit of the annotated tag `v5.9.6-stable` (`381e9618fa0d6570fecf5a47684ed48e3e67e622`), read with `git ls-remote` from `github.com/wolfSSL/wolfssl` (**Verified**) |
| Release | "wolfSSL Release 5.9.6 (December 18, 2026)", published 20 December 2026 (**Verified**, GitHub releases API) |
| Sources | The [release notes](https://github.com/wolfSSL/wolfssl/releases/tag/v5.9.6-stable) and the [vulnerability page](https://www.wolfssl.com/docs/security-vulnerabilities/). Both list the same 19 CVEs for 5.9.6 |
| Licence | Unchanged: `LICENSING` and `COPYING` are identical at both pins (**Verified**). GPL-3.0-or-later in the file headers, or a commercial licence |
| Fix inclusion | The merge commit of each fix that the notes name is an ancestor of the new pin (**Verified**, GitHub compare API). 5.9.4 already held the fix of CVE-2026-110038 and none of the others |

## 2. The advisories

Three Crux uses were checked. **SSH** is wolfCrypt under wolfSSH, which does not use the TLS layer. **HTTPS** is the TLS
layer behind Zephyr's TLS sockets, with the wolfSSL/osp socket patch. **PSA** is wolfCrypt under wolfPSA. The
configuration comes from wolfSSL's `zephyr/user_settings.h` and `zephyr/Kconfig` and from Crux's fragments
(`tests/native/tls_offload_probe/wolf.conf`, `tests/psa_crypto/zephyr/wolfpsa.conf`,
`components/ssh/ports/zephyr/wolf-ssh.conf`, `tests/zephyr/web_compile/wolfssl.conf`). Line numbers of wolfSSL files
are those of 5.9.4 unless 5.9.6 is named.

| CVE | What it needs | What Crux has | Applies |
| --- | --- | --- | --- |
| CVE-2026-118098, Medium: timing of AES table lookups | Software AES with the default table core, on a target where memory timing depends on the data | wolfPSA turns on `WOLFSSL_AES_CONSTANT_TIME` (wolfPSA `zephyr/Kconfig:64-65`), whose default is `WOLFSSL_AES_TOUCH_LINES`. The advisory names that core as not affected. Every management image selects wolfPSA (`wolf.conf:9-10`), and SSH, HTTPS and PSA share one wolfCrypt. The resolved 5.9.4 `.config` files of the RT1060 management images show it, for example `docs/evidence/rt1060-management-image-feasibility/integrated-vehicle/config.txt:277-278` (`CONFIG_WOLFSSL_AES_CONSTANT_TIME=y`, `CONFIG_WOLFSSL_AES_TOUCH_LINES=y`). Five test images use wolfSSL without wolfPSA and without the constant-time option, so they use the table core: `tests/zephyr/ssh_provider` in its default build, `tests/zephyr/ssh_wolf_probe`, `tests/ssh/cli/openssh` and `tests/ssh/sftp/native_sim`, which add only `wolf-ssh.conf` (a recorded SSH provider build: `docs/evidence/rt1060-management-image-feasibility/ssh-provider-baseline/config.txt:240`), and `tests/zephyr/web_compile` with `wolfssl.conf`, the RT1060 HTTPS build of `scripts/test-web.sh target wolfssl`, which loads no wolfPSA (`scripts/test-web.sh:182-191`, module list at line 188). They hold test keys only. The stored-host-key variant of `ssh_provider` adds a PSA provider (`stored-host-key.conf:4-5`) and was not checked | yes, in these test images; no in the management images |
| CVE-2026-150192, High: a peer key stays after `wolfSSL_clear()` | One session object reused for a second handshake that verifies a peer certificate | The socket patch calls `wolfSSL_clear()` only to reset a session, but each accepted connection gets a new object (`ztls_accept_ctx`), and Crux verifies no client certificate: `components/web/ports/zephyr/web_http_server.c:112-128` sets the version and the cipher suite only, and no component sets `ZSOCK_TLS_PEER_VERIFY`. With no level set, the patched backend gives a server `WOLFSSL_VERIFY_NONE` (wolfSSL/osp `zephyr/4.4/zephyr-tls-4.4.1.patch` at `8c32b060`, patch lines 2488-2497). Section 7 covers the one Crux component that is a TLS client. The one client in a management image is a test, `tests/native/management_composition/src/main.c:451-459`, and it verifies its peer | no |
| CVE-2026-154343, Medium: session ticket state stays after `wolfSSL_clear()` | The same reuse on a server that requires client certificates | Session tickets are on by default (`zephyr/Kconfig:407-410`). The rest is as in the row above: a new object for each connection, and no client certificates. The advisory says that Zephyr TLS sockets are believed affected, so a product that requires client certificates needs 5.9.6 | no |
| CVE-2026-154342, Low: client certificate state on resumption | A server that relies on client certificates | None required, as above | no |
| CVE-2026-150191, High | `OPENSSL_EXTRA` and a direct call to `wolfSSL_X509_verify_cert()` | Only `OPENSSL_EXTRA_X509_SMALL` (`user_settings.h:251-252`). Neither Crux nor the socket patch calls it | no |
| CVE-2026-154341, Medium | `OPENSSL_EXTRA` and alternative certificate chains | Neither is on | no |
| CVE-2026-154296, Low | A call to `wolfSSL_X509_check_email()` | No caller | no |
| CVE-2026-154295, Low | TLS 1.2 secure renegotiation | `HAVE_SECURE_RENEGOTIATION` is not defined, and the listener accepts TLS 1.3 only | no |
| CVE-2026-151872, Low | `HAVE_ANON`, on a client | Not defined. Section 7 covers the client component | no |
| CVE-2026-154324, -151701 (Medium), -154291, -121726 (Low) | PKCS #7 (`HAVE_PKCS7`) | Not defined | no |
| CVE-2026-154344, Low | `FP_ECC` with custom curves | `FP_ECC` is commented out (`user_settings.h:361`) | no |
| CVE-2026-122046, Low | The ML-KEM assembly on a Cortex-M3 | The board is a Cortex-M7, `CONFIG_WOLFCRYPT_ASM` is off, and only a test configuration turns ML-KEM on (`tests/zephyr/ssh_provider/mlkem.conf`) | no |
| CVE-2026-110038, Low | The OCSP responder, before 5.9.4 | The old pin held the fix, and the responder is off | no |
| CVE-2026-155377 (High), -153398 (Medium), -124215 (Low) | The Linux kernel module, STM32 CubeMX and Intel QuickAssist ports | None of these ports is built | no |

The notes also name one flaw without a CVE, in dual-algorithm certificates. That feature is experimental and off.

**What would turn a "no" into "applies".** Client certificates on a listener, a TLS client component, a wolfSSL
settings file, `CONFIG_WOLFPSA_AES_FAST`, or a product image that uses wolfSSL without wolfPSA and without
`CONFIG_WOLFSSL_AES_CONSTANT_TIME`. Each needs a new review. The first TLS client component is
reviewed in [section 7](#7-the-client-role).

**Not established.** The resolved `.config` of a wolf image built with the new pin was not read. The configuration is
read from the files. For the AES core it agrees with the resolved 5.9.4 `.config` files of the RT1060 management
images in `docs/evidence/rt1060-management-image-feasibility/`, which show `CONFIG_WOLFSSL_AES_TOUCH_LINES=y`.

## 3. What changes for Crux

| Change in 5.9.6 | Effect on Crux |
| --- | --- |
| On Zephyr without a chosen entropy device, wolfCrypt stops the build unless `WOLFSSL_ACCEPT_WEAK_ENTROPY` is defined (`random.c:11336-11343`). 5.9.4 fell back to `sys_rand_get()` | Safer. The two controls of `tests/psa_entropy/wolf` that need the fallback now define it. A Host check keeps it out of every other build. Crux's own boot check stays as a second guard |
| On Cortex-M the constant-time AES core steps through its tables in 8 bytes, not 32 (`settings.h:3210-3216`) | Stronger, and slower AES on the RT1060. The cost is **not measured** |
| GHASH, the authentication part of AES-GCM, uses `GCM_INT_MUL`, a table-free integer multiply, not `GCM_SMALL` (5.9.4 `zephyr/user_settings.h:458`). The default Kconfig choice `WOLFSSL_GHASH_CONSTANT_TIME` leaves the method unset (5.9.6 `zephyr/Kconfig:538-563`, `zephyr/user_settings.h:506-517`), and 5.9.6 `settings.h:6799-6811` then selects `GCM_INT_MUL` on the Cortex-M7 and on the Host. The masked `GCM_SMALL` stays the default only where the CPU multiply may take variable time (`settings.h:6749-6775`). The Kconfig help still describes the default as a masked bitwise multiply | No table, so no table lookup depends on the key or the data. It is constant time only as far as the CPU multiply is, which `settings.h` assumes for the Cortex-M7 (**Inference**). The speed is **not measured** |
| `CONFIG_WOLFCRYPT_SP_SMALL_STACK` is new and on: temporaries of the fixed-size math move from the stack to the heap | Stack and heap figures of the wolf images change. Older figures do not carry over |
| `CONFIG_WOLFSSL_RSA_MAX_BITS` is new, with 4096 as its default; 5.9.4 stopped at 3072 | More flash where RSA is on. The bench image has RSA off |
| `CONFIG_WOLFSSL_ED25519` is separate from `CONFIG_WOLFSSL_CURVE25519`, and on by default with it | None: Ed25519 stays on |
| Zephyr 4.5 is supported | `CONFIG_WOLFSSL_NO_HAVE_MIN_MAX` in `wolfpsa.conf` still exists and stays. Whether it is still needed is **not verified** |

**Functions and settings.** 455 wolfSSL names that Crux, wolfSSH 1.6.0, wolfPSA 5.9.4 and the patched Zephyr sockets use
were compared between the two header sets. None is gone. One signature changed: the last parameter of
`wc_ParseCert` is now a `WOLFSSL_CERT_MANAGER *` and no longer a `void *`. Only wolfSSH calls it, with `NULL` or a
pointer of that type, so it is compatible. No Kconfig symbol was removed.

**TLS socket patch.** It changes Zephyr files only, so the wolfSSL version does not decide whether it applies. The 4.4.1
patch still applies to Zephyr v4.4.2 and gives the declared `sockets_tls.c` (SHA-256 `106acdbb…`). The optional
decoupling patch touches no file that changed here, and Crux does not use it.

## 4. Mechanisms used

| Mechanism | Label | Source |
| --- | --- | --- |
| The pin follows a tagged stable release, not `master` | Standard for this repository | ADR-0006, Q7 |
| `CONFIG_WOLFSSL_AES_CONSTANT_TIME` | Documented but optional | wolfSSL `zephyr/Kconfig`, help text of the option |
| `WOLFSSL_ACCEPT_WEAK_ENTROPY` in two test controls | Documented but optional, for tests only | wolfSSL `README.md:340` and `random.c:11336-11343` |
| Zephyr v4.4.2 for the TLS socket patch | Project-specific workaround | [`patches/zephyr/README.md`](../patches/zephyr/README.md#wolfssl-tls-socket-backend) |

## 5. Evidence

**Ran on macOS, as supporting evidence only.** The Host PSA conformance cases with wolfPSA gave the same result on both
wolfSSL versions: 45 cases, 0 failed, and the 2 declared deviations. wolfCrypt, wolfSSH and Crux's SFTP port compiled
against both with the settings of the OpenSSH proof server. Neither is the supported Linux run.

**Linux run at `b3a1934b`**, the merge of `main` `e7e7cd27` (which holds #814) into this branch. It ran in a fresh
worktree with a fresh `build/` folder, on Ubuntu 24.04.5 x86_64 in a cloud container that follows the Dev Container
set-up, with an unprivileged user, a workspace with the group `crux-secure-management`, Zephyr v4.5.0 (`41d10b59`),
Zephyr SDK 1.0.1 and no board. The workspace modules matched `west.yml`: wolfSSL `e45c9bb`, wolfSSH `8221e4ee`, wolfPSA
`55ae0ec5`, Mbed TLS `c43f34b9` and TF-PSA-Crypto `765af96a`. Full results, with times, are in the
[results comment](https://github.com/wonny-labs/crux/pull/812#issuecomment-7940161915) on
[PR #812](https://github.com/wonny-labs/crux/pull/812). Each command ran from the worktree root. No code was edited.
Later commits change only this document.

| Step | Command | Result |
| --- | --- | --- |
| 1 | `scripts/test-psa-crypto.sh host` | Pass. 45 cases and 0 failed on each of four builds. "wolfSSL UBSan reports, as pinned: 0" |
| 2 | `scripts/test-psa-crypto.sh zephyr` | Pass. Twister: 131 of 131 executed cases passed, 7 skipped as declared. Entropy: 3 of 3 |
| 3 | `scripts/test-psa-crypto.sh target` | Pass. Compile only, `mimxrt1060_evk@B//qspi` |
| 4 | `scripts/test-wolf-entropy.sh all` | Pass |
| 5 | `scripts/test-ssh-provider.sh` | Pass. 35 PASS lines and 0 FAIL in total, over 8 runs that each end with "All cases passed.", and the Mbed-profile control fails at configuration, as it should |
| 6 | `scripts/test-ssh-sftp-native.sh` | Pass. 28 cases, 0 failures |
| 7 | `scripts/test-ssh-sftp-openssh.sh` | Pass. 28 cases, 0 failures |
| 8 | `scripts/test-ssh-wolf-settings.sh` | Pass. Compiled, not flashed |
| 9 | `scripts/test-ssh-wolf-settings.sh --native --controls` | Pass |
| 10 | `scripts/test-ssh-sftp-compile.sh` | Pass. Compiled, not linked, for the target and `native_sim/native/64` |
| 11 | `scripts/test-web.sh target wolfssl` | Pass. Compiled for `mimxrt1060_evk@B//qspi`, not flashed |
| 12 | `scripts/test-ssh-integrated.sh` | **Fail**, also on `main` `e7e7cd27`. Accepted as an exception, second exception below |
| n/a | `scripts/test-web.sh https wolfssl` | **Not run**, under the first exception below |

Steps 1 to 11 have no failure. The workspace checkouts and tags were the same before and after the runs.

**First exception (project-specific decision by the repository owner).** The owner decided in chat on 22 December 2026
(01:58 UTC) that the PR may merge without a passing `scripts/test-web.sh https wolfssl`, if the review, the full CI and
all other Linux tests pass. Crux pins Zephyr v4.5.0, while wolfSSL has no TLS socket patch for Zephyr 4.5 yet (its
newest is for 4.4; [wolfSSL/osp#370](https://github.com/wolfSSL/osp/pull/370) is the open 4.5 work), so this test
builds a patched v4.4.2 tree. There it stops at configuration, because `tests/native/web_https/nsos_rdhup.cmake`
accepts only the `nsos_adapt.c` of v4.5.0 (see
[`patches/zephyr/README.md`](../patches/zephyr/README.md#wolfssl-tls-socket-backend)). This does not depend on the
wolfSSL version. Remaining risk: wolfSSL HTTPS has not run with 5.9.6.
[Issue #815](https://github.com/wonny-labs/crux/issues/815) tracks running it on v4.5.0 once a patch exists.

**Second exception (project-specific decision by the repository owner): `scripts/test-ssh-integrated.sh`, step 12.**
The script's own controls pass. Then
`scripts/prepare-wolf-tls-zephyr.sh` applies wolfSSL's `zephyr-tls-4.4.1.patch` to an archive of the workspace Zephyr
v4.5.0, and 18 hunks are rejected (11 of 71 in `subsys/net/lib/sockets/sockets_tls.c`, 2 of 5 in
`subsys/net/lib/sockets/Kconfig`, and one each in five other files). The same 18 hunks are rejected on `main`
`e7e7cd27`, with exit 1, so the failure is not new on this branch and does not depend on the wolfSSL version. [Issue
#815](https://github.com/wonny-labs/crux/issues/815) lists "`scripts/test-ssh-integrated.sh` builds and runs" as an
acceptance criterion. The first exception did not name this command. Asked whether this failure is also accepted, the
repository owner decided in chat on 22 December 2026 (06:56 UTC) to accept it as an exception and finish the remaining
work. Limits: it covers this merge only, the test is not recorded as passed, and neither wolfSSL HTTPS nor the combined
SSH, SFTP and HTTPS image is claimed as supported until #815 closes. Remaining risk: that combined image has not been
built or run with 5.9.6.

`scripts/test-psa-crypto.sh` pins the two deviations and the number of UBSan reports inside wolfSSL. 5.9.4 gave four.
With 5.9.6 and the old pin, `host` gave none, with the same case results, and failed only on that pin. The pin is now 0,
with the owner's approval of 22 December 2026 for this protected script. At `b3a1934b`, `host` prints "wolfSSL UBSan
reports, as pinned: 0". An earlier
[rerun comment](https://github.com/wonny-labs/crux/pull/812#issuecomment-7932694331) also shows that the wolfSSL objects
of the sanitizer build carry UBSan checks. Why the four reports are gone:

- The signed overflow in `sp_256_num_bits_29_9` (`sp_c32.c`): wolfSSL commit `ad967742adb2`
  ([PR #12053](https://github.com/wolfSSL/wolfssl/pull/12053)) multiplies as unsigned there. It is in 5.9.6 and not in
  5.9.4 (**Verified** on 22 December 2026, the commit's diff and the GitHub compare API).
- The misaligned loads and stores in the 64-bit `GMULT` (`aes.c`) and `ByteReverseWords64` (`misc.c`): commit
  `7c865a8ead5f` ([PR #12089](https://github.com/wolfSSL/wolfssl/pull/12089)) makes the table-free `GCM_INT_MUL` the
  default GHASH when none is chosen (5.9.6 `settings.h:6799-6811`), and wolfPSA's Host settings choose none, so the
  64-bit `GMULT` path is no longer built (**Inference**: the commit, 5.9.6 `settings.h` and wolfPSA 5.9.4
  `user_settings.h` were read; the path compiled on Linux was not checked).

**Not established by these runs.** No board was used: every run is Host, `native_sim` or compile only. In step 1 the
proxy refused the TF-PSA-Crypto archive download, so that source came from the west checkout at the pinned commit. The
script's "archive ok" line compares that tree, and the archive's download SHA-256 was not checked.

## 6. Record

| Field | Value |
| --- | --- |
| Author and date | Claude Code agent (`claude-opus-5-5`), 21 December 2026 |
| Reviewer | Independent `reviewer` agent, recorded in the pull request |
| Release notes line | wolfSSL 5.9.4 to 5.9.6, for the 19 CVEs of section 2. None reaches a management image that Crux composes. See this review |

## 7. The client role

For the remote syslog output, `CONFIG_CRUX_SYSLOG`, the first Crux component that is a TLS client
([contract](logging-contract.md#remote-syslog)). It is Experimental and off by default. **Conclusion: no CVE of 5.9.6
reaches it.** Read and run on 28 to 30 December 2026 with 5.9.6 at the pin of section 1. These rows of section 2 depend
on the role:

| CVE | What the client does | Applies |
| --- | --- | --- |
| CVE-2026-118098 | `CONFIG_CRUX_SYSLOG_TRANSPORT_WOLFSSL` turns on `CONFIG_WOLFSSL_AES_CONSTANT_TIME`. An image can turn it off again, and then the CVE applies | no, with that setting |
| CVE-2026-150192 | It verifies a peer certificate, which is a condition of the advisory. It never calls `wolfSSL_clear()`: each connection has a new context and a new session object, freed at its end (`syslog_tls_wolfssl.c`) | no |
| CVE-2026-154343, -154342 | Both concern a server that requires client certificates | no |
| CVE-2026-150191, -154341, -154296 | It calls none of these functions. `OPENSSL_EXTRA` and alternative chains stay off | no |
| CVE-2026-154295 | It accepts TLS 1.2. `HAVE_SECURE_RENEGOTIATION` stays off | no |
| CVE-2026-151872 | It is a client. `HAVE_ANON` stays off, and it offers named cipher suites only, each with a certificate | no |
| The other rows | The client uses none of these parts | no |

wolfSSL's defaults are not enough for this client, so it sets these itself:

| Default of the module | What the client sets | Why | Label and source |
| --- | --- | --- | --- |
| The session cache keeps the last six sessions, with their keys and up to 208 bytes of heap each in the test | `wolfSSL_CTX_set_session_cache_mode()` with `WOLFSSL_SESS_CACHE_OFF` for its own context | Each connection checks the certificate again, and no keys of an ended connection stay in memory | Documented but optional: wolfSSL `ssl_sess.c` |
| RSA keys from 1024 bits | At least 2048 bits. For authorities `wolfSSL_CTX_SetMinRsaKey_Sz()`; for the server's own key also a check of the key that `wc_ParseCert()` reads | A server that a fingerprint accepts passes wolfSSL's own check, and wolfSSL compares whole bytes | Standard: [RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.5. The second check is project-specific |
| SHA-1 is on, so an authority's SHA-1 signature on a certificate counts | With authorities, the verify callback reads the signature algorithm of every certificate that the server sent, and refuses SHA-1, also inside RSA-PSS. A configured authority is left out | A forged certificate with the same SHA-1 would be trusted. `NO_SHA` would take SHA-1 from every user of wolfSSL in the image | Standard: [RFC 9325](https://www.rfc-editor.org/rfc/rfc9325) section 4.5, and [RFC 8446](https://www.rfc-editor.org/rfc/rfc8446) section 4.4.2.4 for the exception. The check in the callback is project-specific, because wolfSSL has no setting for it. The client reads the RSA-PSS parameters itself, because wolfSSL marks its own function for that as internal |
| The time since the start as the time for certificate dates | Crux Time, with `wc_SetTimeCb()`, for all users of wolfSSL in the image | Zephyr's clock is not the one that Crux sets | Documented but optional: wolfSSL `asn_public.h` |

In the test on `native_sim` (64-bit) a connection used 9.6 kB of wolfSSL heap at its peak with one ECDSA server
certificate, 12.0 kB with a chain of two, and 18.2 kB with one RSA certificate of 2048 bits. These are measurements, not
an upper bound: larger or more certificates need more. None of it stayed after the connection ended.

**What would change this:** `OPENSSL_EXTRA`, a wolfSSL settings file (the option refuses one), resumption, a client
certificate, or an authority that is fetched and not built in or set by an administrator.

**Not established.** Nothing has run on a board. The runs used the sockets of the host computer
(`CONFIG_NET_NATIVE_OFFLOADED_SOCKETS`), so Zephyr's own TCP stack has never run under this client. The stack of the
thread is not measured, nor heap and time on a 32-bit target. Revocation is not checked.
Default CI does not build this client, because it does not fetch wolfSSL.

**Limits that come from wolfSSL** (**Verified** in the 5.9.6 source; the last has no test):

- **Authority keys.** wolfSSL compares the length of the encoded RSA key, which is about 14 bytes longer than the
  modulus (`ssl_certman.c:3280-3295`, `internal.c:19635-19660`). So an authority key from about 1940 bits passes. That
  matters only in an image with `WOLFSSL_SP_MATH_ALL`: by default wolfSSL cannot use a key of such a size. The test
  shows that 1024 bits are refused in both.
- **A copied certificate without its key.** wolfSSL refuses such a server: in TLS 1.3 a `Finished` without a
  `CertificateVerify` (`tls13.c:16140-16150`), in TLS 1.2 a key exchange that the certificate's key did not sign
  (`internal.c:41078`, `ssl_api_hs.c:652-656`). The test covers a signature by another key, not a missing one.
- **Heap before the check.** Whoever answers at the server's address can make wolfSSL hold a certificate message of up
  to about 18.5 kB (`MAX_CERTIFICATE_SZ`, `wolfssl/internal.h:2270`) and a record of up to 16 kB before the client has
  checked it. If the heap is too small, the attempt fails and the next one follows.
