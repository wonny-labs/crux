# PSA Crypto for `crux_access` and the credential store

This page is for a reviewer or contributor who changes the cryptography of a Crux component or composes an image with it.
Access and the credential store call the PSA Crypto API through private ports, and the image chooses one of two providers at build time: TF-PSA-Crypto or wolfPSA.
The page gives the reason for that structure, the PSA calls of each port, the rules for a provider and a composition, and the limits.

- The [native-free consumer policy](native-interface-policy.md#qualified-psa-crypto-subset) holds the qualified API subset.
- The [qualification record](psa-crypto-qualification.md) holds the provider declarations, the conformance cases and their results.
- The [management composition](native-management-composition.md) is the test image that runs the ports on both providers.

## How a consumer reaches a provider

Only provider files see `<psa/crypto.h>`. The portable cores stay as they are, so the header stays out of every public header,
and a composition chooses the provider at build time.

```mermaid
flowchart TB
    subgraph consumers["Portable cores, no PSA header"]
        access["crux_access core<br/>verification, delay buckets, salts"]
        store["credential_store core<br/>slots, generations, repair"]
    end
    subgraph ports["Private ports, already defined"]
        accessPort["access_port.h<br/>derive, random, hmac"]
        storePort["credential_port.h<br/>declaration, seal, open,<br/>generate_key, random"]
    end
    subgraph selected["Selected by a composition"]
        accessPsa["PSA provider of the Access ports<br/>access/ports/psa"]
        storePsa["PSA provider of the store ports<br/>credential/ports/psa"]
        compose["Composition settings<br/>provider conf, wolfCrypt definitions,<br/>device ID, entropy label"]
    end
    subgraph api["Qualified subset"]
        psa["psa/crypto.h"]
    end
    subgraph providers["Selected by the composition, one per image"]
        wolf["wolfPSA over wolfCrypt<br/>Wolf profile"]
        tf["TF-PSA-Crypto<br/>Mbed profile, no Ed25519"]
    end
    subgraph entropy["Entropy, by environment"]
        host["Linux: the kernel"]
        sim["native_sim: fake_entropy_native_sim<br/>TEST ONLY"]
        trng["RT1060-EVKB: i.MX RT TRNG"]
    end
    wolfTls["Wolf profile: wolfSSL TLS, wolfSSH"]
    mbedTls["Mbed TLS"]
    mixedSsh["SSH beside Mbed TLS: wolfSSH on wolfCrypt"]
    access --> accessPort
    store --> storePort
    accessPort --> accessPsa
    storePort --> storePsa
    accessPsa --> psa
    storePsa --> psa
    compose --> wolf
    compose --> tf
    psa --> wolf
    psa --> tf
    wolfTls -->|"wolfCrypt directly, not PSA"| wolf
    mbedTls -->|"PSA beyond the subset, not qualified"| tf
    mixedSsh -->|"random numbers only"| psa
    wolf --> host
    wolf --> sim
    wolf --> trng
    tf --> host
    tf --> sim
    tf --> trng
```

How TLS and SSH reach cryptography depends on the profile, and the qualified subset covers none of these routes:

| Profile | TLS and SSH | What follows |
| --- | --- | --- |
| Wolf | wolfSSL TLS and wolfSSH call wolfCrypt directly, not PSA. They share its one Hash-DRBG with wolfPSA. | The entropy declaration covers them too, and the conformance cases do not. |
| Mbed | Mbed TLS calls PSA itself, in `ssl_msg.c`, `ssl_tls.c` and `ssl_tls13_keys.c` among others. It shares one TF-PSA-Crypto core, one key table and one random source with the Crux providers. This profile has no SSH. | TLS uses PSA **beyond the subset, unqualified**, including key agreement, key derivation and AEAD. The entropy declaration covers it. The rules below on locks and key slots apply to it. |
| Mbed TLS with wolfCrypt for SSH, Experimental ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)) | TLS as on the Mbed profile. wolfSSH calls wolfCrypt directly, except for random numbers, which come from PSA. There is no wolfPSA. | The Mbed row applies. SSH depends on the entropy of the PSA provider. |

