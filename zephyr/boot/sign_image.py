#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign a built, unsigned Crux application image with MCUboot's imgtool, from a key file or an external signer.

    sign_image.py sign --imgtool <mcuboot>/scripts/imgtool.py --input app.bin --output-dir <dir> \\
        --version 1.2.3+4 --security-counter 7 --header-size 0x400 --slot-size 3145728 --align 1 \\
        [--load-addr 0x80000000] (--key <key.pem> | --signer '<command>' --public-key <pub.pem> --key-id <id>)
    sign_image.py compare <image-a> <image-b>

`sign` writes three files into the output directory, named after the input (app.bin gives app.*):

* <name>.signed.bin: signed, not padded and not confirmed. This is the update image: every update goes
  through a trial boot, and MCUboot reverts it unless the application confirms it. The record calls it
  `update`.
* <name>.factory.bin: signed, padded to the slot size and confirmed (imgtool --pad --confirm). Only for
  writing a slot at the factory; never use it as an update.
* <name>.signing.json: the record: input digest, version, security counter, key source and key id, and
  the digest of each output. It holds no path and no key material.

The layout arguments are those that the Crux MCUboot build passes to imgtool (docs/boot-composition.md).
The security counter (`-s`) is an input of every image.

Key sources. `--key` passes a private key file to `imgtool sign --key`; the key id recorded is the file
name. `--signer` runs an external signer once: imgtool writes the SHA-256 digest that the signature
covers (`--vector-to-sign digest`), the signer command reads those 32 bytes on its standard input and
writes the raw ECDSA P-256 signature r||s (64 bytes) on its standard output, this script converts it
to the DER form that MCUboot images carry, and imgtool inserts it into both outputs (`--fix-sig`, with
`--fix-sig-pubkey` for the key hash entry). The key id recorded is `--key-id`. A signer that does not
answer within `--signer-timeout` seconds (default 60, above 0 and at most 3600) fails the run, and it
and the processes it started are stopped. `--key-id` and `--public-key` are refused with `--key`. This
script never reads, generates or stores a private key itself.

Before any file reaches the output directory, `imgtool verify` checks both outputs against the public
key (`--public-key`, or the key file with `--key`); an output that does not verify fails the run. The
outputs are moved into place one by one, the record last, so a directory without the record holds no
complete set.

`compare` reads two MCUboot images and reports the parts that differ among the header, the body, the
protected area and the SHA-256 and key hash entries. The signature entry is not compared, because ECDSA
signatures differ from one signing to the next. Exit 0 when they match, 1 when they differ, 2 on an
unreadable input.

Nothing here builds, boots or programs anything. Standard library only; imgtool needs its own packages
(<mcuboot>/scripts/requirements.txt).
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import signal
import struct
import subprocess
import sys
import tempfile

# The curve order of NIST P-256 (SEC 2, section 2.4.2).
P256_N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
SCALAR_SIZE = 32
DIGEST_SIZE = 32

# MCUboot image format (boot/bootutil/include/bootutil/image.h).
IMAGE_MAGIC = 0x96F3B83D
IMAGE_HEADER = struct.Struct("<IIHHII8sI")
TLV_INFO_MAGIC = 0x6907
TLV_PROT_INFO_MAGIC = 0x6908
TLV_INFO = struct.Struct("<HH")
TLV_ENTRY = struct.Struct("<HH")
TLV_KEYHASH = 0x01
TLV_SHA256 = 0x10

# The key in the record: the word in the file name, and whether the image is confirmed.
OUTPUTS = {"update": ("signed", False), "factory": ("factory", True)}


class SigningError(Exception):
    pass


