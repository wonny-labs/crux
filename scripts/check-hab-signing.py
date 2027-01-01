#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""HAB-sign a built MCUboot image with throwaway keys, verify it and check that both negative controls fail.

  check-hab-signing.py <unsigned image> --medium {nor,emmc} [--max-size <bytes> | --mcuboot-config <.config>]

The image is the unsigned first-stage image as the build writes it: the NOR zephyr.bin, or the eMMC
mcuboot.bootable.bin of zephyr/boot/make_emmc_boot_image.py. The check runs the repository's own tools, as
docs/boot-hab-signing.md describes them, in a private temporary folder outside the repository, and
deletes the folder on every exit:

1. create two throwaway RSA-3072 key sets, "release" and "other" (zephyr/boot/hab_sign_image.py keys);
2. HAB-sign the image with the release set (hab_sign_image.py sign, which also checks the structure);
3. compute the SRK hash of each set (`nxpcrypto rot calculate-hash`);
4. verify the signed image against the release hash (zephyr/boot/hab_verify_image.py): it must pass;
5. control-wrong-root: verify the signed image against the other set's hash: it must be refused
   because the SRK table hash differs;
6. control-changed-image: change one signed payload byte of a copy and verify it against the release
   hash: it must be refused because the image signature does not verify.

A control counts only when the verifier refuses it for its own reason; a pass, or a refusal for
another reason, fails the check. --mcuboot-config reads CONFIG_SRAM_SIZE from the bootloader's
.config and passes it to the signing step as --max-size, because the boot ROM copies the whole signed
eMMC image, CSF included, into that RAM.

It shows that this image signs and that the offline signature check refuses both controls. It does not
show that a boot ROM accepts the image. Run it with the Python of the pinned SPSDK environment
(docs/boot-hab-signing.md step 1), with its bin folder first on PATH.

Printed lines show the temporary folder and the temporary directory as <tmp>.

Exit status: 0 every step as expected, 1 a step not as expected, an error or a temporary folder left
after the check, 2 a usage error, an unreadable input, a missing tool or a temporary folder inside the
repository.
"""
import argparse
import hashlib
import importlib.util
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[1]
SIGNER = REPO / "zephyr/boot/hab_sign_image.py"
VERIFIER = REPO / "zephyr/boot/hab_verify_image.py"
REQUIREMENTS = REPO / "tests/target/hab-requirements.txt"
DOC = "docs/boot-hab-signing.md"
FAMILY = "mimxrt1060"
KEY_SIZE = "3072"
TIMEOUT = 900
# The IVT offset and the start of the signed payload of each medium, as the signing step lays them out
# (LAYOUTS in zephyr/boot/hab_sign_image.py; a test keeps them equal).
IVT = {"nor": 0x1000, "emmc": 0x400}
PAYLOAD = {"nor": 0x2000, "emmc": 0x1000}
IVT_CSF, IVT_BOOT_DATA = 24, 0x20
# The verifier's own refusal text for each control (zephyr/boot/hab_verify_image.py; a test keeps them).
WRONG_ROOT = "differs from the expected"
CHANGED_IMAGE = "image signature does not verify"


class Unexpected(Exception):
    """A step did not behave as expected; its line is already printed."""


class InputError(Exception):
    """The input or its configuration cannot be used."""


# --- tools ----------------------------------------------------------------------------------------

def spsdk_pin():
    match = re.search(r"^spsdk==(\S+)", REQUIREMENTS.read_text(), re.M)
    return match.group(1) if match else None


def nxpimage_version():
    path = shutil.which("nxpimage")
    if not path:
        return None
    result = subprocess.run([path, "--version"], capture_output=True, text=True, check=False)
    match = re.search(r"version (\S+)", result.stdout)
    return match.group(1) if match else None


def missing_tools(which=shutil.which, version=nxpimage_version,
                  has_module=lambda name: importlib.util.find_spec(name) is not None, pin=None,
                  python=sys.version_info[:2]):
    missing = []
    if python < (3, 12):
        missing.append(f"Python 3.12 (found {python[0]}.{python[1]})")
    if not which("nxpimage"):
        missing.append("nxpimage")
    else:
        found = version()
        if found != pin:
            missing.append(f"nxpimage {pin} (found {found})")
    if not which("nxpcrypto"):
        missing.append("nxpcrypto")
    if not has_module("cryptography"):
        missing.append("cryptography (Python package)")
    return missing


def check_tools():
    return missing_tools(pin=spsdk_pin())


def run_command(argv, cwd):
    try:
        result = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                timeout=TIMEOUT, check=False)
    except subprocess.TimeoutExpired:
        return 124, f"timed out after {TIMEOUT} seconds"
    return result.returncode, result.stdout


def make_work_folder():
    """A private temporary folder (mode 700), resolved so that output lines can shorten its path."""
    return Path(tempfile.mkdtemp(prefix="crux-hab-check-")).resolve()


# --- inputs ---------------------------------------------------------------------------------------

def max_size_from_config(path):
    """The bootloader's RAM size in bytes: CONFIG_SRAM_SIZE (KiB) of its Zephyr .config."""
    try:
        text = Path(path).read_text()
    except OSError as error:
        raise InputError(f"config={path} unreadable: {error.strerror}") from error
    match = re.search(r"^CONFIG_SRAM_SIZE=(\d+)$", text, re.M)
    if not match:
        raise InputError(f"config={path} has no CONFIG_SRAM_SIZE")
    return int(match.group(1)) * 1024


