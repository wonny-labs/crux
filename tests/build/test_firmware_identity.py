# SPDX-License-Identifier: Apache-2.0
"""The firmware identity crux-firmware-identity-v2 of scripts/record-build-provenance.py.

v2 is v1 with one more step: in the normalised configuration, the west workspace prefix of a quoted value is
written as WEST_TOPDIR. The shared vectors were computed with the code of the public consumer repository
wonny-labs/crux-controller, so the name means the same bytes in both repositories. Recorded v1 values stay v1.
"""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
SPEC = importlib.util.spec_from_file_location("provenance", REPO / "scripts/record-build-provenance.py")
PROVENANCE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PROVENANCE)
VECTORS = json.loads((HERE / "fixtures/firmware-identity-v2/shared-vectors.json").read_text())
C8 = REPO / "docs/evidence/rt1060-management-image-feasibility/image-plan-c8/build"

try:
    import yaml  # noqa: F401  PyYAML: west installs it, and the host CI job installs it
    HAVE_YAML = True
except ImportError:
    HAVE_YAML = False


def mapped(text, topdir):
    return PROVENANCE.workspace_mapped_config(text.encode(), topdir)


class Mapping(unittest.TestCase):
    def test_the_algorithm_is_v2(self):
        self.assertEqual(PROVENANCE.FIRMWARE_IDENTITY_ALGORITHM, "crux-firmware-identity-v2")

    def test_a_quoted_value_under_the_workspace_is_written_as_west_topdir(self):
        self.assertEqual(mapped('CONFIG_A="/ws/modules/x"\n', "/ws"), b'CONFIG_A="WEST_TOPDIR/modules/x"\n')

    def test_a_value_equal_to_the_workspace_maps_to_the_token(self):
        self.assertEqual(mapped('CONFIG_A="/ws"\n', "/ws"), b'CONFIG_A="WEST_TOPDIR"\n')

    def test_a_sibling_that_shares_the_prefix_is_not_mapped(self):
        for text in ('CONFIG_A="/wsx/modules"\n', 'CONFIG_A="/wsx"\n'):
            with self.subTest(text=text):
                self.assertEqual(mapped(text, "/ws"), text.encode())

    def test_trailing_slashes_of_the_workspace_are_ignored(self):
        text = 'CONFIG_A="/ws/m"\nCONFIG_B="/ws"\n'
        self.assertEqual(mapped(text, "/ws//"), mapped(text, "/ws"))

    def test_a_workspace_of_only_slashes_maps_nothing(self):
        text = 'CONFIG_A="/ws/m"\n'
        self.assertEqual(mapped(text, "/"), text.encode())

    def test_an_unquoted_path_or_one_outside_the_workspace_stays(self):
        text = "CONFIG_A=/ws/m\nCONFIG_B=\"/opt/ws/m\"\n"
        self.assertEqual(mapped(text, "/ws"), text.encode())

    def test_an_escaped_quote_inside_a_value_is_also_mapped(self):
        self.assertEqual(mapped('CONFIG_A="see \\"/ws/z\\""\n', "/ws"), b'CONFIG_A="see \\"WEST_TOPDIR/z\\""\n')

    def test_the_mapping_runs_after_the_v1_normalisation(self):
        text = '# comment (/ws/crux)\n\n# CONFIG_X is not set\nCONFIG_A="/ws/m"\n'
        self.assertEqual(mapped(text, "/ws"), b'# CONFIG_X is not set\nCONFIG_A="WEST_TOPDIR/m"\n')

    def test_the_record_names_v2_and_hashes_the_mapped_configuration(self):
        config = b'CONFIG_A="/ws/m"\n'
        record = PROVENANCE.firmware_identity_record("aa", config, "board", "/ws")
        self.assertEqual(record, {"algorithm": "crux-firmware-identity-v2", "target": "board", "image_sha256": "aa",
                                  "configuration_sha256": hashlib.sha256(b'CONFIG_A="WEST_TOPDIR/m"\n').hexdigest()})

    def test_the_build_outputs_give_the_same_record(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "zephyr.bin").write_bytes(b"image")
            (root / ".config").write_bytes(b'CONFIG_A="/ws/m"\n')
            self.assertEqual(PROVENANCE.firmware_identity(root, "board", "/ws"),
                             PROVENANCE.firmware_identity_record(hashlib.sha256(b"image").hexdigest(),
                                                                 b'CONFIG_A="/ws/m"\n', "board", "/ws"))