def raw_to_der(raw):
    """Converts a raw ECDSA P-256 signature r||s (64 bytes) to a DER Ecdsa-Sig-Value (RFC 3279, 2.2.3)."""
    if len(raw) != 2 * SCALAR_SIZE:
        raise ValueError(f"a raw ECDSA P-256 signature is 64 bytes, not {len(raw)}")
    parts = []
    for half in (raw[:SCALAR_SIZE], raw[SCALAR_SIZE:]):
        value = int.from_bytes(half, "big")
        if not 0 < value < P256_N:
            raise ValueError("a signature scalar is zero or not below the P-256 group order")
        body = value.to_bytes((value.bit_length() + 7) // 8, "big")
        if body[0] & 0x80:
            body = b"\x00" + body
        parts.append(bytes([0x02, len(body)]) + body)
    content = b"".join(parts)
    return bytes([0x30, len(content)]) + content


def _tlv_area(data, offset, magic, name):
    if offset + TLV_INFO.size > len(data):
        raise ValueError(f"the {name} area is missing")
    found, total = TLV_INFO.unpack_from(data, offset)
    if found != magic or total < TLV_INFO.size or offset + total > len(data):
        raise ValueError(f"the {name} area is malformed")
    entries = []
    at = offset + TLV_INFO.size
    while at < offset + total:
        if at + TLV_ENTRY.size > offset + total:
            raise ValueError(f"an entry of the {name} area is truncated")
        kind, length = TLV_ENTRY.unpack_from(data, at)
        at += TLV_ENTRY.size
        if at + length > offset + total:
            raise ValueError(f"an entry of the {name} area is truncated")
        entries.append((kind, bytes(data[at:at + length])))
        at += length
    return data[offset:offset + total], entries, offset + total


def parse_image(data):
    """Splits an MCUboot image into header, body, protected entries and unprotected entries."""
    if len(data) < IMAGE_HEADER.size:
        raise ValueError("too short for an MCUboot image header")
    magic, _load, header_size, protected_size, image_size, _flags, _version, _pad = IMAGE_HEADER.unpack_from(data)
    if magic != IMAGE_MAGIC:
        raise ValueError("not an MCUboot image: wrong header magic")
    end = header_size + image_size
    if header_size < IMAGE_HEADER.size or end > len(data):
        raise ValueError("the header sizes do not fit the file")
    protected_raw, protected = b"", []
    if protected_size:
        protected_raw, protected, next_offset = _tlv_area(data, end, TLV_PROT_INFO_MAGIC, "protected")
        if next_offset - end != protected_size:
            raise ValueError("the protected area does not match the header")
        end = next_offset
    _raw, unprotected, _end = _tlv_area(data, end, TLV_INFO_MAGIC, "unprotected")
    return {"header": bytes(data[:header_size]), "body": bytes(data[header_size:header_size + image_size]),
            "protected_raw": bytes(protected_raw), "protected": protected, "unprotected": unprotected}


def compare_images(a, b):
    """Returns the differences between two images, signature entry excluded. Empty when they match."""
    first, second = parse_image(a), parse_image(b)
    differences = []
    for part, key in (("header", "header"), ("body", "body"), ("protected area", "protected_raw")):
        if first[key] != second[key]:
            differences.append(f"the {part} differs")
    for name, kind in (("SHA-256", TLV_SHA256), ("key hash", TLV_KEYHASH)):
        values = [[value for found, value in image["unprotected"] if found == kind] for image in (first, second)]
        if not values[0] or not values[1]:
            differences.append(f"the {name} entry is missing")
        elif values[0] != values[1]:
            differences.append(f"the {name} entry differs")
    return differences


def _number(text):
    return int(text, 0)


def _security_counter(text):
    try:
        value = int(text, 0)
    except ValueError:
        raise argparse.ArgumentTypeError("a number from 0 to 4294967295") from None
    if not 0 <= value <= 0xFFFFFFFF:
        raise argparse.ArgumentTypeError("a number from 0 to 4294967295")
    return value


MAX_SIGNER_TIMEOUT = 3600.0


def _signer_timeout(text):
    # 0 or less would time out before the signer runs; nan, inf and very large values make subprocess
    # fail with a traceback. The upper limit of one hour is a choice, long enough for a remote service.
    try:
        value = float(text)
    except ValueError:
        value = None
    if value is None or not 0 < value <= MAX_SIGNER_TIMEOUT:
        raise argparse.ArgumentTypeError("a number of seconds above 0 and at most 3600")
    return value


def _sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def _run_imgtool(args, imgtool_args):
    command = [args.python, str(args.imgtool), *imgtool_args]
    done = subprocess.run(command, capture_output=True, text=True)
    if done.returncode != 0:
        detail = (done.stderr or done.stdout).strip().splitlines()[-1:] or ["no output"]
        raise SigningError(f"imgtool {imgtool_args[0]} failed (exit {done.returncode}): {detail[0]}")


def _stop_signer(process):
    try:
        if hasattr(os, "killpg"):
            os.killpg(process.pid, signal.SIGKILL)
        else:
            process.kill()
    except ProcessLookupError:
        pass
    process.communicate()


def _external_signature(args, layout, work):
    # The signed range is the header, the body and the protected area, so one signature serves the
    # update and the factory image: --pad --confirm only add the trailer after it. The digest is taken
    # without --pad, because imgtool then writes the padded file instead of the digest.
    digest_file = work / "image.digest"
    _run_imgtool(args, ["sign", *layout, "--vector-to-sign", "digest", str(args.input), str(digest_file)])
    digest = digest_file.read_bytes()
    if len(digest) != DIGEST_SIZE:
        raise SigningError(f"imgtool wrote a digest of {len(digest)} bytes, not {DIGEST_SIZE}")
    # The signer runs in a new session, so a timeout stops it and every process it started.
    process = subprocess.Popen(shlex.split(args.signer), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, start_new_session=True)
    try:
        answer, _errors = process.communicate(digest, timeout=args.signer_timeout)
    except subprocess.TimeoutExpired:
        _stop_signer(process)
        raise SigningError(f"the external signer did not answer within {args.signer_timeout:g} s") from None
    except BaseException:
        _stop_signer(process)
        raise
    if process.returncode != 0:
        raise SigningError(f"the external signer failed (exit {process.returncode})")
    try:
        der = raw_to_der(answer)
    except ValueError as error:
        raise SigningError(f"the external signer's answer is not usable: {error}") from None
    signature_file = work / "image.sig"
    signature_file.write_bytes(base64.b64encode(der))
    return ["--fix-sig", str(signature_file), "--fix-sig-pubkey", str(args.public_key)]


def sign(args):
    name = args.input.name.split(".")[0] or "image"
    files = {output: f"{name}.{word}.bin" for output, (word, _confirmed) in OUTPUTS.items()}
    record_name = f"{name}.signing.json"
    out = args.output_dir
    existing = [file for file in [*files.values(), record_name] if (out / file).exists()]
    if existing:
        raise SigningError(f"{out / existing[0]} exists; choose an empty output directory")
    layout = ["--version", args.version, "--header-size", hex(args.header_size), "--slot-size", str(args.slot_size),
              "--align", str(args.align)]
    if args.load_addr is not None:
        layout += ["--load-addr", hex(args.load_addr)]
    layout += ["-s", str(args.security_counter)]

    created = not out.exists()
    out.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=".sign-", dir=out))
    try:
        source = ["--key", str(args.key)] if args.key else _external_signature(args, layout, work)
        for output, (_word, confirmed) in OUTPUTS.items():
            extra = ["--pad", "--confirm"] if confirmed else []
            _run_imgtool(args, ["sign", *layout, *extra, *source, str(args.input), str(work / files[output])])
        # imgtool inserts an external signature without checking it, so each output is verified against
        # the public key (with --key, the key file) before anything reaches the output directory.
        verify_key = args.public_key if args.signer else args.key
        for output in OUTPUTS:
            _run_imgtool(args, ["verify", "-k", str(verify_key), str(work / files[output])])
        record = {
            "input": {"file": args.input.name, "sha256": _sha256(args.input)},
            "version": args.version,
            "security_counter": args.security_counter,
            "key_source": "key file" if args.key else "external signer",
            "key_id": args.key_id or args.key.name,
            "imgtool_layout": layout,
            "outputs": {output: {"file": files[output], "sha256": _sha256(work / files[output]),
                                 "confirmed": confirmed} for output, (_word, confirmed) in OUTPUTS.items()},
        }
        (work / record_name).write_text(json.dumps(record, indent=2) + "\n")
        for file in [*files.values(), record_name]:
            os.replace(work / file, out / file)
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if created and not any(out.iterdir()):
            out.rmdir()
    for output in OUTPUTS:
        print(f"{output}: {out / files[output]}")
    print(f"record: {out / record_name}")


