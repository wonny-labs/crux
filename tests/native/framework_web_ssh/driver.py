#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""HTTPS, the command line over SSH and SFTP against one framework image, from outside.

The image is tests/native/framework_web_ssh: the product template's prj_web_ssh.conf on native_sim. The clients are
OpenSSH's ssh and sftp and Python's HTTPS client, which trusts only the certificate that the image logged. It shows:

- the start runs web management and SSH, and both show the identity that the log names;
- the first account logs in over HTTPS, over SSH with a password and with a key that it added, and over SFTP;
- all three work at the same time, with as many HTTPS connections as the image takes;
- the heaps and the key slots of the template are large enough for that, with the peaks.

It shows nothing about a board: no stack, timing or memory of a target.

    driver.py <zephyr.exe>
"""
import hashlib
import http.client
import importlib.util
import json
import os
import pathlib
import re
import ssl
import subprocess
import sys
import tempfile
import threading
import time

REPOSITORY = pathlib.Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, REPOSITORY / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


framework_ssh = load("framework_run_ssh", "tests/framework/ssh/run_ssh.py")
provider = framework_ssh.provider
check = framework_ssh.check
failures = framework_ssh.failures
HOST = provider.HOST
SSH_PORT = framework_ssh.PORT
WEB_PORT = 8443
USER = framework_ssh.USER
PASSWORD = framework_ssh.PASSWORD
AREA = framework_ssh.AREA
# CONFIG_HTTP_SERVER_MAX_CLIENTS of the template.
WEB_CONNECTIONS = 3
ROUNDS = 12
JOIN_S = 600


class Web:
    """One kept HTTPS connection with its cookies."""

    def __init__(self, context):
        self.connection = http.client.HTTPSConnection(HOST, WEB_PORT, context=context, timeout=60)
        self.cookies = {}

    def call(self, method, path, body=None, headers=()):
        sent = dict(headers)
        if self.cookies:
            sent["Cookie"] = "; ".join(f"{name}={value}" for name, value in self.cookies.items())
        data = None
        if body is not None:
            data = json.dumps(body)
            sent["Content-Type"] = "application/json"
        self.connection.request(method, path, body=data, headers=sent)
        reply = self.connection.getresponse()
        text = reply.read()
        for line in reply.headers.get_all("Set-Cookie") or ():
            name, value = line.split(";", 1)[0].split("=", 1)
            self.cookies[name] = value
        return reply.status, text

    def login(self, user, password):
        status, text = self.call("POST", "/api/v1/session", {"user": user, "password": password},
                                 {"Origin": f"https://{HOST}:{WEB_PORT}"})
        if status != 202:
            return False
        attempt = json.loads(text)["id"]
        deadline = time.monotonic() + 90
        while time.monotonic() < deadline:
            status, text = self.call("GET", f"/api/v1/session/attempt/{attempt}", headers={"X-Crux-Request": "1"})
            if status != 200 or json.loads(text)["state"] != "pending":
                return status == 200 and json.loads(text)["state"] == "success"
            time.sleep(0.1)
        return False

    def close(self):
        self.connection.close()


def pinned(log):
    """A TLS context that trusts only the certificate whose fingerprint the image logged."""
    logged = re.search(r"certificate sha256=(\S+) source=", log)
    pem = ssl.get_server_certificate((HOST, WEB_PORT), timeout=60)
    shown = hashlib.sha256(ssl.PEM_cert_to_DER_cert(pem)).hexdigest()
    if not check(logged and re.sub(r"[^0-9a-f]", "", logged.group(1).lower()) == shown,
                 "the HTTPS server shows the certificate that the image logged"):
        return None
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.load_verify_locations(cadata=pem)
    context.verify_flags |= ssl.VERIFY_X509_PARTIAL_CHAIN
    return context


def sftp(client, batch, name):
    path = client.directory / f"batch-{name}"
    path.write_text("\n".join(batch) + "\n")
    command = ["sftp", "-F", "/dev/null", "-P", str(SSH_PORT), "-b", str(path), "-o", "StrictHostKeyChecking=no",
               "-o", "UserKnownHostsFile=/dev/null", "-o", "ConnectTimeout=20", *client.key_options("ed25519"),
               f"{USER}@{HOST}"]
    return subprocess.run(command, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)


def transfer(client, payload, name):
    """Put a file, get it back, and remove it. An empty text is success."""
    source, copy = client.directory / f"{name}.up", client.directory / f"{name}.down"
    source.write_bytes(payload)
    copy.unlink(missing_ok=True)
    done = sftp(client, [f"put {source} /{AREA}/{name}.bin", f"get /{AREA}/{name}.bin {copy}", f"rm /{AREA}/{name}.bin"],
                name)
    if done.returncode != 0:
        return f"exit {done.returncode}: {done.stderr[-200:]}"
    return "" if copy.exists() and copy.read_bytes() == payload else "the copy differs"


def one_by_one(client, context):
    web = Web(context)
    check(web.login(USER, PASSWORD), "https: the first account logs in")
    status, text = web.call("GET", "/api/v1/status")
    check(status == 200 and isinstance(json.loads(text), dict), f"https: the status answers after the login ({status})")
    status, _ = Web(context).call("GET", "/api/v1/status")
    check(status == 401, f"https: the status is refused without a login ({status})")

    done = client.run("help", client.password_options(), answers=(PASSWORD,), user=USER, timeout=180)
    check(done.returncode == 0 and b"account" in done.stdout, f"ssh: a password login runs help (exit {done.returncode})")
    done = client.run("help", client.password_options(), answers=("not the password",), user=USER, timeout=180)
    check(done.returncode == 255, f"ssh: a wrong password is refused (exit {done.returncode})")
    done = client.run("help", client.key_options("ed25519"), user=USER, timeout=180)
    check(done.returncode == 255, f"ssh: a key that no account holds is refused (exit {done.returncode})")
    key = client.key("ed25519").with_suffix(".pub").read_text().split()[:2]
    done = client.run(f"account key add {USER} {' '.join(key)}", client.password_options(), answers=(PASSWORD,), user=USER,
                      timeout=180)
    check(done.returncode == 0, f"ssh: the account adds a key of its own (exit {done.returncode}: {done.stdout[-200:]})")
    done = client.run("help", client.key_options("ed25519"), user=USER, timeout=180)
    check(done.returncode == 0, f"ssh: the key logs in (exit {done.returncode}: {done.stderr[-200:]})")
    fault = transfer(client, os.urandom(60000), "alone")
    check(not fault, f"sftp: 60,000 bytes come back unchanged ({fault or 'ok'})")
    return web


def at_once(client, context, web):
    """Every HTTPS connection that the image takes, SSH logins and SFTP transfers together. One account holds at most
    three sessions, so there is one web login, one SSH and one SFTP session, and the other connections have no login."""
    outcomes = {"https": [], "ssh": [], "sftp": []}
    busy = threading.Event()
    busy.set()

    def https(connection, wanted):
        # Each new round also makes new TLS connections, so handshakes meet the key exchanges of SSH.
        while busy.is_set():
            try:
                status, _ = connection.call("GET", "/api/v1/status")
            except (OSError, http.client.HTTPException) as error:
                status = repr(error)
            outcomes["https"].append("" if status == wanted else f"{status}, not {wanted}")
            if wanted == 401 and len(outcomes["https"]) % 5 == 0:
                connection.close()

    def ssh():
        for index in range(ROUNDS):
            method = ("curve25519-sha256", "ecdh-sha2-nistp256")[index % 2]
            done = client.run("help", [*client.key_options("ed25519"), "-o", f"KexAlgorithms={method}"], user=USER,
                              timeout=180)
            outcomes["ssh"].append("" if done.returncode == 0 else f"exit {done.returncode}: {done.stderr[-200:]}")

    def files():
        for _ in range(ROUNDS):
            outcomes["sftp"].append(transfer(client, os.urandom(48000), "together"))

    connections = [web] + [Web(context) for _ in range(WEB_CONNECTIONS - 1)]
    browsers = [threading.Thread(target=https, args=(connection, 200 if connection is web else 401), daemon=True)
                for connection in connections]
    others = [threading.Thread(target=ssh, daemon=True), threading.Thread(target=files, daemon=True)]
    for thread in browsers + others:
        thread.start()
    for thread in others:
        thread.join(JOIN_S)
    busy.clear()
    for thread in browsers:
        thread.join(90)
    check(not any(thread.is_alive() for thread in browsers + others), "at once: every client ended")
    for kind, least in (("https", ROUNDS), ("ssh", ROUNDS), ("sftp", ROUNDS)):
        faults = [fault for fault in outcomes[kind] if fault]
        check(len(outcomes[kind]) >= least and not faults,
              f"at once: {len(outcomes[kind]) - len(faults)} of {len(outcomes[kind])} {kind} operations succeeded "
              f"{faults[:3] or ''}")
    for connection in connections:
        connection.close()


def last(lines, name):
    found = [line for line in lines if line.startswith(name + " ")]
    return {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)", found[-1])} if found else {}


def sizes(image):
    time.sleep(3)
    lines = image.snapshot()
    tls, other = last(lines, "MBEDTLS-MEASURE"), last(lines, "SSH-MEASURE")
    print(f"data: {tls} {other}", flush=True)
    if not check(tls and other, "the image reported its peaks"):
        return
    configuration = (pathlib.Path(image.process.args[0]).parent / ".config").read_text()
    arena = int(re.search(r"^CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=(\d+)$", configuration, re.M).group(1))
    check(tls["keys_refused"] == 0 and tls["key_slots_peak"] < tls["key_slots"],
          f"a key slot was free at the peak: {tls['key_slots_peak']} of {tls['key_slots']}")
    check(tls["heap_peak"] * 5 <= tls["heap_size"] * 4,
          f"a fifth of the heap of Mbed TLS was free at the peak: {tls['heap_peak']} of {tls['heap_size']}")
    check(other["heap_peak"] * 5 <= arena * 4,
          f"a fifth of the heap of wolfSSH was free at the peak: {other['heap_peak']} of {arena}")


def run(binary):
    with tempfile.TemporaryDirectory() as directory, provider.Image(binary, ready=False) as image:
        image.wait_for(r"^READY user=", 180)
        log = "\n".join(image.snapshot())
        check(f"https management started on {HOST} port {WEB_PORT}" in log, "the start ran web management")
        printed = re.search(rf"ssh started on port {SSH_PORT} host key (SHA256:[A-Za-z0-9+/]+)", log)
        check(printed is not None and "phase ssh ok" in log, "the start ran SSH")
        check(re.search(r"startup done phases=\d+ failed=0", log) is not None, "no phase of the start failed")
        scan = subprocess.run(["ssh-keyscan", "-p", str(SSH_PORT), "-t", "ecdsa", HOST], capture_output=True, text=True,
                              timeout=60).stdout
        shown = subprocess.run(["ssh-keygen", "-lf", "-"], input=scan, capture_output=True, text=True).stdout
        check(printed is not None and printed.group(1) in shown, "ssh shows the P-256 host key that the image logged")
        context = pinned(log)
        if context is not None:
            client = provider.Client(directory)
            at_once(client, context, one_by_one(client, context))
            sizes(image)
        check(image.process.poll() is None, "the image is still running")
        if failures:
            print("\n".join(image.snapshot()[-60:]), flush=True)


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    run(pathlib.Path(sys.argv[1]).resolve())
    print(f"{len(failures)} failed checks" if failures else "All cases passed.", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
