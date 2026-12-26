#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Drive the SSH scenario of the framework (tests/framework/ssh) with the OpenSSH client of the host.

The image starts the framework on the Wolf profile, makes the first account over the serial command
line and prints READY. This driver then checks, on native_sim only:

- the start ran the ssh step after the command line, and the server printed its host key fingerprint;
- ssh-keyscan and ssh-keygen show the same fingerprint;
- an OpenSSH password login of the first account runs "help" over the command line;
- the command "test fault", which this image has on its serial console, does not exist over SSH;
- OpenSSH sftp uploads a file to the area, lists the area and downloads the file unchanged;
- OpenSSH sftp downloads the log file of this start from the read-only area "logs", and cannot write there.

Usage: run_ssh.py BUILD_DIRECTORY (the directory of a west build of this scenario). It uses only the
standard library and the OpenSSH tools, through the client of tests/zephyr/ssh_provider/openssh_test.py.
Exit status 0 means every check passed.

No CI job runs this scenario. It has no testcase.yaml, and the CI job that runs Twister over
tests/framework builds with the Mbed modules only. Run it by hand on Linux.
"""
import importlib.util
import os
import pathlib
import re
import secrets
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
REPOSITORY = HERE.parents[2]
PORT = 2222
USER = "operator"
PASSWORD = "ssh scenario test password"
AREA = "files"
LOG_AREA = "logs"
BOOT_TIMEOUT_S = 120
# The file log writes 30 seconds after the first waiting message (docs/logging-contract.md).
LOG_TIMEOUT_S = 90


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


provider = load("provider_openssh_test", REPOSITORY / "tests/zephyr/ssh_provider/openssh_test.py")
failures = []


def check(condition, message):
    print(f"{'ok:  ' if condition else 'FAIL:'} {message}", flush=True)
    if not condition:
        failures.append(message)
    return bool(condition)


def sftp(client, batch, directory):
    """OpenSSH sftp with a password from the client's askpass script."""
    batch_file = pathlib.Path(directory) / "batch"
    batch_file.write_text("\n".join(batch) + "\n")
    client.answers.write_text(PASSWORD + "\n")
    environment = dict(os.environ, SSH_ASKPASS=str(client.askpass), SSH_ASKPASS_REQUIRE="force",
                       DISPLAY=":0")
    # sftp -b is meant for a login without a password (sftp(1)), and it passes BatchMode=yes to
    # ssh, which then asks for none. ssh keeps the first value of an option, so BatchMode=no comes
    # before -b.
    command = ["sftp", "-F", "/dev/null", "-P", str(PORT), "-o", "BatchMode=no", "-b",
               str(batch_file),
               "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
               "-o", "ConnectTimeout=20", "-o", "PreferredAuthentications=password",
               "-o", "PubkeyAuthentication=no", f"{USER}@127.0.0.1"]
    return subprocess.run(command, capture_output=True, text=True, timeout=240, env=environment,
                          stdin=subprocess.DEVNULL)


