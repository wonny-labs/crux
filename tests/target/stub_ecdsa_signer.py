#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""A stub external signer for zephyr/boot/sign_image.py. For tests and bench keys only.

    stub_ecdsa_signer.py --key <bench-key.pem> < digest > signature

It reads a 32-byte SHA-256 digest on standard input and writes the raw ECDSA P-256 signature r||s
(64 bytes, big-endian) on standard output, the form an external signer such as a cloud key service
returns. It stands in for such a signer in tests. It never prints the key. Needs the `cryptography`
package, which MCUboot's imgtool also needs.
"""
import argparse
from pathlib import Path
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils


def sign_digest(key_path, digest):
    """Returns the raw r||s signature of a SHA-256 digest with an unencrypted P-256 key file."""
    if len(digest) != 32:
        raise ValueError(f"a SHA-256 digest is 32 bytes, not {len(digest)}")
    try:
        key = serialization.load_pem_private_key(Path(key_path).read_bytes(), password=None)
    except TypeError:  # raised by cryptography for an encrypted key loaded without a password
        raise ValueError("the key is encrypted; the stub signer takes only an unencrypted bench key") from None
    if not isinstance(key, ec.EllipticCurvePrivateKey) or key.curve.name != "secp256r1":
        raise ValueError("the key is not an ECDSA P-256 key")
    der = key.sign(digest, ec.ECDSA(utils.Prehashed(hashes.SHA256())))
    r, s = utils.decode_dss_signature(der)
    return r.to_bytes(32, "big") + s.to_bytes(32, "big")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--key", type=Path, required=True, help="an unencrypted ECDSA P-256 bench key (PEM)")
    args = parser.parse_args(argv)
    try:
        signature = sign_digest(args.key, sys.stdin.buffer.read())
    except (OSError, ValueError) as error:
        print(f"stub signer: {error}", file=sys.stderr)
        return 1
    sys.stdout.buffer.write(signature)
    return 0


if __name__ == "__main__":
    sys.exit(main())
