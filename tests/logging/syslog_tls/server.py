#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The TLS syslog servers of tests/logging/syslog_tls, on 127.0.0.1.

server.py certificates <directory>  makes the keys and certificates, new for each run, and the header
                                    test_certificates.h with what the client trusts.
server.py serve <directory>         serves until it is ended, and prints one line for each message.
"""
import base64
import datetime
import hashlib
import socket
import ssl
import sys
import threading
import time
from pathlib import Path

NAME = "syslog.example.com"
TLS12, TLS13 = ssl.TLSVersion.TLSv1_2, ssl.TLSVersion.TLSv1_3
# Port: the certificate, the only TLS version, and what the server does after the handshake. main.c uses the
# same ports.
SERVERS = {
    7101: ("server", TLS13, "read"),
    7102: ("server", TLS12, "read"),
    7103: ("expired", TLS13, "read"),
    7104: ("expired", TLS12, "read"),
    7105: ("chain", TLS13, "read"),
    7106: ("chain", TLS12, "read"),
    7107: ("server", ssl.TLSVersion.TLSv1_1, "read"),
    7108: ("server", TLS13, "close when told"),
    7109: ("server", TLS13, "never read"),
    7110: ("server", TLS12, "never read"),
    7111: ("server", None, "never answer"),
    7112: ("rsa", TLS13, "read"),
    7113: ("rsa", TLS12, "read"),
    7114: ("server", TLS13, "send tickets without end"),
    7115: ("server", TLS13, "ask for a client certificate"),
    7116: ("server", TLS12, "ask for a client certificate"),
    7117: ("wildcard", TLS13, "read"),
    7118: ("weak_rsa", TLS13, "read"),
    7119: ("weak_rsa", TLS12, "read"),
    7120: ("weak_chain", TLS13, "read"),
    7121: ("weak_chain", TLS12, "read"),
    7122: ("sha1", TLS13, "read"),
    7123: ("sha1", TLS12, "read"),
    7124: ("sha1_chain", TLS13, "read"),
    7125: ("sha1_chain", TLS12, "read"),
    7126: ("sha1_rsa", TLS13, "read"),
    7127: ("sha1_rsa", TLS12, "read"),
    7128: ("sha1_pss", TLS13, "read"),
    7129: ("sha1_pss", TLS12, "read"),
    7130: ("sha256_pss", TLS13, "read"),
    7131: ("sha256_pss", TLS12, "read"),
    7132: ("sha1_root", TLS13, "read"),
    7133: ("sha1_root", TLS12, "read"),
    7134: ("stolen", TLS13, "read"),
    7135: ("stolen", TLS12, "read"),
    7136: ("pss_key", TLS13, "read"),
    7137: ("pss_key", TLS12, "read"),
    7138: ("sha1_pss_salt", TLS13, "read"),
    7139: ("sha1_pss_salt", TLS12, "read"),
}


def element(tag, *parts):
    """One DER element."""
    body = b"".join(parts)
    size = len(body).to_bytes((len(body).bit_length() + 7) // 8, "big")
    return bytes([tag]) + (bytes([len(body)]) if len(body) < 128 else bytes([128 + len(size)]) + size) + body


def elements(data):
    """The elements inside a DER SEQUENCE."""
    def header_and_length(rest):
        count = rest[1] - 128 if rest[1] >= 128 else 0
        return 2 + count, int.from_bytes(rest[2:2 + count], "big") if count else rest[1]

    found, rest = [], data[header_and_length(data)[0]:]
    while rest:
        end = sum(header_and_length(rest))
        found.append(rest[:end])
        rest = rest[end:]
    return found


# AlgorithmIdentifiers. RSA-PSS without parameters means SHA-1 in a signature (RFC 4055 section 3.1), and any hash
# in a key (section 1.2).
ECDSA_SHA256 = bytes.fromhex("300a06082a8648ce3d040302")
ECDSA_SHA1 = bytes.fromhex("300906072a8648ce3d0401")
RSA_SHA1 = bytes.fromhex("300d06092a864886f70d0101050500")
PSS_SHA1 = bytes.fromhex("300d06092a864886f70d01010a3000")
# These name a salt of 16 bytes and no hash, so again SHA-1. wolfSSL refuses a salt longer than the hash itself.
PSS_SHA1_SALT = bytes.fromhex("301206092a864886f70d01010a3005a203020110")
PSS_KEY = bytes.fromhex("300b06092a864886f70d01010a")


def sign_again(certificate, algorithm, sign, key_type=None):
    """The certificate with another signature, and with another type of key if one is given. The Python package can
    make neither SHA-1 signatures of certificates nor keys for RSA-PSS only."""
    from cryptography import x509

    # Of TBSCertificate (RFC 5280 section 4.1): version, serial number, signature, issuer, validity, subject, key.
    parts = elements(certificate.tbs_certificate_bytes)
    parts[2] = algorithm
    if key_type is not None:
        parts[6] = element(0x30, key_type, elements(parts[6])[1])
    signed = element(0x30, *parts)
    return x509.load_der_x509_certificate(element(0x30, signed, algorithm, element(3, b"\0", sign(signed))))


def write_certificates(directory):
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, padding, rsa
    from cryptography.x509.oid import NameOID

    now = datetime.datetime.now(datetime.timezone.utc)
    pem = serialization.Encoding.PEM

    # An authority is valid for longer than the times that main.c sets, so that only the date of the server's
    # certificate can fail.
    def make(subject, issuer=None, authority=False, first_day=None, last_day=None, rsa_bits=None, pss=False):
        first_day = first_day if first_day is not None else (-60 if authority else -1)
        last_day = last_day if last_day is not None else (90 if authority else 30)
        key = rsa.generate_private_key(65537, rsa_bits) if rsa_bits else ec.generate_private_key(ec.SECP256R1())
        issuer_name, issuer_key = (issuer[0].subject, issuer[1]) if issuer else (None, key)
        own_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, subject)])
        builder = (x509.CertificateBuilder().subject_name(own_name).issuer_name(issuer_name or own_name)
                   .public_key(key.public_key()).serial_number(x509.random_serial_number())
                   .not_valid_before(now + datetime.timedelta(days=first_day))
                   .not_valid_after(now + datetime.timedelta(days=last_day))
                   .add_extension(x509.BasicConstraints(ca=authority, path_length=None), critical=True))
        if not authority:
            builder = builder.add_extension(x509.SubjectAlternativeName([x509.DNSName(subject)]), critical=False)
        scheme = padding.PSS(padding.MGF1(hashes.SHA256()), hashes.SHA256.digest_size) if pss else None
        return builder.sign(issuer_key, hashes.SHA256(), rsa_padding=scheme), key

    def with_sha1(made, issuer_key, pss=None):
        """The certificate, signed with SHA-1."""
        sha1 = hashes.SHA1()
        if isinstance(issuer_key, ec.EllipticCurvePrivateKey):
            return sign_again(made[0], ECDSA_SHA1, lambda data: issuer_key.sign(data, ec.ECDSA(sha1))), made[1]
        scheme = padding.PSS(padding.MGF1(sha1), 16 if pss == PSS_SHA1_SALT else 20) if pss else padding.PKCS1v15()
        return sign_again(made[0], pss or RSA_SHA1, lambda data: issuer_key.sign(data, scheme, sha1)), made[1]

    def for_pss_only(made, issuer_key):
        """The certificate and its RSA key, both marked for RSA-PSS only."""
        certificate = sign_again(made[0], ECDSA_SHA256, lambda data: issuer_key.sign(data, ec.ECDSA(hashes.SHA256())),
                                 PSS_KEY)
        parts = elements(made[1].private_bytes(serialization.Encoding.DER, serialization.PrivateFormat.PKCS8,
                                               serialization.NoEncryption()))
        return certificate, element(0x30, parts[0], PSS_KEY, parts[2])

    def without_its_key(made):
        """The certificate with the private key of somebody else. OpenSSL compares only the public key in the key file
        with the certificate, so the file has the right one of those, and the server signs with the wrong key."""
        numbers = ec.generate_private_key(ec.SECP256R1()).private_numbers()
        public = made[0].public_key().public_bytes(serialization.Encoding.X962,
                                                   serialization.PublicFormat.UncompressedPoint)
        # PrivateKeyInfo (RFC 5208) with ECPrivateKey (RFC 5915), on P-256.
        key = element(0x30, b"\x02\x01\x01", element(4, numbers.private_value.to_bytes(32, "big")),
                      element(0xA1, element(3, b"\0", public)))
        curve = bytes.fromhex("301306072a8648ce3d020106082a8648ce3d030107")
        return made[0], element(0x30, b"\x02\x01\x00", curve, element(4, key))

    root = make("Test authority", authority=True)
    other = make("Other authority", authority=True)
    middle = make("Test middle authority", root, authority=True)
    rsa_root = make("Test RSA authority", authority=True, rsa_bits=4096)
    weak_middle = make("Test weak authority", root, authority=True, rsa_bits=1024)
    sha1_middle = with_sha1(make("Test SHA-1 middle authority", root, authority=True), root[1])
    sha1_root = make("Test SHA-1 authority", authority=True)
    sha1_root = with_sha1(sha1_root, sha1_root[1])
    server = make(NAME, root)
    chains = {
        "server": [server],
        "expired": [make(NAME, root, first_day=-30, last_day=-1)],
        "chain": [make(NAME, middle), middle],
        "rsa": [make(NAME, rsa_root, rsa_bits=2048)],
        "weak_rsa": [make(NAME, root, rsa_bits=2047)],
        "weak_chain": [make(NAME, weak_middle), weak_middle],
        "wildcard": [make("*.example.com", root)],
        "sha1": [with_sha1(make(NAME, root), root[1])],
        "sha1_chain": [make(NAME, sha1_middle), sha1_middle],
        "sha1_rsa": [with_sha1(make(NAME, rsa_root), rsa_root[1])],
        "sha1_pss": [with_sha1(make(NAME, rsa_root), rsa_root[1], PSS_SHA1)],
        "sha1_pss_salt": [with_sha1(make(NAME, rsa_root), rsa_root[1], PSS_SHA1_SALT)],
        "sha256_pss": [make(NAME, rsa_root, pss=True)],
        "sha1_root": [make(NAME, sha1_root), sha1_root],
        "stolen": [without_its_key(server)],
        "pss_key": [for_pss_only(make(NAME, root, rsa_bits=2048), root[1])],
    }
    directory.mkdir(parents=True, exist_ok=True)
    values = {"root_der": root[0], "other_der": other[0], "rsa_root_der": rsa_root[0],
              "weak_middle_der": weak_middle[0], "sha1_root_der": sha1_root[0]}
    lines = ["/* Generated by server.py for this run. */", "#include <crux/syslog.h>",
             f"#define TEST_NOW INT64_C({int(now.timestamp())})"]

    def array(data):
        return "{" + ", ".join(str(byte) for byte in data) + "}"

    for name, chain in chains.items():
        key = chain[0][1]
        if isinstance(key, bytes):
            key = b"-----BEGIN PRIVATE KEY-----\n" + base64.encodebytes(key) + b"-----END PRIVATE KEY-----\n"
        else:
            key = key.private_bytes(pem, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())
        (directory / f"{name}.pem").write_bytes(key + b"".join(part[0].public_bytes(pem) for part in chain))
        digest = hashlib.sha256(chain[0][0].public_bytes(serialization.Encoding.DER)).digest()
        lines.append(f"static const crux_syslog_fingerprint_t {name}_fingerprint = {{{array(digest)}}};")
    for name, certificate in values.items():
        der = certificate.public_bytes(serialization.Encoding.DER)
        lines.append(f"static const uint8_t {name}[] = {array(der)};")
    (directory / "test_certificates.h").write_text("\n".join(lines) + "\n")


def say(port, text):
    print(f"{port} {text}", flush=True)


def read_messages(port, connection, behaviour):
    """RFC 5425: "MSG-LEN SP SYSLOG-MSG", one after the other."""
    say(port, f"connected {connection.version()} name={connection.asked_name}")
    waiting = b""
    while data := connection.recv(4096):
        waiting += data
        while b" " in waiting:
            count, rest = waiting.split(b" ", 1)
            if len(rest) < int(count):
                break
            message = rest[:int(count)].decode("utf-8", "replace")
            say(port, "message " + message)
            waiting = rest[int(count):]
            if behaviour == "close when told" and message.endswith("close now"):
                say(port, "closes")
                connection.unwrap()
                return
    say(port, f"ended with {len(waiting)} bytes left")


def serve_one(port, context, behaviour, raw):
    try:
        if behaviour == "never answer":
            time.sleep(3600)
        with context.wrap_socket(raw, server_side=True) as connection:
            if behaviour == "never read":
                say(port, "connected, and does not read")
                time.sleep(3600)
            read_messages(port, connection, behaviour)
    except (OSError, ValueError) as error:
        say(port, f"failed: {error}")


def serve(directory):
    class Connection(ssl.SSLSocket):
        asked_name = None

    def remember_name(connection, name, _context):
        connection.asked_name = name

    def listen(port, certificate, version, behaviour):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.sslsocket_class = Connection
        context.sni_callback = remember_name
        if version is not None:
            if version < TLS12:
                context.set_ciphers("ALL:@SECLEVEL=0")
            context.minimum_version = context.maximum_version = version
        if certificate == "rsa" and version == TLS12:
            # Only the suite that RFC 9662 section 4 asks for. OpenSSL's name for
            # TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256.
            context.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256")
        if certificate.startswith(("weak", "sha1")):
            context.set_ciphers("DEFAULT:@SECLEVEL=0")
        if behaviour == "send tickets without end":
            context.num_tickets = 5_000_000
        if behaviour == "ask for a client certificate":
            context.verify_mode = ssl.CERT_REQUIRED
        context.load_cert_chain(directory / f"{certificate}.pem")
        listener = socket.create_server(("127.0.0.1", port))
        if behaviour == "never read":
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)

        def accept():
            while True:
                raw, _ = listener.accept()
                threading.Thread(target=serve_one, args=(port, context, behaviour, raw), daemon=True).start()

        threading.Thread(target=accept, daemon=True).start()

    for port, server in SERVERS.items():
        listen(port, *server)
    print("ready", flush=True)
    time.sleep(3600)


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("certificates", "serve"):
        sys.exit(__doc__)
    (write_certificates if sys.argv[1] == "certificates" else serve)(Path(sys.argv[2]))
