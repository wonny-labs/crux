# Dependency review: Mbed TLS 4.1.2 and TF-PSA-Crypto 1.1.2 security releases

Status: **review record, decision defer**, 13 December 2026. Owner: the repository maintainers. For the owner and reviewers
of Crux's crypto pins, under the [dependency review procedure](dependency-review.md) and
[ADR-0006](decisions/0006-cryptographic-dependency-policy.md).

**Decision: defer.** The pins stay at Mbed TLS 4.1.1 (`c43f34b9`) and TF-PSA-Crypto 1.1.1 (`765af96a`), the revisions
of Crux's Zephyr v4.5.0 tag (owner decision, 13 December 2026). The two advisories that a dependency scan reported do
not reach what Crux ships (section 2). The move waits for the condition in section 4.

**Open risk.** 20 other advisories of the release are not reviewed. Two may reach the RT1060 and stay open until the
move: a p256-m advisory (p256-m implements P-256; the update agent verifies ECDSA P-256 image signatures, whether through
p256-m is **not verified**) and an AES ROM-table advisory (section 3).

**Labels.** **Verified** means read on 13 December 2026 from the cited upstream file or from this repository.
**Inference** is the author's reading. **Not verified** means no read or run exists.

## 1. Subject

| Item | Value |
| --- | --- |
| Pinned | `mbedtls` `c43f34b93797e81fd0257c30004dcd0ae332ae51` and `tf-psa-crypto` `765af96a20a2b408474dcd950372ba9af4d26b62` (`west.yml`), Zephyr's forks of the 4.1.1 and 1.1.1 releases |
| Upstream releases | Mbed TLS 4.1.2 and TF-PSA-Crypto 1.1.2, 16 November 2026, with 22 advisories between them ([Mbed TLS 4.1.2 release](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-4.1.2)) |
| Candidate | None that Crux's policy allows: Zephyr's `v4.5-branch` still pins 4.1.1 and 1.1.1, and no Zephyr v4.5.x tag exists (**Verified**, `west.yml` of the branch through `gh api`). Zephyr `main` pins `mbedtls` `d050aa11d42a21906d099d4facbe771fadd14dcb` (branch `zephyr_mbedtls_v4.1.2`) and `tf-psa-crypto` `06810b5a216a48371c9b404653902ac28b32cc0a` (branch `zephyr_tf-psa-crypto_v1.1.2`) |

## 2. The two reported advisories

| Advisory | What it needs | What Crux has | Applies | Verdict |
| --- | --- | --- | --- | --- |
| [CVE-2026-115489](https://github.com/Mbed-TLS/mbedtls-docs/blob/main/security-advisories/mbedtls-security-advisory-2026-11-mbedtls_x509_dn_gets-empty-sequence.md), High: `mbedtls_x509_dn_gets()` leaves the output unterminated when it is empty | An application that calls `mbedtls_x509_dn_gets()` itself and reads the output as a string. The advisory says the library's own uses are not affected | No Crux source calls it (**Verified**, `git grep` for `x509_dn_gets`, `x509_crt_info` and `x509_crt_verify_info`: no match). In Zephyr the only caller outside tests is the QUIC library (`subsys/net/lib/quic/quic_tls.c`, present at v4.5.0, **Verified** through `gh api` and GitHub code search of `main`), and no Crux configuration enables QUIC (**Verified**, `git grep` for `QUIC`) | no | not applicable |
| [CVE-2026-115493](https://github.com/Mbed-TLS/mbedtls-docs/blob/main/security-advisories/mbedtls-security-advisory-2026-11-spectre-aes-gcm.md), Medium: a speculative branch to the software AES and GCM fallback | AESNI or AESCE compiled in, with the software fallback, on a processor with speculative execution, and a powerful local attacker such as a normal-world operating system attacking a secure enclave | Zephyr builds: Zephyr's `modules/mbedtls/configs/config-tf-psa-crypto.h` at v4.5.0 defines neither `MBEDTLS_AESNI_C` nor `MBEDTLS_AESCE_C` (**Verified**), and the RT1060's Cortex-M7 has neither instruction set. Host test builds: `cmake/CruxPsaCrypto.cmake` builds TF-PSA-Crypto "as upstream configures it", and upstream's `include/psa/crypto_config.h` at `765af96a` defines both, without `MBEDTLS_AES_USE_HARDWARE_ONLY` (**Verified**). That library runs only Crux's Host tests with test keys and is not shipped (**Inference** from the file's own comment) | no, for what Crux ships; the Host test library has the affected configuration | not applicable to products; no action for the Host tests |

**What would turn a "no" into "applies".** A Crux or product call to `mbedtls_x509_dn_gets()`, a configuration that
enables Zephyr's QUIC library, a Zephyr configuration that defines `MBEDTLS_AESNI_C` or `MBEDTLS_AESCE_C`, or a
target with AESNI or AESCE, such as an Armv8-A board or an x86 product. Each needs a new review.

## 3. The other advisories of the release

The other 20 advisories were **not reviewed** here. From their titles, two may reach the RT1060 and need the full
review before the move: [CVE-2026-93845](https://github.com/Mbed-TLS/mbedtls-docs/blob/main/security-advisories/mbedtls-security-advisory-2026-11-p256m-secret-dependent-borrow-branches.md)
(secret-dependent branches in p256-m) and [CVE-2026-115492](https://github.com/Mbed-TLS/mbedtls-docs/blob/main/security-advisories/mbedtls-security-advisory-2026-11-aes-rom-tables.md)
(AES tables in ROM). Both are **cannot tell**, so under the procedure they are a defer, not a "not applicable". The
review for the move settles them.

## 4. Condition to move

Move both pins together, under ADR-0006 option B, when **a Zephyr release branch or tag that Crux can take pins
Mbed TLS 4.1.2 and TF-PSA-Crypto 1.1.2 (or later 4.1.x and 1.1.x) and its `modules/mbedtls` glue builds them**. Then
run the full review of the 22 advisories, the pin move evidence of the [procedure](dependency-review.md#what-a-pin-move-runs)
and the protected change to `scripts/test-psa-crypto.sh`, with the owner's approval of the move.

Why not now (**Verified**): TF-PSA-Crypto 1.1.2 removes the `pqcp` library target (`drivers/CMakeLists.txt`).
Zephyr v4.5.0's `modules/mbedtls/CMakeLists.txt` line 51 still lists `pqcp` and links it to `zephyr_interface`, so a
Zephyr v4.5.0 build with the 1.1.2 module fails to configure. Zephyr fixed the glue on `main` in commit
`6e3a13a99aaf`, which is not on `v4.5-branch`. Taking the module now would need a carried Zephyr patch, which the
policy does not allow without the owner's approval.

## 5. Record

| Field | Value |
| --- | --- |
| Author and date | Claude Code agent (`claude-opus-5-5`), 13 December 2026 |
| Reviewer | Independent `reviewer` agent, recorded in the pull request |
| Not established | The resolved `.config` of the Mbed-profile image was not read; the configuration is read from files. The 20 other advisories are not reviewed |
