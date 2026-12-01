#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the TLS policy of a resolved build configuration (criterion 39, requirement SEC7).

    check_tls_policy.py --config BUILD/zephyr/.config --reference applications/managed_controller/conf/base.conf --header-root CRUX

The policy (specification section 6.2, SEC7): no protocol below TLS 1.2, and no cipher suite other
than an ECDHE suite with authenticated encryption or a TLS 1.3 suite; the reference configuration
states the key type of the device identity. The check reads what the build resolved, not what a
fragment asked for. It fails closed: a symbol of the protocol, key exchange or cipher suite families
that it does not know fails, and so does a configuration file that Kconfig does not describe.

How the symbols reach Mbed TLS (Zephyr v4.5.0 at the Crux pin, modules/mbedtls: Kconfig,
Kconfig.mbedtls, Kconfig.ciphersuites, Kconfig.tf-psa-crypto, Kconfig.deprecated and
configs/config-mbedtls.h; Mbed TLS 4.1.1 at the pin, library/ssl_ciphersuites.c):

* ``CONFIG_MBEDTLS_SSL_PROTO_*`` become ``MBEDTLS_SSL_PROTO_*``. Mbed TLS 4 has TLS 1.2, DTLS 1.2
  and TLS 1.3 only, so a lower protocol can only appear as a symbol this check does not know.
* ``CONFIG_MBEDTLS_KEY_EXCHANGE_*`` become ``MBEDTLS_KEY_EXCHANGE_*``. Together with the PSA cipher
  modes they decide which TLS 1.2 suites Mbed TLS builds: each suite of ssl_ciphersuites.c is built
  when its key exchange and its algorithms are on. ECDHE-ECDSA, ECDHE-RSA and ECDHE-PSK are
  ephemeral ECDH; PSK and EC J-PAKE are not.
* ``CONFIG_PSA_WANT_ALG_CBC_NO_PADDING`` builds the CBC suites, the only TLS 1.2 suites without
  authenticated encryption that Kconfig can reach. The NULL suites need
  ``MBEDTLS_SSL_NULL_CIPHERSUITES``, which no Kconfig symbol sets; only a configuration file could,
  hence the configuration file rules below.
* ``CONFIG_MBEDTLS_CIPHERSUITE_*`` select the dependencies of one suite and do not limit the list
  that Mbed TLS offers (config-mbedtls.h does not read them). They are still checked, against the
  suites of Kconfig.ciphersuites, so that a fragment cannot ask for a refused suite.
* Every TLS 1.3 suite has authenticated encryption (RFC 8446, section 5.2). The TLS 1.3 key exchange
  modes ``EPHEMERAL`` and ``PSK_EPHEMERAL`` run an ephemeral key exchange and pass; ``PSK`` alone has
  none, so no forward secrecy, and fails (a decision of the maintainer for SEC7, which asks for
  forward-secret suites); an unknown mode fails.

