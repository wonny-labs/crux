"""The TLS test credentials of the native_sim images, which each build generates.

No private key is committed: tests/native/tls_offload_probe/credentials/tls_test_credentials.py makes a
self-signed P-256 certificate and its key in the build folder, and the image loads their DER forms. These
tests run the generator as CMake does, and check that the certificate keeps the declared properties, that
a host client trusting it connects and one trusting only other-ca.crt is refused, and that the drivers
find it from the image path. They need python3 and the openssl command, and no Zephyr.
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
CREDENTIALS = REPO / "tests/native/tls_offload_probe/credentials"
GENERATOR = CREDENTIALS / "tls_test_credentials.py"
OPENSSL = shutil.which("openssl")
# The head of a PKCS #8 P-256 private key with its public key: the form Mbed TLS and wolfSSL load.
PKCS8_P256_HEAD = bytes.fromhex("308187020100301306072a8648ce3d020106082a8648ce3d030107046d306b0201010420")


def load_generator():
    spec = importlib.util.spec_from_file_location("tls_test_credentials", GENERATOR)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def inc_bytes(path):
    """The bytes of a file2hex-style include file: comma-separated 0x.. values."""
    return bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})", path.read_text(encoding="ascii")))


def openssl(*arguments, data=None):
    run = subprocess.run([OPENSSL, *arguments], input=data, capture_output=True, check=True)
    return run.stdout


def generate(build):
    """Runs the generator as the CMake helper does, into build/tls_test_credentials."""
    folder = build / "tls_test_credentials"
    subprocess.run([sys.executable, str(GENERATOR), "--openssl", OPENSSL, str(folder)], check=True,
                   capture_output=True, text=True)
    return folder


class GeneratedCredentials(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if OPENSSL is None:
            raise AssertionError("these tests need the openssl command on PATH")
        cls.tmp = Path(tempfile.mkdtemp())
        cls.folder = generate(cls.tmp / "build")
        cls.certificate = cls.folder / "test-server.crt"
        cls.certificate_der = ssl.PEM_cert_to_DER_cert(cls.certificate.read_text(encoding="ascii"))
        cls.key_der = inc_bytes(cls.folder / "test-server.key.inc")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp)

    def test_the_folder_holds_the_certificate_and_the_two_includes_and_no_key_file(self):
        self.assertEqual({"test-server.crt", "test-server.crt.inc", "test-server.key.inc"},
                         {path.name for path in self.folder.iterdir()})

    def test_the_certificate_include_is_the_certificate(self):
        self.assertEqual(self.certificate_der, inc_bytes(self.folder / "test-server.crt.inc"))

    def test_the_certificate_keeps_the_declared_properties(self):
        text = openssl("x509", "-noout", "-text", "-in", str(self.certificate)).decode()
        subject = openssl("x509", "-noout", "-subject", "-nameopt", "RFC2253", "-in", str(self.certificate))
        issuer = openssl("x509", "-noout", "-issuer", "-nameopt", "RFC2253", "-in", str(self.certificate))
        self.assertEqual(b"CN=localhost,O=Crux test only", subject.partition(b"=")[2].strip())
        self.assertEqual(subject.partition(b"=")[2], issuer.partition(b"=")[2], "self-signed")
        for expected in ("ecdsa-with-SHA256", "prime256v1", "DNS:localhost, IP Address:127.0.0.1", "CA:TRUE",
                         "Digital Signature, Certificate Sign", "X509v3 Subject Key Identifier",
                         "X509v3 Authority Key Identifier"):
            self.assertIn(expected, text)
        self.assertRegex(text, r"X509v3 Basic Constraints: critical")
        self.assertRegex(text, r"X509v3 Key Usage: critical")

    def test_the_key_is_pkcs8_p256_and_belongs_to_the_certificate(self):
        self.assertTrue(self.key_der.startswith(PKCS8_P256_HEAD), self.key_der[:len(PKCS8_P256_HEAD)].hex())
        from_key = openssl("pkey", "-inform", "DER", "-pubout", data=self.key_der)
        from_certificate = openssl("x509", "-noout", "-pubkey", "-in", str(self.certificate))
        self.assertEqual(from_certificate, from_key)

    def test_a_client_trusting_it_connects_and_one_trusting_other_ca_is_refused(self):
        key = self.tmp / "server.key"
        key.write_bytes(openssl("pkey", "-inform", "DER", data=self.key_der))
        server = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        server.load_cert_chain(str(self.certificate), str(key))
        with socket.create_server(("127.0.0.1", 0)) as listener:
            port = listener.getsockname()[1]

            def serve(count):
                for _ in range(count):
                    connection, _ = listener.accept()
                    try:
                        with server.wrap_socket(connection, server_side=True) as tls:
                            tls.sendall(b"ok")
                    except (ssl.SSLError, OSError):
                        pass

            thread = threading.Thread(target=serve, args=(2,), daemon=True)
            thread.start()
            trusting = ssl.create_default_context(cafile=str(self.certificate))
            with socket.create_connection(("127.0.0.1", port), timeout=10) as raw:
                with trusting.wrap_socket(raw, server_hostname="localhost") as tls:
                    self.assertEqual(self.certificate_der, tls.getpeercert(binary_form=True))
                    self.assertEqual(b"ok", tls.recv(2))
            other = ssl.create_default_context(cafile=str(CREDENTIALS / "other-ca.crt"))
            with socket.create_connection(("127.0.0.1", port), timeout=10) as raw:
                with self.assertRaises(ssl.SSLCertVerificationError):
                    other.wrap_socket(raw, server_hostname="localhost")
            thread.join(10)

    def test_each_build_generates_its_own_key(self):
        other = generate(self.tmp / "other-build")
        self.assertNotEqual(self.key_der, inc_bytes(other / "test-server.key.inc"))

    def test_the_drivers_find_the_certificate_from_the_image_path(self):
        generator = load_generator()
        executable = self.tmp / "build" / "zephyr" / "zephyr.exe"
        self.assertEqual(self.certificate, generator.certificate_for(executable))
        with self.assertRaises(SystemExit) as raised:
            generator.certificate_for(self.tmp / "no-build" / "zephyr" / "zephyr.exe")
        self.assertIn("build the image again", str(raised.exception))

    def test_the_ssh_integrated_driver_trusts_the_certificate_of_its_image(self):
        spec = importlib.util.spec_from_file_location(
            "ssh_integrated_driver", REPO / "tests/native/management_ssh/driver.py")
        driver = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(driver)
        commands = []
        real_run = subprocess.run

        def fake_run(command, *arguments, **keywords):
            if command[0] != "curl":
                return real_run(command, *arguments, **keywords)
            commands.append(command)
            return subprocess.CompletedProcess(command, 0, stdout="\n200", stderr="")

        def run_cases(binary, directory, output):
            driver.Curl(directory).run("GET", "/")

        executable = self.tmp / "build" / "zephyr" / "zephyr.exe"
        output = self.tmp / "ssh-driver-output"
        with mock.patch.object(driver, "run_cases", run_cases), \
                mock.patch.object(driver.subprocess, "run", fake_run), \
                mock.patch.object(sys, "argv", ["driver.py", str(executable), "--output", str(output)]):
            self.assertEqual(0, driver.main())
        self.assertEqual(1, len(commands))
        command = commands[0]
        self.assertEqual(str(self.certificate), command[command.index("--cacert") + 1])

    def test_a_missing_openssl_stops_with_one_action(self):
        run = subprocess.run([sys.executable, str(GENERATOR), "--openssl", str(self.tmp / "no-openssl"),
                              str(self.tmp / "unused")], capture_output=True, text=True, check=False)
        self.assertNotEqual(0, run.returncode)
        self.assertIn("openssl", run.stderr)
        self.assertNotIn("Traceback", run.stderr)


class NothingSecretIsCommitted(unittest.TestCase):
    def test_the_credentials_folder_holds_no_private_key(self):
        for path in CREDENTIALS.iterdir():
            self.assertNotEqual(".key", path.suffix, path.name)
            text = path.read_text(encoding="utf-8")
            self.assertIsNone(re.search(r"PRIVATE KEY-----", text), path.name)
        header = (CREDENTIALS / "test_tls_credentials.h").read_text(encoding="utf-8")
        self.assertIsNone(re.search(r"0x[0-9a-fA-F]{2}", header), "the header holds no key or certificate bytes")

    def test_the_header_still_refuses_any_board_but_native_sim_first(self):
        header = (CREDENTIALS / "test_tls_credentials.h").read_text(encoding="utf-8").splitlines()
        self.assertEqual("#ifndef CONFIG_BOARD_NATIVE_SIM", header[8])
        self.assertIn("native_sim only", header[9])
        self.assertTrue(header[9].startswith("#error"))

    def test_the_cmake_helper_and_the_drivers_name_the_same_folder(self):
        generator = load_generator()
        helper = (CREDENTIALS / "test_tls_credentials.cmake").read_text(encoding="utf-8")
        self.assertIn(f"/{generator.FOLDER}", helper)
        device = (REPO / "web/e2e/device.ts").read_text(encoding="utf-8")
        self.assertIn(f"'{generator.FOLDER}'", device)


if __name__ == "__main__":
    unittest.main()
