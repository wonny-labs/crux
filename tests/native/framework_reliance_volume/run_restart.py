#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Start the services image twice on one eMMC image, in processes of their own.

The first start prepares the volume, makes an account and uploads a file. The second finds both. The
process is killed after its last case, so what the model's cache still holds is lost, as at a power cut.
This is evidence about the model, not about a device.
"""
import argparse
import pathlib
import subprocess
import sys
import tempfile
import threading

LIMIT_S = 300
FIRST = "start on a volume that is new"
SECOND = "start on a volume that an earlier run left"
STORED = "PASS - test_02_an_account_and_an_upload_are_stored"
KEPT = "PASS - test_03_the_account_and_the_upload_survive_a_restart"


def start(exe, image):
    """The output of one start, up to the summary of the test program."""
    process = subprocess.Popen([exe, f"--emmc-image={image}"], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace")
    timer = threading.Timer(LIMIT_S, process.kill)
    timer.start()
    lines = []
    try:
        for line in process.stdout:
            lines.append(line)
            if "PROJECT EXECUTION" in line:
                break
    finally:
        timer.cancel()
        process.kill()
        process.wait()
        process.stdout.close()
    return "".join(lines)


def check(output, expected):
    for text in expected + ("PROJECT EXECUTION SUCCESSFUL",):
        if text not in output:
            sys.exit(f"FAIL: no \"{text}\" in:\n{output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True)
    exe = parser.parse_args().exe
    with tempfile.TemporaryDirectory() as directory:
        image = pathlib.Path(directory) / "medium.bin"
        check(start(exe, image), (FIRST, STORED))
        check(start(exe, image), (SECOND, KEPT))
    print("Framework on Reliance Edge: the account and the upload survive a restart")


if __name__ == "__main__":
    main()