Configuration files: Zephyr's own Mbed TLS (``CONFIG_MBEDTLS_BUILTIN``) with its default
``config-mbedtls.h`` and ``config-tf-psa-crypto.h``, no Mbed TLS user file, no TF-PSA-Crypto driver
file, and a TF-PSA-Crypto user file only when it defines nothing but ``USER_FILE_DEFINES`` (the
thread locks of Crux's ``CONFIG_CRUX_PSA_THREADING``). ``--header-root`` is the folder searched for
that file by name (the Crux project of the west workspace). No other TLS library may be on.

Key type: the reference configuration holds one line ``# Device identity key type: TYPE``. TYPE must
be a key of ``KEY_TYPES``, and the build must enable the PSA symbols listed for it.

Exit status: 0 when the policy holds, 1 when it does not, 2 for a usage error.
"""

import argparse
import pathlib
import re
import sys

# Protocols that are TLS 1.2 or later. DTLS in Mbed TLS 4 is DTLS 1.2 only.
ALLOWED_PROTOCOLS = frozenset({
    "CONFIG_MBEDTLS_SSL_PROTO_TLS1_2",
    "CONFIG_MBEDTLS_SSL_PROTO_TLS1_3",
    "CONFIG_MBEDTLS_SSL_PROTO_DTLS",
})
PROTOCOL_PREFIX = "CONFIG_MBEDTLS_SSL_PROTO_"

KEY_EXCHANGE_PREFIX = "CONFIG_MBEDTLS_KEY_EXCHANGE_"
ALLOWED_KEY_EXCHANGES = frozenset({
    "CONFIG_MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED",
    "CONFIG_MBEDTLS_KEY_EXCHANGE_ECDHE_RSA_ENABLED",
    "CONFIG_MBEDTLS_KEY_EXCHANGE_ECDHE_PSK_ENABLED",
})
REFUSED_KEY_EXCHANGES = {
    "CONFIG_MBEDTLS_KEY_EXCHANGE_PSK_ENABLED": "PSK without ECDHE",
    "CONFIG_MBEDTLS_KEY_EXCHANGE_ECJPAKE_ENABLED": "EC J-PAKE is not ECDHE",
    "CONFIG_MBEDTLS_KEY_EXCHANGE_ALL_ENABLED": "turns on PSK and EC J-PAKE",
}

TLS13_MODE_PREFIX = "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_"
ALLOWED_TLS13_MODES = frozenset({
    "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED",
    "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED",
})
REFUSED_TLS13_MODES = {
    "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED":
        "TLS 1.3 PSK without an ephemeral key exchange has no forward secrecy",
}

# PSA cipher modes that build TLS 1.2 suites without authenticated encryption.
REFUSED_TLS12_MODES = {
    "CONFIG_PSA_WANT_ALG_CBC_NO_PADDING": "builds the CBC suites of TLS 1.2, which have no authenticated encryption",
}

SUITE_PREFIX = "CONFIG_MBEDTLS_CIPHERSUITE_"
# The suites of Kconfig.ciphersuites (Zephyr v4.5.0): ECDHE with authenticated encryption, and TLS 1.3.
ALLOWED_SUITES = frozenset({
    "TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256",
    "TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384",
    "TLS_ECDHE_ECDSA_WITH_AES_128_CCM_8",
    "TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256",
    "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256",
    "TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384",
    "TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256",
    "TLS1_3_AES_128_GCM_SHA256",
    "TLS1_3_AES_256_GCM_SHA384",
    "TLS1_3_AES_128_CCM_SHA256",
    "TLS1_3_CHACHA20_POLY1305_SHA256",
})
# The other suites of Kconfig.ciphersuites, with the reason each one is refused.
REFUSED_SUITES = {
    "TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256": "CBC has no authenticated encryption",
    "TLS_ECDHE_PSK_WITH_AES_256_CBC_SHA384": "CBC has no authenticated encryption",
    "TLS_PSK_WITH_AES_256_CBC_SHA384": "PSK without ECDHE, and CBC",
    "TLS_PSK_WITH_AES_128_GCM_SHA256": "PSK without ECDHE",
    "ECJPAKE_WITH_AES_128_CCM_8": "EC J-PAKE is not ECDHE",
}

# Configuration files: symbol, the value it must have ("" also matches an absent symbol).
REQUIRED_ON = ("CONFIG_MBEDTLS", "CONFIG_MBEDTLS_BUILTIN")
FILE_VALUES = {
    "CONFIG_MBEDTLS_CONFIG_FILE": "config-mbedtls.h",
    "CONFIG_MBEDTLS_USER_CONFIG_FILE": "",
    "CONFIG_MBEDTLS_CFG_FILE": "",
    "CONFIG_TF_PSA_CRYPTO_CONFIG_FILE": "config-tf-psa-crypto.h",
    "CONFIG_TF_PSA_CRYPTO_DRIVER_CONFIG_FILE": "",
}
REQUIRED_OFF = {
    "CONFIG_MBEDTLS_USER_CONFIG_ENABLE": "a deprecated Mbed TLS user file switch",
    "CONFIG_WOLFSSL": "a TLS library that this check does not read",
}
USER_FILE_SYMBOL = "CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE"
USER_FILE_DEFINES = frozenset({"MBEDTLS_THREADING_C", "MBEDTLS_THREADING_ALT"})

# Key types of the device identity and the PSA symbols the build needs for each. Crux's TLS
# certificate module makes an ECC key pair of the SECP_R1 family with 256 bits and signs with ECDSA
# (components/tls_certificate/ports/psa/tls_certificate_psa.c at the pin).
KEY_TYPES = {
    "ECDSA P-256": ("CONFIG_PSA_WANT_ECC_SECP_R1_256", "CONFIG_PSA_WANT_ALG_ECDSA",
                    "CONFIG_PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE"),
}
KEY_TYPE_LINE = re.compile(r"^#\s*Device identity key type:\s*(.+?)\s*$", re.MULTILINE)

CONFIG_LINE = re.compile(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$")
DIRECTIVE = re.compile(r"^\s*#\s*(\w+)\s*(\S*)")


def parse_config(text):
    """The symbols of a .config or fragment and their values, strings unquoted."""
    values = {}
    for line in text.splitlines():
        match = CONFIG_LINE.match(line.strip())
        if not match:
            continue
        value = match.group(2)
        if len(value) >= 2 and value[0] == value[-1] == '"':
            value = value[1:-1]
        values[match.group(1)] = value
    return values


def enabled(values):
    return {symbol for symbol, value in values.items() if value == "y"}


def stated_key_type(reference_text):
    """The key type that the reference configuration states, or None."""
    found = KEY_TYPE_LINE.findall(reference_text)
    return found[0] if len(found) == 1 else None


def user_file_problems(name, header_root):
    """Check the TF-PSA-Crypto user file: found once, and defining only the thread locks."""
    if header_root is None or not header_root.is_dir():
        return [f"{USER_FILE_SYMBOL}={name!r}: no header root to find it in"]
    matches = sorted(p for p in header_root.rglob(name) if p.is_file() and ".git" not in p.parts)
    if not matches:
        return [f"{USER_FILE_SYMBOL}={name!r}: not found under {header_root}"]
    if len(matches) > 1:
        return [f"{USER_FILE_SYMBOL}={name!r}: more than one file of that name under {header_root}"]
    found = []
    for number, line in enumerate(matches[0].read_text(errors="replace").splitlines(), start=1):
        match = DIRECTIVE.match(line)
        if not match:
            continue
        directive, symbol = match.groups()
        if directive == "define" and symbol in USER_FILE_DEFINES:
            continue
        found.append(f"{name}:{number}: '#{directive} {symbol}' is not one of the reviewed thread lock "
                     f"defines ({', '.join(sorted(USER_FILE_DEFINES))})")
    return found


def problems(config_path, reference_path, header_root=None):
    """One message per policy violation of a resolved .config."""
    values = parse_config(pathlib.Path(config_path).read_text())
    on = enabled(values)
    found = []

    for symbol in REQUIRED_ON:
        if symbol not in on:
            found.append(f"{symbol}=y is missing: the check reads Zephyr's own Mbed TLS only")
    for symbol, expected in FILE_VALUES.items():
        value = values.get(symbol, "")
        if value != expected:
            found.append(f"{symbol}={value!r}, expected {expected!r}: Kconfig would not describe the TLS build")
    for symbol, why in REQUIRED_OFF.items():
        if symbol in on:
            found.append(f"{symbol}=y: {why}")
    user_file = values.get(USER_FILE_SYMBOL, "")
    if user_file:
        found.extend(user_file_problems(user_file, pathlib.Path(header_root) if header_root else None))

    for symbol in sorted(s for s in on if s.startswith(PROTOCOL_PREFIX)):
        if symbol not in ALLOWED_PROTOCOLS:
            found.append(f"{symbol}=y: not TLS 1.2, TLS 1.3 or DTLS 1.2, or unknown to this check")

    for symbol in sorted(s for s in on if s.startswith(KEY_EXCHANGE_PREFIX)):
        if symbol in ALLOWED_KEY_EXCHANGES:
            continue
        why = REFUSED_KEY_EXCHANGES.get(symbol, "a key exchange unknown to this check")
        found.append(f"{symbol}=y: {why}")

    for symbol in sorted(s for s in on if s.startswith(TLS13_MODE_PREFIX)):
        if symbol in ALLOWED_TLS13_MODES:
            continue
        why = REFUSED_TLS13_MODES.get(symbol, "a TLS 1.3 key exchange mode unknown to this check")
        found.append(f"{symbol}=y: {why}")

    if "CONFIG_MBEDTLS_SSL_PROTO_TLS1_2" in on:
        for symbol, why in REFUSED_TLS12_MODES.items():
            if symbol in on:
                found.append(f"{symbol}=y: {why}")

    for symbol in sorted(s for s in on if s.startswith(SUITE_PREFIX)):
        suite = symbol[len(SUITE_PREFIX):]
        if suite in ALLOWED_SUITES:
            continue
        why = REFUSED_SUITES.get(suite, "a cipher suite unknown to this check")
        found.append(f"{symbol}=y: {why}")

    reference = pathlib.Path(reference_path).read_text()
    key_type = stated_key_type(reference)
    if key_type is None:
        found.append(f"{reference_path}: no single line '# Device identity key type: TYPE' states the key type")
    elif key_type not in KEY_TYPES:
        found.append(f"{reference_path}: key type {key_type!r} is unknown to this check "
                     f"(known: {', '.join(sorted(KEY_TYPES))})")
    else:
        for symbol in KEY_TYPES[key_type]:
            if symbol not in on:
                found.append(f"{symbol}=y is missing, which the stated key type {key_type!r} needs")
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--config", type=pathlib.Path, required=True, help="the resolved .config of the build")
    parser.add_argument("--reference", type=pathlib.Path, required=True, help="the reference configuration")
    parser.add_argument("--header-root", type=pathlib.Path, help="folder that holds the TF-PSA-Crypto user file")
    args = parser.parse_args(argv)
    for path in (args.config, args.reference):
        if not path.is_file():
            print(f"check_tls_policy: no file {path}", file=sys.stderr)
            return 2
    found = problems(args.config, args.reference, args.header_root)
    for problem in found:
        print(problem, file=sys.stderr)
    if found:
        print("check_tls_policy: criterion 39 (SEC7) fails; see docs/framework/design/controller-framework-spec.md "
              "section 6.2", file=sys.stderr)
        return 1
    print(f"check_tls_policy: {args.config} meets the TLS policy; device identity key type "
          f"{stated_key_type(args.reference.read_text())}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