class SharedVectors(unittest.TestCase):
    """The same .config and workspace give the same identity here and in crux-controller (budgets/collect.py)."""

    def test_every_vector_gives_the_recorded_identity(self):
        self.assertEqual(VECTORS["algorithm"], PROVENANCE.FIRMWARE_IDENTITY_ALGORITHM)
        for vector in VECTORS["vectors"]:
            with self.subTest(vector=vector["name"]):
                config = vector["config"].encode()
                record = PROVENANCE.firmware_identity_record(VECTORS["image_sha256"], config, VECTORS["target"],
                                                             vector["topdir"])
                self.assertEqual(record["configuration_sha256"], vector["configuration_sha256"])
                self.assertEqual(PROVENANCE.firmware_digest(record), vector["firmware_identity"])

    def test_two_workspace_paths_give_one_identity_and_other_paths_another(self):
        identity = {vector["name"]: vector["firmware_identity"] for vector in VECTORS["vectors"]}
        self.assertEqual(identity["workspace"], identity["other-path"])
        self.assertEqual(identity["workspace"], identity["trailing-slash"])
        others = [identity[name] for name in ("sibling-not-mapped", "outside-the-workspace", "root-maps-nothing")]
        self.assertEqual(len({identity["workspace"], *others}), 4)

    def test_v1_gives_two_identities_for_the_two_workspace_paths(self):
        """The case that v1 got wrong: the same build at two paths."""
        first, second = (next(v for v in VECTORS["vectors"] if v["name"] == name) for name in ("workspace", "other-path"))
        self.assertNotEqual(PROVENANCE.normalised_config(first["config"].encode()),
                            PROVENANCE.normalised_config(second["config"].encode()))


class RecordedV1Values(unittest.TestCase):
    """Recorded v1 values stay v1. Before Zephyr v4.5.0 a configuration held no quoted workspace path."""

    def test_the_c8_configuration_hash_is_the_same_under_v2(self):
        recorded = json.loads((C8 / "firmware-identity.json").read_text())
        self.assertEqual(recorded["identity"]["algorithm"], "crux-firmware-identity-v1")
        config = (C8 / "config.txt").read_bytes()
        record = PROVENANCE.firmware_identity_record(recorded["identity"]["image_sha256"], config,
                                                     recorded["identity"]["target"], "/ws")
        self.assertEqual(record["configuration_sha256"], recorded["identity"]["configuration_sha256"])
        self.assertEqual(record["image_sha256"], recorded["identity"]["image_sha256"])
        # The algorithm is inside the hashed record: a v1 and a v2 digest of one build never match.
        self.assertNotEqual(PROVENANCE.firmware_digest(record), recorded["firmware_identity_digest"])
        self.assertEqual(PROVENANCE.firmware_digest(recorded["identity"]), recorded["firmware_identity_digest"])


@unittest.skipUnless(HAVE_YAML, "PyYAML is not installed")
class WorkspaceOfTheBuild(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.build = Path(temporary.name)

    def test_the_workspace_is_west_topdir_of_build_info(self):
        (self.build / "build_info.yml").write_text("cmake:\n  board:\n    name: x\nwest:\n  topdir: /ws/q6a\n")
        self.assertEqual(PROVENANCE.west_topdir(self.build), "/ws/q6a")

    def test_a_build_without_build_info_is_refused(self):
        with self.assertRaisesRegex(ValueError, "build_info.yml"):
            PROVENANCE.west_topdir(self.build)

    def test_a_build_info_without_a_west_topdir_is_refused(self):
        for text in ("cmake: {}\n", "west: {}\n", "west:\n  topdir: ''\n", "west:\n  topdir: 7\n", "- a list\n", ""):
            with self.subTest(text=text):
                (self.build / "build_info.yml").write_text(text)
                with self.assertRaisesRegex(ValueError, "topdir"):
                    PROVENANCE.west_topdir(self.build)

    def test_a_build_info_that_does_not_parse_is_refused(self):
        (self.build / "build_info.yml").write_text("west: [unclosed\n")
        with self.assertRaisesRegex(ValueError, "does not parse"):
            PROVENANCE.west_topdir(self.build)


if __name__ == "__main__":
    unittest.main()
