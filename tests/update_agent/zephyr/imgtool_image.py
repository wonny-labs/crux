#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Signs the all_options configuration's test image with MCUboot's imgtool at build time.

It generates a throwaway ECDSA P-256 key with `imgtool keygen` in a temporary folder, signs a
fixed body with `imgtool sign --security-counter`, takes the public key with `imgtool getpub`, and
deletes the folder before it returns. Only the signed image and the public key leave it, as C
initialiser lists for src/imgtool_image.c. The private key is never printed, copied or kept.
"""

import argparse
import pathlib
import subprocess
import sys
import tempfile

# The DER SubjectPublicKeyInfo prefix of an uncompressed P-256 point (RFC 5480): id-ecPublicKey,
# secp256r1, then a BIT STRING of 66 bytes. The 65 bytes after it are the point.
SPKI_P256_PREFIX = bytes.fromhex('3059301306072a8648ce3d020106082a8648ce3d030107034200')
POINT_SIZE = 65


def initialiser(data):
    """The bytes as a C initialiser list, twelve per line."""
    lines = []
    for at in range(0, len(data), 12):
        lines.append(' '.join(f'0x{b:02x},' for b in data[at:at + 12]))
    return '\n'.join(lines) + '\n'


def imgtool(tool, *args):
    command = [sys.executable, str(tool), *map(str, args)]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode != 0:
        # imgtool's own messages name no key material; the command holds only paths.
        sys.exit(f'imgtool {args[0]} failed (exit {result.returncode}):\n{result.stderr}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--imgtool', required=True, type=pathlib.Path)
    parser.add_argument('--header-size', required=True)
    parser.add_argument('--load-addr', required=True)
    parser.add_argument('--slot-size', required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument('--security-counter', required=True)
    parser.add_argument('--body-size', required=True, type=int)
    parser.add_argument('--image-out', required=True, type=pathlib.Path)
    parser.add_argument('--key-out', required=True, type=pathlib.Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='crux-imgtool-') as folder:
        tmp = pathlib.Path(folder)
        key = tmp / 'key.pem'
        body = tmp / 'body.bin'
        signed = tmp / 'signed.bin'
        public = tmp / 'public.der'
        body.write_bytes(bytes((i * 13 + 5) & 0xff for i in range(args.body_size)))
        imgtool(args.imgtool, 'keygen', '-t', 'ecdsa-p256', '-k', key)
        imgtool(args.imgtool, 'sign', '--key', key, '--header-size', args.header_size,
                '--pad-header', '--load-addr', args.load_addr, '--slot-size', args.slot_size,
                '--version', args.version, '--security-counter', args.security_counter, body,
                signed)
        imgtool(args.imgtool, 'getpub', '-k', key, '-e', 'raw', '-o', public)
        spki = public.read_bytes()
        image = signed.read_bytes()

    if len(spki) != len(SPKI_P256_PREFIX) + POINT_SIZE or not spki.startswith(SPKI_P256_PREFIX):
        sys.exit('imgtool getpub did not give a P-256 SubjectPublicKeyInfo')
    args.image_out.parent.mkdir(parents=True, exist_ok=True)
    args.image_out.write_text(initialiser(image))
    args.key_out.write_text(initialiser(spki[len(SPKI_P256_PREFIX):]))


if __name__ == '__main__':
    main()
