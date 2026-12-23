# `native_sim` management composition

This page is the reference for a developer who builds on `tests/native/management_composition`, the first test composition of the management services on real PSA providers, or on the TLS probe beside it.
It gives what the composition holds, how each port maps, how the TLS profiles behave over the socket offload, and the limits.
Both the Mbed and the Wolf profile run Access, the credential store, security events, status and configuration for real on `native_sim`.

**Physical verification: none.**
`native_sim` results use the host's TCP stack, and the simulator's clock, memory and entropy, and say nothing about a device.
[Real here means](psa-crypto-design.md#what-real-means-on-native_sim) that the protocol and the algorithms run for real, not that any secret is safe.
PSA is a prerequisite of real HTTPS on `native_sim` (decision W17), and Host and `native_sim` completion is an interim result (decision W18).
The HTTPS services on these providers are in [every management service on `native_sim`](native-management-services.md).
The runs, mutation checks and review decisions are in the [validation record](native-management-composition-validation.md).

## What the composition holds

| Item | State |
| --- | --- |
| Access ports: derive, random, keyed hash | PSA, `components/access/ports/psa` |
| Access clock, `crux_access_port_now_ms` | Crux Time, `crux_access_time_clock` |
| Credential store ports: declaration, seal, open, key generation, random | PSA, `components/credential/ports/psa`, with the device ID from `hwinfo` |
| Event providers | `crux_config_service_port_event`, `crux_credential_port_event`, `crux_mgmt_status_port_security_events` and `crux_security_event_access_port` |
| Store status | `crux_mgmt_status_port_credential` |
| First credential | **Test step**: serial provisioning called directly |
| TLS certificate | **Declared test certificate** |
| Configuration save | **No provider**, `configuration_no_provider` (decision C6). A save returns `ERR_STORE` with `NOT_SUPPORTED`. |
| Logging | The Crux provider on an **emulated UART**: a line counts as delivered when `crux_log_write` returns `CRUX_OK`, and nothing reads the wire |
| Reset causes, watchdog | Real System on `native_sim`; `system.watchdog_state` reads `not_supported` |
| Roles | A `guest` role holds a permission that no service names, so that "unpermitted" can be shown where every other role is permitted |
| HTTPS listener, login routes, TLS certificate from the store | Not in this image |

The PSA providers are source files that a composition lists.
They have no CMake target in the root build, which holds no PSA.
`hwinfo` stays in `ports/zephyr`: the provider reads the device ID through `crux_credential_psa_device_id`, so it runs on Linux Host under sanitizers.
The composition lives under `tests/native`, because it is a test image with stand-ins. The framework's composition is in `framework/compose`.

```mermaid
flowchart TB
    subgraph test["Test: login, status, configuration, events, three boots"]
        suite["src/main.c"]
    end
    subgraph services["Product cores, no test hook compiled"]
        access["crux_access"]
        store["credential store"]
        events["security events"]
        config["config service"]
        status["status service"]
    end
    subgraph providers["Providers"]
        accessPsa["Access on PSA"]
        storePsa["Store on PSA"]
        clock["Access clock on Time"]
        eventPorts["Config and store event ports"]
        sources["Status: event counts and store"]
    end
    subgraph profile["One provider profile per image"]
        wolf["Wolf: wolfPSA, wolfSSL socket backend, one wolfCrypt"]
        mbed["Mbed: TF-PSA-Crypto, Mbed TLS, core locks"]
    end
    subgraph sim["native_sim only"]
        fake["fake_entropy_native_sim: TEST ONLY"]
        hwinfo["hwinfo --device_id: an identifier"]
        disk["FatFs on a host file"]
        nsos["Socket offload: the host's TCP stack"]
        uart["Emulated UART"]
    end
    suite --> access & store & events & config & status
    access --> accessPsa & clock
    access -->|"bridge"| store
    store --> storePsa
    store --> disk
    config --> eventPorts
    store --> eventPorts
    access -->|"crux_security_event_access_port"| events
    eventPorts --> events
    status --> sources
    sources --> events & store
    events --> uart
    accessPsa --> wolf & mbed
    storePsa --> wolf & mbed
    storePsa --> hwinfo
    wolf --> fake & nsos
    mbed --> fake & nsos
```

## Declarations

| Point | Declaration |
| --- | --- |
| Entropy | **Test-only.** `fake_entropy_native_sim`, which `composition.cmake` requires, so that a change needs review. A key here repeats for the same seed, so each run has its own `--seed`: repeating one repeats every nonce on the same device key. The private keys these runs generate are test keys, and they appear only in the file on the host. |
| Credential confidentiality | **Simulation.** The device key comes from a 4-byte identifier that `--device_id` or `gethostid()` sets. It is not secret on `native_sim`, and not secret on a target either. `status` reports `device_id_key`, `software`, not confidential. |
| The disk | A file on the host that belongs to the test, so the composition formats a blank one. A board composition does not: a blank card reads `UNUSABLE`. |
| Test certificate | Each build generates the certificate and its private key with `openssl`, from [the test credentials](../tests/native/tls_offload_probe/credentials/README.md), and the image refuses any board but `native_sim`. A committed key would make secret scanners flag the repository. |

## What each port maps

The mapping is [the design's](psa-crypto-design.md#what-each-port-calls), and these are the choices it left.

| Port | Choice |
| --- | --- |
| `crux_access_port_now_ms` | A clock that fails, or reads negative, returns `CRUX_ACCESS_CLOCK_FAILED`. `crux_monotonic_now` fails only for a NULL argument, in an ISR or on a provider error. A login or key attempt during the fault returns `NOT_READY`, creates no session and leaves every bucket as it was. Sessions from before the fault expire. `tests/access/clock_fault.c` holds this, and the [Access contract](access-contract.md) states it. |
| Device key | Derived for each call, and its slot goes at once, because a slot is scarce and shared with TLS on the Mbed profile. This costs a hash and an import per seal or open. |
| Declaration | `BASIS_DEVICE_ID_KEY`, `EVIDENCE_SOFTWARE`, not confidential, forgery detected without the ID, no rollback detection. `NULL` if the ID or PSA cannot run. The same on `native_sim` as the design states for a target. |
| `crux_credential_port_seal` failure | `ERR_ENTROPY` for `PSA_ERROR_INSUFFICIENT_ENTROPY`, otherwise `ERR_STORE`, which the store reports as a failed save |
| Test generator on a board | `access_psa.c` and `credential_psa.c` each refuse to compile if `CONFIG_FAKE_ENTROPY_NATIVE_SIM` or `CONFIG_TEST_RANDOM_GENERATOR` reaches any board but `native_sim`. The composition's CMake and `test_tls_credentials.h` also refuse any board but `native_sim`. Each has a control. |

## Locks on the Mbed profile

On TF-PSA-Crypto, serialising Crux's own calls does not make the providers safe beside TLS threads.

| Point | Rule or limit |
| --- | --- |
| Option | `CONFIG_CRUX_PSA_THREADING` (Experimental, `zephyr/psa_threading`) turns on `MBEDTLS_THREADING_C` and `MBEDTLS_THREADING_ALT` and gives the core locks on `k_mutex` and `k_condvar` before the module's own start |
| Images | The `native_sim` test images set it through `mbed-threading.conf`; the RT1060 Mbed image sets it in its own `prj.conf`. `composition.cmake` refuses the Mbed profile without it. The TLS probe, on one thread, does not use it. |
| What it covers | The core's own key table and random source, for Mbed TLS and the Crux providers alike |
| **Not shown** | That no race remains: a `native_sim` thread that does not sleep is never preempted. Its overhead on a target is unmeasured. |
| Wolf profile | `CONFIG_WOLFPSA_THREAD_SAFE` is on. wolfSSL's own use of its one Hash-DRBG beside wolfPSA is equally unshown. |

## Provider results

`tests/psa_ports` runs the providers alone, through a device ID that a test controls: known answers, tampering, a wrong or missing device ID, a whole slot's payload and key generation.

- TF-PSA-Crypto has no Ed25519: asking for it gives `ERR_ENTROPY` and wiped buffers. wolfPSA generates it.
- The check for a leaked key slot can detect one only on TF-PSA-Crypto on `native_sim` (16 static slots), not on Linux Host or wolfPSA. How many of the 16 slots TLS takes is not measured.
- The RT1060-EVKB result is compile only.

### The existing suites on the real ports

`scripts/test-native-composition.sh host` runs the Access and credential suites on TF-PSA-Crypto on Linux Host, through `tests/psa_ports/suites`.
Each port runs the fake first, for its counters, hooks and faults, and then the real provider.
Only `-DCRUX_TEST_SUITES_ON_PSA=ON` builds this.

Not covered on real ports: the Access `faults` suite (it needs a derive quicker than a change to the account), the credential `faults` suite on a 1 KiB slot, `credential_access_store`, the production refusal, and any suite on wolfPSA or `native_sim`.
Random, the clock, store and events stay fake for the Access suites; the declaration and Ed25519 stay fake for the credential suites.

## Composition results

`scripts/test-native-composition.sh mbed` (or `wolf`) runs one image three times on one disk file, as separate processes:

```mermaid
sequenceDiagram
    participant S as Script
    participant I as Image
    participant D as Disk file on the host
    S->>I: first boot, device ID A
    I->>D: blank: format, seal the first device key
    I->>I: first_boot suite: login, status, configuration, events, medium, TLS beside the services
    S->>I: second run, device ID B
    I->>D: both tags fail
    I->>I: other_device suite: everything refused, provisioning stays closed
    S->>I: third run, device ID A
    I->>D: opens, nothing was rewritten
    I->>I: later_boot suite: accounts and keys survive, no new key
    S->>S: the device keys of the first and last runs are identical
```

The run checks that no fake is linked (the listed ports and contracts come from their real sources, read from the image with `nm -l`), that services permit and refuse as their contracts say, and that another device ID makes the store `UNUSABLE`.
It shows sealing, not confidentiality against someone with the device ID.
It does not show a client over HTTP, power loss, a real card or entropy.
The stored password cost is 10,000, a placeholder.

CI runs the Mbed profile in the `psa-crypto` workflow.
The Wolf profile is local only, because a default workflow must not fetch the wolf stacks ([Issue #247](https://github.com/wonny-labs/crux/issues/247)).

### Limits of the composition

| Limit | Effect |
| --- | --- |
| The simulated clock does not count a thread's computing | No duration here means anything for a device |
| The security event drain runs at low priority, and a thread that never sleeps lets nothing else run | A burst with no pause fills the ring and drops records |
| Stack, heap and memory are the host's; wolfSSL allocates from the host's `malloc` | No memory figure |
| **A Ztest image over the offload needs `CONFIG_NATIVE_SIM_SLOWDOWN_TO_REAL_TIME`** | Otherwise the simulated clock runs as fast as it can while the host's TCP stack keeps real time, and a TLS handshake can time out (`-110`) |
| `native_sim/native`, the 32-bit width, has no run | The images are built for `native_sim/native/64` |

## TLS probe

`tests/native/tls_offload_probe` shows that **a TLS server socket works over the native socket offload on both profiles, on TLS 1.2 and TLS 1.3, and wolfPSA runs on `native_sim` beside the wolfSSL socket backend**.
Run it with `scripts/test-tls-offload-probe.sh [all|mbed|wolf]`; CI runs `mbed`.

```mermaid
sequenceDiagram
    participant C as Client on the host, Python ssl on OpenSSL
    participant H as The host's TCP stack
    participant N as Offload, NET_NATIVE_OFFLOADED_SOCKETS
    participant T as Zephyr TLS socket, Mbed TLS or wolfSSL
    participant P as Probe thread, one poll set
    P->>T: zsock_socket with TLS 1.2 or 1.3, sec tag, bind, listen
    T->>N: an ordinary socket
    N->>H: bind and listen, visible in /proc/net/tcp
    C->>H: connect
    P->>T: poll, then accept
    T-->>C: handshake, inside accept
    C->>P: data
    P->>C: the same data, up to 64 KiB
    C->>P: close_notify
    P->>C: close_notify, then close
```

| Setting | Mbed profile | Wolf profile |
| --- | --- | --- |
| Files | `prj.conf`, `mbed.conf` | `prj.conf`, `wolf.conf` |
| TLS library | Mbed TLS, heap 120,000 B, `MBEDTLS_SSL_MAX_CONTENT_LEN` 16,384 | wolfSSL, on the module's Kconfig, with no settings file |
| PSA provider | `CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS` | wolfPSA, `CONFIG_PSA_CRYPTO_PROVIDER_CUSTOM`, `CONFIG_WOLFPSA_THREAD_SAFE` |
| Sockets | `NET_SOCKETS_OFFLOAD`, `NET_NATIVE_OFFLOADED_SOCKETS`, `NET_SOCKETS_TLS_MAX_CONTEXTS` 6, `ZVFS_OPEN_MAX` 24, `ZVFS_POLL_MAX` 16 | The same |

The negotiated suites differ between the profiles, because the probe restricts none.
The listener's declared profile is in the [HTTPS composition](https-composition.md#declared-tls-profile).

### Limits found

None of these is device evidence.

| # | Limit | Profile |
| --- | --- | --- |
| 1 | **A TCP close with no `close_notify` is invisible to `poll`.** A host socket reports a peer's FIN as `POLLIN` alone, where Zephyr's native sockets add `POLLHUP`. The TLS layer reads the end of the stream as a partial record and retries, so a server can spin and the simulated clock can stop. The probe image builds the [offload copy](https-composition.md#abrupt-close-and-the-cpu-spin) that reports the FIN as `POLLHUP`, and turns it off in one step to show the raw offload; the script fails if the limit stops holding. The probe's server also reads every client when a poll returns nothing; with the FIN reported as `POLLHUP`, the abrupt-close step does not exercise that sweep. This is `native_sim` only. | Mbed |
| 2 | wolfSSL peeks instead, so the close is seen and the CPU stays idle | Wolf |
| 3 | The handshake runs inside `accept`, on the caller's thread, for non-blocking sockets too. A silent client holds a one-thread server for `NET_SOCKETS_TLS_CONNECT_TIMEOUT` ([stalled handshake](https-composition.md#stalled-handshake)). From the source, this is not specific to `native_sim`; it has no target run. | Both |
| 4 | When the Mbed TLS heap is full, `accept` fails with `EINVAL`, not `ENOMEM`. Held connections keep working, and later ones work once these close. Size the heap from the connection count ([heap](https-composition.md#heap-and-the-client-limit)). | Mbed |
| 5 | wolfSSL allocates from the host's `malloc`, so no memory limit applies here. The bound is `NET_SOCKETS_TLS_MAX_CONTEXTS`, then `ENOMEM`. | Wolf |
| 6 | A record size under 16 KiB loses a browser's data unless the server negotiates less, so the probe holds 16 KiB. A smaller value is not tested. | Mbed |
| 7 | `NET_IPPROTO_TLS_1_2` means different things: **Mbed TLS takes it as a minimum, wolfSSL as exact** | Both |

### How the Wolf profile gets its socket backend

The backend is a patch on Zephyr, which stays out of this repository ([patches README](../patches/zephyr/README.md); [product options](https-composition.md#how-a-product-applies-the-wolfssl-patch)).
For a test, `scripts/prepare-wolf-tls-zephyr.sh` makes a patched copy of the tree, without documents, samples and tests, after checking the pin and the recorded SHA-256 values.
Only that build uses the copy through `ZEPHYR_BASE`; the West checkout is not edited.
On the pinned Zephyr v4.5.0 the patch does not apply, so the Wolf modes of the composition and the probe fail closed today ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)).
The Wolf results on this page are from earlier pins.

## What #142 asked of this issue

The [PSA design](psa-crypto-design.md#what-the-next-issue-must-supply) lists what a composition supplies.
Where each piece is:

| Piece | Where |
| --- | --- |
| Provider selection on each profile | `tests/native/tls_offload_probe/mbed.conf`, `wolf.conf`, `tests/native/management_composition/profile-psa.conf` |
| `WOLFSSL_AESGCM_STREAM` | `composition.cmake` |
| The providers | `components/access/ports/psa`, `components/credential/ports/psa` |
| The label on what `native_sim` proves, and the seed choice | [Declarations](#declarations) |
| A guard for product images | `access_psa.c` and `credential_psa.c`, with controls |
| Provider tests | `tests/psa_ports`, the composition and [the existing suites](#the-existing-suites-on-the-real-ports) |
| The Mbed profile's limits | [Locks](#locks-on-the-mbed-profile), and [provider results](#provider-results) for Ed25519 and key slots |
