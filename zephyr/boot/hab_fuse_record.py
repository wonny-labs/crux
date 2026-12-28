#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the fuse record of a HAB key set, and verify a signed image against it.

  write <SRK table> -o <record>
  verify <signed image> --medium {nor,emmc} --record <record> [--srk-index {0,1,2,3}]

docs/boot-hab-signing.md (step 6) is the procedure.

write reads an SRK table file as `nxpcrypto rot export` or the keys command of hab_sign_image.py writes
it, and writes a JSON record that identifies the key set:
- srk_hash: the SRK hash that is fused, SHA-256 over the SHA-256 of each SRK table entry, as SPSDK 3.14.1
  spsdk/image/hab/hab_srk.py SrkTable.export_fuses computes it;
- srk_count: the number of SRKs in the table (1 to 4);
- srk_entry_sha256: the SHA-256 of each SRK table entry, in table order. These identify the key set and
  each of its SRKs; together they give the SRK hash.
The record holds no key material (the table entries hold public keys, and only their digests are
written) and names no fuse position: take the positions from the vendor's fuse map for the chip. It is
not a secret. write refuses a table unless each entry is a whole RSA key (its key lengths fill the
entry, the modulus has at least 2048 bits, the exponent is not zero), and never overwrites a record.

verify checks the record (its fields, and that the digests give the SRK hash), then runs the independent
check of hab_verify_image.py with the record's SRK hash and the expected SRK index (default 0), which must
be below the record's SRK count. It needs the `cryptography` package, as that check does.

None of this programs a fuse or says what a boot ROM accepts.

Exit status: 0 done or pass, 1 refused or fail, 2 a usage error, an unreadable file or a missing
`cryptography` package. verify prints one line, `PASS: ...` on stdout or `FAIL: ...` on stderr.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import sys

RECORD = "HAB SRK fuse record"
VERSION = 1
FIELDS = {"record", "version", "srk_hash", "srk_count", "srk_entry_sha256"}
DIGEST = re.compile(r"[0-9a-f]{64}")
VERIFIER = Path(__file__).resolve().with_name("hab_verify_image.py")


def _verifier():
    """hab_verify_image.py, imported without writing __pycache__ under zephyr/boot."""
    spec = importlib.util.spec_from_file_location("hab_verify_image_for_fuse_record", VERIFIER)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


verifier = _verifier()
Refused = verifier.Refused


def make_record(table):
    """The fuse record of an SRK table file: header (tag 0xD7, length, parameter), then the entries."""
    tag, length, _ = verifier._header(table, 0, "SRK table")
    if tag != verifier.CERT_TAG:
        raise Refused(f"the file starts with tag {tag:#x}, not the SRK table tag {verifier.CERT_TAG:#x}")
    if length != len(table):
        raise Refused(f"the SRK table declares {length} bytes, but the file holds {len(table)}")
    found = verifier.srk_entries(table[4:])
    for index, entry in enumerate(found):
        modulus, exponent = verifier.srk_key_numbers(entry, index)
        if modulus.bit_length() < verifier.MIN_RSA_BITS or exponent == 0:
            raise Refused(f"SRK {index} is not an RSA key of at least {verifier.MIN_RSA_BITS} bits "
                          f"(modulus of {modulus.bit_length()} bits, exponent {exponent})")
    digests = [hashlib.sha256(entry).hexdigest() for entry in found]
    return {"record": RECORD, "version": VERSION, "srk_hash": verifier.srk_table_hash(table[4:]).hex(),
            "srk_count": len(digests), "srk_entry_sha256": digests}


