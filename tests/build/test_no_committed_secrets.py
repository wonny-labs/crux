"""No tracked file holds a private key block or a password in a URL.

Test credentials are generated when they are needed, and tests that prove a secret never reaches output
build their URLs at run time, so secret-detection tools find nothing in the repository. This guard checks
every tracked text file. The private key pattern is the private-key rule of Gitleaks' default
configuration. The URL pattern is a scheme, a user, a colon, a literal password and an @; a password that
is exactly ${VARIABLE} is a reference, not a literal, and any other password, with $, { or } or not, is a
literal.
"""
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[2]
PRIVATE_KEY = re.compile(r"(?i)-----BEGIN[ A-Z0-9_-]{0,100}PRIVATE KEY(?: BLOCK)?-----[\s\S-]{64,}?KEY(?: BLOCK)?-----")
PASSWORD_IN_URL = re.compile(
    r"\b[a-zA-Z][a-zA-Z0-9+.-]*://[^\s/:@\"'`${}]+:(?!\$\{[A-Za-z_][A-Za-z0-9_]*\}@)[^\s/@\"'`]+@")


def tracked_text_files():
    names = subprocess.run(["git", "ls-files", "-z"], cwd=REPO, capture_output=True, check=True).stdout
    for name in filter(None, names.decode().split("\0")):
        path = REPO / name
        if not path.is_file():
            continue
        data = path.read_bytes()
        if b"\0" not in data:
            yield name, data.decode("utf-8", errors="replace")


class NoCommittedSecrets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = list(tracked_text_files())

    def test_the_guard_reads_the_tracked_files(self):
        self.assertIn("AGENTS.md", [name for name, _ in self.files])

    def test_no_tracked_file_holds_a_private_key_block(self):
        found = [name for name, text in self.files if PRIVATE_KEY.search(text)]
        self.assertEqual([], found)

    def test_no_tracked_file_holds_a_password_in_a_url(self):
        found = [f"{name}:{text.count(chr(10), 0, match.start()) + 1}" for name, text in self.files
                 for match in PASSWORD_IN_URL.finditer(text)]
        self.assertEqual([], found)

    def test_the_patterns_find_what_they_name(self):
        marker = "-----BEGIN " + "PRIVATE KEY-----"
        self.assertTrue(PRIVATE_KEY.search(marker + "\n" + "A" * 64 + "\n-----END PRIVATE KEY-----"))
        self.assertTrue(PASSWORD_IN_URL.search("https://" + "user:pass" + "@host/"))
        self.assertFalse(PASSWORD_IN_URL.search("https://" + "x-access-token:${TOKEN}" + "@host/"))
        self.assertFalse(PASSWORD_IN_URL.search("https://" + "user:${TOKEN}" + "@host/"))
        self.assertTrue(PASSWORD_IN_URL.search("https://" + "user:pa$$" + "@host/"))
        self.assertTrue(PASSWORD_IN_URL.search("https://" + "user:p{a}ss" + "@host/"))
        self.assertTrue(PASSWORD_IN_URL.search("https://" + "user:${TOKEN}x" + "@host/"))
        self.assertFalse(PASSWORD_IN_URL.search("ssh://git@host:7999/repo.git"))


if __name__ == "__main__":
    unittest.main()
