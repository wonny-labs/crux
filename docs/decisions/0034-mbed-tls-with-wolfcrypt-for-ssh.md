# ADR-0034: Mbed TLS with wolfCrypt for SSH in one image

Status: **Accepted** by the owner on 31 December 2026, as recommended (X1 to X5), **Experimental**. It amends decision D5 of the [secure management design](../plans/secure-management-design.md#decisions) and the scope of [ADR-0033](0033-ssh-start-as-a-composition-interface.md). D5 keeps its wording and gets one added sentence (X1). ADR-0033 keeps its text. This record says what changes.

**Reader:** Crux maintainers and anyone who builds a product with HTTPS and SSH. **Decision:** one image may have HTTPS, SSH and SFTP on Zephyr v4.5.0. Mbed TLS provides TLS and the PSA Crypto API, and wolfSSH uses wolfCrypt, the cryptography part of wolfSSL, without wolfSSL's TLS layer. **Main risk:** AES outside SSH stays table-based, which X4 accepts only while the profile is Experimental.

## Context

- A product needs HTTPS web management, SSH and SFTP in one image.
- The Wolf profile has SSH, but no HTTPS on Zephyr v4.5.0: the wolfSSL patch for Zephyr's TLS sockets covers v4.4 ([patches](../../patches/zephyr/README.md)).
- The Mbed profile has HTTPS. Mbed TLS has no SSH, and Crux refused SSH beside it, because an image with SSH must not have two TLS stacks.

## Options

| Option | For | Against |
| --- | --- | --- |
| A. The Wolf profile for HTTPS too | One cryptographic library and constant-time AES everywhere | Crux would own a port of the TLS socket patch to v4.5.0, whose licence terms are unconfirmed |
| **B. Mbed TLS, with wolfCrypt for SSH only** | No Zephyr patch, one TLS stack, and wolfPSA leaves the image | Two cryptographic libraries to watch; AES outside SSH is table-based (X4) |
| C. Mbed TLS for TLS on wolfPSA | One cryptographic core with constant-time AES and Ed25519 | Not evaluated. wolfPSA is qualified for Crux's own [PSA subset](../native-interface-policy.md#qualified-psa-crypto-subset) only |
| D. Zephyr's SSH server | One library | Experimental in v4.5.0, with no SFTP and only RSA host keys |
| E. Both TLS stacks in one image | Remote syslog keeps its transport | Twice the TLS attack surface, which the rule exists to stop |

**Recommendation:** B. A is the better long-term result, and [issue #815](https://github.com/wonny-labs/crux/issues/815) stays open for it.

## Decision

| Code | Decision | Reason |
| --- | --- | --- |
| X1 | D5 of the secure management design gets this addition: "One profile may pair Mbed TLS, as the only TLS stack, with wolfCrypt for SSH." The profile is still chosen at build time, and SSH in an image with two TLS stacks stays refused. | Of the evaluated options for v4.5.0, B and E have SFTP and need no Zephyr patch. E is rejected, because it has two TLS stacks. |
| X2 | A first start creates an ECDSA P-256 host key in this profile. A stored key keeps its type. | TF-PSA-Crypto cannot generate Ed25519. The rejected alternative, generating it in wolfCrypt, would put a wolfSSL call behind the credential store, which uses PSA only. |
| X3 | The build refuses remote syslog in this profile until it has a transport on Zephyr's TLS sockets. | Its only transport uses wolfSSL's TLS layer, which this profile removes. |
| X4 | Table-based AES in HTTPS and in the credential store is accepted **only while this profile is Experimental**. Exit condition: before it becomes Supported, both use hardware AES or a cipher that is not table-based, or the owner decides again. | Every Mbed TLS image has this exposure today, and a client that is not logged in cannot choose what the store encrypts. This is a judgement, not a measurement. |
| X5 | SSH takes its random numbers from PSA, and no accepted configuration may replace a failed entropy read by a generator that is not cryptographically secure. A declared `native_sim` test image is the only exception. | One predictable random number in a P-256 signature can reveal the host key. |

## What the build requires

[`crypto_profile.cmake`](../../components/ssh/ports/zephyr/crypto_profile.cmake) checks these rules for every build that has SSH, and names each one that an image breaks. [`wolf-ssh-mbedtls.conf`](../../components/ssh/ports/zephyr/wolf-ssh-mbedtls.conf) sets the options. The Wolf profile keeps its own rules.

| Choice | Label and source |
| --- | --- |
| Mbed TLS as the PSA and TLS provider, without wolfPSA | *Standard*: Zephyr `modules/mbedtls/Kconfig.psa.logic` and its TLS sockets |
| `CONFIG_WOLFSSL_CRYPTO_ONLY=y` | *Documented but optional*: wolfSSL `zephyr/Kconfig` |
| `CONFIG_WOLFSSL_AES_CONSTANT_TIME=y`, because the default AES of wolfCrypt leaks timing (CVE-2026-118098) | *Documented but optional*: wolfSSL `zephyr/Kconfig` |
| The locks of the PSA core (`CONFIG_CRUX_PSA_THREADING`, or a product's own), also without Access | *Documented but optional*: TF-PSA-Crypto's threading interface. The locks are Crux's |
| `CUSTOM_RAND_GENERATE_BLOCK=wc_psa_get_random` | The macro is *documented but optional* (wolfSSL `random.h`). Setting it from Crux is a *project-specific workaround*: at the pin `random.h` does not see the definition that wolfSSL's Zephyr port makes |
| The corrected entropy source on the entropy driver route | *Project-specific workaround*: [entropy failure](../psa-crypto-qualification.md#entropy-failure) |
| `WOLFSSL_PSA_NO_AES` and `WOLFSSL_PSA_NO_HASH`, so that SSH keeps wolfCrypt's own constant-time AES | *Documented but optional*: wolfSSL `wolfcrypt/src/port/psa/README.md` |
| P-256 host key, `ecdsa-sha2-nistp256` | *Standard*: RFC 5656, sections 3.1 and 10.1 |
| One CMake function for the check | *Project-specific*, as `zephyr/access_psa_profile.cmake` |

## Consequences

- Two cryptographic libraries need vulnerability watching: Mbed TLS with TF-PSA-Crypto for HTTPS, the credential store and Access, and wolfSSL with wolfSSH for SSH and SFTP. Both belong in the software bill of materials, and [ADR-0006](0006-cryptographic-dependency-policy.md) applies to both.
- An SSH image that moves from the Wolf profile to this one loses constant-time AES for its credential store (X4).
- A factory reset does not change the key type of a stored host key. A new credential store gets a P-256 key, so SSH clients that knew an Ed25519 key of the device warn.
- wolfSSL and wolfSSH stay GPL-3.0-or-later or commercial ([product dependencies](../product-dependencies.md)). This record decides nothing about the licence, and no default CI job fetches or builds this profile.
- [`scripts/test-ssh-mbedtls.sh`](../../scripts/test-ssh-mbedtls.sh) tests the profile on `native_sim` ([results and limits](../ssh-integrated-image.md#the-image-on-mbed-tls)). It was not built for or run on a board.
- Decide again if issue #815 is met, or if the maintenance of Mbed TLS's TLS code ends.

## Decisions taken

X1 to X5, accepted by the owner on 31 December 2026, as the status line states.