def check_record(record):
    """The record's SRK hash as bytes and its SRK count, after checking that the record is whole."""
    if not isinstance(record, dict) or set(record) != FIELDS:
        raise ValueError(f"its fields are not exactly {', '.join(sorted(FIELDS))}")
    # type(...) is int: JSON true and 1.0 compare equal to 1 in Python, but are not version 1.
    if record["record"] != RECORD or type(record["version"]) is not int or record["version"] != VERSION:
        raise ValueError(f"it is not a {RECORD}, version {VERSION}")
    digests, count = record["srk_entry_sha256"], record["srk_count"]
    if not isinstance(digests, list) or not all(isinstance(item, str) and DIGEST.fullmatch(item) for item in digests):
        raise ValueError("an SRK entry digest is not 64 lower-case hexadecimal digits")
    if type(count) is not int or not 1 <= count <= 4 or count != len(digests):
        raise ValueError(f"its SRK count {count!r} is not the number of its entry digests ({len(digests)})")
    if not isinstance(record["srk_hash"], str) or not DIGEST.fullmatch(record["srk_hash"]):
        raise ValueError("its SRK hash is not 64 lower-case hexadecimal digits")
    if hashlib.sha256(b"".join(bytes.fromhex(item) for item in digests)).hexdigest() != record["srk_hash"]:
        raise ValueError("its SRK hash is not the hash of its entry digests")
    return bytes.fromhex(record["srk_hash"]), count


def command_write(args):
    table = Path(args.table).read_bytes()
    try:
        record = make_record(table)
    except Refused as error:
        print(f"refused: {args.table}: {error}; give the SRK table file of the key set", file=sys.stderr)
        return 1
    try:
        descriptor = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644)
    except FileExistsError:
        print(f"refused: {args.output} exists; a fuse record is never overwritten", file=sys.stderr)
        return 1
    with os.fdopen(descriptor, "w") as stream:
        json.dump(record, stream, indent=2)
        stream.write("\n")
    print(f"{args.output}: fuse record of a key set of {record['srk_count']} SRKs, SRK hash {record['srk_hash']}. "
          "It names no fuse position; take those from the vendor's fuse map.")
    return 0


def command_verify(args):
    text = Path(args.record).read_text()
    data = Path(args.image).read_bytes()
    try:
        try:
            srk_hash, count = check_record(json.loads(text))
        except ValueError as error:  # json.JSONDecodeError is a ValueError
            raise Refused(f"the fuse record {args.record} is damaged: {error}",
                          "do not release against this record; restore the original from the release records, and "
                          "never rebuild it from the key set that signed the image") from error
        if args.srk_index >= count:
            raise Refused(f"the expected SRK {args.srk_index} is not in the key set: the record holds {count} SRKs",
                          "do not release this image; pass the --srk-index of an SRK of the recorded set")
        summary = verifier.verify(data, args.medium, srk_hash, args.srk_index)
    except Refused as error:
        print(f"FAIL: {args.image}: {error}; {error.action}", file=sys.stderr)
        return 1
    print(f"PASS: {args.image}: the image matches the fuse record {args.record} (SRK {args.srk_index} of "
          f"{count}); {summary}. This does not show that a boot ROM accepts the image.")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(prog="hab_fuse_record.py", description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    write = sub.add_parser("write", help="write the fuse record of the key set of an SRK table")
    write.add_argument("table", help="the SRK table file of the key set")
    write.add_argument("-o", "--output", required=True, help="the record to write; it must not exist")
    check = sub.add_parser("verify", help="verify a HAB-signed image against a fuse record")
    check.add_argument("image", help="the HAB-signed device image, as the signing step wrote it")
    check.add_argument("--medium", required=True, choices=sorted(verifier.MEDIA), help="the boot medium of the image")
    check.add_argument("--record", required=True, help="the fuse record of the key set")
    check.add_argument("--srk-index", type=int, choices=verifier.SRK_INDICES, default=0,
                       help="the SRK of the set that the image must be signed with (default 0)")
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    try:
        return {"write": command_write, "verify": command_verify}[args.command](args)
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2
    except UnicodeDecodeError as error:
        print(f"error: {args.record}: not a text file ({error.reason})", file=sys.stderr)
        return 2
    except verifier.ToolMissing as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
