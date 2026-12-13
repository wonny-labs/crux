#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run the no-board secure boot demo: HAB signing and its checks on a synthetic image.

Each step runs the repository's own tools, as docs/boot-hab-signing.md describes them, on a synthetic
unsigned NOR MCUboot image with two throwaway RSA-3072 key sets. Keys and images live in a temporary
folder outside the repository, which is deleted on every exit. Every scenario prints one line: what
was done, what was expected and what happened. The run stops at the first scenario that does not
behave as expected. A refused image is the expected result of the wrong-key, tamper and no-CSF
scenarios; a pass there is a failure.

Run it with the Python of the SPSDK environment of docs/boot-hab-signing.md step 1, with that
environment's bin folder first on PATH. Exit status: 0 every scenario as expected, 1 a scenario not
as expected or an error, 2 a usage error, missing tools or a step that is not available here.

The demo shows structure and signature checks only. It does not show that a boot ROM accepts an
image, and no board runs. Steps that need the Linux Dev Container and the west workspace are listed
as not available; they are placeholders for later steps.
"""
import argparse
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
CHECKER = REPO / "tests/target/check_hab_structure.py"
REQUIREMENTS = REPO / "tests/target/hab-requirements.txt"
DOC = "docs/boot-hab-signing.md"
CONTAINER = "needs the Linux Dev Container and the west workspace"
TIMEOUT = 900

# The NOR layout of the repository's MCUboot build, as tests/build/test_hab_sign_image.py builds it:
# FCB at 0, IVT at 0x1000, vector table and payload from 0x2000, all from 0x60000000.
START, IVT, VECTORS = 0x60000000, 0x1000, 0x2000
DCD = bytes.fromhex("d2001841cc001404") + struct.pack(">IIII", 0x400FC068, 0xFFFFFFFF, 0x400FC06C, 0xFFFFFFFF)


class Unexpected(Exception):
    """A scenario did not behave as expected; its line is already printed."""


class Step:
    def __init__(self, name, summary, body, needs=(), available=True):
        self.name, self.summary, self.body = name, summary, body
        self.needs, self.available = tuple(needs), available


# --- images ---------------------------------------------------------------------------------------

def synthetic_nor_image(payload_size=0x3000):
    """An unsigned NOR MCUboot image: FCB tag, IVT with a DCD, vector table and a counting payload."""
    data = bytearray(VECTORS) + bytes(range(256)) * (payload_size // 256)
    data[0:4] = b"FCFB"
    dcd_offset = IVT + 0x30
    data[dcd_offset:dcd_offset + len(DCD)] = DCD
    struct.pack_into("<4s7I", data, IVT, bytes.fromhex("d1002041"), START + VECTORS, 0, START + dcd_offset,
                     START + IVT + 0x20, START + IVT, 0, 0)
    struct.pack_into("<II", data, VECTORS, START + 0x8000, START + VECTORS + 0x101)
    data += bytes(-len(data) % 0x200)
    struct.pack_into("<III", data, IVT + 0x20, START, len(data), 0)
    return bytes(data)


def _csf_commands(image):
    """File offset of the CSF and of its last command."""
    csf = struct.unpack_from("<I", image, IVT + 24)[0] - START
    end, offset, last = csf + struct.unpack_from(">H", image, csf + 1)[0], csf + 4, None
    while offset < end:
        last = offset
        offset += struct.unpack_from(">H", image, offset + 1)[0]
    return csf, last


def flip(image, where):
    """A copy of a NOR image with bit 0 of one byte flipped: in the payload, the DCD, the last CSF
    command (its engine configuration byte) or the last byte of the image signature record."""
    if where == "payload":
        offset = VECTORS + 0x10
    elif where == "dcd":
        offset = struct.unpack_from("<I", image, IVT + 12)[0] - START + 8
    else:
        csf, last = _csf_commands(image)
        if where == "csf":
            offset = last + 7
        elif where == "signature":
            record = csf + struct.unpack_from(">I", image, last + 8)[0]
            offset = record + struct.unpack_from(">H", image, record + 1)[0] - 1
        else:
            raise ValueError(where)
    data = bytearray(image)
    data[offset] ^= 0x01
    return bytes(data)


def zero_csf(image):
    """A copy of a NOR image with the IVT's csf pointer set to zero."""
    data = bytearray(image)
    struct.pack_into("<I", data, IVT + 24, 0)
    return bytes(data)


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
    """A private temporary folder (mode 700), resolved so that tool output names it the same way."""
    return Path(tempfile.mkdtemp(prefix="crux-demo-")).resolve()


# --- judging and printing -------------------------------------------------------------------------

def judge(expect_code, phrase, code, output):
    """True when the exit status and the phrase match. A refusal must not also print a PASS: line."""
    if code != expect_code or phrase not in output:
        return False
    return expect_code == 0 or not any(line.startswith("PASS:") for line in output.splitlines())