## What each port calls

Each row uses only the [qualified subset](native-interface-policy.md#qualified-psa-crypto-subset), and a named case runs that exact sequence.

| Port | Calls | Result mapping | Cases |
| --- | --- | --- | --- |
| `crux_access_port_derive` | `psa_key_derivation_setup` with `PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256)`, `_input_integer` for the cost, `_input_bytes` for the 16-byte salt then the password, `_output_bytes` for 32 bytes, `_abort` | Any failure is `false`. The core does the constant-time comparison, so `psa_key_derivation_verify_bytes` is not needed. | `pbkdf2_longest_password_known_answer`, `pbkdf2_empty_password_known_answer`, `pbkdf2_hmac_sha256_known_answer_*` |
| `crux_access_port_random` | `psa_generate_random` | Any failure is `false` | `random_*` |
| `crux_access_port_hmac` | `psa_import_key` as `PSA_KEY_TYPE_HMAC`, 256 bits, `PSA_KEY_USAGE_SIGN_MESSAGE`, `psa_mac_compute`, `psa_destroy_key` | Any failure is `false` | `hmac_*` |
| `crux_credential_port_seal` | `psa_aead_encrypt_setup`, `_set_lengths`, `_set_nonce`, `_update_ad`, `_update`, `_finish` | `OK`, or an error other than `ENTROPY` | `aes256_gcm_multipart_separate_tag_known_answer`, `aes256_gcm_slot_image_known_answer` |
| `crux_credential_port_open` | `psa_aead_decrypt_setup`, `_set_lengths`, `_set_nonce`, `_update_ad`, `_update`, `_verify` | `PSA_ERROR_INVALID_SIGNATURE` is `ERR_UNUSABLE`, a corrupt slot. Anything else is another error, an unreadable slot. | `aes256_gcm_tampering_is_invalid_signature` |
| `crux_credential_port_generate_key` | `psa_generate_key`, `psa_export_key`, `psa_export_public_key`, `psa_destroy_key` | Any failure is `ERR_ENTROPY`, as the port states | `p256_generate_export_forms`, `ed25519_generate_export_forms`, and the `signs_and_verifies` cases |
| `crux_credential_port_random` | `psa_generate_random` | Failure is `ERR_ENTROPY` | `random_*` |
| Device key, inside the store provider | `psa_hash_compute` over a fixed label and the `hwinfo` ID, then `psa_import_key` as AES, 256 bits, `PSA_ALG_GCM`, encrypt and decrypt | The provider cannot run without an ID: its declaration is `NULL` | `sha256_*`, `aes256_*` |

### What a provider must take care of

| Point | Why |
| --- | --- |
| Use the multipart AEAD calls, and not the one-shot ones | The port hands over the tag apart from the payload, and it does not promise that the tag follows the payload in memory. |
| Allow `psa_aead_update` to hold back part of the payload, and write the rest from `_finish` or `_verify` | The API allows it, and the cases accept it. Its output size is not the input size. |
| Wipe `plain` after a failed `_verify` | The multipart path has already written unauthenticated bytes to `plain` by then. |
| Report only `INVALID_SIGNATURE` as a corrupt slot | A passing failure must not fall back to an older generation. This is decision 11 of the [credential store](credential-store.md#decisions-for-review), and the tampering case holds both providers to it. |
| Keep the two store buffers apart | The port says `plain` and `sealed` do not overlap. Overlap is **not** qualified, so decision 4 of the store stands, with about 32 KiB of RAM. |
| Call `psa_crypto_init` before first use | It is idempotent on both providers, and neither provider's boot call is relied on. |
| Destroy a key and zero its exported bytes once they are copied | Volatile key slots are limited, and with Mbed TLS the handshakes take slots from the same table. Zephyr's default of 16 (`CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT`) can leave none free with three TLS connections: see [the sizes of an image with HTTPS and SSH](../templates/product/README.md#https-and-ssh-in-one-image). |
| Do not treat a successful import of a public key as validated | wolfPSA imports an off-curve point and only refuses it at use. See [deviations](psa-crypto-qualification.md#provider-deviations). |
| On TF-PSA-Crypto, do not ask for an Ed25519 key | TF-PSA-Crypto has no Ed25519, and the port reports any key generation failure as `ERR_ENTROPY`. So the request surfaces as an entropy error, which is misleading, and `crux_credential_key_ensure` fails. SSH beside Mbed TLS asks for a P-256 key ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). |
| On TF-PSA-Crypto, lock the core and not only the Crux provider | Mbed TLS threads call the same core, and a lock in a Crux provider cannot cover them. `CONFIG_CRUX_PSA_THREADING` (Experimental) gives the core its locks. |

## What a composition supplies

| # | Piece | Rule |
| --- | --- | --- |
| 1 | Wolf profile | `CONFIG_PSA_CRYPTO=y`, `CONFIG_PSA_CRYPTO_PROVIDER_CUSTOM=y`, `CONFIG_WOLFSSL=y`, `CONFIG_WOLFSSL_CURVE25519=y`, `CONFIG_ENTROPY_GENERATOR=y`, and the `PSA_WANT` symbols in [`prj.conf`](../tests/psa_crypto/zephyr/prj.conf). |
| 2 | Mbed profile | `CONFIG_PSA_CRYPTO=y`, `CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y`, and the same `PSA_WANT` symbols, plus what TLS needs, which the subset does not qualify. |
| 3 | One more wolfCrypt definition on the Wolf profile | `WOLFSSL_AESGCM_STREAM`, on the module's `wolfSSL` target with those in `wolf_ssh_settings.cmake`. Without it, multipart GCM reports `NOT_SUPPORTED`, and the module's Kconfig has no option for it. |
| 4 | Locks of the provider | On TF-PSA-Crypto `CONFIG_CRUX_PSA_THREADING=y` or the product's own locks; on wolfPSA `CONFIG_WOLFPSA_THREAD_SAFE=y` with a multi-threaded wolfCrypt. `CONFIG_CRUX_ACCESS` refuses an image without them. |
| 5 | Device ID | `CONFIG_HWINFO=y`. The store's provider derives its key from the ID and declares `BASIS_DEVICE_ID_KEY`, `EVIDENCE_SOFTWARE` and no confidentiality. |
| 6 | Entropy | A build for a real board must fail if `CONFIG_FAKE_ENTROPY_NATIVE_SIM` or `CONFIG_TEST_RANDOM_GENERATOR` is set. The PSA ports of Crux stop such a build with `#error`. |
| 7 | Seed in a test | A test that needs values to differ between runs passes `--seed-random`. The default seed repeats every value in every run. |
| 8 | The label on a `native_sim` result | It states that the random values are test-only. See [What "real" means](#what-real-means-on-native_sim). |

The fakes in `tests/access` and `tests/credential` stay for fault injection, beside the real providers.

The device ID on `native_sim` comes from `HWINFO_NATIVE`: 4 bytes, from the host's `gethostid()` or `--device_id`.
It is an identifier and is not secret, as on the target, so the provider's declaration is the same.

## What "real" means on `native_sim`

**Real here means that the protocol and the algorithms run for real. It does not mean that any secret is safe.**
A composition must not claim more.

`native_sim` entropy is **declared test-only**. It is not proven otherwise, and the source says the opposite:

- Zephyr's driver is named `fake_entropy_native_sim`, its help text says that it "does not generate real entropy", and it prints a warning at boot.
- It uses the host's `random()`, a non-cryptographic generator. With no option it uses a fixed seed, `--seed` picks another fixed sequence, and `--seed-random` draws only a 32-bit seed, which it also prints.
- [`scripts/test-psa-crypto.sh zephyr`](../scripts/test-psa-crypto.sh) shows it for each provider on every run: two default runs give the same bytes, and two runs with one seed give the same bytes. It fails if that stops holding, so that the declaration gets reviewed.

| A `native_sim` management result can show | It cannot show |
| --- | --- |
| A real TLS handshake with a real client, and a real SSH session, using the real provider code | Unpredictable keys: with the default seed, every generated key, nonce, salt and token repeats in every run |
| Verifiers, sealed slots and device keys in their real formats, through the real algorithms | Confidentiality: a repeated seed also repeats AES-GCM nonces between runs on one device key |
| That the PSA subset is enough for the composition | Entropy quality, or anything about the target's TRNG |
| That the software works on Linux and `native_sim` | Anything about a board |

So a private key that a `native_sim` run generates is a test key, and it must not be reused anywhere.

## Entropy by environment

| Environment | Source | What may be claimed |
| --- | --- | --- |
| Linux | The kernel | The quality is that of the Linux system |
| `native_sim` | `fake_entropy_native_sim` | Nothing: test-only, as above |
| RT1060-EVKB | The i.MX RT TRNG ([source](psa-crypto-qualification.md#rt1060-evkb-entropy-source)) | No entropy quality, health check or start-up behaviour of the TRNG is shown. A board run needs its own hardware approval. |

## Decisions for review

Each was taken without an owner decision, with the narrower choice where there was one, and stays open for review.

| # | Decision | Why | If changed |
| --- | --- | --- | --- |
| 1 | The default root build does not include PSA. Only test compositions call `cmake/CruxPsaCrypto.cmake`; the root build does so only with `-DCRUX_TEST_SUITES_ON_PSA=ON`. | The default build stays free of cryptography, and Host CI keeps its current downloads. | A provider test on Linux calls the module. |
| 2 | Linux Host defaults to TF-PSA-Crypto, by archive, and wolfPSA on Host is a test built from the west workspace | A Host consumer can then build with no GPL stack and no west. The script can still run the Wolf profile on Linux. | A consumer that needs Ed25519 on Host uses the west path. |
| 3 | Keep the projects in the `crux-secure-management` group and do not add them to `name-allowlist` | An ordinary workspace fetches no cryptography. | One line per project in `west.yml`. |
| 4 | Two provider results are declared deviations rather than passes. Each covers one assertion and one named status. | See [deviations](psa-crypto-qualification.md#provider-deviations). Both fail safe. The classifier is that narrow so that a deviation cannot hide another failure of its case. | Remove the declaration when a provider changes, and the harness fails until that is done. |
| 5 | `psa_key_derivation_verify_bytes` is outside the subset | TF-PSA-Crypto does not implement it, and the Access core already compares in constant time. | None for consumers. |
| 6 | A workflow of its own, `psa-crypto.yml`, and not a step in `zephyr.yml` | The other workflows need no cryptography. | The steps move into `zephyr.yml`. |
| 7 | **CI runs TF-PSA-Crypto only, and wolfPSA stays out of default CI** | `scripts/check-ssh-boundaries.py` and its test forbid a default workflow from selecting the secure management stacks. The workflow keeps to that rule and does not hide the group's name: it selects `mbedtls` and `tf-psa-crypto` by `manifest.project-filter`, which fetches no GPL stack, the rule's stated purpose. | wolfPSA in CI needs the owner to approve a change to that rule. `scripts/test-psa-crypto.sh all` runs it locally. |
| 8 | The workflow uploads logs and reports, and never binaries | Kept as the rule, so that widening it later cannot publish a program linked with a GPL stack by accident. | None. |

## Limits

- **Concurrency.** The locks show no absence of a race: no case exercises concurrent use of a provider, on either profile. wolfSSL's own use of its Hash-DRBG beside wolfPSA is equally unshown ([locks on the Mbed profile](native-management-composition.md#locks-on-the-mbed-profile)).
- **TLS over PSA** is not qualified. It goes beyond the subset.
- **Stack, heap and timing** have no figure for a target, and the cost of the password verifier is a placeholder ([Access bounds](access-contract.md#bounds)), tracked in [#197](https://github.com/wonny-labs/crux/issues/197).
- **Entropy** on a board: see [Entropy by environment](#entropy-by-environment).
- **`psa-arch-tests`** is a reference only and does not run here.
