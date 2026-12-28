#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build and run the Access image on wolfPSA, and check that the module refuses a Wolf image without locks.

Needs Linux and a west workspace with the crux-secure-management group (wolfssl, wolfpsa). Run it from anywhere:

    python3 tests/native/access_wolfpsa/run_access_wolfpsa.py --workspace <west workspace> --output <folder>

1. Builds the image for native_sim/native/64 with wolf.conf, and checks the resolved configuration.
2. Runs it twice on one simulated disk, as separate processes. The first run starts on a blank disk; the second
   must open what the first stored.
3. Builds the image in each way of REFUSALS that leaves wolfPSA's lock off, makes wolfCrypt single-threaded or hides
   which wolfCrypt it is. Each must stop with the module's message: the Kconfig values when the image is configured,
   and the compiler option, which no Kconfig value of the wolfSSL module shows, when it is compiled.
The disk is a file on the host, so this shows that the store outlives a process. It is no evidence about power
loss, a card or a device, and native_sim gives a computation no time.
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

FIXTURE = Path(__file__).resolve().parent
BOARD = "native_sim/native/64"
PROFILE = "-DEXTRA_CONF_FILE=wolf.conf"
DEVICE_ID = "0x12345678"
# wolfPSA preprocesses the settings file while the image is configured, before the module can refuse it, so it exists.
SETTINGS_FILE = "wolfcrypt_settings.h"
OTHER_WOLFCRYPT = "CONFIG_CRUX_ACCESS on wolfPSA needs the wolfSSL module's own sources and Kconfig settings"
REFUSALS = (
    ("CONFIG_WOLFPSA_THREAD_SAFE=n", "CONFIG_CRUX_ACCESS on wolfPSA needs its lock"),
    ("CONFIG_WOLFSSL_SINGLE_THREADED=y", "CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt"),
    ('CONFIG_WOLFSSL_SETTINGS_FILE="{output}/' + SETTINGS_FILE + '"', OTHER_WOLFCRYPT),
    ("CONFIG_WOLFSSL_LIBRARY=y", OTHER_WOLFCRYPT),
    ('CONFIG_COMPILER_OPT="-DSINGLE_THREADED"', "CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt"),
)
EXPECTED_CONFIG = ("CONFIG_CRUX_ACCESS=y", "CONFIG_WOLFPSA=y", "CONFIG_WOLFPSA_THREAD_SAFE=y",
                   "CONFIG_CRUX_CREDENTIAL=y", "CONFIG_CRUX_SECURITY_EVENT=y")


def build(workspace, build_dir, *overrides):
    command = ["west", "build", "-p", "always", "-b", BOARD, "-d", str(build_dir), str(FIXTURE), "--", PROFILE]
    command += [f"-D{override}" for override in overrides]
    env = dict(os.environ, ZEPHYR_TOOLCHAIN_VARIANT=os.environ.get("ZEPHYR_TOOLCHAIN_VARIANT", "host"))
    return subprocess.run(command, cwd=workspace, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors="replace", check=False)


def run(executable, disk, seed, log):
    result = subprocess.run([str(executable), f"--flash={disk}", f"--device_id={DEVICE_ID}", f"--seed={seed}"],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                            timeout=600, check=False)
    log.write_text(result.stdout, encoding="utf-8")
    return result.returncode, result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    # west runs in the workspace folder, so a relative path must mean the caller's folder before it is passed on.
    args.output = args.output.resolve()
    if sys.platform != "linux":
        print("native_sim needs a Linux host", file=sys.stderr)
        return 2
    args.output.mkdir(parents=True, exist_ok=True)
    failures = []

    image = args.output / "image"
    result = build(args.workspace, image)
    (args.output / "build.log").write_text(result.stdout, encoding="utf-8")
    if result.returncode != 0:
        print("\n".join(result.stdout.splitlines()[-40:]))
        print("FAIL: the image did not build")
        return 1
    config = (image / "zephyr/.config").read_text().splitlines()
    for line in EXPECTED_CONFIG:
        if line not in config:
            failures.append(f"{line} is not in the resolved configuration")
    if "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y" in config or "CONFIG_WOLFSSL_SINGLE_THREADED=y" in config:
        failures.append("the image resolved to the Mbed provider or a single-threaded wolfCrypt")

    disk = args.output / "disk.bin"
    if disk.exists():
        disk.unlink()
    for name, seed, suite, marker in (("first", 21, "first_boot", "ACCESS WOLF first boot complete"),
                                      ("later", 22, "later_boot", "ACCESS WOLF later boot complete")):
        code, output = run(image / "zephyr/zephyr.exe", disk, seed, args.output / f"{name}.log")
        passed = (code == 0 and "PROJECT EXECUTION SUCCESSFUL" in output and
                  f"TESTSUITE {suite} succeeded" in output and marker in output)
        formatted = "ACCESS WOLF formatted the disk" in output
        if passed and formatted != (name == "first"):
            passed = False
            print(f"{name}: the disk was {'not ' if name == 'first' else ''}formatted")
        print(f"{name} run: {'pass' if passed else 'FAIL'}, exit {code}")
        if not passed:
            failures.append(f"{name} run")
            print("\n".join(line for line in output.splitlines()
                            if "Assertion failed" in line or "FAIL" in line or "ACCESS WOLF" in line))

    (args.output / SETTINGS_FILE).write_text("/* A wolfCrypt settings file that leaves every default. */\n",
                                             encoding="utf-8")
    for override, message in REFUSALS:
        override = override.replace("{output}", args.output.as_posix())
        result = build(args.workspace, args.output / "refused", override)
        text = " ".join(result.stdout.split())
        refused = result.returncode != 0 and message in text
        print(f"refusal with {override}: {'pass' if refused else 'FAIL'}")
        if not refused:
            failures.append(f"not refused: {override}")

    if failures:
        print(f"FAIL: {failures}")
        return 1
    print(f"access on wolfPSA: two runs on one disk pass, and all {len(REFUSALS)} refusals hold")
    return 0


if __name__ == "__main__":
    sys.exit(main())
