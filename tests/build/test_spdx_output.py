# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/check-spdx-output.py, which checks the two SBOM outputs of `west spdx`.

The samples are written by hand in the shape that the Zephyr v4.5.0 serializers write
(scripts/pylib/zspdx/serializers/spdx2 and spdx3). The real outputs come from the product
template build in scripts/test-product-template.sh.
"""
import copy
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-spdx-output.py"
DOCUMENTS = ("app", "zephyr", "build", "modules-deps")
CONTEXT = "https://spdx.org/rdf/3.0.1/spdx-context.jsonld"
PACKAGES = {
    "app": ["app-sources"],
    "zephyr": ["zephyr-sources", "crux-sources"],
    "build": ["app", "zephyr_final"],
    "modules-deps": ["zephyr-deps", "crux-deps"],
}


def tag_value(name, packages):
    lines = [
        "SPDXVersion: SPDX-2.3",
        "DataLicense: CC0-1.0",
        "SPDXID: SPDXRef-DOCUMENT",
        f"DocumentName: {name}",
        f"DocumentNamespace: http://spdx.org/spdxdocs/zephyr-0000/{name}",
        "Creator: Tool: Zephyr SPDX builder",
        "Created: 2026-11-28T00:00:00Z",
        "",
    ]
    for package in packages:
        lines += [f"##### Package: {package}", "", f"PackageName: {package}",
                  f"SPDXID: SPDXRef-{package}", ""]
    return "\n".join(lines) + "\n"


def json_ld(name, packages, imports=()):
    namespace = f"http://spdx.org/spdxdocs/zephyr-0000/{name}"
    graph = [
        {"type": "CreationInfo", "@id": f"{namespace}/creationinfo", "specVersion": "3.0.1",
         "created": "2026-11-28T00:00:00Z", "createdBy": [f"{namespace}/agent"]},
        {"type": "Tool", "spdxId": f"{namespace}/tool", "name": "West SPDX Tool",
         "creationInfo": f"{namespace}/creationinfo"},
        {"type": "SpdxDocument", "spdxId": f"{namespace}/documents/{name}", "name": name,
         "creationInfo": f"{namespace}/creationinfo",
         "import": [{"type": "ExternalMap", "externalSpdxId": f"x/{other}",
                     "locationHint": f"./{other}.jsonld"} for other in imports]},
    ]
    for package in packages:
        graph.append({"type": "software_Package", "spdxId": f"{namespace}/{package}",
                      "name": package, "creationInfo": f"{namespace}/creationinfo"})
    return {"@context": CONTEXT, "@graph": graph}


def write_outputs(base, spdx2=None, spdx3=None):
    """Write a valid pair of outputs, with optional per-document replacements."""
    dir2 = Path(base) / "spdx"
    dir3 = Path(base) / "spdx3"
    dir2.mkdir()
    dir3.mkdir()
    for name in DOCUMENTS:
        (dir2 / f"{name}.spdx").write_text((spdx2 or {}).get(name, tag_value(name, PACKAGES[name])))
        imports = ("zephyr",) if name == "build" else ()
        document = (spdx3 or {}).get(name, json_ld(name, PACKAGES[name], imports))
        text = document if isinstance(document, str) else json.dumps(document, indent=2)
        (dir3 / f"{name}.jsonld").write_text(text)
    return dir2, dir3


def run(dir2, dir3):
    return subprocess.run([sys.executable, str(SCRIPT), "--spdx2", str(dir2), "--spdx3", str(dir3)],
                          capture_output=True, text=True, check=False)


class SpdxOutputTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)

    def assertRefused(self, result, words):
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(words, result.stdout + result.stderr)

    def test_a_valid_pair_passes(self):
        result = run(*write_outputs(self.base))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("SPDX 2.3", result.stdout)
        self.assertIn("SPDX 3.0.1", result.stdout)

    def test_the_sdk_document_is_allowed_in_both(self):
        dir2, dir3 = write_outputs(self.base)
        (dir2 / "sdk.spdx").write_text(tag_value("sdk", ["sdk-sources"]))
        (dir3 / "sdk.jsonld").write_text(json.dumps(json_ld("sdk", ["sdk-sources"])))
        self.assertEqual(run(dir2, dir3).returncode, 0)

    def test_a_missing_document_is_refused(self):
        dir2, dir3 = write_outputs(self.base)
        (dir3 / "modules-deps.jsonld").unlink()
        self.assertRefused(run(dir2, dir3), "modules-deps.jsonld")

    def test_a_missing_2_3_document_is_refused(self):
        dir2, dir3 = write_outputs(self.base)
        (dir2 / "app.spdx").unlink()
        self.assertRefused(run(dir2, dir3), "app.spdx")

    def test_documents_of_the_other_version_are_refused(self):
        # The release gates glob *.spdx, so a 3.0 file must not land among the 2.3 files.
        dir2, dir3 = write_outputs(self.base)
        (dir2 / "app.jsonld").write_text(json.dumps(json_ld("app", ["app-sources"])))
        self.assertRefused(run(dir2, dir3), "app.jsonld")
        (dir2 / "app.jsonld").unlink()
        (dir3 / "app.spdx").write_text(tag_value("app", ["app-sources"]))
        self.assertRefused(run(dir2, dir3), "app.spdx")

    def test_an_unknown_document_is_refused(self):
        dir2, dir3 = write_outputs(self.base)
        (dir2 / "extra.spdx").write_text(tag_value("extra", []))
        self.assertRefused(run(dir2, dir3), "extra.spdx")

    def test_a_2_2_document_is_refused(self):
        text = tag_value("app", PACKAGES["app"]).replace("SPDX-2.3", "SPDX-2.2")
        self.assertRefused(run(*write_outputs(self.base, spdx2={"app": text})), "SPDX-2.3")

    def test_a_2_3_document_without_a_namespace_is_refused(self):
        text = tag_value("zephyr", PACKAGES["zephyr"]).replace("DocumentNamespace:", "Namespace:")
        self.assertRefused(run(*write_outputs(self.base, spdx2={"zephyr": text})), "DocumentNamespace")

    def test_a_3_0_document_that_is_not_json_is_refused(self):
        self.assertRefused(run(*write_outputs(self.base, spdx3={"app": "{not json"})), "app.jsonld")

    def test_a_3_0_document_with_another_context_is_refused(self):
        document = json_ld("app", PACKAGES["app"])
        document["@context"] = "https://spdx.org/rdf/3.0.0/spdx-context.jsonld"
        self.assertRefused(run(*write_outputs(self.base, spdx3={"app": document})), "@context")

    def test_a_3_0_document_without_a_graph_is_refused(self):
        document = json_ld("app", PACKAGES["app"])
        del document["@graph"]
        self.assertRefused(run(*write_outputs(self.base, spdx3={"app": document})), "@graph")

    def test_a_3_0_document_with_two_spdx_documents_is_refused(self):
        # SPDX 3.0.1 serialization: a serialization must not contain more than one SpdxDocument.
        document = json_ld("app", PACKAGES["app"])
        document["@graph"].append(copy.deepcopy(document["@graph"][2]))
        self.assertRefused(run(*write_outputs(self.base, spdx3={"app": document})), "SpdxDocument")

    def test_a_3_0_document_with_another_spec_version_is_refused(self):
        document = json_ld("build", PACKAGES["build"])
        document["@graph"][0]["specVersion"] = "3.1.0"
        self.assertRefused(run(*write_outputs(self.base, spdx3={"build": document})), "3.0.1")

    def test_a_3_0_document_without_creation_info_is_refused(self):
        document = json_ld("build", PACKAGES["build"])
        del document["@graph"][0]
        self.assertRefused(run(*write_outputs(self.base, spdx3={"build": document})), "CreationInfo")

    def test_an_import_that_names_a_missing_file_is_refused(self):
        document = json_ld("build", PACKAGES["build"], imports=("sdk",))
        self.assertRefused(run(*write_outputs(self.base, spdx3={"build": document})), "sdk.jsonld")

    def test_packages_that_differ_between_the_versions_are_refused(self):
        # Both outputs come from one build, so the outward 3.0 SBOM lists what the gates checked.
        document = json_ld("zephyr", ["zephyr-sources"])
        self.assertRefused(run(*write_outputs(self.base, spdx3={"zephyr": document})), "crux-sources")
        text = tag_value("app", ["app-sources", "extra-sources"])
        second = self.base / "second"
        second.mkdir()
        self.assertRefused(run(*write_outputs(second, spdx2={"app": text})), "extra-sources")

    def test_a_missing_folder_is_a_usage_error(self):
        dir2, _ = write_outputs(self.base)
        result = run(dir2, self.base / "absent")
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_the_template_build_writes_and_checks_both_outputs(self):
        # The product template build in CI is where the real outputs of Zephyr are checked.
        runner = (REPO / "scripts/test-product-template.sh").read_text()
        self.assertIn('west spdx -d "$build"', runner)
        self.assertIn('--spdx-version 3.0 -s "$build/spdx3"', runner)
        self.assertIn('check-spdx-output.py" --spdx2 "$build/spdx" --spdx3 "$build/spdx3"', runner)
        self.assertNotIn("spdx --init", runner)

    def test_the_tool_is_listed_in_the_test_guide(self):
        # Approved change (one documentation set, 2026-12-02): the per-suite text moved to tests/suites.md.
        guide = (REPO / "tests/suites.md").read_text()
        self.assertIn("| `scripts/check-spdx-output.py` |", guide)

    def test_the_module_reports_every_problem(self):
        spec = importlib.util.spec_from_file_location("check_spdx_output", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        dir2, dir3 = write_outputs(self.base)
        (dir2 / "app.spdx").unlink()
        (dir3 / "zephyr.jsonld").write_text("[]")
        problems = module.check(dir2, dir3)
        self.assertTrue(any("app.spdx" in p for p in problems), problems)
        self.assertTrue(any("zephyr.jsonld" in p for p in problems), problems)


if __name__ == "__main__":
    unittest.main()