def describe(expect_code, phrase):
    if expect_code == 0:
        return f"exit 0 and '{phrase}'"
    return f"refusal: exit {expect_code} and '{phrase}'"


class Context:
    def __init__(self, work, call, out):
        self.work, self.call, self.out = work, call, out
        self.python = sys.executable
        self.state = {}

    def summary(self, output):
        lines = [line.strip() for line in output.splitlines() if line.strip()]
        text = lines[-1] if lines else "(no output)"
        text = text.replace(str(self.work), "<tmp>")
        return text if len(text) <= 200 else text[:197] + "..."

    def expect(self, name, doing, argv, expect_code, phrase):
        code, output = self.call([str(a) for a in argv], self.work)
        ok = judge(expect_code, phrase, code, output)
        print(f"{'ok' if ok else 'FAILED'} {name}: {doing}; expected {describe(expect_code, phrase)}; "
              f"got exit {code}: {self.summary(output)}", file=self.out, flush=True)
        if not ok:
            raise Unexpected(name)
        return output

    def tool(self, script, *args):
        return [self.python, script, *args]


# --- steps ----------------------------------------------------------------------------------------

def srk_hash(ctx, key_set):
    """The SRK hash of a key set, as `nxpcrypto rot calculate-hash` gives it (computed once)."""
    if key_set not in ctx.state:
        certificates = sorted((ctx.work / key_set / "crts").glob("SRK*_rsa3072_ca_cert.pem"))
        argv = [shutil.which("nxpcrypto") or "nxpcrypto", "rot", "calculate-hash", "-f", "mimxrt1060"]
        for certificate in certificates:
            argv += ["-k", certificate]
        output = ctx.expect(f"srk-hash/{key_set}", f"compute the SRK hash of the {key_set} key set", argv, 0,
                            "RoT hash:")
        match = re.search(r"RoT hash: '([0-9a-f]{64})'", output)
        if not match:
            print(f"FAILED srk-hash/{key_set}: no 64-digit hash in the output", file=ctx.out)
            raise Unexpected(key_set)
        ctx.state[key_set] = match.group(1)
    return ctx.state[key_set]


def verify(ctx, name, doing, image, key_set, expect_code, phrase):
    argv = ctx.tool(VERIFIER, image, "--medium", "nor", "--srk-hash", srk_hash(ctx, key_set))
    ctx.expect(name, doing, argv, expect_code, phrase)


def step_sign(ctx):
    for key_set in ("release", "other"):
        ctx.expect(f"sign/keys-{key_set}", f"create the throwaway RSA-3072 key set '{key_set}'",
                   ctx.tool(SIGNER, "keys", "-o", ctx.work / key_set, "--key-size", "3072"), 0, "throwaway RSA-3072")
    (ctx.work / "unsigned.bin").write_bytes(synthetic_nor_image())
    for key_set in ("release", "other"):
        ctx.expect(f"sign/{key_set}", f"HAB-sign the synthetic NOR image with the '{key_set}' set",
                   ctx.tool(SIGNER, "sign", ctx.work / "unsigned.bin", "--medium", "nor", "--keys", ctx.work / key_set,
                            "--key-size", "3072", "-o", ctx.work / f"signed-{key_set}.bin"),
                   0, "well-formed CSF")


def step_structure(ctx):
    signed = ctx.work / "signed-release.bin"
    ctx.expect("structure/inspect", "read the key and signature sizes in the CSF",
               ctx.tool(SIGNER, "inspect", signed, "--medium", "nor", "--key-size", "3072"),
               0, "Result: sizes match RSA-3072")
    ctx.expect("structure/signed", "check the signed image's HAB structure",
               ctx.tool(CHECKER, "check", signed, "--medium", "nor", "--csf", "present", "--dcd", "present"),
               0, "Result: structure consistent")
    ctx.expect("structure/unsigned", "check the unsigned image's HAB structure",
               ctx.tool(CHECKER, "check", ctx.work / "unsigned.bin", "--medium", "nor", "--csf", "absent"),
               0, "Result: structure consistent")


def step_structure_negative(ctx):
    zeroed = ctx.work / "zeroed.bin"
    zeroed.write_bytes(zero_csf((ctx.work / "signed-release.bin").read_bytes()))
    ctx.expect("structure-negative", "check a signed copy with the CSF pointer zeroed",
               ctx.tool(CHECKER, "check", zeroed, "--medium", "nor", "--csf", "present"),
               1, "Result: structure inconsistent")


def step_verify(ctx):
    verify(ctx, "verify", "verify the signature against the release set's SRK hash",
           ctx.work / "signed-release.bin", "release", 0, "PASS:")


def step_wrong_key(ctx):
    verify(ctx, "wrong-key/expected-hash", "verify the release-signed image against the other set's SRK hash",
           ctx.work / "signed-release.bin", "other", 1, "differs from the expected")
    verify(ctx, "wrong-key/signed-image", "verify the image signed with the other set against the release hash",
           ctx.work / "signed-other.bin", "release", 1, "differs from the expected")


