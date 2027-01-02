# Secure management: a review guide

This guide is for a reviewer who must judge the secure management of Crux for a real product from the documents alone.
It describes the controls as built, the threats and the assumptions, which checks cover each part, and the [open items](#open-items).
It adds no behaviour and no decision, and a claim that could not be checked is marked **unverified**.

> **No published record shows a management service running on a board.**
> Nothing here supports a claim about the speed, the stack use, the entropy or the safety of a device.
> [Component readiness](component-readiness.md) holds the evidence level of each component, and a product tests its own board.

| To learn | Read |
| --- | --- |
| How to compose the services in a product | [Secure management in a product](management-in-a-product.md) |
| The threats of an image of the framework, row by row | [Framework threat model](framework/design/framework-threat-model.md#4-threats) |
| Which decisions of the original design are in force | [Secure management design](plans/secure-management-design.md) |
| The terms | [Management glossary](management-glossary.md) |

| Level | Meaning here |
| --- | --- |
| **Linux test** | A test that runs on Linux, usually on fakes of the layers around the code under test |
| **`native_sim`** | The code that a product links runs on Zephyr's `native_sim`, with real cryptography and a **test-only entropy source** ([what "real" means there](psa-crypto-design.md#what-real-means-on-native_sim)) |
| **Target build** | Built for `mimxrt1060_evk@B//qspi`. Nothing runs. |

## The security model as built

### Trust boundaries

```mermaid
flowchart LR
    subgraph net["Network: untrusted"]
        browser["Browser or curl"]
        sshc["SSH and SFTP client"]
    end
    subgraph local["Local access: trusted for setup"]
        serialc["Serial console user"]
        person["Person at the device while it starts"]
        reader["Anyone who can read Flash, the medium or the chip ID"]
    end
    subgraph device["Device image"]
        https["HTTPS listener<br/>TLS 1.3, one suite"]
        sshl["SSH listener<br/>wolfSSH"]
        console["Serial console"]
        input["Reset input<br/>if the image has it"]
        syslog["Remote syslog<br/>if the image has it"]
        access["Access: accounts, roles,<br/>8 session slots, delays"]
        events["Security events<br/>RAM ring, to Logging<br/>files only if enabled"]
        store[("Credential store<br/>two sealed slots<br/>NOT confidential")]
    end
    logserver["Syslog server"]
    browser -->|"TLS"| https
    sshc -->|"SSH"| sshl
    serialc -->|"UART"| console
    https --> access
    sshl --> access
    console --> access
    access --> store
    access --> events
    events --> syslog
    syslog -->|"TLS"| logserver
    person -->|"no login"| input
    input -->|"factory reset"| store
    reader -.->|"reads every secret"| store
```

| Boundary | What protects it | Source |
| --- | --- | --- |
| Network to HTTPS | TLS 1.3 only, `TLS_AES_128_GCM_SHA256`, no plain listener and no redirect; a missing certificate means nothing listens | [HTTPS composition](https-composition.md#declared-tls-profile), [no plain listener](https-composition.md#no-plain-http-listener-and-no-redirect) |
| Network to SSH | wolfSSH with a fixed algorithm list, `max_auth_attempts` 3, a 30 s login timer, 4 connections | [Product guide, SSH](management-in-a-product.md#ssh), [Kconfig](management-in-a-product.md#kconfig) |
| Channels to Access | Every channel logs in through Access, which holds one session table, one delay table and the role check | [Access contract](access-contract.md) |
| Access to storage | The credential store seals each slot with a key derived from the device ID; it is **not confidential** against someone with the medium and the chip ID | [Credential store](credential-store.md#limits) |
| Syslog server | Remote syslog (Experimental, off by default) opens one TLS connection to the one configured server, checks its certificate and never sends clear text. It carries the lines of security events unless the application holds them back. | [Remote syslog](logging-contract.md#remote-syslog) |
| Reset input | Experimental, off by default. A person at the device starts a factory reset **without a login**, by a hold and a release in time while the device starts. The device identity stays. The product decides who reaches the input. | [Factory reset by a physical input](framework/capabilities.md#factory-reset-by-a-physical-input) |
| Serial | Provisioning of the first account is refused on every origin but serial. The origin is what the calling code declares: the rule trusts the composition's own code, as the bench step declares a serial origin in code (`tests/zephyr/management_rt1060_compile/first_account/bench_first_account_provision.c`). The command `network recover` is limited to serial by its command registration ([recovery](network-settings-service.md#recovery)) | `components/access/adapter/crux_access_adapter.h` (`crux_access_provision_first_account`), [ADR-0004, phasing](decisions/0004-product-composition-of-management-services.md#phasing-and-the-licence-boundary) |

### Accounts, roles and sessions

| Item | As built | Source |
| --- | --- | --- |
| Roles | Crux holds the mechanism; the **product supplies the role table** (`crux_access_policy_t`). The test compositions define `guest`, `viewer`, `operator` and `administrator`, with an idle limit of 15 min and an absolute limit of 8 h. | `tests/native/management_composition/composition/crux_native_management.c` (`roles`, `policy`) |
| Permissions | Strings compared exactly, for example `status.read`, `events.read`, `access.manage`, `tls.manage` | `components/mgmt_status/include/crux/management_status.h`, `components/security_event/include/crux/security_event.h`, [TLS permissions](tls-certificate.md#permissions) |
| Session slots | 8, slot 0 reserved for serial, so 7 shared by HTTPS and SSH; 3 per account across both channels, a fourth ends the oldest | `components/access/src/access_port.h`, [session limits](ssh-integrated-image.md#session-limits-when-both-listeners-are-busy) (`native_sim`) |
| Password verifier | PBKDF2 through PSA; `CRUX_ACCESS_VERIFIER_ITERATIONS` is 10,000, **an unmeasured placeholder** | [Access bounds](access-contract.md#bounds) |
| Login delays | 5 free failures, then delays from a 1 s base up to a 60 s cap, kept in tables per source and per name (32 buckets each) | [Access bounds](access-contract.md#bounds), `tests/access/security.c` |
| Equal treatment | A wrong password, an unknown name and a disabled account give the same answer on every channel | [Web rules](web-session.md#rules), [serial console](cli-contract.md#serial-console), `tests/access/security.c` |
| User keys for SSH | Access accepts only `ssh-ed25519` and `ecdsa-sha2-nistp256`, the two types SSH offers; a P-384 or P-521 key is `INVALID_ARGUMENT`. A stored key of such a type is [skipped and reported](access-contract.md#stored-keys-of-an-unsupported-type). The command `account key add` registers a key, and no web route does; a product can also call `crux_access_account_add_key` itself. | `components/access/src/access_record.c`, `tests/access/keys.c`, `tests/access/faults.c`, [user key types](access-contract.md#user-key-types-issue-316), [registering a user key](management-in-a-product.md#registering-a-user-key) |

### Web login, CSRF and `Origin`

A login is two requests: `POST /api/v1/session` queues the attempt and answers `202` with an identifier, and the client polls `GET /api/v1/session/attempt/{id}` with `X-Crux-Request: 1`. Password verification runs on one worker, one attempt at a time. The full flow is in [web session](web-session.md#how-a-login-flows).

```mermaid
sequenceDiagram
    participant B as Browser
    participant S as Session layer
    participant A as Access
    B->>S: POST /api/v1/session (Origin checked before the body)
    S-->>B: 202 {"id"}, connection closed (password cleared)
    S->>A: verify on the worker
    B->>S: GET .../attempt/{id}, X-Crux-Request: 1
    S-->>B: success, Set-Cookie crux_session (HttpOnly) and XSRF-TOKEN
    B->>S: state change: cookie, Origin, X-XSRF-TOKEN
    S->>S: session, then Origin, then token, then idle refresh
```

| Control | As built | Shown by |
| --- | --- | --- |
| Cookies | `Secure; SameSite=Strict; Path=/`, the session cookie `HttpOnly`, no persistent expiry | `tests/web/session/login.c`, `tests/native/web_session/test_driver.py` |
| Tokens | 256 bits from the PSA random port; stored as SHA-256 hashes | [Web rules](web-session.md#rules) |
| CSRF | Every method but `GET` needs `X-XSRF-TOKEN` equal to the `XSRF-TOKEN` cookie; else `403 csrf_rejected` | `tests/web/session/sessions.c` |
| `Origin` | Scheme, `://` and the request's own `Host`, compared whole, or an exact list from the composition; else `403 origin_rejected` | `tests/web/session/sessions.c`, `login.c` |
| Headers | CSP, `nosniff`, `no-referrer`, `no-store`; **no HSTS and no CORS header** | [Web rules](web-session.md#rules) |
| Events for a refused CSRF token or `Origin` | The web session module emits `web.csrf_rejected` (0x0601) for a refused token and `web.origin_rejected` (0x0605, Experimental) for a refused `Origin`, also on a login, with the result `DENIED` and at most 3 per kind in 60 s. A request with no session (`401`) and a poll without `X-Crux-Request` leave no event. **Covered by Linux tests only.** | `tests/web/session/events.c`, `events_provider.c`; [web session](web-session.md#security-events-for-a-refused-csrf-token-or-origin) |

### The credential store

| Item | As built | Source |
| --- | --- | --- |
| Contents | Accounts, device keys (the TLS key and the SSH host key) and the certificate, in two sealed slots on a Crux File provider | [Credential store](credential-store.md) |
| SSH host key | `crux_ssh_start()` loads the key from the store and wipes its copy once the provider holds its own; the provider wipes its copy at stop. `crux_ssh_host_key_fingerprint()` gives the fingerprint to print. No command replaces the key. | [The SSH start](composition-interfaces.md#the-ssh-start), [ADR-0033](decisions/0033-ssh-start-as-a-composition-interface.md) |
| Confidentiality basis | `BASIS_DEVICE_ID_KEY`, declared with **no confidentiality**: someone who can read the medium and the chip ID can read every secret | `test_info_carries_the_declaration` in `tests/credential/conformance.c`, [limits](credential-store.md#limits) |
| Rollback | Not detected; losing both directory entries reads as empty and **reopens provisioning** (S6) | `test_accepted_limits`; `test_lost_directory_entries_reopen_provisioning` in `tests/credential/access_store.c` |
| Power loss | Covered byte by byte on a fake medium only, and not on a real card | `tests/credential/faults.c`, [what is untested](credential-store.md#what-is-untested) |

### The TLS certificate

| Item | As built | Source |
| --- | --- | --- |
| Key and certificate | P-256 key from the store, self-signed certificate at first boot, valid from `2026-01-01` to `9999-12-31` by default | [What the device generates](tls-certificate.md#what-the-device-generates) |
| Upload | One DER certificate, checked for **format and key match only**: no chain, no signature, no dates, no revocation | [What an upload is checked for](tls-certificate.md#what-an-upload-is-checked-for), `tests/tls_certificate/install.c` |
| Private key in RAM | One PKCS #8 copy for the life of the program, handed to Zephyr's TLS credentials | [The private key](tls-certificate.md#the-private-key) |
| First connection | Trust on first use: compare the SHA-256 fingerprint that the composition prints | [The first connection](tls-certificate.md#the-first-connection) |
| Routes and commands | **None.** No web route and no command requests, installs or regenerates a certificate, or shows its fingerprint. | [Routes](management-in-a-product.md#routes), [CLI contract](cli-contract.md#what-exists) (`device fingerprint` not built) |
| What a listener serves | The `native_sim` test compositions under `tests/native/` serve the **declared test certificate, whose key is unprotected**. The framework's images register a generated certificate with `tls_credential_add` (`framework/compose/management_start.c`), and so do the two board management images (`tests/zephyr/management_rt1060_compile/src/mgmt_start.c`, `samples/boards/nxp/mimxrt1060_evk/web_management/src/composition.c`). The product's own adapter does it in another image ([ADR-0004](decisions/0004-product-composition-of-management-services.md#the-owners-decisions), C4). | [TLS certificate](tls-certificate.md#what-is-built-faked-and-untested) |

### Security events and the flood bound

Records go into a RAM ring and a low-priority thread writes each as one Logging line with the tag `crux.security`, for example `evt=access.login_failed seq=184 ... res=denied` ([log line](security-event-contract.md#log-line)). Nothing persists across a reset unless the image has the [file store](security-event-contract.md#file-store) (`CONFIG_CRUX_SECURITY_EVENT_STORE`, Experimental, off by default; the framework does not attach it). Nothing is tamper-evident, in the files either. `GET /api/v1/events` reads the ring by cursor under `events.read`, covered by Linux tests only ([read over HTTPS](security-event-contract.md#read-over-https)).

| Bound | Value | Source |
| --- | --- | --- |
| Ring | 32 records; routine (R) records dropped from 24 pending, change (C) records admitted until full | [Admission](security-event-contract.md#admission), `tests/security_event/ring.c` |
| Loss | Counted, reported as an `event.lost` line with `first` and `count` | [Loss](security-event-contract.md#loss) |
| Drain pacing | 4 lines, then a 100 ms pause | [Pacing](security-event-contract.md#pacing), `tests/security_event/drain.c` |
| Secrets | No password, key, salt or verifier in any record or line | `tests/security_event/secrets.c`, `tests/access/secrets.c` |
| Per-identifier rate limit | Only the web session module's window for its two forgery events (3 per kind in 60 s). `ssh.auth_limit` has no rate bound of its own; the ring is the bound. | [The bound](web-session.md#the-bound), [SSH adapter port](security-event-contract.md#from-the-ssh-adapter-port) |
| Logging threshold | Must stay at `INFO` or more verbose (E6); **nothing enforces it** | [Limits](security-event-contract.md#limits) |

## The channels

| Channel | Stack | Coverage | Licence |
| --- | --- | --- | --- |
| HTTPS web | Zephyr HTTP server behind the Crux route table, on Mbed TLS with TF-PSA-Crypto or on wolfSSL with wolfPSA. On the pinned Zephyr v4.5.0 the Wolf profile has no HTTPS, because its patch covers v4.4 ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)). | `native_sim`, in CI on Mbed TLS only | Mbed TLS and TF-PSA-Crypto are Apache-2.0 OR GPL-2.0-or-later ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)) |
| Command line over serial | `crux_cli` login loop and `!setup` over `crux_serial` (`CONFIG_CRUX_CLI_CONSOLE`) | Linux tests, `native_sim`, target build | |
| SSH command line and SFTP | wolfSSH, on the Wolf profile or, Experimental, beside Mbed TLS | `native_sim` with OpenSSH, by hand and not in CI | See below |
| HTTPS, SSH and SFTP in one image | Experimental: Mbed TLS for TLS and PSA, wolfCrypt for SSH ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). The application template selects it with `-DFILE_SUFFIX=web_ssh` ([HTTPS and SSH in one image](../templates/product/README.md#https-and-ssh-in-one-image)). The build refuses remote syslog in it. | `native_sim` with HTTPS, `ssh` and `sftp` at once, by hand and not in default CI ([wolf suites](ci.md#wolf-suites)) | See below |

**Licence of the Wolf profile.** wolfSSL and wolfSSH are offered under GPL-3.0-or-later or a commercial licence, and wolfPSA's source states GPL-3.0-or-later only. The Wolf profile also needs a Zephyr TLS socket patch from `wolfSSL/osp` that this repository does not store, because its terms are unconfirmed ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)). Per the cited documents, a closed product that wants SSH or SFTP from this stack therefore needs a commercial licence, or another SSH stack. The route for applying the patch is open, with option B (a Zephyr fork in the product's own manifest) recommended ([HTTPS composition](https-composition.md#how-a-product-applies-the-wolfssl-patch)). **This guide does not decide any licence question.** The RT1060-EVKB bench image is built on the Wolf profile, so even its HTTPS checks need the Wolf stack. The [Mbed management image](rt1060-mbed-management-image.md) uses no Wolf stack and no GPL source: HTTPS only, on Mbed TLS with TF-PSA-Crypto.

## Threat model summary

This table covers the services of Crux.
The [framework threat model](framework/design/framework-threat-model.md#4-threats) adds the threats of a framework image: the reset input and its record (rows 28 to 30), SSH and SFTP (31 to 36, 43), HTTPS beside SSH (37), remote syslog (38 to 40) and the other network interfaces (41, 42).

| Threat | Control | Residual risk, as documented |
| --- | --- | --- |
| Password guessing over the network | Shared delay table, equal answers, one verification at a time | Four uncollected login results hold every attempt slot for 20 s, so one client can keep logins at `503` ([web decision 2](web-session.md#decisions-taken-without-an-answer)) |
| Cross-site request forgery | `SameSite=Strict`, synchronizer token, `Origin` check | A rate-limited event, covered by Linux tests only; past 3 per kind in 60 s refusals are only counted ([web session](web-session.md#the-bound)) |
| Eavesdropping, downgrade | TLS 1.3 only, one suite; SSH without CBC, SHA-1 or `diffie-hellman` | Clients without TLS 1.3 cannot connect (by published support, not tested) |
| Impersonation of the device | Trust on first use of a printed fingerprint | No route shows the fingerprint; the composition must print it |
| Slow or silent clients | Bounds, not defences: 3 HTTP clients, a 2 s handshake stall each, 4 SSH connections, each held for at most 30 s without a login, and [room for a new client](ssh-wolf-provider.md#room-for-a-new-client) when all are taken | A web client that trickles its headers, or a body after the server's own answer (for example a plain `404` or `405`), is closed at the header deadline from its first byte, 10 s by default, but one that reconnects holds a slot for up to that long per connection, or [later after an answer that timed out](web-contract.md#a-body-after-the-servers-own-answer); one that never reads the server's answers holds the server thread, normally for one send timeout for each plain answer of the server, 0.25 s by default, and for two on the native socket offload ([bound](web-contract.md#a-client-that-never-reads-the-servers-own-answer)); an answer of a route takes several sends, each with that limit ([slow reader bound](web-contract.md#the-slow-reader-bound)); SSH clients that do not log in can still delay a user, or keep one out, from as many addresses as there are slots without a session, or from the user's own address. When more than one login is in progress at the user's address, a client from another address can also end the oldest of them at once. |
| Event flood hiding other records | Class R and C admission, counted loss | A flood costs other routine records; nothing is persisted without the optional file store, and its rotation drops the oldest file |
| Physical access to the medium or Flash | None: the store is not confidential | Every secret is readable. The bench image also holds its first-account password in plaintext in Flash ([bench first account](rt1060-bench-first-account.md#what-the-image-holds)). |

The model rests on these **assumptions**, each from the cited document and none shown on a target:

1. An attacker on the network cannot read the device's medium, Flash or chip ID ([credential store](credential-store.md#limits)).
2. The entropy source of the target is sound. Nothing here shows token or key strength ([web session](web-session.md#what-is-not-verified)).
3. The person at the serial console during setup is trusted, and the first account comes from a password that person types, with nothing in the image ([what a product does instead](rt1060-bench-first-account.md#what-a-product-does-instead)).
4. Users compare the certificate and host key fingerprints on first connection.
5. The product binds the listeners to a management interface (`CONFIG_CRUX_WEB_BIND_ADDRESS` or the `bind_address` of `crux_web_config_t`, and `CONFIG_CRUX_SSH_BIND_ADDRESS`); by default they listen on every address. The framework's web management requires a web address at build.
6. The image has no Zephyr shell: the shell rule refuses `CONFIG_SHELL` in a management image that is not marked as a development image ([shell rule](cli-contract.md#zephyr-shell-rule)). No document records the image check on an image that sets `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH`.

### Security assumptions of a product composition

| Assumption | State | Source |
| --- | --- | --- |
| The [test certificate](../tests/native/tls_offload_probe/credentials/README.md), which each `native_sim` build generates as `tls_test_credentials/test-server.crt`, has an unprotected key and is a `CA:TRUE` certificate. **It must never ship in a product.** The listener of the `native_sim` test compositions serves it today. The framework's images, the Mbed management image and the RT1060 bench image do not: their code generates a certificate and registers it with Zephyr's TLS credentials before the listener starts. The test certificate's header (`test_tls_credentials.h:10`) also refuses every build but `native_sim`. The bench image refuses to start in `main()`. | A product must install its own. [TLS certificate](tls-certificate.md) step 6 describes the hand-off. The framework's web management start and the Mbed management image's code do it. No `native_sim` test composition under `tests/native/` does. | [TLS certificate](tls-certificate.md), [services image](native-management-services.md), [bench image](rt1060-management-image-feasibility.md) |
| First connection to a device: the product's user checks the SHA-256 fingerprint by hand, which is trust on first use. | The composition must print the fingerprint. | [TLS certificate](tls-certificate.md#the-first-connection) |
| The private key of the device certificate sits in RAM as PKCS #8 for the life of the program. | By design. The store's confidentiality basis applies to the stored copy only. | [TLS certificate](tls-certificate.md) |
| The credential store is **not confidential** on the planned basis, and entropy on `native_sim` is test-only, so no token or key strength is shown. | Declared | [Credential store](credential-store.md), [PSA design](psa-crypto-design.md) |
| The shell rule (L5): an image that has `CONFIG_CRUX_CLI`, `CONFIG_CRUX_WEB` or `CONFIG_CRUX_SSH` and is not marked as a development image must have no Zephyr shell. | Checked at configuration for every image. Whether it ran on the integrated image is not recorded in a document. An image that selects SFTP alone still selects `CONFIG_CRUX_SSH`. | [Command line contract](cli-contract.md#zephyr-shell-rule) |
| No HSTS and no CORS header. Plain HTTP is not offered, and no redirect exists. | Real on `native_sim` | [Web session](web-session.md#rules) |
| TLS 1.3 only. | Declared, not yet final: [open items](#open-items), HTTPS approval A2 | [HTTPS composition](https-composition.md) |
| A listener can be bound to one address. Which address or interface is the product's choice. | Address binding built. Nothing here limits a listener to an interface | [Integrated image](ssh-integrated-image.md) |
| Silent clients hold server resources: a bound, not a defence. A web client that trickles its headers, or a body after the server's own answer (for example a plain `404` or `405`), is closed at `CONFIG_CRUX_WEB_HEADER_DEADLINE_MS` from its first byte, 10 s by default, but one that reconnects holds a slot for up to that long per connection, or [later after an answer that timed out](web-contract.md#a-body-after-the-servers-own-answer). One that never reads the server's answers holds the server thread, normally for one send timeout for each plain answer of the server, 0.25 s by default, and for two on the native socket offload ([bound](web-contract.md#a-client-that-never-reads-the-servers-own-answer)); an answer of a route takes several sends, each with that limit ([slow reader bound](web-contract.md#the-slow-reader-bound)). Every accepted socket has this timeout, `CONFIG_CRUX_WEB_SEND_TIMEOUT_MS`. | Declared: both limits come from Zephyr patches of Crux (`patches/zephyr/http-header-deadline.patch`). The patch list that the bench image declares does not have them. | [Web contract](web-contract.md#trickled-headers-the-header-phase-deadline) |
| SSH clients that do not log in hold connection slots: a bound by source, not a defence. When all slots are taken, one such connection makes room for a new client, and a connection that has logged in never does. | Linux tests of the rule. Its `native_sim` cases are not in CI. | [Room for a new client](ssh-wolf-provider.md#room-for-a-new-client) |
| Whoever reaches the reset input while the device starts can erase it, and then make the first account on the serial console. The device identity stays, so clients still trust the device. | Only in an image with `CONFIG_CRUX_FRAMEWORK_RESET_INPUT`. The product places the input and acts on the reset record. | [Framework threat model](framework/design/framework-threat-model.md#4-threats), rows 28 and 29 |
| Table-based AES in HTTPS and in the credential store, whose timing can depend on the key, is accepted only while the profile of HTTPS beside SSH is Experimental. | Declared. Before the profile becomes Supported, both use another AES or cipher, or the owner decides again. | [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md#decision), X4 |
| The operator of a syslog server reads the device's log, with account names and network addresses. Messages can be lost, and the server does not authenticate the device. | Only in an image that starts remote syslog. It is not an audit log. | [Remote syslog](logging-contract.md#remote-syslog) |
| A refusal by the SSH provider before a callback emits no event. A refused CSRF token or `Origin`, the SSH limit and a missing host key do emit. | Reserved for the SSH refusal; the others covered by Linux tests | The events table of the [product guide](management-in-a-product.md#errors-and-events) |

## What is verified, and where

<a id="evidence-for-each-part"></a>

The parts are those of [what you get](management-in-a-product.md#what-you-get-and-what-is-not-built) in the product guide.
The table says which checks exist for each part; [what CI covers](#what-ci-covers) says which of them run automatically.
No row has a published board record.

| Part | Linux tests | `native_sim` | Limits of that coverage |
| --- | --- | --- | --- |
| Access: accounts, roles, sessions, delays | `tests/access` | With the real PSA ports | |
| Credential store | `tests/credential` | On FatFs over a RAM disk | Test-only entropy. No power cut on a real medium. |
| Factory reset by command | `tests/framework/host` | `tests/framework/storage`; `tests/framework/factory_reset_boot_data` for the data that a reset keeps; both erases and the restart in the management composition | The refusal while the application has not stopped is covered on Linux only. No scenario resets a device with SSH running |
| Factory reset by the reset input, and the reset record | `tests/framework/host` | `tests/framework/reset_input`, with a stuck input and a power cut before the account erase | The input is simulated |
| Security events | `tests/security_event` | Counts only, nothing on a wire | |
| Security event file store | `SecurityEventStore.*` | `scripts/test-security-event-store.sh`, LittleFS over a RAM disk | No power cut |
| HTTPS adapter, login, sessions, CSRF, `Origin` | `tests/web` | Over HTTPS, with browsers | A record of a refused token or `Origin` is covered on Linux only |
| Status, configuration and account routes | `tests/web` | Over HTTPS | The services image has no save provider; `tests/framework/storage` saves through a Settings File provider |
| Network settings, and their routes | `tests/network_settings`, `tests/web/network` | Routes over HTTPS, with an apply port that does nothing; the real apply port in `scripts/test-network-settings-native.sh` and `tests/framework/network_settings` | The routes are not covered together with the real apply port |
| Reboot routes | `tests/web/reboot` | None | Only the Mbed management image composes them. The framework's serial `reboot` command runs in `tests/framework/application`. |
| Packaged web assets | `scripts/test-web-assets.sh host` | Both examples in Chrome over HTTPS | |
| TLS certificate | `tests/tls_certificate` | Generated and reloaded; served by the framework's images | The compositions under `tests/native/` serve the declared test certificate, whose key is unprotected |
| Command line over serial, `!setup` | `tests/cli` | `tests/native/cli_console`; the framework scenario `crux.framework.native_sim.interactive` | |
| Account commands | `tests/cli` | None | Linux only, also over SSH |
| Module commands | `tests/cli` | `crux.framework.native_sim.commands`, `tests/native/cli_console/modules` | |
| Update commands | `tests/update_agent` | `tests/framework/update`, on the serial console | Not covered over SSH |
| SSH command line and SFTP | `tests/ssh`, on a fake provider | With OpenSSH, also as the framework starts them (`tests/framework/ssh`) | Not in CI |
| `ssh.auth_limit`, `ssh.host_key_missing` | `tests/ssh/access/security_events_test.c` | No check looks for a record | See [open items](#open-items) |
| HTTPS, SSH and SFTP in one image | None | `scripts/test-template-web-ssh.sh` with `tests/native/framework_web_ssh`; `scripts/test-ssh-mbedtls.sh` | Not in default CI ([wolf suites](ci.md#wolf-suites)), and not built for a target |
| Remote syslog | `Logging.Syslog.*` | `tests/logging/zephyr/syslog`, without TLS; `scripts/test-syslog-tls.sh`, with TLS over the sockets of the Linux system | The TLS part is not in default CI, only in the manual [wolf suites](ci.md#wolf-suites). Never over Zephyr's own TCP stack. |
| Example frontends | On a mock server | Chrome over HTTPS | |

These images with management services build for the RT1060-EVKB. Other images, such as the board test images, are in the [test suite list](../tests/suites.md):

| Image | Content | Limit |
| --- | --- | --- |
| The framework's base image and the application template | Web management, or SSH and SFTP on the Wolf profile | See the [template's own limits](../templates/product/README.md) |
| [Mbed management image](rt1060-mbed-management-image.md), `samples/boards/nxp/mimxrt1060_evk/web_management` | HTTPS only, on the Mbed profile, with a RAM disk and a test-only first account that is off by default | It can run, but has no board record |
| [Bench image](rt1060-bench-image-plan.md), `tests/zephyr/management_rt1060_compile` | HTTPS, SSH and SFTP on the Wolf profile, with four declared test forms: a test host key, no time source, a RAM disk and a first-account password embedded from a file | **It refuses to start in `main()`** (`CRUX_BENCH_RUN_REFUSED`), and a static check pins that. [What blocks its board plan](rt1060-bench-image-plan.md#what-blocks-the-plan-today) is in the plan, which is not an approval. |

### What CI covers

CI means the automated checks of a pull request: on GitHub the workflows under `.github/workflows`, which the table names.

| Area | In CI | Only by hand |
| --- | --- | --- |
| Linux tests of the web adapter, Access, the command line, the command line over SSH and the log outputs | `host.yml` | |
| Web adapter and packaged assets on `native_sim` | `zephyr.yml`, over plain HTTP | |
| HTTPS, Mbed profile | `psa-crypto.yml`: the management composition, the services image and the adapter over HTTPS. Login and sessions run there over plain HTTP. | |
| HTTPS, **Wolf profile** | | All of it. A default workflow must not fetch a GPL stack. The checks fail closed on the pinned Zephyr v4.5.0 ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)). |
| Framework images on `native_sim` | `framework.yml`: the scenarios of `tests/framework` that Twister finds, among them the management listener over TLS and the reset input | |
| SSH and SFTP | Linux tests, and a compile of the command line's entry points for `native_sim` and RT1060-EVKB (`zephyr.yml`) | Everything with wolfSSH: `scripts/test-ssh-provider.sh`, `scripts/test-ssh-sftp-native.sh`, `scripts/test-ssh-mbedtls.sh`, `scripts/test-template-web-ssh.sh`, and `tests/framework/ssh` with `run_ssh.py`. `scripts/test-ssh-integrated.sh` fails closed on the pinned Zephyr v4.5.0. |
| Remote syslog | Linux tests, and `tests/logging/zephyr/syslog` without TLS | `scripts/test-syslog-tls.sh`, because default CI does not build wolfSSL. The manual [wolf suites](ci.md#wolf-suites) run it and `scripts/test-ssh-mbedtls.sh` |
| Security event file store on `native_sim` | `zephyr.yml` | |
| Module integration of Access, the store and the events (`CONFIG_CRUX_ACCESS`) | `host.yml`: the static checks of `tests/build/test_management_module.py`. `psa-crypto.yml`: `scripts/test-management-module.sh` | |
| Browsers against firmware (`e2e-mbed`, `e2e-wolf`), Firefox and Chromium header capture, WinSCP | | All of it |
| Browsers on the mock server, the Angular example, the specification lint | `web.yml` | |
| RT1060-EVKB | `psa-crypto.yml` cross-builds the Mbed management image, the web adapter on Mbed TLS and the PSA ports, and flashes nothing | The bench image. **No check runs on a board.** |

### Client coverage

SSH and SFTP clients are covered against `native_sim` images only, each in the version that the linked record names.

| Client | Covered | Not covered |
| --- | --- | --- |
| OpenSSH | The provider, command line and SFTP cases; a key login with each key exchange that the provider can offer; rekeys that the client starts ([SSH validation](ssh-validation.md#results)) | A rekey that the server starts, or one during an SFTP transfer; OpenSSH 10.1 |
| WinSCP | SFTP, with keepalive off and on ([SFTP design](sftp-design.md#winscp)) | A rekey |
| PuTTY and any other client | **Nothing** | Everything ([SSH provider](ssh-wolf-provider.md#what-was-not-verified)) |

### Browsers

| Browser | Covered | Not covered |
| --- | --- | --- |
| Chrome, headless | Both examples end to end over HTTPS on `native_sim` ([end to end](web-e2e-native-validation.md)) | A successful configuration save, and a reboot |
| Chromium | Header capture over plain HTTP on `localhost` ([web contract record](web-contract-validation.md)) | HTTPS |
| Firefox | Header capture over plain HTTP and over HTTPS ([web contract](web-contract.md#header-capture), [HTTPS composition](https-composition.md)) | Loading a packaged folder |
| **Safari** | **Nothing against firmware.** On the mock server of the web examples, a `Secure` cookie set over plain HTTP does not work in Safari ([web session](web-session.md#decisions-taken-without-an-answer)). | Everything else, also its 825-day rule for TLS server certificates ([TLS certificate](tls-certificate.md), decision A) |
| **Edge** | **Nothing** | Everything |

No issue tracks a check of firmware in Safari.

### The product guide's snippets

No check compiles the CMake and Kconfig snippets of the product guide as written.
The test images `tests/native/management_services` and `tests/native/management_ssh` use the same calls.

## Test evidence matrix

Each row names the test that holds a claim of this guide.

| Claim | Backed by | Level |
| --- | --- | --- |
| The CSRF token and `Origin` are checked on every method but `GET` | `tests/web/session/sessions.c`; `tests/native/web_session/test_driver.py` | Linux, `native_sim` |
| Login replies do not reveal whether a user exists | `tests/web/session/login.c`; [web cases](web-session.md#tests) | Linux, `native_sim` |
| The password does not stay in the server's buffers | `tests/web/session/login.c` (marker password) | Linux |
| Sessions are shared and capped across HTTPS and SSH | `case_slots_with_both_busy`, `case_sessions_across_channels` in `tests/native/management_ssh/driver.py` | `native_sim` |
| No plain HTTP listener | [Listener check](https-composition.md#no-plain-http-listener-and-no-redirect); `case_ports` in `tests/native/management_ssh/driver.py` | `native_sim` |
| The store declares no confidentiality | `test_info_carries_the_declaration` | Linux |
| A product core refuses the test-only store ports | `tests/credential/production_refuses.c` | Linux |
| A malformed or mismatched certificate upload is refused and logged | `tests/tls_certificate/install.c`, `events.c`, `differential.c` | Linux |
| No secret in an event | `tests/security_event/secrets.c` | Linux |
| A routine flood cannot evict change records | `tests/security_event/ring.c`, `ring_small` | Linux |
| SSH offers no RSA, CBC or SHA-1 | [Provider results](ssh-validation.md#results) | `native_sim` |
| `ssh.auth_limit` is reported once at the limit | `case_auth_limit_is_reported_at_the_limit` in `tests/ssh/conformance.c` | Linux, fake provider only |
| No Zephyr shell in a management image | `scripts/check-management-shell.py`, `tests/build/test_management_shell.py` | Linux, builds |
| The bench image refuses to start | `tests/build/test_management_bench_declaration.py` | Linux |

## Open items

This table holds open items only.
The limits of what is decided and built are in the sections above.

| Item | Current position | Recommendation |
| --- | --- | --- |
| Events for refused file operations, tracked in [#270](https://github.com/wonny-labs/crux/issues/270) | The decision for each refusal is taken ([SFTP design](sftp-design.md#the-decision-for-the-refusals-with-no-event-270)). The one new rate-limited event, for a session's bound of open files or listings, is not implemented | Add it when SSH leaves Experimental; the remaining criteria of the issue stay open |
| A possibly false `ssh.auth_limit` on wolfSSH | **Unverified.** A changed user name or a fatal `key_verified` result may end a connection with the same wolfSSH error and report a limit that was not reached. Whether wolfSSH counts a refusal before a callback is unknown ([open cases](ssh-wolf-provider.md#open-cases-of-the-attempt-limit-report-on-wolfssh)) | Run the cases on wolfSSH with `scripts/test-ssh-provider.sh`; revisit if keyboard-interactive or `WOLFSSH_ALLOW_USERAUTH_NONE` is ever enabled |
| Replacing the SSH host key | Not built | None recorded ([provider decision 24](ssh-wolf-provider.md#decisions-for-review)) |
| First account of the bench image | Its plaintext password is in the image, as a declared test form. A product uses `!setup` on the serial console | A derived-record entry in Access ([option A](rt1060-bench-first-account.md#why-the-plaintext-is-in-the-image)) |
| TLS certificate decision A: validity `2026-01-01` to `9999-12-31` | Not decided | Accept for a device with no trusted clock; a composition with one sets 825 days ([TLS certificate](tls-certificate.md#owner-decisions-needed-before-adoption)) |
| TLS certificate decision B: private key as PKCS #8 in RAM | Not decided | Accept: both profiles need it at the pinned Zephyr ([TLS certificate](tls-certificate.md#owner-decisions-needed-before-adoption)) |
| TLS certificate decision C: `psa_sign_hash` outside the qualified subset | Not decided | Accept for review, and qualify it on wolfPSA before a Wolf-profile composition ([TLS certificate](tls-certificate.md#owner-decisions-needed-before-adoption)) |
| TLS certificate decision D: the two event identifiers and their classes | Not decided | Accept ([TLS certificate](tls-certificate.md#owner-decisions-needed-before-adoption)) |
| HTTPS approval A1: the Wolf profile's late first read, tracked in [#280](https://github.com/wonny-labs/crux/issues/280) | Not decided; the document lists the options | None recorded ([HTTPS composition](https-composition.md#approvals-needed)) |
| HTTPS approval A2: TLS 1.3 only | Not decided | Keep TLS 1.3 only, the narrower choice ([HTTPS composition](https-composition.md#tls-13-only-who-cannot-connect)) |
| HTTPS approval A3: how a product applies the wolfSSL patch | Not decided | Option B, a Zephyr fork with the patch in the product's own manifest ([HTTPS composition](https-composition.md#how-a-product-applies-the-wolfssl-patch)) |
| HTTPS approval A4: a separately approved physical run | Not decided | None recorded ([HTTPS composition](https-composition.md#approvals-needed)) |
| HTTPS on the Wolf profile on the pinned Zephyr, tracked in [#815](https://github.com/wonny-labs/crux/issues/815) | Does not build: the patch covers v4.4 | None recorded |
| AES of HTTPS and the credential store beside SSH | Table-based, accepted only while the profile is Experimental | The exit condition of [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md#decision), X4 |
| wolfPSA conformance in CI, tracked in [#247](https://github.com/wonny-labs/crux/issues/247) | Deferred; default CI fetches no GPL-3.0 stack | Revisit after the wolfSSL patch question is settled |
| Terminal flag for SSH `exec`, tracked in [#269](https://github.com/wonny-labs/crux/issues/269) | `ssh -t host command` gets LF only | None recorded |
| Integrated validation, tracked in [#197](https://github.com/wonny-labs/crux/issues/197) | Needs sizing of the web defaults, control jitter, a port scan and board evidence | None recorded |
| Client audit, tracked in [#195](https://github.com/wonny-labs/crux/issues/195) | Needs WinSCP defaults, an algorithm audit and board figures | None recorded |
| Web file transfer, tracked in [#188](https://github.com/wonny-labs/crux/issues/188) | Not built | None recorded |
| Browser console, tracked in [#204](https://github.com/wonny-labs/crux/issues/204) | Not built | None recorded |
| Firmware upload over HTTPS, tracked in [#191](https://github.com/wonny-labs/crux/issues/191) | Not built | None recorded |
| Firmware upload over SFTP, tracked in [#196](https://github.com/wonny-labs/crux/issues/196) | The [update commands](update-agent-contract.md#update-commands) install a file that SFTP uploaded; they are not covered over SSH or on a board | None recorded |
| Saving a configuration or network change in the management images | Not built there. A Settings File save provider exists, off by default ([product guide](management-in-a-product.md#what-you-get-and-what-is-not-built)) | None recorded |

Open issues also cover acceptance criteria of components that are built: the contract issues #177 to #182, and the web issues #184 to #188 and #190.
This guide does not check their remaining criteria: read the issue before you treat a component as complete.

## What a reviewer should not assume

- That `native_sim` results say anything about speed, stack use, entropy or safety on a device. Stack sizes, such as the 8,192 B of a Crux thread, are **not measured** on a target.
- That the bench image is a product image. Its host key form, embedded password, RAM disk and missing time source are declared test forms, refused outside its declaration.
- That anything here is approved for a board. A board operation needs its own approval, which this guide does not give.
