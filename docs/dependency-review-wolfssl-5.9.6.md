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
- **The Linux builds and runs of section 5 have to pass before the merge.** All of them ran once with the new pin, at
  `0e1d68db`, and six commands failed, as section 5 shows. The PSA `host`, `zephyr` and `target` runs passed at
  `d1ac9d7b`, with the UBSan pin at 0. Results at later heads are in
  [PR #812](https://github.com/wonny-labs/crux/pull/812). One exception to this condition is recorded in section 5.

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
| CVE-2026-118098, Medium: timing of AES table lookups | Software AES with the default table core, on a target where memory timing depends on the data | wolfPSA turns on `WOLFSSL_AES_CONSTANT_TIME` (wolfPSA `zephyr/Kconfig:64-65`), whose default is `WOLFSSL_AES_TOUCH_LINES`. The advisory names that core as not affected. Every management image selects wolfPSA (`wolf.conf:9-10`), and SSH, HTTPS and PSA share one wolfCrypt. The resolved 5.9.4 `.config` files of the RT1060 management images show it, for example `docs/evidence/rt1060-management-image-feasibility/integrated-vehicle/config.txt:277-278` (`CONFIG_WOLFSSL_AES_CONSTANT_TIME=y`, `CONFIG_WOLFSSL_AES_TOUCH_LINES=y`). Five test images use wolfSSL without wolfPSA and without the constant-time option, so they use the table core: `tests/zephyr/ssh_provider` in its default build, `tests/zephyr/ssh_wolf_probe`, `tests/ssh/cli/openssh` and `tests/ssh/sftp/native_sim`, which add only `wolf-ssh.conf` (a recorded SSH provider build: `docs/evidence/rt1060-management-image-feasibility/ssh-provider-baseline/config.txt:240`), and `tests/zephyr/web_compile` with `wolfssl.conf`, the RT1060 HTTPS build of `scripts/test-web.sh target wolfssl`, which loads no wolfPSA (`scripts/test-web.sh:170-181`). They hold test keys only. The stored-host-key variant of `ssh_provider` adds a PSA provider (`stored-host-key.conf:4-5`) and was not checked | yes, in these test images; no in the management images |
| CVE-2026-150192, High: a peer key stays after `wolfSSL_clear()` | One session object reused for a second handshake that verifies a peer certificate | The socket patch calls `wolfSSL_clear()` only to reset a session, but each accepted connection gets a new object (`ztls_accept_ctx`), and Crux verifies no client certificate: `components/web/ports/zephyr/web_http_server.c:112-128` sets the version and the cipher suite only, and no component sets `ZSOCK_TLS_PEER_VERIFY`. With no level set, the patched backend gives a server `WOLFSSL_VERIFY_NONE` (wolfSSL/osp `zephyr/4.4/zephyr-tls-4.4.1.patch` at `8c32b060`, patch lines 2488-2497). No Crux component is a TLS client. The one client is a test, `tests/native/management_composition/src/main.c:451-459`, and it verifies its peer | no |
| CVE-2026-154343, Medium: session ticket state stays after `wolfSSL_clear()` | The same reuse on a server that requires client certificates | Session tickets are on by default (`zephyr/Kconfig:407-410`). The rest is as in the row above: a new object for each connection, and no client certificates. The advisory says that Zephyr TLS sockets are believed affected, so a product that requires client certificates needs 5.9.6 | no |
| CVE-2026-154342, Low: client certificate state on resumption | A server that relies on client certificates | None required, as above | no |
| CVE-2026-150191, High | `OPENSSL_EXTRA` and a direct call to `wolfSSL_X509_verify_cert()` | Only `OPENSSL_EXTRA_X509_SMALL` (`user_settings.h:251-252`). Neither Crux nor the socket patch calls it | no |
| CVE-2026-154341, Medium | `OPENSSL_EXTRA` and alternative certificate chains | Neither is on | no |
| CVE-2026-154296, Low | A call to `wolfSSL_X509_check_email()` | No caller | no |
| CVE-2026-154295, Low | TLS 1.2 secure renegotiation | `HAVE_SECURE_RENEGOTIATION` is not defined, and the listener accepts TLS 1.3 only | no |
| CVE-2026-151872, Low | `HAVE_ANON`, on a client | Not defined, and no component is a client | no |
| CVE-2026-154324, -151701 (Medium), -154291, -121726 (Low) | PKCS #7 (`HAVE_PKCS7`) | Not defined | no |
| CVE-2026-154344, Low | `FP_ECC` with custom curves | `FP_ECC` is commented out (`user_settings.h:361`) | no |
| CVE-2026-122046, Low | The ML-KEM assembly on a Cortex-M3 | The board is a Cortex-M7, `CONFIG_WOLFCRYPT_ASM` is off, and only a test configuration turns ML-KEM on (`tests/zephyr/ssh_provider/mlkem.conf`) | no |
| CVE-2026-110038, Low | The OCSP responder, before 5.9.4 | The old pin held the fix, and the responder is off | no |
| CVE-2026-155377 (High), -153398 (Medium), -124215 (Low) | The Linux kernel module, STM32 CubeMX and Intel QuickAssist ports | None of these ports is built | no |

The notes also name one flaw without a CVE, in dual-algorithm certificates. That feature is experimental and off.

**What would turn a "no" into "applies".** Client certificates on a listener, a TLS client component, a wolfSSL
settings file, `CONFIG_WOLFPSA_AES_FAST`, or a product image that uses wolfSSL without wolfPSA and without
`CONFIG_WOLFSSL_AES_CONSTANT_TIME`. Each needs a new review.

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

**Must pass on Linux before the merge**, in a workspace with the group `crux-secure-management`. The result column is
the Linux run of every command at `0e1d68db`, on Ubuntu 24.04, and the rerun of the PSA commands at `d1ac9d7b`, both
recorded with their environment and causes in [PR #812](https://github.com/wonny-labs/crux/pull/812). Results at later
heads are recorded there too.

| Command | Zephyr | Result |
| --- | --- | --- |
| `scripts/test-psa-crypto.sh host` | none | At `0e1d68db`: fail, only on the old UBSan count of 4 (see below), and every conformance result passes. At `d1ac9d7b`, with the pin at 0: pass |
| `scripts/test-psa-crypto.sh zephyr`, then `target` | v4.5.0, from `west.yml` | Pass at `0e1d68db` and at `d1ac9d7b` |
| `scripts/test-wolf-entropy.sh all` | v4.5.0 | Pass |
| `scripts/test-ssh-provider.sh` | v4.5.0 | Fail at the last control, the Mbed-profile build, which Zephyr v4.5.0 no longer selects. Every conformance and OpenSSH case before it passes |
| `scripts/test-ssh-sftp-native.sh` | v4.5.0 | Pass |
| `scripts/test-ssh-sftp-openssh.sh` | none | Pass |
| `scripts/test-ssh-wolf-settings.sh`, then `scripts/test-ssh-sftp-compile.sh` | v4.4.2 with the socket patch | Both fail: the target build stops in devicetree |
| `scripts/test-web.sh https wolfssl`, then `target wolfssl` | v4.4.2 with the socket patch | Both fail: the HTTPS image does not configure, and the target build stops in devicetree |

**One exception.** The repository owner decided in chat on 22 December 2026 (01:58 UTC) that the PR may merge without a
passing `scripts/test-web.sh https wolfssl`, if the review, the full CI and all other Linux tests pass. Only that one
command is excepted. Crux pins Zephyr v4.5.0, while wolfSSL's TLS socket patch exists for Zephyr 4.4 only
([wolfSSL/osp#370](https://github.com/wolfSSL/osp/pull/370) is the open 4.5 work), so this test builds a patched v4.4.2
tree, where it fails for reasons that do not depend on the wolfSSL version. Remaining risk: wolfSSL HTTPS has not run
with 5.9.6. [Issue #815](https://github.com/wonny-labs/crux/issues/815) tracks running it on v4.5.0 once a patch exists.

Only the `host` failure comes from this pin move. The causes of the other failures also occur on `main` with 5.9.4 and do
not depend on the wolfSSL version. On `main`, `scripts/test-ssh-provider.sh` fails earlier, because 5.9.4 does not link
on Zephyr v4.5.0.

`scripts/test-psa-crypto.sh` pins the two deviations and the number of UBSan reports inside wolfSSL. 5.9.4 gave four.
The `host` run at `0e1d68db` gave none, with the same case results, and failed only on that pin. The pin is now 0, with
the owner's approval of 22 December 2026 for this protected script. At `d1ac9d7b`, with the pin at 0, `host`, `zephyr`
and `target` passed, and `host` printed "wolfSSL UBSan reports, as pinned: 0". The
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

**Cannot run at this revision.** `scripts/test-ssh-integrated.sh all`, the one image with SSH, SFTP and HTTPS, stops
before it builds: it takes Zephyr v4.5.0 from `west.yml`, and the socket patch does not apply there. The pin move does not
cause this and does not solve it.

## 6. Record

| Field | Value |
| --- | --- |
| Author and date | Claude Code agent (`claude-opus-5-5`), 21 December 2026 |
| Reviewer | Independent `reviewer` agent, recorded in the pull request |
| Release notes line | wolfSSL 5.9.4 to 5.9.6, for the 19 CVEs of section 2. None reaches a management image that Crux composes. See this review |
