"""Check the UBSan instrumentation guard of scripts/test-psa-crypto.sh.

A count of zero UBSan reports inside wolfSSL means something only if the wolfCrypt objects were built
with UBSan. The real function text runs in bash against small objects that the C compiler builds here,
with and without -fsanitize=undefined.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/test-psa-crypto.sh"
BASH = shutil.which("bash")
CC = shutil.which("cc")
NM = shutil.which("nm")

DRIVER = r"""
set -uo pipefail
body=$(awk '/^check_ubsan_instrumented\(\)/,/^}/' "$SCRIPT")
[[ -n "$body" ]] || { printf 'no check_ubsan_instrumented in the script\n' >&2; exit 3; }
eval "$body"
( set -euo pipefail; fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }; check_ubsan_instrumented "$OBJECTS" )
"""

# A signed multiplication, which UBSan checks for overflow.
SOURCE = "int crux_test_multiply(int a, int b) { return a * b; }\n"


@unittest.skipUnless(BASH and CC and NM, "bash, cc and nm are needed")
class UbsanGuardTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        self.objects = self.dir / "obj"
        self.objects.mkdir()
        (self.dir / "multiply.c").write_text(SOURCE)

    def build(self, name, sanitize):
        flags = ["-fsanitize=undefined"] if sanitize else []
        subprocess.run([CC, "-c", *flags, "-o", str(self.objects / name), str(self.dir / "multiply.c")],
                       check=True, capture_output=True)

    def run_guard(self):
        env = {"PATH": "/usr/bin:/bin:" + str(Path(NM).parent), "SCRIPT": str(SCRIPT), "OBJECTS": str(self.objects)}
        return subprocess.run([BASH, "-c", DRIVER], env=env, capture_output=True, text=True, check=False)

    def test_instrumented_objects_pass(self):
        self.build("wolfcrypt_sp_c32.o", True)
        self.build("wolfcrypt_aes.o", True)
        result = self.run_guard()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("UBSan instrumentation ok: wolfcrypt_sp_c32.o wolfcrypt_aes.o", result.stdout)

    def test_an_uninstrumented_object_fails_by_name(self):
        for plain in ("wolfcrypt_sp_c32.o", "wolfcrypt_aes.o"):
            with self.subTest(plain=plain):
                for name in ("wolfcrypt_sp_c32.o", "wolfcrypt_aes.o"):
                    self.build(name, name != plain)
                result = self.run_guard()
                self.assertEqual(1, result.returncode)
                self.assertIn(f"FAIL: {plain} has no UBSan checks", result.stderr)

    def test_a_missing_object_fails(self):
        self.build("wolfcrypt_sp_c32.o", True)
        self.build("wolfcrypt_misc.o", True)
        result = self.run_guard()
        self.assertEqual(1, result.returncode)
        self.assertIn("FAIL: wolfcrypt_aes.o is missing", result.stderr)

    def test_a_file_that_nm_cannot_read_fails(self):
        self.build("wolfcrypt_sp_c32.o", True)
        (self.objects / "wolfcrypt_aes.o").write_text("not an object\n")
        result = self.run_guard()
        self.assertEqual(1, result.returncode)
        self.assertIn("FAIL: nm cannot read", result.stderr)


if __name__ == "__main__":
    unittest.main()