TAMPER = (("payload", "one payload byte", "image signature does not verify"),
          ("dcd", "one DCD byte", "image signature does not verify"),
          ("csf", "one CSF command byte", "CSF signature does not verify"),
          ("signature", "one byte of the CMS image signature", "image signature does not verify"))


def step_tamper(ctx):
    signed = (ctx.work / "signed-release.bin").read_bytes()
    for where, what, phrase in TAMPER:
        path = ctx.work / f"tampered-{where}.bin"
        path.write_bytes(flip(signed, where))
        verify(ctx, f"tamper/{where}", f"flip {what} of the signed image and verify", path, "release", 1, phrase)


def step_no_csf(ctx):
    verify(ctx, "no-csf/unsigned", "verify the unsigned image", ctx.work / "unsigned.bin", "release", 1, "no CSF")
    zeroed = ctx.work / "zeroed-csf.bin"
    zeroed.write_bytes(zero_csf((ctx.work / "signed-release.bin").read_bytes()))
    verify(ctx, "no-csf/zeroed", "verify a signed copy with the CSF pointer zeroed", zeroed, "release", 1, "no CSF")


def placeholder(ctx):
    raise AssertionError("a step that is not available never runs")


STEPS = [
    Step("sign", "create two throwaway key sets and HAB-sign a synthetic NOR image with each", step_sign),
    Step("structure", "inspect the CSF sizes and check the HAB structure of the signed and unsigned images",
         step_structure, needs=("sign",)),
    Step("structure-negative", "the structure check refuses a copy with the CSF pointer zeroed",
         step_structure_negative, needs=("sign",)),
    Step("verify", "the independent signature check passes the signed image", step_verify, needs=("sign",)),
    Step("wrong-key", "the check refuses another set's SRK hash and an image signed with another set",
         step_wrong_key, needs=("sign",)),
    Step("tamper", "the check refuses one flipped byte in the payload, the DCD, the CSF and the signature",
         step_tamper, needs=("sign",)),
    Step("no-csf", "the check refuses an image without a CSF", step_no_csf, needs=("sign",)),
    Step("template-build", "signed template build (tests/framework/template/run.sh board)", placeholder,
         available=False),
    Step("mcuboot-tamper", "MCUboot refuses a changed image (scripts/test-boot-composition.sh)", placeholder,
         available=False),
    Step("update-agent", "update agent native_sim and power-cut tests", placeholder, available=False),
]


# --- runner ---------------------------------------------------------------------------------------

def parse_args(argv, steps=None):
    names = [step.name for step in (steps or STEPS)]
    parser = argparse.ArgumentParser(description="Run the no-board secure boot demo (HAB signing and checks).")
    parser.add_argument("--list", action="store_true", help="list the steps in the order of the talk and exit")
    parser.add_argument("--step", choices=names, help="run one step, after the steps it needs")
    return parser.parse_args(argv)


def plan(steps, selected):
    by_name = {step.name: step for step in steps}
    if selected is None:
        return list(steps)
    order = []

    def add(name):
        for need in by_name[name].needs:
            add(need)
        if by_name[name] not in order:
            order.append(by_name[name])
    add(selected)
    return order


def main(argv=None, steps=None, tools=check_tools, call=run_command, out=None, err=None,
         make_work=make_work_folder):
    steps = steps or STEPS
    out, err = out or sys.stdout, err or sys.stderr
    args = parse_args(sys.argv[1:] if argv is None else argv, steps)
    if args.list:
        for step in steps:
            note = "" if step.available else f" (not available here: {CONTAINER})"
            print(f"{step.name:<19} {step.summary}{note}", file=out)
        return 0
    order = plan(steps, args.step)
    if args.step and not order[-1].available:
        print(f"not run {args.step}: {order[-1].summary}; {CONTAINER}", file=out)
        return 2
    missing = tools()
    if missing:
        print(f"missing tools: {', '.join(missing)}; install them as {DOC} step 1 says and run this script "
              "with that environment's Python, its bin folder first on PATH", file=err)
        return 2
    work = make_work()
    try:
        if work.resolve().is_relative_to(REPO):
            print(f"error: the temporary folder {work} is inside the repository; set TMPDIR outside it", file=err)
            return 1
        print("HAB demo: synthetic image, throwaway keys in a temporary folder, structure and signature checks "
              "only; it does not show that a boot ROM accepts the image, and no board runs.", file=out)
        ctx = Context(work, call, out)
        count = 0
        for step in order:
            if not step.available:
                print(f"not run {step.name}: {step.summary}; {CONTAINER}", file=out)
                continue
            try:
                step.body(ctx)
            except Unexpected:
                print(f"stopped: step {step.name} did not behave as expected", file=out)
                return 1
            except Exception as error:  # noqa: BLE001 - one line for the presenter, then clean up
                print(f"error in step {step.name}: {type(error).__name__}: {error}", file=err)
                return 1
            count += 1
        print(f"done: {count} step(s) behaved as expected; keys and images are deleted", file=out)
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
