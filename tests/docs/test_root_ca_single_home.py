# SPDX-License-Identifier: Apache-2.0
"""The organisation root CA step has one home: .devcontainer/certs/README.md.

The home states the file types that .devcontainer/install-org-ca.sh accepts. Every other Markdown page that
sends the reader to .devcontainer/certs/ keeps only the symptom and a link to the home, so that a change of the
accepted files is made in one page. The Dockerfile and the script are not Markdown and may name the file types.
"""

import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOME = ".devcontainer/certs/README.md"
INSTALLER = ".devcontainer/install-org-ca.sh"

# A bare extension such as `.pem` or "a .crt file", not a file name such as ci-org-ca.crt.
FILE_TYPE = re.compile(r"(?<![\w.-])\.(?:crt|pem|cer)\b|\bPEM or DER\b|\bDER\b", re.I)


def accepted_extensions():
    """The extensions in the case pattern that install-org-ca.sh installs, for example ['crt', 'pem', 'cer']."""
    text = (ROOT / INSTALLER).read_text(encoding="utf-8")
    match = re.search(r"^\s*(\*\.\w+(?:\s*\|\s*\*\.\w+)+)\)\s*;;", text, re.M)
    if match is None:
        raise AssertionError(f"{INSTALLER}: no case pattern of accepted extensions found")
    return re.findall(r"\*\.(\w+)", match.group(1))


def units(text):
    """Paragraphs, with each table row as its own unit and fenced code removed."""
    text = re.sub(r"(?ms)^(```|~~~).*?^\1[^\n]*$", "", text)
    for block in re.split(r"\n\s*\n", text):
        lines = [line for line in block.splitlines() if line.strip()]
        if lines and all(line.lstrip().startswith("|") for line in lines):
            yield from lines
        elif lines:
            yield " ".join(line.strip() for line in lines)


def markdown_pages():
    raw = subprocess.check_output(["git", "-C", str(ROOT), "ls-files", "-z", "--", "*.md"])
    for name in sorted(entry.decode() for entry in raw.split(b"\0") if entry):
        if name != HOME and (ROOT / name).is_file():
            yield name


class RootCaSingleHome(unittest.TestCase):
    def test_the_home_names_every_file_type_the_installer_accepts(self):
        text = (ROOT / HOME).read_text(encoding="utf-8")
        steps = text[text.index("## Add the CA"):text.index("## What trusts the CA")]
        extensions = accepted_extensions()
        self.assertEqual(["crt", "pem", "cer"], extensions)
        for extension in extensions:
            self.assertIn(f"`.{extension}`", steps, extension)

    def test_the_home_does_not_ask_for_one_extension_only(self):
        text = (ROOT / HOME).read_text(encoding="utf-8")
        # The drift this guards against: "with the extension `.crt` (for example ...)", one extension only.
        self.assertNotRegex(text, r"with the extension `\.crt`(?!,)")

    def test_the_home_states_the_lowercase_extension_rule_and_the_rename(self):
        # install-org-ca.sh matches the extensions with a case-sensitive shell case, so org-root.CER is skipped.
        text = (ROOT / HOME).read_text(encoding="utf-8")
        steps = text[text.index("## Add the CA"):text.index("## What trusts the CA")]
        flat = " ".join(steps.split())
        self.assertRegex(flat, r"(?i)extension must be lowercase")
        self.assertIn("renamed to `.cer`", flat)
        self.assertNotIn("needs no new name", flat)

    def test_no_other_page_repeats_the_rename_instruction(self):
        repeats = []
        for name in markdown_pages():
            text = (ROOT / name).read_text(encoding="utf-8")
            if re.search(r"org-root\.CER|rename[^.\n]*\.CER|\.CER[^.\n]*rename", text):
                repeats.append(name)
        self.assertEqual([], repeats, f"state the rename only in {HOME}")

    def test_other_pages_link_the_home_instead_of_repeating_the_file_types(self):
        repeats = []
        unlinked = []
        for name in markdown_pages():
            for unit in units((ROOT / name).read_text(encoding="utf-8")):
                if ".devcontainer/certs" not in unit:
                    continue
                if FILE_TYPE.search(unit):
                    repeats.append(f"{name}: {unit[:120]}")
                if "root CA" in unit and "certs/README.md" not in unit:
                    unlinked.append(f"{name}: {unit[:120]}")
        self.assertEqual([], repeats, f"state the accepted CA files only in {HOME}")
        self.assertEqual([], unlinked, f"link {HOME} where a page sends the reader to the folder")


if __name__ == "__main__":
    unittest.main()
