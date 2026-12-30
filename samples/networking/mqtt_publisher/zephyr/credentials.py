#!/usr/bin/env python3
"""Make a test CA, and a broker certificate and key that it signs, for the MQTT publisher sample.

    credentials.py [--openssl PATH] [--name DNS-NAME] FOLDER

Writes ca.crt, broker.crt and broker.key (PEM, P-256) to FOLDER. The CA key is not kept.
For tests on an isolated network only: broker.key is not protected.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

DAYS = "3650"
CONFIG = """\
[req]
distinguished_name = subject
prompt = no
[subject]
O = Crux test only
CN = {common_name}
[ca]
subjectKeyIdentifier = hash
basicConstraints = critical, CA:TRUE, pathlen:0
keyUsage = critical, keyCertSign
[broker]
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = DNS:{common_name}
"""


def run(openssl, *arguments):
    done = subprocess.run([openssl, *map(str, arguments)], capture_output=True, text=True)
    if done.returncode:
        raise SystemExit(f"openssl {arguments[0]} failed: {done.stderr.strip()}")


def make_key(openssl, path):
    run(openssl, "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", path)


def generate(folder, names, openssl="openssl"):
    """Writes ca.crt, and STEM.crt and STEM.key for each STEM: DNS name in names, all signed by that CA."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        config, ca_key = Path(scratch) / "openssl.cnf", Path(scratch) / "ca.key"
        request = Path(scratch) / "request.pem"
        config.write_text(CONFIG.format(common_name="Crux MQTT test CA"), encoding="ascii")
        make_key(openssl, ca_key)
        run(openssl, "req", "-new", "-x509", "-config", config, "-extensions", "ca", "-sha256", "-days", DAYS,
            "-key", ca_key, "-out", folder / "ca.crt")
        for serial, (stem, name) in enumerate(names.items(), start=2):
            config.write_text(CONFIG.format(common_name=name), encoding="ascii")
            make_key(openssl, folder / f"{stem}.key")
            run(openssl, "req", "-new", "-config", config, "-key", folder / f"{stem}.key", "-out", request)
            run(openssl, "x509", "-req", "-in", request, "-CA", folder / "ca.crt", "-CAkey", ca_key,
                "-set_serial", serial, "-extfile", config, "-extensions", "broker", "-sha256", "-days", DAYS,
                "-out", folder / f"{stem}.crt")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--openssl", default="openssl")
    parser.add_argument("--name", default="broker.test", help="DNS name in the broker certificate")
    parser.add_argument("folder", type=Path)
    arguments = parser.parse_args()
    generate(arguments.folder, {"broker": arguments.name}, arguments.openssl)


if __name__ == "__main__":
    main()
