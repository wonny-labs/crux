#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The header-phase deadline correction refuses a drifted source and output inside Zephyr.

The good run needs a Zephyr tree with an accepted source, named by ZEPHYR_BASE: the pinned
checkout (v4.5.0), or the patched copy of v4.4.2 of the wolfSSL runs. scripts/test-web.sh runs it
on each.
"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
if not os.environ.get("ZEPHYR_BASE"):
    raise RuntimeError("ZEPHYR_BASE is unset: set it to the pinned Zephyr checkout")
ZEPHYR = Path(os.environ["ZEPHYR_BASE"])
SPEC = importlib.util.spec_from_file_location(
    "prepare_header_deadline", ROOT / "components/web/ports/zephyr/prepare_header_deadline.py")
PREPARE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PREPARE)
V4_5_0 = "db56e2d173caed14e3b5e463b2a3e98bf40944ad6aab1a95f789b9ed04dabb9b"
V4_4_2 = "f0d0ce9123bb2b07fd512c04a8f94d8b0142e80c54894adddd83b61e0e1e5150"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def fake_zephyr(root, source):
    """A Zephyr tree holding only the given http_server_core.c bytes."""
    zephyr = root / "zephyr"
    (zephyr / PREPARE.RELATIVE_SOURCE).parent.mkdir(parents=True)
    (zephyr / PREPARE.RELATIVE_SOURCE).write_bytes(source)
    return zephyr


class Preparation(unittest.TestCase):
    def setUp(self):
        self.pinned = (ZEPHYR / PREPARE.RELATIVE_SOURCE).read_bytes()

    def test_the_tree_holds_an_accepted_source(self):
        self.assertIn(sha256(self.pinned), PREPARE.SOURCES)

    def test_exactly_the_v4_5_0_and_v4_4_2_sources_are_accepted(self):
        self.assertEqual({V4_5_0, V4_4_2}, set(PREPARE.SOURCES))

    def test_each_source_has_its_own_patch_in_patches(self):
        patches = {base: patch for base, (patch, _) in PREPARE.SOURCES.items()}
        self.assertEqual(ROOT / "patches/zephyr/http-header-deadline.patch", patches[V4_5_0])
        self.assertEqual(ROOT / "patches/zephyr/http-header-deadline-v4.4.2.patch", patches[V4_4_2])
        for patch in patches.values():
            self.assertTrue(patch.is_file(), patch)

    def test_each_source_gives_its_own_result(self):
        results = [patched for _, patched in PREPARE.SOURCES.values()]
        self.assertEqual(len(results), len(set(results)))
        self.assertFalse(set(results) & set(PREPARE.SOURCES))

    def test_source_with_one_changed_byte_is_rejected(self):
        changed = bytearray(self.pinned)
        changed[len(changed) // 2] ^= 0x01
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            zephyr = fake_zephyr(root, bytes(changed))
            output = root / "out/http_server_core.c"
            with self.assertRaises(ValueError):
                PREPARE.prepare(zephyr, output)
            self.assertFalse(output.exists())
            self.assertFalse(output.with_suffix(".json").exists())

    def test_output_inside_zephyr_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            zephyr = fake_zephyr(Path(directory), self.pinned)
            output = zephyr / "subsys/net/lib/http/generated/http_server_core.c"
            with self.assertRaises(ValueError):
                PREPARE.prepare(zephyr, output)
            self.assertFalse(output.exists())

    def test_good_run_writes_the_source_and_its_record(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            zephyr = fake_zephyr(root, self.pinned)
            output = root / "out/http_server_core.c"
            metadata = PREPARE.prepare(zephyr, output)
            generated = output.read_bytes()
            self.assertNotEqual(generated, self.pinned)
            self.assertIn(b"header_deadline_check", generated)
            self.assertIn(b"CONFIG_CRUX_WEB_HEADER_DEADLINE_MS", generated)
            # Every accepted socket gets the send timeout.
            self.assertIn(b"ZSOCK_SO_SNDTIMEO", generated)
            self.assertIn(b"CONFIG_CRUX_WEB_SEND_TIMEOUT_MS", generated)
            # A client whose time is up is closed with a reset.
            self.assertIn(b"ZSOCK_SO_LINGER", generated)
            self.assertEqual(json.loads(output.with_suffix(".json").read_text()), metadata)
            patch, patched = PREPARE.SOURCES[sha256(self.pinned)]
            self.assertEqual(metadata["generated_sha256"], patched)
            self.assertEqual(sha256(generated), patched)
            self.assertEqual(metadata["upstream_sha256"], sha256(self.pinned))
            self.assertEqual(metadata["patch_sha256"], sha256(patch.read_bytes()))
            self.assertEqual((zephyr / PREPARE.RELATIVE_SOURCE).read_bytes(), self.pinned)

    def test_the_other_version_s_patch_does_not_fit_this_source(self):
        """Each patch is tied to its own source: the other one does not apply here."""
        this_patch, _ = PREPARE.SOURCES[sha256(self.pinned)]
        other = next(patch for patch, _ in PREPARE.SOURCES.values() if patch != this_patch)
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            copied = work / PREPARE.RELATIVE_SOURCE
            copied.parent.mkdir(parents=True)
            copied.write_bytes(self.pinned)
            result = subprocess.run(["git", "apply", "--no-index", "--check", str(other)], cwd=work,
                                    capture_output=True)
            self.assertNotEqual(0, result.returncode)


if __name__ == "__main__":
    unittest.main()