def change_payload_byte(image, medium):
    """A copy of a signed image with bit 0 of one payload byte flipped, inside the signed range and
    before the CSF, so that only the image signature can catch it."""
    ivt = IVT[medium]
    csf = struct.unpack_from("<I", image, ivt + IVT_CSF)[0]
    if csf == 0:
        raise ValueError("no CSF pointer in the IVT: the image is not signed")
    csf_offset = csf - struct.unpack_from("<I", image, ivt + IVT_BOOT_DATA)[0]
    offset = PAYLOAD[medium] + 0x10
    if not offset < csf_offset <= len(image):
        raise ValueError(f"offset={offset:#x} is not before the CSF at offset={csf_offset:#x}")
    data = bytearray(image)
    data[offset] ^= 0x01
    return bytes(data)


# --- judging and printing -------------------------------------------------------------------------

def mask(text, work=None):
    """The text with the work folder and the temporary directory, as given and resolved, shown as <tmp>.
    The signing tool's own crux-hab-sign-* folder lies in the temporary directory."""
    roots = {tempfile.gettempdir(), str(Path(tempfile.gettempdir()).resolve())}
    if work is not None:
        roots |= {str(work), str(Path(work).resolve())}
    for root in sorted(roots, key=len, reverse=True):
        text = text.replace(root, "<tmp>")
    return text


def say(stream, text, work=None):
    print(mask(text, work), file=stream, flush=True)


def judge(expect_code, phrase, code, output):
    """True when the exit status and the phrase match. A refusal must not also print a PASS: line."""
    if code != expect_code or phrase not in output:
        return False
    return expect_code == 0 or not any(line.startswith("PASS:") for line in output.splitlines())


class Context:
    def __init__(self, work, call, out):
        self.work, self.call, self.out = work, call, out
        self.python = sys.executable

    def summary(self, output):
        lines = [line.strip() for line in output.splitlines() if line.strip()]
        text = mask(lines[-1] if lines else "(no output)", self.work)
        return text if len(text) <= 200 else text[:197] + "..."

    def say(self, text):
        say(self.out, text, self.work)

    def expect(self, step, argv, expect_code, phrase):
        code, output = self.call([str(a) for a in argv], self.work)
        ok = judge(expect_code, phrase, code, output)
        line = f"{'ok' if ok else 'FAILED'} step={step} expect_exit={expect_code} exit={code}"
        if not ok:
            line += f" expect_text='{phrase}' detail='{self.summary(output)}'"
        self.say(line)
        if not ok:
            raise Unexpected(step)
        return output

    def tool(self, script, *args):
        return [self.python, script, *args]


def srk_hash(ctx, key_set):
    """The SRK hash of a key set as `nxpcrypto rot calculate-hash` gives it: the value a fuse would hold."""
    certificates = sorted((ctx.work / key_set / "crts").glob("SRK*_rsa3072_ca_cert.pem"))
    argv = [shutil.which("nxpcrypto") or "nxpcrypto", "rot", "calculate-hash", "-f", FAMILY]
    for certificate in certificates:
        argv += ["-k", certificate]
    output = ctx.expect(f"srk-hash-{key_set}", argv, 0, "RoT hash:")
    match = re.search(r"RoT hash: '([0-9a-f]{64})'", output)
    if len(certificates) != 4 or not match:
        ctx.say(f"FAILED step=srk-hash-{key_set} certificates={len(certificates)} detail='no 64-digit hash'")
        raise Unexpected(key_set)
    return match.group(1)