def run(binary):
    with tempfile.TemporaryDirectory() as directory, \
            provider.Image(binary, ready=False) as image:
        image.wait_for(r"^READY user=", BOOT_TIMEOUT_S)
        output = "\n".join(image.snapshot())
        check("phase command line ok" in output, "the start ran the command line step")
        check("phase ssh ok" in output, "the start ran the ssh step")
        check(output.find("phase command line ok") < output.find("phase ssh ok"),
              "the ssh step came after the command line step")
        printed = re.search(r"ssh started on port 2222 host key (SHA256:[A-Za-z0-9+/]+)", output)
        check(printed is not None, "the server printed its host key fingerprint")

        scan = subprocess.run(["ssh-keyscan", "-p", str(PORT), "-t", "ed25519", "127.0.0.1"],
                              capture_output=True, text=True, timeout=60).stdout
        shown = subprocess.run(["ssh-keygen", "-lf", "-"], input=scan, capture_output=True,
                               text=True).stdout
        check(printed is not None and printed.group(1) in shown,
              "ssh-keyscan and ssh-keygen show the fingerprint that the image printed")

        client = provider.Client(directory)
        done = client.run("help", client.password_options(), answers=(PASSWORD,), user=USER,
                          timeout=180)
        check(done.returncode == 0 and len(done.stdout) > 0,
              f"ssh password login of the first account runs help (exit {done.returncode})")

        # The image has "test fault" (prj.conf), which would end this process. The CLI gives 127 for a
        # command that the channel does not have (components/cli/src/cli_internal.h), and the SFTP
        # steps below need the image to be running still.
        refused = client.run("test fault", client.password_options(), answers=(PASSWORD,), user=USER,
                             timeout=180)
        check(refused.returncode == 127 and b"test fault" not in done.stdout,
              f"SSH has no fault command (exit {refused.returncode})")

        work = pathlib.Path(directory) / "sftp"
        work.mkdir()
        payload = secrets.token_bytes(30000)
        (work / "up.bin").write_bytes(payload)
        done = sftp(client, [f"put {work}/up.bin /{AREA}/up.bin", f"ls -l /{AREA}",
                             f"get /{AREA}/up.bin {work}/down.bin"], directory)
        same = (work / "down.bin").exists() and (work / "down.bin").read_bytes() == payload
        check(done.returncode == 0 and same,
              f"sftp uploads 30,000 bytes to the area and downloads them unchanged "
              f"(exit {done.returncode}: {done.stderr.strip()[-200:]})")
        # ls -l prints the long name that the server builds for each entry, with the local time of
        # the file (wolfSSH WLOCALTIME, localtime_r).
        # The batch echo lines start with "sftp>"; a long name of a file starts with "-".
        listed = [line for line in done.stdout.splitlines()
                  if line.startswith("-") and line.rstrip().endswith("up.bin")]
        check(done.returncode == 0 and len(listed) == 1,
              f"sftp lists the area with the file's long name ({listed[:1]})")

        logs = pathlib.Path(directory) / "logs"
        logs.mkdir()
        deadline = time.monotonic() + LOG_TIMEOUT_S
        while True:
            done = sftp(client, [f"get /{LOG_AREA}/*.log {logs}/"], directory)
            text = "".join(path.read_text(errors="replace") for path in sorted(logs.iterdir()))
            if (done.returncode == 0 and "start: boot " in text) or time.monotonic() > deadline:
                break
            time.sleep(5)
        check(done.returncode == 0 and "start: boot " in text and "ssh started on port" in text,
              f"sftp downloads the log file of this start (exit {done.returncode}, {len(text)} bytes: "
              f"{done.stderr.strip()[-200:]})")
        # The server answers every refused open with SSH_FX_FAILURE and has no permission status for
        # it (docs/sftp-design.md), so a missing area gives the same text. The listing afterwards
        # shows that the area exists and that the refused file was not created.
        done = sftp(client, [f"put {work}/up.bin /{LOG_AREA}/up.bin"], directory)
        refusal = f'dest open "/{LOG_AREA}/up.bin": Failure'
        check(done.returncode == 1 and refusal in done.stderr,
              f"the server refuses a write to the log area (exit {done.returncode}: "
              f"{done.stderr.strip()[-200:]})")
        done = sftp(client, [f"ls -1 /{LOG_AREA}"], directory)
        names = [line.rsplit("/", 1)[-1].strip() for line in done.stdout.splitlines()
                 if not line.startswith("sftp>")]
        check(done.returncode == 0 and any(name.endswith(".log") for name in names)
              and "up.bin" not in names,
              f"the log area holds its log file and not the refused file (exit {done.returncode}, "
              f"{names})")
        if failures:
            print("\n".join(image.snapshot()[-40:]), flush=True)


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    binary = pathlib.Path(sys.argv[1]).resolve() / "zephyr" / "zephyr.exe"
    if not binary.exists():
        print(f"no image at {binary}", file=sys.stderr)
        return 2
    run(binary)
    print(f"{'PASS' if not failures else 'FAIL'}: {len(failures)} failed checks", flush=True)
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
