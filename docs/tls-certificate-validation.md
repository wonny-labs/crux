# TLS certificate: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2026-12-10.

Reader: someone who checks how the TLS certificate model was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from those pages, as written, with links adjusted. Small wording edits are in Git history.
It is not the home of current rules: those are on the linked pages.

## From [`tls-certificate.md`](tls-certificate.md)

### Opening text

Status: **Nothing here ran on a board.** The owner's gate #183 has passed. The evidence of #190 is Host suites on fakes and on the real credential store, and a Linux Host composition of the PSA
ports on TF-PSA-Crypto whose output OpenSSL checks. The module ran later on `native_sim` on both profiles, including wolfPSA, in [the services image](native-management-services.md) of #242: see the rows below. The listener there still serves the declared test certificate. The design follows the
[certificate model](plans/secure-management-web-design.md#certificate-model) of the web design.

Owner: `components/tls_certificate`. Public headers `<crux/tls_certificate.h>` (get, copy, request, install and regenerate, none of which returns the key) and `<crux/tls_certificate_start.h>` (start, material, change callback and fingerprint, which carry the key to the application's TLS registration; ADR-0004 phase 1a, Experimental), usage target `crux::tls_certificate`.
The adapter header `crux_tls_certificate_adapter.h` only forwards to the second, for the compositions of this repository, and the target `crux_tls_certificate_adapter` stays for a composition and its TLS
provider only. Private ports in `components/tls_certificate/src/tls_certificate_port.h`, with the PSA provider in
`components/tls_certificate/ports/psa` and the event provider `crux_tls_certificate_security_events`.

### Acceptance criteria of #190

| # | Criterion | State | Evidence |
| --- | --- | --- | --- |
| 1 | Invalid, mismatched and malformed uploads are rejected and logged | **Met on Host.** Each refusal after the permission check keeps the previous certificate, writes nothing, and emits `web.certificate_rejected` with the user, the origin and the reason. | `install.c`, `store.c` on the real store, `events.c`, and the [mutations](#mutations) |
| 2 | The private key is never exported | **Met on Host, as defined [below](tls-certificate.md#the-private-key).** No operation of `<crux/tls_certificate.h>` returns it, no output or event holds it, and no management route or command reaches it. The one accepted exception is `crux_tls_certificate_material_take()` in `<crux/tls_certificate_start.h>`, which hands the PKCS #8 bytes to the image's TLS registration (ADR-0004 C4, A1), so product adapter code holds the key while it registers it. | `test_private_key_in_no_output`, the credential boundary rule on the adapter |
| 3 | Results state that an uploaded certificate is checked for format and key match only | **Met.** Every description carries `CRUX_TLS_CERTIFICATE_CHECKS`, and the header says the same. | `test_checks_statement`, `test_accepted` |

| Scope of #190 | State |
| --- | --- |
| ECDSA P-256 key and self-signed certificate at first boot | Built. The key comes from the credential store, the signature from the PSA port. |
| Certificate request | Built: PKCS #10, signed by the device key, alternative names requested |
| Certificate installation | Built: one DER certificate for the device key |
| Fingerprint display | Built: SHA-256 in every description, and without a session for the serial console |
| Rejection keeping the previous certificate | Built |
| User guidance for the first-connection warning and for expiry | [Below](tls-certificate.md#user-guidance) |
| Web routes | **Not in #190.** The routes of the web design call these operations later. |

### What is built, faked and untested

| Item | State | Evidence |
| --- | --- | --- |
| Public operations: describe, copy, request, install, regenerate, dates | **Built** | Host, on the real Access core |
| Composition adapter: start, material for a TLS stack, change callback, fingerprint | **Built** | Host |
| Bounded DER parser and builders | **Built** | Host, with every truncation, every flipped byte and 60,000 seeded mutations, also under ASan and UBSan |
| Credential store | **Real** in `store.c` over the File fake with the store's test-only protection. **Faked** in the other suites, for fault injection. | Host |
| Hash, signature and random source | **Faked** in the Host suites: real SHA-256, but the "signature" is not ECDSA. **Real** PSA ports on TF-PSA-Crypto in `tests/tls_certificate/psa`. | Host |
| Self-signed certificate, request and PKCS #8 key from a real P-256 key | **Checked**: TF-PSA-Crypto's own key parser takes the key and verifies both signatures with it; OpenSSL 3.0.13 parses all three, verifies the certificate and the request, and completes a TLS 1.3 handshake with them | Host |
| Event provider onto `web.*` records | **Built** | Host, on the recording fake of the event contract |
| Registration with Zephyr's TLS credentials, on either profile | **Not built in the `native_sim` images**, which keep the declared test certificate of #263. The adapter is the interface a composition uses. The RT1060 bench image builds it (`crux_mgmt_rt1060_tls_credentials`, compile-only): it still refuses to start in `main()` and has not run on a board ([feasibility report](rt1060-management-image-feasibility.md)). | None |
| wolfPSA signing, wolfSSL parsing the key and the certificate | **Not run by #190.** Run in [the services image](native-management-services.md) on wolfPSA: the certificate is generated at first boot, loaded at the second with the same fingerprint, and OpenSSL verified it. A run, not a qualification. | `native_sim` |
| Browsers accepting the self-signed profile | **Not run** | None |
| RT1060-EVKB | **Compiled and linked** in the Mbed management image (`samples/boards/nxp/mimxrt1060_evk/web_management`), which `psa-crypto.yml` cross-builds on each pull request and push to `main` that changes more than documentation, and in the bench image (`tests/zephyr/management_rt1060_compile`, one local cross-build), which refuses to start. Neither has run on a board | None for a run |

#### Mutations

Each was applied once to the source on Host, at the review fixes, and the parser, service, install, store and
differential suites were run. A count is the failing checks. 45 mutations: 44 caught, one equivalent. Three came from
the re-check of `c73ed8d`, which no case caught until one was added for each, with no change to the parser. The first
run, at
`f51e277`, also found a gap, a two-byte length that fits one byte, which a case now covers.

| Mutation | Caught by |
| --- | --- |
| Key match skipped | 6 in `service.c`, 258 in `install.c`, 2 in `store.c` |
| Key match on the first byte only | 6 in `service.c`, 258 in `install.c`, 2 in `store.c` |
| Key match on all but the last byte | 8 in `install.c` |
| Bytes after the certificate accepted | 2 in `x509.c`, 8 in `install.c` |
| Non-minimal one-byte long length accepted | 1 in `x509.c` |
| Non-minimal two-byte long length accepted | 2 in `x509.c` |
| A TLV one byte longer than its parent accepted | **Not caught**, also under ASan. Equivalent: each parent must then be used up exactly, and the overrun leaves its count wrapped, so the input is refused before the extra byte is read. |
| Inner and outer algorithms not compared | 1 in `x509.c`, 8 in `install.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| Reversed dates accepted | 2 in `x509.c` |
| Version 3 not required | 1 in `x509.c` |
| Named curve not checked | 1 in `x509.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| Point form not checked | 35 in `x509.c`, 2 in `store.c` |
| Unused bits in the key accepted | 2 in `x509.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| Critical flag not DER TRUE accepted | 2 in `x509.c` |
| Duplicate extension accepted | 1 in `x509.c` |
| Non-minimal integer accepted | 3 in `x509.c`, `differential.c` (1 disagreement) |
| Time without Z accepted | 1 in `x509.c` |
| Policy refusal reported as accepted when malformed checks pass | 27 in `x509.c`, 2 cases crashed in `install.c`, 2 cases crashed in `store.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| Upload too large not refused as such | 2 in `install.c` |
| Universal tag 0 accepted | 1 in `x509.c` |
| Attribute value type and content not checked | 20 in `x509.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| UTF-8 overlong forms accepted | 2 in `x509.c` |
| UTF-8 surrogates accepted | 1 in `x509.c` |
| PrintableString content not checked | 2 in `x509.c` |
| GeneralizedTime before 2050 accepted | 2 in `x509.c` |
| Parsed extension values not checked | 16 in `x509.c` |
| Subject alternative names not checked | 6 in `x509.c` |
| Key usage with an unused bit set accepted, from the re-check | 1 in `x509.c`, after a case was added |
| Subject alternative names: directoryName content not checked, from the re-check | 1 in `x509.c`, after a case was added |
| Subject key identifier with data after it accepted, from the re-check | 1 in `x509.c`, after a case was added |
| Unknown critical extension accepted | 2 in `x509.c` |
| Bound of 32 extensions removed | 1 in `x509.c` |
| Element after the key accepted | 1 in `x509.c` |
| Unique identifier unused bits not checked | 1 in `x509.c`, `differential.c` (at least 10 disagreements with OpenSSL) |
| Key record copy not cleared | 4 in `service.c` |
| PKCS #8 copy kept after a failed start | 1 in `service.c` |
| Refusal not logged | 1 in `service.c`, 73 in `install.c`, 1 in `store.c` |
| Refusal logged with the wrong reason | 6 in `install.c` |
| Upload written over the active buffer | 14 in `service.c`, 12 in `install.c` |
| A held buffer overwritten | 5 in `service.c` |
| Refused stored certificate replaced at start (fail open) | 36 in `service.c` |
| Permission not checked | 15 in `service.c`, 5 in `install.c` |
| Failed save treated as saved | 3 in `service.c`, 4 in `install.c` |
| Stored refusal logged as an upload refusal | 9 in `service.c` |
| Absence assumed on a read error at start | 9 in `service.c` |

#### Local results

Container `crux-190`, image `crux-pilot-devcontainer:local` under amd64 emulation. CI results are in the pull request.

| Check | Level | Result |
| --- | --- | --- |
| Suites before the implementation, against stubs | Host | Red: `x509` 24 of 26 cases failed, `service` 27 of 27, `install` 10 of 10; the event conformance suite did not compile without the new identifier |
| `TlsCertificate.*` and `SecurityEvent.conformance`, `host-debug`, with clang 18 in the root build and with gcc through the runner | Host | Pass |
| The same under `host-sanitize`, with gcc, because this container's clang has no sanitizer runtime: `scripts/test-tls-certificate.sh all` | Host | Pass |
| clang-tidy 18 on the module, the PSA ports and the suites | Host | No finding |
| `scripts/check-format.sh` | Host | Pass |
| `scripts/check-dependencies.sh`, `scripts/check-credential-boundary.py`, `scripts/check_docs.py` | Host | Pass |
| Negative probe by hand, before the automated one: `crux::tls_certificate` made to link the adapter, root configure | Host | Refused by `cmake/CruxCredentialBoundary.cmake`, as intended. Reverted. |
| `scripts/test-tls-certificate.sh psa`, gcc with ASan and UBSan, TF-PSA-Crypto `dc575a2`, OpenSSL 3.0.13 | Host | Pass |
| The mutations above | Host | 44 of 45 caught, one equivalent |
| Review fixes, tests first | Host | Red before the fixes: `x509` 6 of 32 cases failed, the event tests did not build without `web.certificate_unusable`, and the wipe test did not link without its hook |
| `tls_certificate_differential`, 300,000 rounds | Host | 0 disagreements with OpenSSL 3.0.13's `d2i_X509`; 9,994 on the parser before the fixes |
| `TlsCertificate.boundary_leak`, `boundary_clean` | Host | Leak refused by `cmake/CruxCredentialBoundary.cmake`, clean accepted |
| `scripts/check-host.sh`, both presets | Host | **Not run locally.** CI's host workflow runs it. |
| `native_sim`, target compile | | **Not run by #190.** `native_sim` ran in #242: [the services image](native-management-services.md). Target compile: not run |

### Limits

| Limit | Shown by |
| --- | --- |
| No certificate chain: intermediates are neither kept nor served | By design. The record holds one certificate. |
| A release names material by its buffer and generation, not by the take. A stale release after the buffer was reused is refused, but a second release of material from the current generation decrements another holder's count of the same material. Closing that needs a per-take token, a public API change. | `test_stale_release_after_slot_reuse` shows the refused stale release. The double release within a generation is **not shown**. |
| The private key is in RAM as PKCS #8 for the program's life | By design, for Zephyr's TLS credentials. The store's confidentiality basis applies to the stored copy. |
| Mbed profile: the signature port and TLS share one PSA core, whose locks the image must supply, as the [PSA design](psa-crypto-design.md#what-a-provider-must-take-care-of) states | **Not shown by #190.** The module ran in [the services image](native-management-services.md), but no case was written for this race. |
| `psa_sign_hash` is outside the qualified subset | Run here on TF-PSA-Crypto on Host only. #142 ran it in tests on both providers. |
| One more mutex from the Sync pool, which the gate record already counts as full | **Not measured.** The integrated composition must raise the pool. |
| 10,840 bytes of static RAM on the 64-bit Host build: two buffers of 8,800 bytes together, a request buffer of 1,600, the key of 138, and the key record of 101 used during start | `size` and `nm` on the Host object. A 32-bit target differs a little, and nothing was measured there. |
| An install or regeneration waits on one store save, so a web route must run it on a worker | The header says so. No route exists. |
| A browser's view of the self-signed profile, including Safari's validity rule | **Not run** |
| A fuzzer with coverage feedback | **Not run**: this container's clang has no fuzzer runtime. The seeded mutation suite under ASan and UBSan, and the differential test against OpenSSL, stand in. |
| What parsed extension values mean is not checked, and other extension values are not parsed | By design, decision 7. A certificate without server authentication installs and clients refuse it. |

### Owner decisions needed before adoption

These are security-sensitive. **An independent review PASS and green CI are not this approval.**

| # | Decision | Recommendation |
| --- | --- | --- |
| A | The reference self-signed validity, 2026-01-01 to 9999-12-31, against Safari's 825-day rule for TLS server certificates, which no browser run has tested | Accept for a device with no trusted clock; a composition with one sets 825 days |
| B | Decision 2: the private key as PKCS #8 bytes in RAM, handed to Zephyr's TLS credentials, which keep the pointer | Accept: both profiles need it at the pinned Zephyr |
| C | Decision 3: `psa_sign_hash` used by a consumer, outside #142's qualified subset, run on TF-PSA-Crypto on Host in #190, and on both providers on `native_sim` in #242 | Accept for review now, and qualify it on wolfPSA before a Wolf-profile composition. #242 ran it on wolfPSA, which is not a qualification. |
| D | Decision 5: the two event identifiers and their classes | Accept |

### Decisions for review

Each was taken without asking the owner, as the task instructs. The narrower choice was taken where there was one.

| # | Decision | Why | If changed |
| --- | --- | --- | --- |
| 1 | A component of its own, `components/tls_certificate`, with a public header for sessions and an adapter for the composition | Keeps it apart from `components/web`, where #281 and #189 work, and from either TLS library | A move into `components/web` |
| 2 | The module reads no clock. The reference notBefore is 2026-01-01, and notAfter `99991231235959Z`. | A device with no clock cannot renew on time, and a fixed expiry date would hit every device at once | A composition with a trusted clock sets its own dates |
| 3 | The TLS stack gets the key as PKCS #8 bytes through the composition-only adapter | Zephyr's TLS credentials take bytes on both profiles and keep the pointer | An opaque key on the Mbed profile alone |
| 4 | The adapter target links the credential adapter, so the existing boundary rule covers it | No change to a protected or shared CMake module | A rule of its own |
| 5 | Two new identifiers: `web.certificate_rejected`, 0x0603, routine like `config.rejected`, for an upload; `web.certificate_unusable`, 0x0604, change class like `credential.slot_invalid`, for the stored certificate refused at start | The contract adds identifiers and never reuses one. A refused upload changes nothing; a refused stored certificate takes HTTPS down, so its record must survive a full ring. Changed after the review of `d7e86bd`, which had one routine identifier for both. | Other classes, or one identifier |
| 6 | A stored certificate refused at start fails closed and is never regenerated there | A missing or invalid credential fails closed in the store's rules, and silent regeneration would replace an operator's certificate | Regenerate with an event |
| 7 | DER only, one certificate, dates not checked, and the meaning of extension values not checked | The design says format and key match only; a client decides the rest | PEM, a chain record, or requiring digital signature and server authentication |
| 8 | Refusal classes: malformed, invalid, key mismatch, too large | Each tells an operator something different | Fewer classes |
| 9 | The lock is polled, so a busy module answers `BUSY` | A web thread never waits behind a save | A bounded wait |
| 10 | Two certificate buffers; a change returns `BUSY` while both are held | Zephyr keeps the pointer; overwriting a registered buffer would race a handshake | A copy into Zephyr's own storage, which it does not offer |
| 11 | The self-signed profile in [the table above](tls-certificate.md#what-the-device-generates), with no key identifiers | What clients need and no more | Add subject and authority key identifiers |
| 12 | The fingerprint is also available without a session, through the adapter | The first connection needs it before anyone can log in, and it is public | Only through a session |
| 13 | At most 4 alternative names, and a common name of 1 to 64 safe characters | Bounds the request at 1,536 bytes and the certificate well inside its record | Wider rules |
| 14 | The request asks only for alternative names | CAs set usage themselves | Request key usages too |
| 15 | No web routes, no Zephyr registration, no `native_sim` image in #190 | The task makes the interface and its Host tests the deliverable | Follow-up work |
| 16 | "Format" includes what a client's decoder needs: string types and their content in names, the time form for each year, the structure of five extension values, and no unknown critical extension | The review of `d7e86bd` found certificates for the device key that the parser installed and OpenSSL refused, which would leave HTTPS down until someone reached the serial console. Refusing them up front is the narrower outcome. | Parse every extension, or check fewer |
| 17 | TeletexString content is accepted unchecked | Its T.61 repertoire is not decoded consistently by clients, and old CAs wrote Latin-1 in it | Refuse TeletexString |
| 18 | The differential test links the Host's OpenSSL `libcrypto`, and only when CMake finds its headers; otherwise it is skipped with a message | It is a test oracle, not a dependency of the module | Fetch OpenSSL, or keep the test local |
| 19 | The key record read at start is copied into a static buffer, cleared before start returns | A test can then show that it is cleared; on the stack it could not | The stack, with the wipe untested |
| 20 | The module's lock is taken after `crux_access_check` and held across `crux_credential_write`, the Access session getters and the event emit. It is recorded in the [gate's lock order](plans/secure-management-gate-decisions.md#rules-across-the-contracts). | No path takes it from under the store lock, the Access state lock or the ring lock, so there is no cycle today | Release it across the save |
| 21 | One more Sync mutex, beyond the eight the gate record already counts as claimed. Recorded there for #197. | The default pool of 8 is then exceeded in a composition with every service, which must raise `CRUX_SYNC_MUTEX_COUNT` | Share the store's lock |

### Not verified

- Registration of the material with Zephyr's TLS credentials, and a handshake on either profile with it.
- wolfPSA signing, and wolfSSL parsing the PKCS #8 key and the certificate. TF-PSA-Crypto's key parser and OpenSSL took
  them.
- Any browser with the self-signed profile.
- A change of certificate under a running listener on either profile.
- Multithreaded use beyond the contention cases, which run on one thread through hooks.
- RT1060-EVKB RAM, stack and timing. The module is compiled and linked in the Mbed management image (in CI) and the bench image (locally), and has not run on a board.
- Entropy: Host suites use a counting fake, and the PSA composition uses the Host kernel's random source.
