# TLS certificate model

Reader: a developer who composes or operates a device that serves HTTPS.
Purpose: the reference for `components/tls_certificate`, which holds the device's TLS key and certificate.

In short:

- The device makes an ECDSA P-256 key and a self-signed certificate at first boot, signs certificate requests, and installs an operator's certificate.
- An uploaded certificate is checked for format and key match only.
- The framework's web management start, or a product's own adapter code, registers the certificate and key with the TLS stack. No web route calls this module.
- The API is Experimental. Physical verification: no board evidence exists. The [owner decisions](#owner-decisions-needed-before-adoption) before adoption are open.

The design follows the [certificate model](plans/secure-management-web-design.md#certificate-model) of the web design.
Delivery evidence is in the [validation record](tls-certificate-validation.md).

Owner: `components/tls_certificate`.

| Header | What it offers |
| --- | --- |
| `<crux/tls_certificate.h>` | Get, copy, request, install and regenerate. None returns the key. |
| `<crux/tls_certificate_start.h>` | Start, material, change callback and fingerprint. They carry the key to the application's TLS registration (ADR-0004 phase 1a, Experimental). |

The usage target is `crux::tls_certificate`.
The adapter header `crux_tls_certificate_adapter.h` only forwards to the second header, for the compositions of this repository.
The target `crux_tls_certificate_adapter` is for a composition and its TLS provider only.
The private ports are in `components/tls_certificate/src/tls_certificate_port.h`.
The PSA provider is in `components/tls_certificate/ports/psa`, and the event provider is `crux_tls_certificate_security_events`.

## What is built, faked and untested

| Item | State |
| --- | --- |
| Public operations, composition adapter, bounded DER parser and builders, event provider | Built, tested on the Host |
| Credential store | Real in `store.c`, over the File fake with the store's test-only protection. Faked in the other suites, for fault injection. |
| Hash, signature and random source | Faked in the Host suites: real SHA-256, but the "signature" is not ECDSA. Real PSA ports on TF-PSA-Crypto in `tests/tls_certificate/psa`, which CI does not run. |
| wolfPSA signing and wolfSSL loading the key and certificate | Run on `native_sim` in [the services image](native-management-services.md). A run, not a qualification. |
| Registration with Zephyr's TLS credentials | Built in the framework's web management start (`framework/compose/management_start.c`). Not built in the `native_sim` test images under `tests/native/`, which serve the declared test certificate. The [Mbed management image](rt1060-mbed-management-image.md) and the RT1060 bench image build it. The bench image refuses to start. Physical verification: no board evidence exists for any of them. |

What is not shown is listed under [Limits](#limits). The evidence level is in [Component readiness](component-readiness.md).

## Structure

```mermaid
flowchart TB
    subgraph consumers["Consumers"]
        routes["A web or command line service<br/>tls.manage"]
        console["Serial console<br/>fingerprint at boot"]
        tlsprov["Composition's TLS provider<br/>Zephyr TLS credentials"]
    end
    subgraph component["components/tls_certificate"]
        public["crux/tls_certificate.h<br/>get, copy, request, install, regenerate"]
        adapter["crux/tls_certificate_start.h<br/>start, material, on_change, fingerprint"]
        core["tls_certificate.c<br/>state, two buffers, lock"]
        der["tls_x509.c<br/>bounded DER parse and build"]
        port["tls_certificate_port.h<br/>sha256, sign, random, event"]
    end
    subgraph below["Selected by the composition"]
        store["Credential store<br/>TLS_KEY, TLS_CERTIFICATE records"]
        access["crux_access<br/>crux_access_check"]
        psa["ports/psa<br/>PSA Crypto"]
        events["crux_tls_certificate_security_events<br/>web.certificate_*"]
    end
    stacks["Mbed TLS or wolfSSL socket backend"]
    routes --> public
    console --> adapter
    tlsprov --> adapter
    tlsprov --> stacks
    public --> core
    adapter --> core
    core --> der
    core --> port
    core --> access
    core -->|credential adapter, PRIVATE| store
    port --> psa
    port --> events
```

The module depends on neither TLS library. Both socket backends read Zephyr's TLS credentials, so a composition hands
the material to `tls_credential_add` for either profile.

| Target | Who links it | What it exposes |
| --- | --- | --- |
| `crux::tls_certificate` | A web or command-line service, a product | Both public headers. On Host it links the core, which needs the ports, so an image without providers does not link. In the Zephyr module (`CONFIG_CRUX_TLS_CERTIFICATE`) it is an INTERFACE target that adds the include root and links `crux::access`, and the module links the library itself. |
| `crux_tls_certificate_adapter` | A composition and its TLS provider, always `PRIVATE` | The forwarding adapter header. It links `crux_credential_adapter` on purpose, so `cmake/CruxCredentialBoundary.cmake` refuses any public target or project that reaches it. |
| `crux_tls_certificate_security_events` | A composition | Nothing. It implements the event port. |
| `ports/psa/tls_certificate_psa.c` | A composition with a PSA provider | Nothing. It implements the hash, signature and random ports. |

### Boot order

| Step | Call | Notes |
| --- | --- | --- |
| 1 | `crux_credential_start` | As the store requires |
| 2 | `crux_access_init`, `crux_security_event_init` | As their contracts require |
| 3 | `crux_tls_certificate_on_change` | Optional, before start |
| 4 | `crux_tls_certificate_start(options, &how)` | Ensures the P-256 key, then loads or generates the certificate. A failure can be retried, except a refused stored certificate, which stays refused until an operator acts. |
| 5 | `crux_tls_certificate_fingerprint` | The composition prints it on the serial console or in the log, for the first connection |
| 6 | `crux_tls_certificate_material_take`, then `tls_credential_add` for the certificate and the key | Before the TLS listener starts. Nothing is served if this fails. |

`require_existing_identity` in the options, false by default, is for a product that makes the key and the certificate while the device is prepared and never at a normal boot. Set, start refuses with `CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY` when either record is missing, before anything is written, and the product enters its own recovery. An [account-only reset](management-in-a-product.md#account-only-reset) keeps both records, so the next start loads them and the fingerprint stays the same.

```mermaid
sequenceDiagram
    participant C as Composition
    participant T as tls_certificate
    participant S as Credential store
    participant P as PSA port
    participant Z as Zephyr TLS credentials
    C->>T: start(options)
    opt require_existing_identity
        T->>S: is TLS_KEY stored, is TLS_CERTIFICATE stored
        T-->>C: NO_IDENTITY if either is missing, nothing written
    end
    T->>S: key_ensure(TLS_KEY, ECDSA P-256)
    T->>S: read(TLS_KEY), build PKCS #8, clear the copy
    T->>S: read(TLS_CERTIFICATE)
    alt absent: first boot
        T->>P: random serial, SHA-256 of the TBS, sign
        T->>S: write(TLS_CERTIFICATE)
        T-->>C: GENERATED, web.certificate_replaced
    else present and matching
        T-->>C: STARTED
    else malformed, invalid or another key's
        T-->>C: refused, web.certificate_unusable, nothing served
    end
    C->>T: material_take
    C->>Z: tls_credential_add(certificate), tls_credential_add(PKCS #8 key)
```

### States

```mermaid
stateDiagram-v2
    [*] --> NotStarted
    NotStarted --> NotStarted: start fails, retry allowed
    NotStarted --> Active: start, generated or loaded
    NotStarted --> NoCertificate: start, stored certificate refused
    NoCertificate --> Active: install or regenerate, by a session
    Active --> Active: install or regenerate, previous kept on any refusal
```

| State | Describe, copy, material, fingerprint | Request | Install, regenerate |
| --- | --- | --- | --- |
| NotStarted | `NOT_READY` | `NOT_READY` | `NOT_READY` |
| NoCertificate | `NOT_READY`, so a TLS provider serves nothing | Allowed: it needs the key alone | Allowed, for recovery |
| Active | Allowed | Allowed | Allowed |

## Interface

### Public operations

Every operation checks `tls.manage` through `crux_access_check` first, before the module's lock, as the
[gate's lock rule](plans/secure-management-gate-decisions.md#rules-across-the-contracts) asks. The lock is polled: an
operation that finds another running returns `BUSY` and does not wait.

| Operation | Does | Waits on storage | Logs |
| --- | --- | --- | --- |
| `crux_tls_certificate_get` | Describes the active certificate: source, SHA-256 fingerprint and its text, subject and issuer common names, dates, length, and `CRUX_TLS_CERTIFICATE_CHECKS` | No | Nothing |
| `crux_tls_certificate_copy` | Copies its DER bytes, which are public | No | Nothing |
| `crux_tls_certificate_request` | Builds a PKCS #10 request for the device key, with given names or the start's | No | Nothing |
| `crux_tls_certificate_install` | Checks, saves and activates an operator's certificate | Yes, one save | `web.certificate_replaced`, or `web.certificate_rejected` |
| `crux_tls_certificate_regenerate` | Makes a new self-signed certificate with a new serial number | Yes, one save | `web.certificate_replaced`, `self_signed` |
| `crux_tls_certificate_dates_at` | Compares dates with a clock that may be unset | No, and needs no session | Nothing |

| Result | Meaning |
| --- | --- |
| `ERR_MALFORMED` | Not one strict DER X.509 certificate with nothing after it: a PEM file, a truncated one, a request, any DER rule broken, universal tag 0, a name value that is not one of the string types names use or whose content breaks its type (UTF-8, PrintableString, IA5String, NumericString, BMPString, UniversalString), a GeneralizedTime for a year from 1950 to 2049, or a malformed value of basic constraints, key usage, extended key usage, subject alternative names or subject key identifier |
| `ERR_INVALID` | Well formed, but not X.509 v3, not an uncompressed P-256 key, inner and outer signature algorithms differ, notAfter before notBefore, a serial over 20 octets, one extension twice, more than 32 extensions, or a critical extension the device does not recognise |
| `ERR_KEY_MISMATCH` | Another key's certificate |
| `ERR_TOO_LARGE` | Over 4,088 bytes, the largest that fits the store's certificate record with this module's header |
| `ERR_STORE` | The save failed and the previous certificate stays active. As for any replaced record of the store, a failed save can still win at the next boot if the store could not invalidate it. |
| `ERR_BUSY` | Another operation runs, or both buffers are held by the TLS side. Nothing was checked or logged. |

### Composition adapter

These calls are declared in the public `<crux/tls_certificate_start.h>`, which `crux::tls_certificate` carries, so a product needs no adapter directory (ADR-0004 C2). The credential boundary rule is unchanged: the public target never reaches the credential adapter, and `crux_tls_certificate_adapter` is still refused.

| Function | Does |
| --- | --- |
| `crux_tls_certificate_start` | Validates the options, ensures the key, loads or generates, as in the sequence above |
| `crux_tls_certificate_material_take`, `_release` | Borrow the active certificate's buffer and the key, for a TLS stack that keeps pointers |
| `crux_tls_certificate_on_change` | A callback after an install or a regeneration, on that thread, with no lock held |
| `crux_tls_certificate_fingerprint` | The fingerprint text without a session, for the serial console and boot log |

Zephyr's `tls_credential_add` keeps the pointer it is given. The module therefore owns two certificate buffers and one key
buffer. A change writes the buffer that is not active, and returns `BUSY` if the TLS side still holds that one. A TLS
provider's change callback takes the new material, registers it, and releases the old, so neither buffer changes under
the stack. `test_material_held_blocks_overwrite` holds both and shows the refusal.

On the Wolf profile the socket patch may read credentials when the listener is created rather than at each handshake.
Whether a change needs the listener recreated there is **not known**.

### Stored record

The `CRUX_CREDENTIAL_RECORD_TLS_CERTIFICATE` record of the store, sealed with the rest of the image.

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| 0 | 4 | Magic | `CXTC` |
| 4 | 1 | Format | 1 |
| 5 | 1 | Source | 1 self-signed, 2 installed |
| 6 | 2 | Reserved | Zero |
| 8 | n | Certificate | DER, at most 4,088 bytes, so the record fits the store's 4,096-byte limit exactly, which a build assertion holds |

Any other header, a certificate that does not parse, or one for another key, is refused at start and never replaced
there.

## The certificate

### What the device generates

| Field | Value | Why |
| --- | --- | --- |
| Version | 3 | Extensions |
| Serial number | 16 random bytes, the top two bits `01` | Positive, always 16 bytes, new at each regeneration, so a browser never sees two certificates with one issuer and serial |
| Signature | `ecdsa-with-SHA256` over the device key | P-256 on both profiles |
| Subject and issuer | `CN=` the composition's common name | 1 to 64 of `[A-Za-z0-9 ._-]` |
| notBefore | The composition's value, by default 2026-01-01T00:00:00Z | See [Dates](#dates-without-a-clock) |
| notAfter | `99991231235959Z`, or notBefore plus the composition's days | |
| Basic constraints | Critical, not a CA | |
| Key usage | Critical, digital signature | TLS 1.3 with ECDSA |
| Extended key usage | Server authentication | Safari's platform requires it of a TLS server certificate |
| Subject alternative names | The composition's DNS names and IPv4 and IPv6 addresses, at most 4, left out when none | Browsers match the name here and ignore the common name |

The certificate has no subject or authority key identifier.
A certificate request asks only for the alternative names, because a CA sets the usage itself.

### What an upload is checked for

| Checked | Not checked |
| --- | --- |
| Exactly one DER element, with definite and minimal lengths, low tag numbers, no universal tag 0, and nothing after it | The signature, so any issuer and any signature algorithm is accepted |
| The X.509 shape: TBS, algorithm, signature, and inside the TBS each field in order | The chain: one certificate only, and no intermediate is kept or served |
| Version 3, a serial of at most 20 octets, the same algorithm inside and outside | Trust in any CA |
| Names: each value one of UTF8String, PrintableString, IA5String, NumericString, TeletexString, BMPString or UniversalString, with its content valid for the type. TeletexString content is not checked. | Revocation |
| Times: `YYMMDDHHMMSSZ` for 1950 to 2049 and `YYYYMMDDHHMMSSZ` otherwise, real dates, notAfter not before notBefore | The names against the device's address |
| Extensions: each well formed, none twice, at most 32. The values of basic constraints, key usage, extended key usage, subject alternative names and subject key identifier are parsed for their structure. A critical extension other than those and name constraints, certificate policies, policy mappings, policy constraints and inhibit any policy is refused. | The values of any other extension, which are not parsed |
| An uncompressed P-256 point equal to the device key's | What the parsed values say: a certificate whose key usage lacks digital signature, or whose extended key usage lacks server authentication, is installed, and clients will refuse it |
| At most 4,088 bytes | The dates against any clock: an expired certificate is installed and reported |

The parser has no recursion and no allocation. Each read is checked against what remains of its parent, and each parent
must be used up exactly. It copies the subject's and issuer's first common name, with any byte outside printable ASCII
shown as `?`, so a description never carries raw input.

PrintableString is checked against its specified character set, which is stricter than OpenSSL: OpenSSL loads a
PrintableString holding `*`, `@`, `_` or `&`, and this parser refuses it. An older CA's certificate with a wildcard
common name in a PrintableString is therefore refused as malformed. That follows the specification and fails safe:
nothing is installed, and the previous certificate stays.

A differential test holds the parser to OpenSSL's decoder: of 300,000 seeded mutations of the OpenSSL fixtures, every one
the parser accepts must also decode with `d2i_X509`.

### Dates without a clock

**Decision: the module reads no clock.** The composition passes notBefore and a validity in days.

| Case | notBefore | notAfter |
| --- | --- | --- |
| Reference, clock unset or untrusted | `CRUX_TLS_CERTIFICATE_DEFAULT_NOT_BEFORE_S`, 2026-01-01T00:00:00Z | `99991231235959Z`, RFC 5280's value for no well-defined expiration |
| A composition that trusts its clock | Its time | Its choice, such as 825 days |

A fixed notBefore in the past is valid for any client whose own clock is right. A fixed notAfter would expire on one
date whatever the boot date, and a device with no clock cannot renew on time, so the reference sets none. Safari's
platform has refused TLS server certificates valid for more than 825 days; whether that applies to a self-signed
certificate a user has accepted is **not known**: no browser behaviour is shown. A composition with a trusted clock can set
825 days and regenerate before then.

`crux_tls_certificate_dates_at` reports `UNKNOWN` when the clock is unset, and never `EXPIRED` for no expiry.

## The private key

| Where | Form | Who can reach it |
| --- | --- | --- |
| Credential store, `TLS_KEY` record | 32-byte scalar, sealed with the image | The store's adapter, linked privately. On the planned basis someone with the medium and the chip ID can read it, as the [store declares](credential-store.md#limits). |
| This module's RAM | One PKCS #8 copy of 138 bytes, for the life of the program | The TLS stack, through the material, which the product's registration code takes with `crux_tls_certificate_material_take()` (ADR-0004 C4, A1), and the signature port. The copy read from the store is cleared at once. |
| Zephyr TLS credentials | A pointer to that copy | The socket backend, which parses it per connection |
| Signature port | The scalar, for one signature | PSA imports it into a volatile key slot, signs and destroys the slot |

"Exported" here means leaving the device, or reaching a management route, a command, a file area, an
event or a log, or being returned by an operation that takes a session.
The private key is never exported in that sense.
The one accepted exception is `crux_tls_certificate_material_take()` in `<crux/tls_certificate_start.h>` (ADR-0004 C4, A1).
It hands the PKCS #8 bytes to the image's TLS registration, so product adapter code holds the key while it registers it.
The TLS stack in the same image is the key's user, and Zephyr's credential interface takes key bytes on
both profiles, so the material holds them. An opaque PSA key would keep the scalar out of the TLS stack on the Mbed
profile, but Zephyr's TLS credentials at the pinned revision take no key handle, and wolfSSL does not use PSA.

## Events

| Identifier | Class | Result | Subject | When |
| --- | --- | --- | --- | --- |
| `web.certificate_replaced` 0x0602 | C | `OK` | `self_signed` | First boot, with no user, or a regeneration, with the session's user and origin |
| `web.certificate_replaced` 0x0602 | C | `OK` | `installed` | An install |
| `web.certificate_replaced` 0x0602 | C | `FAILED` | `save_failed` | A save failed and the previous certificate stays |
| `web.certificate_rejected` 0x0603 | R | `INVALID` | `malformed`, `invalid`, `key_mismatch`, `too_large` | An upload refused after the permission check |
| `web.certificate_unusable` 0x0604 | C | `FAILED` | `malformed`, `invalid`, `key_mismatch` | The stored certificate refused at start, so nothing is served. A change event, like `credential.slot_invalid`, so a full ring still admits it. |

A refused permission is Access's `access.permission_denied`, and this module logs nothing for it, so a session without
`tls.manage` learns nothing about its upload. No event holds certificate or key bytes: the port's structure has none.

## Permissions

`tls.manage`, the name the [gate record](plans/secure-management-gate-decisions.md#rules-across-the-contracts) fixes,
covers every public operation, as the web design's route table states.
The module's lock is taken after `crux_access_check` and held across the credential store write, the Access session getters and the event emit, as the [gate's lock order](plans/secure-management-gate-decisions.md#rules-across-the-contracts) records. A product's role table grants it. The fingerprint
for the first connection therefore comes from the serial console, not from a route.

## User guidance

### The first connection

The device's own certificate is not signed by anyone the browser trusts, so the first visit shows a warning. Do not
click through it blindly.

1. Read the device's SHA-256 fingerprint from the serial console or the log, where the composition prints it at boot, or from
   someone who has.
2. In the browser's warning, open the certificate details and find its SHA-256 fingerprint.
3. Compare all 32 pairs. If they match, accept the certificate for this site. If they differ, stop: something between
   you and the device may be presenting its own certificate, or the device has a new one, which its console shows.
4. A browser remembers the exception for one name or address. Another name, or a new address, asks again.
5. To end the warnings, have the device's request signed by a CA your clients trust, and install the result.

### Replacing the certificate

1. Call `crux_tls_certificate_request`. No web route exists for it. The device signs a request with its own
   key. The key never leaves the device.
2. Have the request signed. The device does not check the result's chain, so the CA's intermediate certificates must
   already be known to clients.
3. Install the signed certificate in DER form. A PEM file is refused as malformed. The result states that the
   certificate was checked for format and a key match only.
4. A refused upload changes nothing, and the device keeps serving the previous certificate.

### Expiry

| Certificate | What happens |
| --- | --- |
| The reference self-signed one | It does not expire. Browsers still warn, because nobody they trust signed it. |
| An installed one | The device keeps serving it after notAfter, and its description shows the dates. With a trusted clock, `dates_at` reports `EXPIRED`. Browsers refuse it until a renewed certificate is installed. Install the renewal before notAfter. |
| Any | The device does not check dates on upload, so it accepts a certificate that has already expired or is not yet valid. Check the dates in the result. |

The reference configuration sends no HSTS, so an expired or reset certificate brings back the warning rather than
locking users out, as the web design explains.

### An address change

| Certificate | What happens |
| --- | --- |
| Self-signed | It is not regenerated by itself. Its alternative names still give the old address, so browsers add a name mismatch to the warning. The fingerprint is unchanged, so the comparison above still works. An administrator can regenerate it with the new names ([Recovery](#recovery) says how), which gives a new fingerprint to compare. |
| Installed | It does not name the device's new address. The device keeps serving it until an operator installs one that does. |

### Recovery

When the stored certificate is refused at boot, as after a key rotation through `crux_credential_key_replace`, the device
serves no HTTPS, and the event log shows `web.certificate_unusable` with the reason. An administrator on the serial console
installs a certificate for the key or regenerates a self-signed one. No serial command and no web route does this yet:
the product's code calls `crux_tls_certificate_install()` or `crux_tls_certificate_regenerate()` with that
administrator's session. Nothing regenerates silently.

## Tests

`scripts/test-tls-certificate.sh host` runs the suites under the `host-debug` and `host-sanitize` presets and clang-tidy
on the module and its suites. The root Host build also runs them as `TlsCertificate.*` under `scripts/check-host.sh`, which
CI runs. `scripts/test-tls-certificate.sh psa` runs the PSA composition and the OpenSSL checks, which CI does not run.

| Suite | Covers |
| --- | --- |
| `tls_certificate_x509` | Six certificates made by OpenSSL; hand-made variants of each refusal, including each string type and its content, universal tag 0, the time form for each year, each parsed extension value, unknown critical extensions, 32, 33 and 120 extensions, an element after the key, and unique-identifier bits; three byte edits of a certificate for the device key; every truncation of four certificates; every byte of one flipped three ways; 60,000 seeded random mutations; the builders' output, bounds, signature encoding, serial forms, dates across 2050, the largest names, name rules, and the PKCS #8 bytes |
| `tls_certificate_differential` | 300,000 seeded mutations of the fixtures; every one the parser accepts must decode with OpenSSL's `d2i_X509`. Built only where CMake finds OpenSSL's headers. |
| `TlsCertificate.boundary_leak`, `boundary_clean` | A separate project configured twice: a consumer reaching the adapter is refused by the credential boundary rule, and one of the public target is accepted |
| `tls_certificate_service` | First boot, a later boot, start's arguments and failures, a stored record refused for each reason and recovered, read failures, permissions, the request, regeneration and an address change, the material and its two buffers, contention, no output holding the private key, and the key record and the PKCS #8 copy cleared when start fails |
| `tls_certificate_install` | Each kind of refusal logged with nothing changed, every truncation and flip of another key's certificate, accepted certificates, a failed save, and the checks statement |
| `tls_certificate_store` | The module on the real credential store: first boot, a power cycle, refused uploads leaving the stored record, an installed certificate across a power cycle, an unusable store, a store-generated key, the same certificate after an account-only erase, self-signed or installed, and `require_existing_identity` refusing with nothing written |
| `tls_certificate_events` | Each port event to its record, on the recording fake of the event contract |
| `tls_certificate_cpp_headers` | Both headers from C++ |
| `tests/tls_certificate/psa` | The PSA ports on TF-PSA-Crypto: SHA-256 known answer, random draws, a refused zero scalar; a real P-256 key's certificate, request and PKCS #8 key, parsed and verified with TF-PSA-Crypto's key parser. OpenSSL then parses all three, verifies the certificate for the server purpose and the request, matches the key to both, completes a TLS 1.3 handshake, and gives the same fingerprint text. |

`fixtures.h` holds only public parts of the OpenSSL certificates: no private key of any of them is in the repository.

## Limits

| Limit | Detail |
| --- | --- |
| No certificate chain | The record holds one certificate. Intermediates are neither kept nor served. |
| Double release within one generation | A release names material by its buffer and generation, not by the take. A stale release after the buffer was reused is refused. A second release of material from the current generation decrements another holder's count of the same material, and no test shows it. Closing that needs a per-take token, a public API change. |
| Private key in RAM | It stays as PKCS #8 for the program's life, for Zephyr's TLS credentials. The store's confidentiality basis applies to the stored copy. |
| Mbed profile concurrency | The signature port and TLS share one PSA core with no lock, as the [PSA design](psa-crypto-design.md#what-a-provider-must-take-care-of) states. No test covers this race. |
| `psa_sign_hash` | It is outside the qualified PSA subset. Tests have run it on both providers, which is not a qualification. |
| Sync pool | The module takes one mutex beyond the eight that the gate record counts as claimed. A composition with every service must raise `CRUX_SYNC_MUTEX_COUNT`. |
| Static RAM | Two certificate buffers (8,800 bytes together), a request buffer (1,600), the key (138) and the key record used during start (101): 10,840 bytes on the 64-bit Host build. Not measured on a 32-bit target. |
| Blocking save | An install or a regeneration waits on one store save, so a web route must run it on a worker. |
| Parsed values | What parsed extension values mean is not checked, and other extension values are not parsed. A certificate without server authentication installs, and clients refuse it. |
| Browsers | No browser behaviour with the self-signed profile is shown, including Safari's validity rule. |
| Listener | A change of certificate under a running listener is not shown on either profile. A handshake with registered material on a target is not shown. |
| Threads | Multithreaded use is shown only by the contention cases, which run on one thread through hooks. |
| Target | RT1060-EVKB RAM, stack and timing are not measured. Physical verification: no board evidence exists. |
| Entropy | Host suites use a counting fake, and the PSA composition uses the Host kernel's random source. |
| Fuzzing | No coverage-guided fuzzer runs. The seeded mutation suite under ASan and UBSan, and the differential test against OpenSSL, stand in. |

## Owner decisions needed before adoption

These are security-sensitive and open. **An independent review PASS and green CI are not this approval.**

| # | Decision | Recommendation |
| --- | --- | --- |
| A | The reference self-signed validity, 2026-01-01 to 9999-12-31, against Safari's 825-day rule for TLS server certificates, which no browser run has tested | Accept for a device with no trusted clock. A composition with one sets 825 days. |
| B | The private key as PKCS #8 bytes in RAM, handed to Zephyr's TLS credentials, which keep the pointer | Accept: both profiles need it at the pinned Zephyr |
| C | `psa_sign_hash` used by a consumer, outside the qualified PSA subset | Accept for review, and qualify it on wolfPSA before a Wolf-profile composition. A `native_sim` run on wolfPSA is not a qualification. |
| D | The event identifiers `web.certificate_rejected` and `web.certificate_unusable` and their classes | Accept |

## Decisions for review

These were taken without the owner, and apply until the owner changes them.
Their reasons and alternatives are in the [validation record](tls-certificate-validation.md).

| # | Decision |
| --- | --- |
| 1 | A component of its own, `components/tls_certificate`, with a public header for sessions and an adapter for the composition |
| 2 | The module reads no clock. The reference notBefore is 2026-01-01, and notAfter `99991231235959Z`. |
| 3 | The TLS stack gets the key as PKCS #8 bytes through the composition-only adapter |
| 4 | The adapter target links the credential adapter, so the existing boundary rule covers it |
| 5 | The identifiers: `web.certificate_rejected`, 0x0603, routine like `config.rejected`, for an upload; `web.certificate_unusable`, 0x0604, change class like `credential.slot_invalid`, for the stored certificate refused at start |
| 6 | A stored certificate refused at start fails closed and is never regenerated there |
| 7 | DER only, one certificate, dates not checked, and the meaning of extension values not checked |
| 8 | Refusal classes: malformed, invalid, key mismatch, too large |
| 9 | The lock is polled, so a busy module answers `BUSY` |
| 10 | Two certificate buffers; a change returns `BUSY` while both are held |
| 11 | The self-signed profile in [the table above](#what-the-device-generates), with no key identifiers |
| 12 | The fingerprint is also available without a session, through the adapter |
| 13 | At most 4 alternative names, and a common name of 1 to 64 safe characters |
| 14 | The request asks only for alternative names |
| 16 | "Format" includes what a client's decoder needs: string types and their content in names, the time form for each year, the structure of five extension values, and no unknown critical extension |
| 17 | TeletexString content is accepted unchecked |
| 18 | The differential test links the Host's OpenSSL `libcrypto`, and only when CMake finds its headers; otherwise it is skipped with a message |
| 19 | The key record read at start is copied into a static buffer, cleared before start returns |
| 20 | The module's lock is taken after `crux_access_check` and held across `crux_credential_write`, the Access session getters and the event emit. It is recorded in the [gate's lock order](plans/secure-management-gate-decisions.md#rules-across-the-contracts). |
| 21 | One more Sync mutex, beyond the eight the gate record already counts as claimed. |