def parse_arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)

    signing = commands.add_parser("sign", help="sign an unsigned application image")
    signing.add_argument("--imgtool", type=Path, required=True, help="the path of MCUboot's scripts/imgtool.py")
    signing.add_argument("--python", default=sys.executable, help="the Python that runs imgtool")
    signing.add_argument("--input", type=Path, required=True, help="the unsigned image, for example app.bin")
    signing.add_argument("--output-dir", type=Path, required=True)
    signing.add_argument("--version", required=True, help="the image version, major.minor.revision+build")
    signing.add_argument("--security-counter", type=_security_counter, required=True,
                         help="the security counter epoch written into the image (imgtool -s)")
    signing.add_argument("--header-size", type=_number, required=True)
    signing.add_argument("--slot-size", type=_number, required=True)
    signing.add_argument("--align", choices=["1", "2", "4", "8", "16", "32"], default="1")
    signing.add_argument("--load-addr", type=_number, help="the RAM-load address, for a RAM-load image")
    source = signing.add_mutually_exclusive_group(required=True)
    source.add_argument("--key", type=Path, help="a private key file (bench key)")
    source.add_argument("--signer", help="an external signer command: digest on stdin, raw r||s on stdout")
    signing.add_argument("--public-key", type=Path, help="with --signer: the signer's public key (PEM)")
    signing.add_argument("--key-id", help="with --signer: the key id or key version to record (required)")
    signing.add_argument("--signer-timeout", type=_signer_timeout, default=60.0,
                         help="with --signer: seconds to wait for the signer's answer, above 0 and at most 3600 "
                              "(default 60)")

    comparing = commands.add_parser("compare", help="compare two signed images, signature entry excluded")
    comparing.add_argument("first", type=Path)
    comparing.add_argument("second", type=Path)

    args = parser.parse_args(argv)
    if args.command == "sign" and args.signer is not None:
        try:
            words = shlex.split(args.signer)
        except ValueError as error:
            signing.error(f"--signer is not a valid command line: {error}")
        if not words:
            signing.error("--signer needs a command")
    if args.command == "sign" and args.signer and not (args.public_key and args.key_id):
        signing.error("--signer needs --public-key and --key-id")
    if args.command == "sign" and args.key:
        # With a key file, the key id recorded is the file name and imgtool derives the public key.
        for option, value in (("--key-id", args.key_id), ("--public-key", args.public_key)):
            if value is not None:
                signing.error(f"{option} is only for --signer; with --key the key id is the key file name")
    return args


def main(argv=None):
    args = parse_arguments(argv)
    if args.command == "compare":
        try:
            differences = compare_images(args.first.read_bytes(), args.second.read_bytes())
        except (OSError, ValueError) as error:
            print(f"compare: {error}", file=sys.stderr)
            return 2
        for line in differences:
            print(line)
        print("match (signature entry not compared)" if not differences else "differ")
        return 1 if differences else 0
    try:
        sign(args)
    except (OSError, SigningError) as error:
        print(f"sign_image: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
