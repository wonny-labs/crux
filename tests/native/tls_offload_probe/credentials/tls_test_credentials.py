#!/usr/bin/env python3
"""Generate the TLS test certificate and key of a native_sim image, and find the certificate from an image.

    tls_test_credentials.py [--openssl PATH] FOLDER

The CMake helper test_tls_credentials.cmake runs this once per build, with FOLDER the tls_test_credentials
folder of the build. It writes a fresh self-signed P-256 certificate, CN=localhost with SAN DNS:localhost
and IP:127.0.0.1, as test-server.crt (PEM, which the host clients trust), and the DER forms of the
certificate and of its PKCS #8 private key as test-server.crt.inc and test-server.key.inc, which
test_tls_credentials.h includes. The key exists only in the build folder, and no PEM copy of it is kept.

The drivers import certificate_for() to find the certificate of the image they run.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

# The folder in the build, next to the zephyr folder that holds zephyr.exe.
FOLDER = "tls_test_credentials"
CERTIFICATE = "test-server.crt"
# The certificate as the committed one declared it. The basic constraints and key usage make it its own
# trust anchor for the host clients, which load it as their CA file.
CONFIG = """\
[req]
distinguished_name = subject
x509_extensions = extensions
prompt = no
[subject]
O = Crux test only
CN = localhost
[extensions]
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
subjectAltName = DNS:localhost, IP:127.0.0.1
basicConstraints = critical, CA:TRUE
keyUsage = critical, digitalSignature, keyCertSign
"""
DAYS = "36500"


def certificate_for(executable):
    """The test certificate that the build of this native_sim image generated, or a stop with one action."""
    path = Path(executable).absolute().parent.parent / FOLDER / CERTIFICATE
    if not path.is_file():
        raise SystemExit(f"{path} is missing: build the image again, which generates its test certificate. "
                         "See tests/native/tls_offload_probe/credentials/README.md.")
    return path


def include_text(data):
    """The bytes as comma-separated hex, 16 a line, as Zephyr's file2hex.py writes them."""
    return "".join(", ".join(f"0x{byte:02x}" for byte in data[start:start + 16]) + ",\n"
                   for start in range(0, len(data), 16))


def run(openssl, *arguments):
    try:
        return subprocess.run([openssl, *arguments], capture_output=True, check=True).stdout
    except FileNotFoundError:
        raise SystemExit(f"no openssl command at {openssl}: install OpenSSL, or pass its path with --openssl. "
                         "See tests/native/tls_offload_probe/credentials/README.md.") from None
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"openssl {arguments[0]} failed: {error.stderr.decode(errors='replace').strip()}") from None


def generate(folder, openssl="openssl"):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        key = Path(scratch) / "key.pem"
        config = Path(scratch) / "openssl.cnf"
        config.write_text(CONFIG, encoding="ascii")
        run(openssl, "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256",
            "-pkeyopt", "ec_param_enc:named_curve", "-out", str(key))
        certificate = run(openssl, "req", "-new", "-x509", "-config", str(config), "-key", str(key), "-sha256",
                          "-days", DAYS)
        key_der = run(openssl, "pkcs8", "-topk8", "-nocrypt", "-outform", "DER", "-in", str(key))
        pem = Path(scratch) / "certificate.pem"
        pem.write_bytes(certificate)
        certificate_der = run(openssl, "x509", "-outform", "DER", "-in", str(pem))
    (folder / CERTIFICATE).write_bytes(certificate)
    (folder / f"{CERTIFICATE}.inc").write_text(include_text(certificate_der), encoding="ascii")
    (folder / "test-server.key.inc").write_text(include_text(key_der), encoding="ascii")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--openssl", default="openssl", help="the openssl command (default: openssl)")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    generate(args.folder, args.openssl)
    return 0


if __name__ == "__main__":
    sys.exit(main())