def run_steps(ctx, image, medium, max_size):
    for key_set in ("release", "other"):
        ctx.expect(f"keys-{key_set}", ctx.tool(SIGNER, "keys", "-o", ctx.work / key_set, "--key-size", KEY_SIZE),
                   0, "throwaway RSA-3072")
    signed = ctx.work / "signed.bin"
    sign = ["sign", image, "--medium", medium, "--keys", ctx.work / "release", "--key-size", KEY_SIZE, "-o", signed]
    if max_size is not None:
        sign += ["--max-size", max_size]
    ctx.expect("sign", ctx.tool(SIGNER, *sign), 0, "well-formed CSF")
    expected = {key_set: srk_hash(ctx, key_set) for key_set in ("release", "other")}

    def verify(step, path, key_set, expect_code, phrase):
        ctx.expect(step, ctx.tool(VERIFIER, path, "--medium", medium, "--srk-hash", expected[key_set]),
                   expect_code, phrase)

    verify("verify", signed, "release", 0, "PASS:")
    verify("control-wrong-root", signed, "other", 1, WRONG_ROOT)
    changed = ctx.work / "changed.bin"
    changed.write_bytes(change_payload_byte(signed.read_bytes(), medium))
    verify("control-changed-image", changed, "release", 1, CHANGED_IMAGE)


# --- runner ---------------------------------------------------------------------------------------

def parse_args(argv):
    parser = argparse.ArgumentParser(description="HAB-sign a built MCUboot image with throwaway keys, verify it "
                                                 "and check that both negative controls fail.")
    parser.add_argument("image", type=Path, help="the unsigned first-stage image as the build writes it")
    parser.add_argument("--medium", required=True, choices=sorted(IVT), help="the boot medium of the image")
    limit = parser.add_mutually_exclusive_group()
    limit.add_argument("--max-size", type=int, help="largest signed image in bytes, passed to the signing step")
    limit.add_argument("--mcuboot-config", type=Path, help="the bootloader's .config: CONFIG_SRAM_SIZE sets "
                                                           "--max-size")
    return parser.parse_args(argv)


def main(argv=None, tools=check_tools, call=run_command, out=None, err=None, make_work=make_work_folder):
    out, err = out or sys.stdout, err or sys.stderr
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        data = args.image.read_bytes()
        max_size = args.max_size
        if args.mcuboot_config is not None:
            max_size = max_size_from_config(args.mcuboot_config)
    except OSError as error:
        say(err, f"error: image={args.image} unreadable: {error.strerror}")
        return 2
    except InputError as error:
        say(err, f"error: {error}")
        return 2
    missing = tools()
    if missing:
        say(err, f"error: missing tools: {', '.join(missing)}; install them as {DOC} step 1 says and run this "
                 "script with that environment's Python, its bin folder first on PATH")
        return 2
    image = args.image.resolve()
    digest = hashlib.sha256(data).hexdigest()
    work = make_work()
    code = 1
    try:
        code = check_in(work, call, out, err, image, args.medium, max_size)
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if work.exists():
            say(err, "error: the temporary crux-hab-check-* folder was not removed; delete it by hand", work)
            code = 1
        say(out, f"result={'pass' if code == 0 else 'fail'} image={image.name} input_sha256={digest}", work)
    return code


def check_in(work, call, out, err, image, medium, max_size):
    """Run the steps in the work folder; the exit status."""
    if work.resolve().is_relative_to(REPO):
        say(err, "error: the temporary folder is inside the repository; set TMPDIR outside it")
        return 2
    say(out, f"hab signing check: medium={medium} keys=throwaway-rsa3072 board=none rom_acceptance=not-shown")
    try:
        run_steps(Context(work, call, out), image, medium, max_size)
    except Unexpected:
        return 1
    except Exception as error:  # noqa: BLE001 - one line, then the folder is deleted
        say(err, f"error: {type(error).__name__}: {error}", work)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
