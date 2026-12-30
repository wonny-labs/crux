"""Check the product template and the Core product sample: what they declare, then real west on throwaway repositories.

The template's application, the framework-based starter image, has its own checks in
tests/framework/tooling/test_template.py. The Core example that the template held before ADR-0032 M2
is the sample samples/core_product: its domain and shell are checked here."""
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from test_crux_pins import git

try:
    import yaml  # west depends on it, and the host CI job installs both.
except ImportError:
    yaml = None

REPO = Path(__file__).resolve().parents[2]
TEMPLATE = REPO / "templates/product"
MANIFEST = TEMPLATE / "west.yml"
SAMPLE = REPO / "samples/core_product"
DOMAIN = SAMPLE / "common"
SHELL = SAMPLE / "zephyr"
# The import of Crux in the template manifest, which blocks the wolf projects by name.
CRUX_IMPORT = ("      import:\n        name-blocklist:\n          - wolfssl\n          - wolfssh\n"
               "          - wolfpsa\n")
GUIDE = REPO / "docs/product-composition.md"
# The how-to pages that hold the guide's task sections.
DEPENDENCIES = REPO / "docs/product-dependencies.md"
THIRD_PARTY = REPO / "docs/third-party-code.md"
RELEASE_GUIDE = REPO / "docs/product-release.md"
GUIDES = (GUIDE, DEPENDENCIES, THIRD_PARTY, RELEASE_GUIDE)
RELEASE = TEMPLATE / "RELEASE.md"
WEST = shutil.which("west")
GIT = shutil.which("git")
PUBLIC_BASE = "https://github.com/"
INTERNAL_BASE = "https://git.example/"
OUTSIDE = "outside-allowlist"  # a module in Zephyr's manifest that Crux did not allow


def public_targets():
    """Return the crux:: usage targets a Zephyr application can link."""
    sources = [REPO / "zephyr/CMakeLists.txt", *REPO.glob("components/*/ports/zephyr/CMakeLists.txt")]
    found = set()
    for source in sources:
        found.update(re.findall(r"add_library\((crux::\w+)\s+ALIAS", source.read_text()))
    return found


def public_header_text():
    headers = sorted(REPO.glob("components/*/include/crux/**/*.h"))
    return "\n".join(header.read_text() for header in headers)


def guide_text():
    """Return the guide and its how-to pages as one text."""
    return "\n".join(page.read_text() for page in GUIDES)


def guide_section(heading, page=GUIDE):
    """Return one section of a guide page, from its heading to the next at that level or above."""
    level = len(heading.split(" ")[0])
    kept = None
    fenced = False
    for line in page.read_text().splitlines():
        if line.startswith("```"):
            fenced = not fenced
        hashes = re.match(r"#+ ", line) if not fenced else None
        if kept is None:
            kept = [line] if line == heading else None
        elif hashes and len(hashes.group().strip()) <= level:
            break
        else:
            kept.append(line)
    return "\n".join(kept)


def guide_commands(marker):
    """Return the fenced shell block of the guide that holds a marker, so a test runs what it says."""
    blocks = re.findall(r"```sh\n(.*?)```", guide_text(), re.DOTALL)
    return next(block for block in blocks if marker in block)


def with_examples(text):
    """Uncomment the manifest examples. A comment line holding only # opens one."""
    lines = []
    inside = False
    for line in text.splitlines():
        stripped = line.strip()
        if stripped == "#":
            inside = True
        elif inside and stripped.startswith("# "):
            lines.append(line[:line.index("#")] + stripped[2:])
        else:
            inside = False
            lines.append(line)
    return "\n".join(lines) + "\n"


def core_manifest():
    """The template manifest as a Core-only product writes it: Crux imported whole, no optional group.

    The routes of the guide start from this shape. The template itself switches on the groups of its
    framework-based starter image and blocks the wolf projects (ManifestTest)."""
    text = MANIFEST.read_text()
    assert CRUX_IMPORT in text, "the template no longer imports Crux with the wolf blocklist"
    text = text.replace(CRUX_IMPORT, "      import: true\n")
    return re.sub(r"(?m)^  group-filter: .*\n", "", text)


class TemplateFilesTest(unittest.TestCase):
    def test_every_file_a_team_copies_exists(self):
        for name in ("west.yml", ".gitignore", "README.md", "RELEASE.md"):
            with self.subTest(name=name):
                self.assertTrue((TEMPLATE / name).is_file())

    def test_gitignore_keeps_the_build_directory_out_of_the_source_record(self):
        self.assertRegex((TEMPLATE / ".gitignore").read_text(), r"(?m)^/?build/$")


class CoreSampleFilesTest(unittest.TestCase):
    """The shell of the Core product sample links real Crux capabilities through public names only."""

    def setUp(self):
        self.cmake = (SHELL / "CMakeLists.txt").read_text()
        self.conf = (SHELL / "prj.conf").read_text()
        self.source = (SHELL / "src/main.c").read_text()

    def test_cmake_links_a_real_capability_through_public_targets_only(self):
        used = set(re.findall(r"crux::\w+", self.cmake))
        self.assertTrue(used, "the application must link a real Crux capability")
        self.assertLessEqual(used, public_targets())
        self.assertNotRegex(self.cmake, r"\bcrux_\w+", "implementation targets are not public")
        self.assertNotRegex(self.cmake, r"components/|ports/|target_include_directories")

    def test_each_linked_capability_is_enabled(self):
        for target in re.findall(r"crux::(\w+)", self.cmake):
            with self.subTest(target=target):
                self.assertIn(f"CONFIG_CRUX_{target.upper()}=y", self.conf.splitlines())

    def test_configuration_uses_real_options_and_records_the_sbom_inputs(self):
        self.assertIn("CONFIG_BUILD_OUTPUT_META=y", self.conf.splitlines())
        kconfig = (REPO / "zephyr/Kconfig").read_text()
        for option in re.findall(r"^CONFIG_(CRUX_\w+)=", self.conf, re.MULTILINE):
            with self.subTest(option=option):
                self.assertRegex(kconfig, rf"(?m)^config {option}$")

    def test_source_includes_only_public_crux_headers(self):
        # The shell may name a header of the product's own domain, and no other quoted header.
        for header in re.findall(r'#\s*include\s*"([^"]+)"', self.source):
            with self.subTest(header=header):
                resolved = (SHELL / "src" / header).resolve()
                self.assertTrue(resolved.is_file())
                self.assertTrue(resolved.is_relative_to(DOMAIN.resolve()))
        headers = re.findall(r"#\s*include\s*<(crux/[^>]+)>", self.source)
        self.assertTrue(headers)
        for header in headers:
            with self.subTest(header=header):
                self.assertEqual(1, len(list(REPO.glob(f"components/*/include/{header}"))))

    def test_source_uses_only_publicly_declared_crux_names(self):
        declared = public_header_text()
        names = set(re.findall(r"\b(?:crux|CRUX)_\w+", self.source))
        self.assertTrue(names)
        for name in names:
            with self.subTest(name=name):
                self.assertRegex(declared, rf"\b{name}\b")


class TemplateLocationTest(unittest.TestCase):
    """The template moved from samples/product_template to templates/product on 9 November 2026."""

    def test_the_template_files_are_under_templates_product(self):
        for name in (".gitignore", "README.md", "RELEASE.md", "west.yml",
                     "app/CMakeLists.txt", "app/prj.conf", "app/src/main.c", "app/src/app.c",
                     "check_domain_includes.py"):
            with self.subTest(name=name):
                self.assertTrue((REPO / "templates/product" / name).is_file())

    def test_the_core_example_is_a_sample_and_the_template_has_no_domain(self):
        # ADR-0032 M2: the Core example that runs its own threads moved from the template to samples/.
        for name in ("README.md", "zephyr/CMakeLists.txt", "zephyr/prj.conf", "zephyr/sample.yaml",
                     "zephyr/src/main.c", "common/product_domain.h", "common/product_domain.c",
                     "common/product_port.h"):
            with self.subTest(name=name):
                self.assertTrue((SAMPLE / name).is_file())
        self.assertFalse((TEMPLATE / "domain").exists())

    def test_the_old_location_is_gone_and_leaves_no_stub(self):
        self.assertFalse((REPO / "samples/product_template").exists())

    def test_the_documents_do_not_tell_the_story_of_the_move(self):
        self.assertNotIn("samples/product_template", (TEMPLATE / "README.md").read_text())
        self.assertNotIn("samples/product_template", RELEASE.read_text())

    def test_the_copy_command_names_the_new_location(self):
        text = (TEMPLATE / "README.md").read_text()
        self.assertIn("cp -R crux/templates/product product-workspace/product-x", text)
        self.assertNotIn("cp -R crux/samples/", text)


class TemplateScriptTest(unittest.TestCase):
    def test_the_script_builds_the_template_application_and_runs_these_tests(self):
        script = (REPO / "scripts/test-product-template.sh")
        self.assertTrue(os.access(script, os.X_OK))
        text = script.read_text()
        self.assertIn("west build -p always", text)
        self.assertIn("samples/core_product/zephyr", text)
        self.assertIn("test_product_template.py", text)
        self.assertNotRegex(text, r"\bwest (flash|debug|attach)\b")

    def test_the_script_runs_the_pin_check_on_the_real_manifest_before_the_build(self):
        text = (REPO / "scripts/test-product-template.sh").read_text()
        self.assertIn('(cd "$workspace" && west crux-pins)', text)
        self.assertLess(text.index("west crux-pins"), text.index("west build -p always"))


FROZEN_CRUX_HEADERS = ("crux/thread.h", "crux/sync.h", "crux/queue.h", "crux/serial.h")
ZEPHYR_HEADERS = ("zephyr/kernel.h", "zephyr/sys/printk.h", "zephyr/device.h", "zephyr/net/socket.h")


def load_domain_check():
    spec = importlib.util.spec_from_file_location(
        "check_domain_includes", TEMPLATE / "check_domain_includes.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class TemplateDomainSplitTest(unittest.TestCase):
    """The Core sample has a plain C domain and a shell that calls it through one product-owned port."""

    def setUp(self):
        self.domain = DOMAIN
        self.shell = (SHELL / "src/main.c").read_text()
        self.cmake = (SHELL / "CMakeLists.txt").read_text()

    def test_the_domain_has_one_port_header_and_no_zephyr_or_frozen_include(self):
        self.assertEqual(["product_domain.c", "product_domain.h", "product_port.h"],
                         sorted(path.name for path in self.domain.iterdir()))
        for path in self.domain.iterdir():
            with self.subTest(path=path.name):
                text = path.read_text()
                self.assertNotRegex(text, r"zephyr|\bk_[a-z]+_\w+|CONFIG_", "plain C only")
                self.assertNotRegex(text, r"crux/(thread|sync|queue|serial)\.h")

    def test_the_domain_declares_what_it_needs_in_the_port_and_the_shell_provides_it(self):
        port = (self.domain / "product_port.h").read_text()
        names = re.findall(r"\b(product_port_\w+)\s*\(", port)
        self.assertTrue(names)
        for name in names:
            with self.subTest(name=name):
                self.assertRegex(self.shell, rf"(?m)^\w[\w \*]*\b{name}\(")
                self.assertRegex((self.domain / "product_domain.c").read_text(), rf"\b{name}\(")
        domain_header = (self.domain / "product_domain.h").read_text()
        self.assertNotRegex(domain_header, r"product_port_\w+\(", "the header does not define the port")

    def test_the_build_compiles_the_domain_sources_without_adding_include_paths(self):
        self.assertIn("../common/product_domain.c", self.cmake)
        self.assertNotRegex(self.cmake, r"target_include_directories|zephyr_include_directories")

    def test_the_shell_calls_the_domain_and_takes_no_frozen_header(self):
        self.assertIn("product_domain_step(", self.shell)
        for header in FROZEN_CRUX_HEADERS:
            with self.subTest(header=header):
                self.assertNotIn(f"<{header}>", self.shell)

    @unittest.skipUnless(shutil.which("cc"), "needs a host C compiler")
    def test_the_domain_builds_and_behaves_on_the_host_with_a_fake_port(self):
        fake = r'''
#include <stdio.h>
#include "product_domain.h"
#include "product_port.h"
static const int32_t script[] = {300000, 300000, 340000, 340000, 340000, 340000, 340000, 340000};
static unsigned next;
int product_port_read_temperature(int32_t *millikelvin)
{
    if (next >= sizeof script / sizeof script[0]) {
        return -1;
    }
    *millikelvin = script[next++];
    return 0;
}
int main(void)
{
    struct product_domain d;
    product_domain_init(&d, 320000);
    for (int i = 0; i < 8; i++) {
        int rc = product_domain_step(&d);
        printf("%d %d %d\n", rc, (int)product_domain_filtered(&d), product_domain_alarm(&d) ? 1 : 0);
    }
    product_domain_set_limit(&d, 500000);
    next = 0;
    product_domain_step(&d);
    printf("limit %d\n", product_domain_alarm(&d) ? 1 : 0);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "fake.c"
            source.write_text(fake)
            binary = Path(tmp) / "fake"
            subprocess.run(["cc", "-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-I", str(self.domain),
                            str(source), str(self.domain / "product_domain.c"), "-o", str(binary)],
                           check=True)
            lines = subprocess.run([str(binary)], check=True, capture_output=True,
                                   text=True).stdout.splitlines()
        steps = [line.split() for line in lines[:8]]
        self.assertEqual(["0", "300000", "0"], steps[0])
        self.assertEqual("0", steps[1][0])
        self.assertEqual("0", steps[2][2], "one hot sample is filtered below the limit")
        self.assertEqual("1", steps[-1][2], "a sustained hot input raises the alarm")
        self.assertEqual("limit 0", lines[8], "a new limit applies to the state at once")


class DomainIncludeCheckTest(unittest.TestCase):
    """The check rejects the three frozen Crux headers, the removed queue header and every Zephyr header in the domain."""

    @classmethod
    def setUpClass(cls):
        cls.check = load_domain_check()

    def domain_copy(self, tmp):
        root = Path(tmp) / "domain"
        shutil.copytree(DOMAIN, root)
        return root

    def run_cli(self, *args):
        return subprocess.run([sys.executable, str(TEMPLATE / "check_domain_includes.py"), *args],
                              capture_output=True, text=True)

    def violations_of(self, text, name="product_domain.c", prepend=True):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.domain_copy(tmp)
            path = root / name
            original = path.read_text(encoding="utf-8")
            path.write_text(text + original if prepend else original + text, encoding="utf-8")
            return self.check.check(root)

    def test_the_sample_domain_as_shipped_passes(self):
        self.assertEqual([], self.check.check(DOMAIN))

    def test_the_command_passes_on_the_sample_domain_as_shipped(self):
        result = self.run_cli(str(DOMAIN))
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("passed", result.stdout)

    def test_each_frozen_crux_header_fails(self):
        for header in FROZEN_CRUX_HEADERS:
            with self.subTest(header=header):
                found = self.violations_of(f"#include <{header}>\n")
                self.assertEqual([header], [v.include for v in found])
                self.assertIn("frozen", found[0].reason)

    def test_each_zephyr_header_fails(self):
        for header in ZEPHYR_HEADERS:
            with self.subTest(header=header):
                found = self.violations_of(f"#include <{header}>\n")
                self.assertEqual([header], [v.include for v in found])
                self.assertIn("Zephyr", found[0].reason)

    def test_the_quoted_form_fails_too(self):
        for header in (FROZEN_CRUX_HEADERS[0], ZEPHYR_HEADERS[0]):
            with self.subTest(header=header):
                found = self.violations_of(f'#include "{header}"\n')
                self.assertEqual([header], [v.include for v in found])

    def test_a_header_file_and_a_file_of_any_suffix_are_checked(self):
        found = self.violations_of("#include <crux/queue.h>\n", "product_domain.h")
        self.assertEqual(["product_domain.h"], [Path(v.path).name for v in found])
        with tempfile.TemporaryDirectory() as tmp:
            root = self.domain_copy(tmp)
            (root / "helper.inc").write_text("#include <zephyr/kernel.h>\n")
            self.assertEqual(["helper.inc"], [Path(v.path).name for v in self.check.check(root)])

    def test_directive_spellings_that_a_compiler_accepts_fail(self):
        spellings = (
            "  #  include <crux/thread.h>\n",
            "%:include <crux/thread.h>\n",
            "??=include <crux/thread.h>\n",
            "#include_next <crux/thread.h>\n",
            "#import <crux/thread.h>\n",
            "#include <crux/\\\nthread.h>\n",
            "#include <crux/thread.h> // trailing comment\n",
            "/* note */ #include <crux/thread.h>\n",
            "#include <crux/thread.h>\r\n",
            "\ufeff#include <crux/thread.h>\n",  # a byte order mark at offset 0
        )
        for text in spellings:
            with self.subTest(text=text):
                found = self.violations_of(text)
                self.assertEqual(["crux/thread.h"], [v.include for v in found])

    def test_a_header_named_only_in_a_comment_or_string_passes(self):
        text = '/* never #include <crux/thread.h> or <zephyr/kernel.h> here */\n// <crux/sync.h>\n'
        self.assertEqual([], self.violations_of(text))
        self.assertEqual([], self.violations_of('static const char *note = "#include <crux/queue.h>";\n'))

    def test_the_other_public_crux_headers_and_iso_c_stay_allowed(self):
        text = "#include <crux/time.h>\n#include <crux/status.h>\n#include <stdint.h>\n#include <stdbool.h>\n"
        self.assertEqual([], self.violations_of(text))

    def test_a_crux_composition_interface_fails(self):
        for header in ("crux/file_zephyr.h", "crux/queue_linux.h", "crux/anything_zephyr.h",
                       "crux/file_reliance_edge_zephyr.h"):
            with self.subTest(header=header):
                found = self.violations_of(f"#include <{header}>\n")
                self.assertEqual([header], [v.include for v in found])
                self.assertIn("composition", found[0].reason)

    def test_a_header_name_cannot_hide_behind_dot_components(self):
        for header in ("crux/./thread.h", "./zephyr/kernel.h", "crux/../crux/thread.h",
                       "crux/../zephyr/kernel.h", "zephyr//kernel.h", "crux/./file_zephyr.h"):
            for form in ("<{}>", '"{}"'):
                text = "#include " + form.format(header) + "\n"
                with self.subTest(text=text):
                    self.assertTrue(self.violations_of(text), text)

    def test_a_macro_operand_or_a_missing_header_fails(self):
        for text in ("#define H <crux/thread.h>\n#include H\n", '#include "missing.h"\n'):
            with self.subTest(text=text):
                self.assertTrue(self.violations_of(text), text)

    def test_a_quoted_include_of_a_real_file_outside_the_domain_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.domain_copy(tmp)
            (Path(tmp) / "outside.h").write_text("#define OUTSIDE 1\n")
            (root / "product_domain.h").write_text(
                (root / "product_domain.h").read_text() + '#include "../outside.h"\n')
            found = self.check.check(root)
        self.assertEqual(["../outside.h"], [v.include for v in found])
        self.assertIn("inside the domain", found[0].reason)

    def test_a_quoted_include_of_another_domain_file_passes(self):
        self.assertEqual([], self.violations_of('#include "product_port.h"\n'))

    def test_the_command_names_the_file_line_and_header_and_exits_nonzero(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.domain_copy(tmp)
            path = root / "product_domain.c"
            path.write_text(path.read_text() + "#include <zephyr/kernel.h>\n")
            line = len(path.read_text().splitlines())
            result = self.run_cli(str(root))
        self.assertEqual(1, result.returncode)
        self.assertIn(f"product_domain.c:{line}: zephyr/kernel.h", result.stdout)

    def test_an_empty_domain_directory_is_an_error_not_a_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "domain"
            root.mkdir()
            result = self.run_cli(str(root))
            with self.assertRaises(ValueError):
                self.check.check(root)
            (root / "empty-subdirectory").mkdir()
            self.assertEqual(2, self.run_cli(str(root)).returncode)
        self.assertEqual(2, result.returncode)
        self.assertNotIn("passed", result.stdout)

    def test_a_missing_domain_directory_is_an_error_not_a_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = self.run_cli(str(Path(tmp) / "nowhere"))
        self.assertEqual(2, result.returncode)
        self.assertNotIn("passed", result.stdout)


class ProductIncludeCheckTest(unittest.TestCase):
    """--product ROOT runs the check over a whole product repository (domain and adapters)."""

    @classmethod
    def setUpClass(cls):
        cls.check = load_domain_check()

    def product_copy(self, tmp):
        """A copy of the template with the Core sample's domain as its domain/."""
        root = Path(tmp) / "product-x"
        shutil.copytree(TEMPLATE, root, ignore=shutil.ignore_patterns("build", ".git"))
        shutil.copytree(DOMAIN, root / "domain")
        return root

    def run_cli(self, *args):
        return subprocess.run([sys.executable, str(TEMPLATE / "check_domain_includes.py"), *args],
                              capture_output=True, text=True)

    def product(self, root, *extra):
        return self.run_cli("--product", str(root), *extra)

    def write(self, root, relative, text):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def test_the_template_as_shipped_passes(self):
        result = self.run_cli("--product", str(TEMPLATE))
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("product include check passed", result.stdout)

    def test_each_frozen_header_fails_in_an_adapter_file_of_any_source_suffix(self):
        for header in FROZEN_CRUX_HEADERS:
            for relative in ("app/src/adapter.c", "app/src/deep/er/adapter.h", "adapters/net.cpp",
                             "adapters/net.hpp", "adapters/net.cc", "adapters/start.S", "app/src/x.inc"):
                with self.subTest(header=header, relative=relative), tempfile.TemporaryDirectory() as tmp:
                    root = self.product_copy(tmp)
                    self.write(root, relative, f"#include <{header}>\n")
                    result = self.product(root)
                    self.assertEqual(1, result.returncode, result.stdout + result.stderr)
                    self.assertIn(f"{relative}:1: {header}: frozen Crux header", result.stdout)

    def test_the_quoted_form_and_every_directive_spelling_fail_in_an_adapter(self):
        spellings = (
            '#include "crux/thread.h"\n',
            "  #  include <crux/thread.h>\n",
            "%:include <crux/thread.h>\n",
            "??=include <crux/thread.h>\n",
            "#include_next <crux/thread.h>\n",
            "#import <crux/thread.h>\n",
            "#include <crux/\\\nthread.h>\n",
            "#include <crux/./thread.h>\n",
            "#include <crux//thread.h>\n",
            "#include <crux/../crux/thread.h>\n",
            "#include <crux/thread.h>\r\n",
            "﻿#include <crux/thread.h>\n",
            "/* note */ #include <crux/thread.h>\n",
        )
        for text in spellings:
            with self.subTest(text=text), tempfile.TemporaryDirectory() as tmp:
                root = self.product_copy(tmp)
                self.write(root, "app/src/adapter.c", text)
                found = self.check.check_product(root)
                self.assertEqual(["app/src/adapter.c"], [v.path for v in found])
                self.assertIn("frozen", found[0].reason)

    def test_an_adapter_may_include_zephyr_composition_and_unfrozen_crux_headers(self):
        text = ("#include <zephyr/kernel.h>\n#include <zephyr.h>\n#include <zephyr/net/socket.h>\n"
                "#include <crux/file_zephyr.h>\n#include <crux/queue_linux.h>\n#include <crux/time.h>\n"
                "#include <crux/status.h>\n#include <stdint.h>\n#include \"../domain/product_domain.h\"\n"
                "#include \"local_helper.h\"\n#include <./anything.h>\n")
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "app/src/adapter.c", text)
            self.assertEqual([], self.check.check_product(root))

    def test_the_domain_keeps_its_stricter_rules_in_product_mode(self):
        cases = {
            "zephyr/kernel.h": "Zephyr",
            "crux/file_zephyr.h": "composition",
            "crux/sync.h": "frozen",
        }
        for header, word in cases.items():
            with self.subTest(header=header), tempfile.TemporaryDirectory() as tmp:
                root = self.product_copy(tmp)
                path = root / "domain/product_domain.c"
                path.write_text(f"#include <{header}>\n" + path.read_text())
                found = self.check.check_product(root)
                self.assertEqual([("domain/product_domain.c", header)], [(v.path, v.include) for v in found])
                self.assertIn(word, found[0].reason)

    def test_the_domain_still_rejects_a_macro_operand_and_a_quoted_file_outside_it(self):
        for text in ("#define H <stdint.h>\n#include H\n", '#include "../app/src/main.c"\n'):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as tmp:
                root = self.product_copy(tmp)
                path = root / "domain/product_domain.c"
                path.write_text(text + path.read_text())
                self.assertEqual(["domain/product_domain.c"], [v.path for v in self.check.check_product(root)])

    def test_a_comment_across_lines_cannot_hide_a_frozen_include_in_an_adapter(self):
        for text in ("#include /*\n*/ <crux/thread.h>\n", "#include\\\n"):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as tmp:
                root = self.product_copy(tmp)
                self.write(root, "app/src/adapter.c", text)
                found = self.check.check_product(root)
                self.assertEqual(["app/src/adapter.c"], [v.path for v in found])

    def test_an_adapter_macro_operand_is_not_a_violation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "app/src/adapter.c", "#define H <stdint.h>\n#include H\n")
            self.assertEqual([], self.check.check_product(root))

    def test_a_header_named_only_in_a_comment_or_string_passes_in_an_adapter(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "app/src/adapter.c",
                       '/* no #include <crux/thread.h> */\n// <crux/sync.h>\nstatic const char *n = "#include <crux/queue.h>";\n')
            self.assertEqual([], self.check.check_product(root))

    def test_build_output_git_and_non_source_files_are_not_scanned(self):
        text = "#include <crux/thread.h>\n"
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            for relative in ("build/app/generated.c", ".git/hooks/x.c", ".west/y.c",
                             "README.md", "west.yml", "notes.txt", "app/src/data.bin"):
                self.write(root, relative, text)
            self.assertEqual([], self.check.check_product(root))

    def test_a_symlinked_directory_is_not_followed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            outside = Path(tmp) / "outside"
            self.write(outside.parent, "outside/x.c", "#include <crux/thread.h>\n")
            try:
                (root / "linked").symlink_to(outside, target_is_directory=True)
            except OSError:
                self.skipTest("symlinks are not available")
            self.assertEqual([], self.check.check_product(root))

    def test_exclude_skips_a_legacy_path_and_nothing_else(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "legacy/old.c", "#include <crux/thread.h>\n")
            self.write(root, "legacy-other/old.c", "#include <crux/thread.h>\n")
            self.assertEqual(1, self.product(root).returncode)
            found = self.check.check_product(root, excludes=("legacy",))
            self.assertEqual(["legacy-other/old.c"], [v.path for v in found])
            result = self.product(root, "--exclude", "legacy", "--exclude", "legacy-other")
            self.assertEqual(0, result.returncode, result.stdout + result.stderr)
            self.assertIn("excluded", result.stdout)

    def test_exclude_may_name_one_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "app/src/old.c", "#include <crux/thread.h>\n")
            self.assertEqual([], self.check.check_product(root, excludes=("app/src/old.c",)))

    def test_exclude_cannot_name_a_missing_path_or_leave_the_root_or_cover_the_domain(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            for bad in ("nowhere", "../x", "/etc", ".", "", "domain", "domain/product_domain.c"):
                with self.subTest(bad=bad):
                    self.assertEqual(2, self.product(root, "--exclude", bad).returncode)

    def test_the_domain_option_picks_other_directories_and_a_missing_one_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "core/logic.c", "#include <zephyr/kernel.h>\n")
            self.assertEqual([], self.check.check_product(root))
            found = self.check.check_product(root, domain_dirs=("domain", "core"))
            self.assertEqual(["core/logic.c"], [v.path for v in found])
            self.assertEqual(1, self.product(root, "--domain", "domain", "--domain", "core").returncode)
            self.assertEqual(2, self.product(root, "--domain", "nowhere").returncode)
            self.assertEqual(2, self.product(root, "--domain", "../x").returncode)

    def test_a_product_without_a_domain_directory_is_checked_for_frozen_headers_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "product-y"
            self.write(root, "app/src/main.c", "#include <zephyr/kernel.h>\n")
            self.assertEqual(0, self.product(root).returncode)
            self.write(root, "app/src/more.c", "#include <crux/serial.h>\n")
            self.assertEqual(1, self.product(root).returncode)

    def test_a_domain_that_is_the_product_root_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.assertEqual(2, self.product(root, "--domain", ".").returncode)

    def test_the_command_names_file_line_and_header_and_counts(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = self.product_copy(tmp)
            self.write(root, "app/src/adapter.c", "int x;\n#include <crux/queue.h>\n#include <crux/serial.h>\n")
            result = self.product(root)
        self.assertEqual(1, result.returncode)
        self.assertIn("app/src/adapter.c:2: crux/queue.h: frozen Crux header", result.stdout)
        self.assertIn("app/src/adapter.c:3: crux/serial.h: frozen Crux header", result.stdout)
        self.assertIn("2 product include violation(s)", result.stdout)

    def test_a_root_with_no_source_or_a_missing_root_is_an_error_not_a_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "empty"
            root.mkdir()
            self.write(root, "README.md", "text\n")
            with self.assertRaises(ValueError):
                self.check.check_product(root)
            for args in ((str(root),), (str(Path(tmp) / "nowhere"),)):
                result = self.run_cli("--product", *args)
                self.assertEqual(2, result.returncode)
                self.assertNotIn("passed", result.stdout)

    def test_a_product_root_and_a_positional_domain_directory_cannot_be_combined(self):
        result = self.run_cli("--product", str(TEMPLATE), str(DOMAIN))
        self.assertEqual(2, result.returncode)
        self.assertNotIn("passed", result.stdout)

    def test_the_domain_mode_command_is_unchanged(self):
        result = self.run_cli(str(DOMAIN))
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("domain include check passed", result.stdout)

    def test_the_bare_domain_mode_in_the_template_is_an_error_because_it_has_no_domain(self):
        # The starter image has no domain/, and the unchanged script refuses a missing domain.
        result = self.run_cli()
        self.assertEqual(2, result.returncode)
        self.assertNotIn("passed", result.stdout)

    def test_the_readme_tells_a_product_repository_how_to_run_it(self):
        text = (TEMPLATE / "README.md").read_text()
        self.assertIn("python3 check_domain_includes.py --product .", text)
        for word in ("--exclude", "--domain", "adapter"):
            self.assertIn(word, text)


class SharedStatePatternTest(unittest.TestCase):
    """The shell shows the pattern of docs/choosing-an-api.md: one owner, snapshot reads, message writes."""

    def setUp(self):
        self.shell = (SHELL / "src/main.c").read_text()

    def function(self, name):
        match = re.search(rf"(?ms)^[\w \*]*\b{name}\([^)]*\)\s*\{{(.*?)^\}}", self.shell)
        self.assertIsNotNone(match, f"the shell defines {name}")
        return match.group(1)

    def test_one_owner_thread_runs_the_domain_and_nothing_else_does(self):
        self.assertIn("K_THREAD_DEFINE(", self.shell)
        pattern = r"\bproduct_domain_(init|step|set_limit)\("
        owner = self.function("product_owner_entry")
        self.assertTrue(re.search(pattern, owner))
        self.assertEqual(len(re.findall(pattern, self.shell)), len(re.findall(pattern, owner)),
                         "only the owner thread calls the domain")

    def test_a_status_read_is_a_snapshot_read_with_an_atomic_and_takes_no_lock(self):
        body = self.function("product_status_read")
        self.assertIn("atomic_load", body)
        self.assertNotRegex(body, r"k_mutex|k_sem|k_msgq|irq_lock|product_domain_")

    def test_the_owner_publishes_the_snapshot_with_an_atomic_store(self):
        self.assertIn("atomic_store", self.function("product_owner_entry"))

    def test_a_command_is_a_message_to_the_owner_queue_that_never_blocks(self):
        body = self.function("product_command_set_limit")
        self.assertIn("k_msgq_put", body)
        self.assertIn("K_NO_WAIT", body)
        self.assertNotRegex(body, r"product_domain_")
        self.assertIn("K_MSGQ_DEFINE(", self.shell)

    def test_the_snapshot_read_is_lock_free_on_every_target_and_a_full_queue_is_documented(self):
        self.assertIn("BUILD_ASSERT(ATOMIC_INT_LOCK_FREE == 2", self.shell)
        self.assertIn("-ENOMSG", self.shell)
        self.assertIn("-ENOMSG", (SAMPLE / "README.md").read_text())

    def test_the_owner_applies_messages_between_steps(self):
        body = self.function("product_owner_entry")
        self.assertIn("k_msgq_get", body)
        self.assertLess(body.index("k_msgq_get"), body.index("product_domain_step"))


class GuideTest(unittest.TestCase):
    def test_guide_says_at_the_top_that_it_is_adopted_and_untagged(self):
        top = GUIDE.read_text()[:800].lower()
        self.assertIn("adopted practice", top)
        self.assertIn("no crux release tag", top)

    def test_guide_says_at_the_top_that_the_routes_are_provisional(self):
        self.assertIn("provisional", GUIDE.read_text()[:800].lower())

    def test_examples_use_the_neutral_internal_host(self):
        for path in (GUIDE, MANIFEST):
            with self.subTest(path=path.name):
                self.assertNotIn("bitbucket.example", path.read_text())
                self.assertIn("git.example", path.read_text())
        self.assertNotIn("bitbucket.example", guide_text())

    def test_readers_can_reach_the_guide(self):
        self.assertIn("docs/product-composition.md", (REPO / "README.md").read_text())
        self.assertIn("(product-composition.md)", (REPO / "docs/build.md").read_text())
        self.assertIn("product-composition.md", (TEMPLATE / "README.md").read_text())

    def test_guide_draws_its_structure_decision_upgrade_and_release_flows(self):
        self.assertGreaterEqual(guide_text().count("```mermaid"), 4)

    def test_guide_chooses_the_modification_route_by_kind_of_code(self):
        text = THIRD_PARTY.read_text().lower()
        for route in ("vendor branch", "different project name", "soft fork", "west blobs",
                      "outside the checkout"):
            with self.subTest(route=route):
                self.assertIn(route, text)

    def test_guide_says_a_hand_pinned_product_must_name_the_commands(self):
        self.assertIn("west-commands: scripts/west-commands.yml", DEPENDENCIES.read_text())

    def test_guide_lists_the_carried_changes_of_a_vendor_branch_as_tested(self):
        self.assertIn("git log --no-merges upstream/1.1.0..HEAD", THIRD_PARTY.read_text())

    def test_guide_gives_each_delivery_line_its_own_branches(self):
        text = guide_section("## Vendor branch", THIRD_PARTY)
        for name in ("upstream/1.x", "work-1.x", "upstream/2.x", "work-2.x"):
            with self.subTest(name=name):
                self.assertIn(name, text)
        self.assertIn("never `upstream/1.x` beside a branch `upstream`", text)
        self.assertNotIn("git switch upstream\n", text)
        self.assertIn("work/1.0.1-acme1", THIRD_PARTY.read_text(), "a released SHA needs a durable ref")

    def test_guide_says_what_the_build_record_holds_of_a_delivery(self):
        text = guide_section("## Vendor branch", THIRD_PARTY)
        self.assertIn("holds only the commit", text)
        self.assertIn("git describe --tags --match 'upstream/*'", text)
        self.assertIn("not a count of local changes", text)
        self.assertRegex(text, r"only if it is a Zephyr module.*not built")

    def test_release_manifest_lists_deliveries_and_replaced_modules(self):
        row = next(line for line in guide_section("## Release bundle", RELEASE_GUIDE).splitlines()
                   if line.startswith("| `release-manifest.json`"))
        for words in ("delivery tag", "hash of its hash list", "replaced"):
            with self.subTest(words=words):
                self.assertIn(words, row)

    def test_bundle_row_gives_the_history_and_what_is_carried(self):
        section = guide_section("## Release bundle", RELEASE_GUIDE)
        row = next(line for line in section.splitlines() if line.startswith("| Carried-changes list"))
        self.assertIn("git log --no-merges <last-delivery-tag>..HEAD", row)
        self.assertIn("git diff <last-delivery-tag> HEAD", row)
        self.assertNotIn("command above", section)

    def test_guide_gives_the_steps_for_a_zephyr_patch_release(self):
        text = guide_section("## Upgrades and security fixes", DEPENDENCIES)
        for words in ("`MISMATCH`", "`crux-override`", "allowlist", "each module", "CRUX_REQUIRE_VERIFIED_ZEPHYR",
                      "reachable"):
            with self.subTest(words=words):
                self.assertIn(words, text)

    def test_guide_covers_a_product_that_imports_zephyr_only(self):
        text = guide_section("### Pinning by hand", DEPENDENCIES)
        self.assertIn("name-allowlist: [hal_nxp, <a module Crux did not allow>]", text)
        self.assertRegex(text, r"older Crux revision has no `west crux-pins`")

    def test_guide_states_the_patch_the_tls_backend_needs(self):
        bullet = next(line for line in DEPENDENCIES.read_text().splitlines() if "Optional groups are off" in line)
        self.assertIn("not stored in this repository", bullet)
        self.assertIn("Issue #185", bullet)
        self.assertIn("Issue #185", (REPO / "patches/zephyr/README.md").read_text())

    def test_sbom_section_covers_repairs_and_organisation_strings(self):
        text = guide_section("## SBOM")
        self.assertIn("each modified package", text)
        self.assertIn("module dependency records", text)
        self.assertIn("organisation string", text)

    def test_sbom_section_keeps_2_3_for_the_gates_and_adds_3_0(self):
        text = guide_section("## SBOM")
        self.assertRegex(text, r"SPDX 2\.3[^\n]*release gates")
        self.assertIn("--spdx-version 3.0", text)
        self.assertIn("spdx3/", text)
        self.assertIn("scripts/check-spdx-output.py", text)

    def test_release_flow_writes_both_sboms_and_checks_them(self):
        guide = RELEASE_GUIDE.read_text()
        commands = ["west spdx -d product-x/build/app\n",
                    "west spdx -d product-x/build/app --spdx-version 3.0 -s product-x/build/app/spdx3",
                    "crux/scripts/check-spdx-output.py --spdx2 product-x/build/app/spdx "
                    "--spdx3 product-x/build/app/spdx3"]
        positions = []
        for command in commands:
            with self.subTest(command=command):
                self.assertIn(command, guide)
            positions.append(guide.find(command))
        self.assertEqual(sorted(positions), positions)

    def test_guide_says_a_reduction_removes_an_internal_purl(self):
        self.assertRegex(GUIDE.read_text(), r"carries the host and path.*reduction must remove it")

    def test_guide_calls_the_bundle_checks_a_schema_and_checker(self):
        text = guide_text()
        self.assertGreaterEqual(text.count("schema"), 3)
        self.assertNotRegex(text, r"convention with no tool|A tool to assemble|No bundle, signing")

    def test_guide_points_at_the_provisional_schema_and_checker_in_this_repository(self):
        text = RELEASE_GUIDE.read_text()
        for path in ("release-bundle-checker.md", "schemas/release-manifest.schema.json",
                     "scripts/check-release-bundle.py"):
            with self.subTest(path=path):
                linked = re.findall(r"\]\(([^)#]*" + re.escape(path) + r")[^)]*\)", text)
                self.assertTrue(linked, path + " is named without a link")
                for target in linked:
                    self.assertTrue((RELEASE_GUIDE.parent / target).resolve().is_file(), target)
        section = guide_section("## Release bundle", RELEASE_GUIDE).lower()
        for words in ("provisional", "can still change", "no product release", "assembler", "hashes only"):
            with self.subTest(words=words):
                self.assertIn(words, section)
        self.assertIn("provisional schema and checker", GUIDE.read_text()[:1200].lower())

    def test_guide_no_longer_calls_the_bundle_a_convention_without_a_checker(self):
        text = guide_text()
        for stale in ("is a convention", "adopted neither", "No adopted bundle schema or checker",
                      "exist in a product repository", "comes at the first product release"):
            with self.subTest(stale=stale):
                self.assertNotIn(stale, text)

    def test_guide_gives_no_number_of_years_of_support(self):
        self.assertNotRegex(guide_text(), r"(?i)\b(\d+|one|two|three|five|ten)[- ]years?\b")

    def test_release_flow_checks_the_pins_before_it_burns_a_tag(self):
        text = RELEASE_GUIDE.read_text()
        tag = text.index("git -C product-x tag -a")
        self.assertLess(text.index("west crux-pins\n"), tag)
        self.assertGreater(text.rindex("west crux-pins\n"), tag)

    def test_release_bundle_lists_the_manifest_and_licences(self):
        text = RELEASE_GUIDE.read_text()
        self.assertIn("`release-manifest.json`", text)
        self.assertIn("`licences/`", text)

    def test_release_flow_creates_the_lock_directory_before_writing_to_it(self):
        text = RELEASE_GUIDE.read_text()
        self.assertLess(text.index("mkdir -p product-x/locks\n"), text.index("> product-x/locks/west.frozen.yml"))

    def test_release_build_requires_the_verified_zephyr(self):
        self.assertIn("west build -b <board> -d product-x/build/app product-x/app -- "
                      "-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON\n", RELEASE_GUIDE.read_text())

    SIGNED = "## Signed release with sysbuild and MCUboot"

    def test_a_signed_release_builds_with_sysbuild_the_gate_and_the_products_own_key(self):
        text = guide_section(self.SIGNED, RELEASE_GUIDE)
        self.assertIn("west build --sysbuild -b <board> -d product-x/build/signed product-x/app -- \\\n", text)
        self.assertIn("    -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \\\n", text)
        # The template's sysbuild/mcuboot.conf sets the option for the MCUboot image.
        self.assertNotIn("-Dmcuboot_CONFIG_BUILD_OUTPUT_META=y \\\n", text)
        self.assertIn("`CONFIG_BUILD_OUTPUT_META=y` in `templates/product/app/sysbuild/mcuboot.conf`", text)
        self.assertIn('    -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\\"<', text)
        for words in ("its own key", "outside every repository", "published development key",
                      "never program", "templates/product/app/sysbuild.conf"):
            with self.subTest(words=words):
                self.assertIn(words, text)

    def test_a_signed_release_takes_reports_and_the_sbom_from_the_application_image_folder(self):
        text = guide_section(self.SIGNED, RELEASE_GUIDE)
        commands = ["west build -d product-x/build/signed/app -t rom_report\n",
                    "west build -d product-x/build/signed/app -t ram_report\n",
                    "west spdx -d product-x/build/signed/app\n",
                    "west spdx -d product-x/build/signed/app --spdx-version 3.0 -s product-x/build/signed/app/spdx3\n",
                    "crux/scripts/check-spdx-output.py --spdx2 product-x/build/signed/app/spdx "
                    "--spdx3 product-x/build/signed/app/spdx3"]
        positions = []
        for command in commands:
            with self.subTest(command=command):
                self.assertIn(command, text)
            positions.append(text.find(command))
        self.assertEqual(sorted(positions), positions)

    def test_a_signed_release_names_each_image_and_what_it_is_for(self):
        text = guide_section(self.SIGNED, RELEASE_GUIDE)
        for image in ("build/signed/mcuboot/zephyr/zephyr.bin", "build/signed/app/zephyr/zephyr.signed.bin",
                      "build/signed/app/zephyr/zephyr.signed.confirmed.bin"):
            with self.subTest(image=image):
                self.assertIn(image, text)

    def test_a_signed_release_says_that_the_gate_only_warns_in_the_mcuboot_image(self):
        # zephyr_get(... SYSBUILD LOCAL) gives the unprefixed option to the main image only.
        gate = next(line for line in guide_section(self.SIGNED, RELEASE_GUIDE).splitlines()
                    if line.startswith("- **Zephyr gate.**"))
        for words in ("SYSBUILD LOCAL", "MCUboot image", "only warns"):
            with self.subTest(words=words):
                self.assertIn(words, gate)

    def test_a_signed_release_states_what_it_does_not_cover_yet(self):
        text = guide_section(self.SIGNED, RELEASE_GUIDE)
        for words in ("scripts/record-build-provenance.py", "product-composition.md#mcuboot-image",
                      "Not verified"):
            with self.subTest(words=words):
                self.assertIn(words, text)
        # The opening no longer says that the guide leaves signing out.
        self.assertNotIn("it does not cover signing", RELEASE_GUIDE.read_text())

    def test_release_flow_settles_the_west_configuration_before_the_capture(self):
        block = guide_commands("--capture-inputs")
        self.assertLess(block.index("west crux-pins"), block.index("--capture-inputs"))
        bullet = next((line for line in guide_section("## Release flow", RELEASE_GUIDE).splitlines()
                       if line.startswith("- **West configuration.**")), "")
        for words in (".west/config", "`zephyr.base`", "extension", "before the capture",
                      "west config zephyr.base zephyr"):
            with self.subTest(words=words):
                self.assertIn(words, bullet)


def release_text():
    return RELEASE.read_text()


def release_section(heading):
    """Return one `## ` section of the release template, without its heading line."""
    lines = []
    inside = False
    fenced = False
    for line in release_text().splitlines():
        if line.startswith("```"):
            fenced = not fenced
        if not fenced and line.startswith("## "):
            if inside:
                break
            inside = line == f"## {heading}"
        elif inside:
            lines.append(line)
    if not inside:
        raise AssertionError(f"RELEASE.md has no section {heading!r}")
    return "\n".join(lines)


def table_header(text):
    """Return the cell names of the first Markdown table in a text."""
    for line in text.splitlines():
        if line.startswith("|"):
            return [cell.strip() for cell in line.strip().strip("|").split("|")]
    raise AssertionError("no table")


SECTIONS = (
    "Release identity",
    "Dependency inventory",
    "Modified upstreams",
    "Support period",
    "Release steps",
    "Bundle contents",
    "Release revision",
    "Checks run",
    "Vulnerability check",
)
# Names that a neutral sample must not carry: an employer, a commercial product or edition,
# a vendor SDK, or a private or consumer repository.
FORBIDDEN_NAMES = (
    "codesys", "wolfssl", "wolfssh", "nxp", "mcuxpresso", "datalight", "reliance",
    "crux-controller", "crux-codesys", "bitbucket", "employer",
)
ALLOWED_URL_PREFIXES = ("https://github.com/wonny-labs/crux/", "https://git.example/")


class ReleaseTemplateTest(unittest.TestCase):
    """The release record that a product copies, fills in and keeps with a release."""

    def setUp(self):
        self.text = release_text()

    def test_the_template_exists_and_the_readme_lists_and_links_it(self):
        readme = (TEMPLATE / "README.md").read_text()
        self.assertTrue(RELEASE.is_file())
        self.assertIn("](RELEASE.md)", readme)
        self.assertRegex(readme, r"(?m)^\| `RELEASE.md` \|")

    def test_it_has_each_required_section(self):
        headings = re.findall(r"(?m)^## (.+)$", self.text)
        for section in SECTIONS:
            with self.subTest(section=section):
                self.assertTrue(any(heading.startswith(section) for heading in headings), headings)
        self.assertRegex(self.text, r"(?m)^# Release record")

    def test_it_never_links_a_relative_path_that_a_copy_would_break(self):
        self.assertNotRegex(self.text, r"\]\((?!https://|#)")

    def test_the_inventory_asks_for_revision_licence_and_an_optional_end_of_support(self):
        section = release_section("Dependency inventory")
        header = table_header(section)
        for column in ("Project", "Pinned revision", "Licence"):
            with self.subTest(column=column):
                self.assertIn(column, header)
        self.assertTrue(any(re.match(r"End of support \(optional\)", cell) for cell in header), header)
        self.assertIn("every", section.lower())
        self.assertIn("west.frozen.yml", section)

    def test_the_inventory_leaves_the_end_of_support_to_the_upstream_and_the_product(self):
        section = release_section("Dependency inventory")
        self.assertNotRegex(section, r"(?i)\b(years?|months?)\b")
        self.assertNotRegex(section, r"\b\d{4}-\d{2}-\d{2}\b", "no example date")

    def test_modified_upstreams_name_the_guides_routes_and_ask_why(self):
        section = release_section("Modified upstreams")
        guide = guide_text().lower()
        routes = ("vendor branch", "commercial edition", "soft fork", "west patch",
                  "binary-only", "outside the checkout")
        for route in routes:
            with self.subTest(route=route):
                self.assertIn(route, section.lower())
                self.assertIn(route, guide, "the template must use the guide's own route names")
        header = table_header(section)
        for column in ("Project", "Route", "Why"):
            with self.subTest(column=column):
                self.assertTrue(any(cell.startswith(column) for cell in header), header)
        self.assertIn("provisional", section.lower())
        self.assertRegex(section, r"(?i)nothing (is )?modified")
        self.assertRegex(section, r"(?i)short-term development check")

    def test_the_support_period_is_a_field_the_product_sets_with_no_figure(self):
        section = release_section("Support period")
        self.assertRegex(section, r"(?m)^- Support period: `<[^>]+>`$")
        self.assertRegex(section, r"(?i)the product sets")
        self.assertRegex(section, r"(?i)crux (does not|sets no)")
        self.assertNotRegex(section, r"\d", "no digit may sit in the support-period section")

    def test_no_support_period_figure_appears_anywhere(self):
        self.assertNotRegex(self.text, r"(?i)\b(years?|yrs?)\b")
        self.assertNotRegex(self.text, r"(?i)\b(one|two|three|four|five|six|seven|eight|nine|ten|\d+)[- ]+(years?|months?|yrs?)\b")
        self.assertNotRegex(self.text, r"(?i)\b\d+\s*(y|yr|yrs|mo|months?|years?)\b")
        for line in self.text.splitlines():
            if re.search(r"(?i)support period", line):
                with self.subTest(line=line):
                    self.assertNotRegex(line, r"\d")

    def test_no_owner_field_is_filled_in(self):
        fields = re.findall(r"(?im)^[-*|]\s*(?:owner|support owner|decided by|responsible)[^:\n]*:\s*(.*)$", self.text)
        self.assertTrue(fields, "the support section needs a decided-by field")
        for value in fields:
            with self.subTest(value=value):
                self.assertRegex(value.strip(), r"^`<[^>]+>`$")

    def test_release_steps_link_the_guide_at_a_pinned_revision_placeholder(self):
        urls = re.findall(r"https://\S*product-composition\.md\S*?(?=[`)\s]|$)", self.text)
        self.assertTrue(urls)
        for url in urls:
            with self.subTest(url=url):
                self.assertTrue(url.startswith("https://github.com/wonny-labs/crux/blob/<crux-revision>/"), url)
        self.assertNotRegex(self.text, r"/(blob|tree)/(main|master|HEAD)\b")
        # A copy pins any Crux revision, so it cites the guide's Release anchor, which stays as a stub.
        self.assertIn("### Release", GUIDE.read_text().splitlines())
        self.assertIn("product-composition.md#release`", self.text)
        section = release_section("Release steps")
        self.assertRegex(section, r"(?i)moving branch")
        self.assertRegex(section, r"(?m)^1\. ")

    def test_release_steps_use_commands_the_guide_gives(self):
        section = release_section("Release steps")
        guide = RELEASE_GUIDE.read_text()
        for command in ("west crux-pins", "west manifest --freeze --active-only",
                        "-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", "record-build-provenance.py"):
            with self.subTest(command=command):
                self.assertIn(command, section)
                self.assertIn(command, guide)

    def test_release_steps_write_both_sboms_before_the_bundle(self):
        steps = release_section("Release steps")
        order = ["`west spdx`", "--spdx-version 3.0", "check-spdx-output.py", "check-release-bundle"]
        positions = []
        for marker in order:
            with self.subTest(marker=marker):
                self.assertIn(marker, steps)
            positions.append(steps.find(marker))
        self.assertEqual(sorted(positions), positions)

    def test_release_steps_write_and_check_the_mcuboot_sbom_as_a_release_sbom(self):
        # Without --release the scripts write and pass a developer SBOM that says so.
        steps = release_section("Release steps")
        for command in ("crux/scripts/write-mcuboot-spdx.py --release",
                        "crux/scripts/check-mcuboot-spdx.py --release"):
            with self.subTest(command=command):
                self.assertIn(command, steps)
                self.assertLess(steps.index(command), steps.index("check-release-bundle"))
        self.assertIn("release build script", steps)

    def test_release_steps_keep_the_guides_order_around_the_build(self):
        steps = release_section("Release steps")
        # Zephyr v4.5.0 prepares the SBOM inputs in a build with CONFIG_BUILD_OUTPUT_META and
        # deprecates `west spdx --init`, so no step runs it.
        self.assertNotIn("spdx --init", steps)
        order = ["west crux-pins", "west manifest --freeze --active-only", "--capture-inputs",
                 "-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", "using the captured inputs",
                 "`west spdx`", "check-release-bundle", "checks below"]
        positions = []
        for marker in order:
            with self.subTest(marker=marker):
                self.assertIn(marker, steps)
            positions.append(steps.find(marker))
        self.assertEqual(sorted(positions), positions)
        self.assertRegex(steps, r"(?i)mirror rewrites off")

    def test_release_steps_settle_the_west_configuration_before_the_capture(self):
        steps = release_section("Release steps")
        order = ["`west crux-pins` again", "`zephyr.base`", "west config zephyr.base zephyr", "--capture-inputs"]
        positions = []
        for marker in order:
            with self.subTest(marker=marker):
                self.assertIn(marker, steps)
            positions.append(steps.find(marker))
        self.assertEqual(sorted(positions), positions)
        self.assertIn(".west/config", steps)

    def test_the_bundle_may_hold_hashes_only_and_a_public_repository_must(self):
        section = release_section("Bundle contents")
        lowered = section.lower()
        self.assertIn("hashes only", lowered)
        for artefact in ("`.elf`", "`.map`", "image"):
            with self.subTest(artefact=artefact):
                self.assertIn(artefact, lowered)
        self.assertRegex(lowered, r"public product repository")
        self.assertRegex(lowered, r"never[^.\n]*release asset")
        self.assertIn("sha-256", lowered)

    def test_the_bundle_table_says_what_goes_outward_and_what_stays_internal(self):
        section = release_section("Bundle contents")
        header = table_header(section)
        self.assertIn("Item", header)
        self.assertIn("Audience", header)
        self.assertTrue(any(cell.startswith("In this bundle") for cell in header), header)
        self.assertRegex(section, r"\| Outward")
        self.assertRegex(section, r"\| Internal")
        for item in ("Firmware image", "licences/", "release-manifest.json", "Build record",
                     "Lock file", "Pin report", "Full SBOM", "Debug files"):
            with self.subTest(item=item):
                self.assertIn(item, section)

    def test_the_schema_and_checker_are_named_by_existing_paths_and_called_provisional(self):
        paths = set(re.findall(r"\b((?:docs|scripts)/[A-Za-z0-9_./-]*[A-Za-z0-9_])", self.text))
        self.assertGreaterEqual(paths, {"docs/schemas/release-manifest.schema.json",
                                        "scripts/check-release-bundle.py"})
        for path in paths:
            with self.subTest(path=path):
                self.assertTrue((REPO / path).exists(), f"{path} does not exist in the repository")
        paragraphs = [p for p in self.text.split("\n\n") if "release-manifest.schema.json" in p]
        self.assertTrue(paragraphs)
        for paragraph in paragraphs:
            with self.subTest(paragraph=paragraph[:40]):
                self.assertIn("provisional", paragraph.lower())
                self.assertIn("not frozen", paragraph.lower())

    def test_the_release_revision_section_records_each_identity(self):
        section = release_section("Release revision")
        for field in ("Release tag", "Product commit", "Crux revision", "Zephyr revision",
                      "Image SHA-256", "Firmware identity"):
            with self.subTest(field=field):
                self.assertRegex(section, rf"(?m)^- {field}: `<[^>]+>`")
        self.assertRegex(section, r"(?i)cannot name its own commit")

    def test_the_checks_section_records_command_result_who_and_what_was_skipped(self):
        section = release_section("Checks run")
        header = table_header(section)
        for column in ("Check", "Command", "Result", "Run by"):
            with self.subTest(column=column):
                self.assertIn(column, header)
        self.assertRegex(section, r"(?i)skipped")
        self.assertRegex(section, r"(?i)not run|did not run")

    def test_the_vulnerability_check_is_a_marked_placeholder_with_no_procedure(self):
        section = release_section("Vulnerability check")
        self.assertRegex(section, r"(?i)not defined yet")
        self.assertRegex(section, r"(?i)placeholder")
        self.assertIn("SBOM", section)
        self.assertNotIn("```", section)
        self.assertNotRegex(section, r"(?m)^\s*(\d+\.|- \[ \])", "no steps: none is defined")
        self.assertNotRegex(section, r"(?i)\b(grype|trivy|osv|cve-|nvd|dependency-check)\b")

    def test_the_template_names_no_employer_commercial_product_or_private_repository(self):
        lowered = self.text.lower()
        for name in FORBIDDEN_NAMES:
            with self.subTest(name=name):
                self.assertNotIn(name, lowered)
        for url in re.findall(r"https?://[^\s`)>]+", self.text):
            with self.subTest(url=url):
                self.assertTrue(url.startswith(ALLOWED_URL_PREFIXES), url)
        self.assertNotRegex(self.text, r"git@|ssh://")

    def test_the_template_leaves_the_manifest_alone(self):
        self.assertNotIn("RELEASE.md", MANIFEST.read_text())


@unittest.skipUnless(yaml, "PyYAML is required to parse the manifests; west installs it")
class ManifestTest(unittest.TestCase):
    def setUp(self):
        self.text = MANIFEST.read_text()
        self.product = yaml.safe_load(self.text)["manifest"]
        self.crux = yaml.safe_load((REPO / "west.yml").read_text())["manifest"]

    def test_manifest_imports_crux_without_the_wolf_projects_and_names_the_product(self):
        projects = {entry["name"]: entry for entry in self.product["projects"]}
        self.assertEqual({"name-blocklist": ["wolfssl", "wolfssh", "wolfpsa"]}, projects["crux"]["import"])
        self.assertEqual("product-x", self.product["self"]["path"])
        self.assertEqual("none", self.product["self"]["userdata"]["template-revision"])
        self.assertIn(CRUX_IMPORT, self.text)

    def test_crux_revision_is_main_with_a_note_to_pin_for_releases(self):
        projects = {entry["name"]: entry for entry in self.product["projects"]}
        self.assertEqual("main", projects["crux"]["revision"])
        self.assertRegex(self.text, r"(?i)pin a tag or (a )?sha before the first build")

    def test_manifest_pins_nothing_the_crux_manifest_already_pins(self):
        pinned = {entry["name"] for entry in self.crux["projects"]}
        zephyr = next(entry for entry in self.crux["projects"] if entry["name"] == "zephyr")
        pinned.update(zephyr["import"]["name-allowlist"])
        own = {entry["name"] for entry in self.product["projects"]} - {"crux"}
        self.assertEqual(set(), own & pinned)

    def test_the_starter_image_groups_are_on_and_the_examples_show_module_and_override(self):
        # The starter image needs Mbed TLS (crux-secure-management), on native_sim picolibc
        # (crux-framework-test), and for its signed build MCUboot (crux-boot). The blocklist keeps
        # the wolf projects of the first group out.
        crux_groups = {group for entry in self.crux["projects"] for group in entry.get("groups", [])}
        enabled = [entry.lstrip("+") for entry in self.product["group-filter"]]
        self.assertEqual(["crux-secure-management", "crux-framework-test", "crux-boot"], enabled)
        self.assertTrue(all(entry.startswith("+") for entry in self.product["group-filter"]))
        self.assertLessEqual(set(enabled), crux_groups)
        examples = yaml.safe_load(with_examples(self.text))["manifest"]
        self.assertEqual(self.product["group-filter"], examples["group-filter"])
        names = {entry["name"]: entry for entry in examples["projects"]}
        self.assertIn("vendor-runtime", names)
        reasons = [entry["userdata"]["crux-override"] for entry in names.values()
                   if entry.get("userdata")]
        self.assertEqual(1, len(reasons))

    def test_reliance_edge_stays_in_its_optional_group(self):
        # Without its group the project would drop out of the check that optional stacks stay
        # off by default, and an ordinary workspace would fetch the GPLv2 source.
        projects = {entry["name"]: entry for entry in self.crux["projects"]}
        self.assertEqual(["crux-reliance"], projects["reliance-edge"].get("groups"))
        self.assertIn("-crux-reliance", self.crux["group-filter"])

    def test_mcuboot_stays_in_its_optional_group(self):
        # Zephyr puts mcuboot in its own bootloader group, which its group-filter keeps active,
        # so a name-allowlist entry would fetch it unless Crux also filtered that group. A plain
        # project in Crux's own optional group fetches nothing by default, and west crux-pins
        # sees its pin, which -DEXTRA_ZEPHYR_MODULES would hide,
        # and reports a workspace whose checkout differs from it. For an explicit Crux entry
        # the contract is Crux's own west.yml, so crux-pins does not compare the revision with
        # Zephyr's manifest. The literal below is MCUboot 2.5.2, the revision in Zephyr's west.yml
        # on v4.5-branch (a security move ahead of the pinned v4.5.0 tag, see west.yml), copied by
        # hand. Nothing checks it against Zephyr's manifest after a Zephyr bump; the same gap
        # exists for mbedtls and tf-psa-crypto.
        projects = {entry["name"]: entry for entry in self.crux["projects"]}
        self.assertEqual(["crux-boot"], projects["mcuboot"].get("groups"))
        self.assertEqual("d7a6b3d9f4e3c3781c27bf7b6c401fff9c6d4b46", projects["mcuboot"]["revision"])
        self.assertIn("-crux-boot", self.crux["group-filter"])
        self.assertNotIn("mcuboot", projects["zephyr"]["import"]["name-allowlist"])

    def test_the_boot_group_holds_mcuboot_alone(self):
        # The scripts and guides that switch crux-boot on run `west update mcuboot` and fetch nothing
        # else. With CONFIG_BUILD_OUTPUT_META, Zephyr's zephyr_module.py fails on an active project
        # that is not fetched, so a second project in this group breaks those builds.
        self.assertEqual(["mcuboot"], [entry["name"] for entry in self.crux["projects"]
                                       if "crux-boot" in entry.get("groups", [])])

    def test_zcbor_stays_in_the_group_of_serial_recovery(self):
        projects = {entry["name"]: entry for entry in self.crux["projects"]}
        self.assertEqual(["crux-serial-recovery"], projects["zcbor"].get("groups"))
        self.assertIn("-crux-serial-recovery", self.crux["group-filter"])
        self.assertNotIn("zcbor", projects["zephyr"]["import"]["name-allowlist"])


@unittest.skipUnless(WEST and GIT and yaml, "west, git and PyYAML are required for the workspace tests")
class TemplateWorkspaceTest(unittest.TestCase):
    """Run the template through real west. Local repositories stand in for every remote."""

    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.root = Path(cls.temporary.name).resolve()
        (cls.root / "config").mkdir()
        (cls.root / "public").mkdir()
        (cls.root / "internal").mkdir()
        git_config = cls.root / "config/gitconfig"
        git_config.write_text(
            "[user]\n\tname = Template Test\n\temail = template@example.invalid\n"
            "[init]\n\tdefaultBranch = main\n"
            f'[url "{(cls.root / "public").as_uri()}/"]\n\tinsteadOf = {PUBLIC_BASE}\n'
            f'[url "{(cls.root / "internal").as_uri()}/"]\n\tinsteadOf = {INTERNAL_BASE}\n')
        # GIT_ALLOW_PROTOCOL makes a rule that fails to apply an error, never a network call.
        cls.env = {**os.environ, "GIT_CONFIG_GLOBAL": str(git_config),
                   "GIT_CONFIG_SYSTEM": os.devnull, "GIT_CONFIG_NOSYSTEM": "1",
                   "GIT_ALLOW_PROTOCOL": "file",
                   "WEST_CONFIG_GLOBAL": str(cls.root / "config/westconfig"),
                   "WEST_CONFIG_SYSTEM": str(cls.root / "config/west-system")}
        cls.env.pop("WEST_CONFIG_LOCAL", None)
        cls.env.pop("ZEPHYR_BASE", None)
        cls.build_upstream()

    @classmethod
    def commit(cls, directory, files, message):
        for name, content in files.items():
            path = directory / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)
        git(directory, "add", "-A", env=cls.env)
        git(directory, "commit", "-q", "-m", message, env=cls.env)
        return git(directory, "rev-parse", "HEAD", env=cls.env)

    @classmethod
    def repository(cls, relative, files):
        directory = cls.root / relative
        directory.mkdir(parents=True)
        git(directory, "init", "-q", env=cls.env)
        return cls.commit(directory, files, "initial")

    @classmethod
    def build_upstream(cls):
        """Build fake repositories for the real Crux manifest, with the real names and groups."""
        crux_text = (REPO / "west.yml").read_text()
        crux = yaml.safe_load(crux_text)["manifest"]
        remotes = {remote["name"]: remote["url-base"] for remote in crux["remotes"]}
        zephyr_entry = next(entry for entry in crux["projects"] if entry["name"] == "zephyr")
        cls.allowlist = list(zephyr_entry["import"]["name-allowlist"])
        cls.optional = [entry for entry in crux["projects"] if entry.get("groups")]
        cls.zephyr_url = f"{PUBLIC_BASE}zephyrproject-rtos/zephyr"
        modules = ""
        cls.modules = {}
        for name in [*cls.allowlist, OUTSIDE]:
            cls.modules[name] = cls.repository(f"public/zephyrproject-rtos/{name}", {"m.txt": name})
            modules += (f"    - name: {name}\n"
                        f"      url: {PUBLIC_BASE}zephyrproject-rtos/{name}\n"
                        f"      revision: {cls.modules[name]}\n"
                        f"      path: modules/{name}\n")
        zephyr_manifest = f"manifest:\n  projects:\n{modules}  self:\n    path: zephyr\n"
        for entry in crux["projects"]:
            base = remotes[entry["remote"]].removeprefix(PUBLIC_BASE)
            repository = entry.get("repo-path", entry["name"])
            files = {"west.yml": zephyr_manifest} if entry is zephyr_entry else {"o.txt": repository}
            fake = cls.repository(f"public/{base}/{repository}", files)
            crux_text = crux_text.replace(str(entry["revision"]), fake)
            if entry is zephyr_entry:
                cls.zephyr = fake
        base = cls.remote_base().removeprefix(PUBLIC_BASE)
        directory = cls.root / f"public/{base}/crux"
        directory.mkdir(parents=True)
        git(directory, "init", "-q", env=cls.env)
        # West writes bytecode beside the command, which the real repository ignores.
        cls.older_crux = cls.commit(directory, {"west.yml": crux_text, ".gitignore": (REPO / ".gitignore").read_text()},
                                    "crux manifest, before the command")
        shutil.copytree(REPO / "scripts/west_commands", directory / "scripts/west_commands",
                        ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy(REPO / "scripts/west-commands.yml", directory / "scripts/west-commands.yml")
        cls.crux = cls.commit(directory, {}, "crux pin command")
        # Another Zephyr that Crux does not pin. Everything else pins by SHA, so it moves nothing.
        cls.other_zephyr = cls.commit(cls.root / "public/zephyrproject-rtos/zephyr", {"o.txt": "next"},
                                      "zephyr, one commit on")

    @staticmethod
    def remote_base():
        product = yaml.safe_load(MANIFEST.read_text())["manifest"]
        crux = next(entry for entry in product["projects"] if entry["name"] == "crux")
        return next(remote["url-base"] for remote in product["remotes"]
                    if remote["name"] == crux["remote"])

    def west(self, *arguments, cwd, check=False):
        result = subprocess.run([WEST, *arguments], cwd=cwd, env=self.env,
                                capture_output=True, text=True)
        if check and result.returncode:
            self.fail(f"west {' '.join(arguments)} failed:\n{result.stdout}\n{result.stderr}")
        return result

    def prepared(self, manifest=None):
        """Copy the template as a team would, then run west init -l."""
        workspace = Path(tempfile.mkdtemp(dir=self.root))
        product = workspace / "product-x"
        shutil.copytree(TEMPLATE, product)
        if manifest is not None:
            (product / "west.yml").write_text(manifest)
        git(product, "init", "-q", env=self.env)
        git(product, "add", "-A", env=self.env)
        git(product, "commit", "-q", "-m", "start product-x", env=self.env)
        self.west("init", "-l", str(product), cwd=workspace, check=True)
        return workspace

    def workspace(self, manifest=None):
        """Prepare a workspace, then run west update."""
        workspace = self.prepared(manifest)
        self.west("update", cwd=workspace, check=True)
        return workspace

    def active_names(self, workspace):
        return self.west("list", "-f", "{name}", cwd=workspace, check=True).stdout.split()

    def assert_pins_pass(self, workspace):
        result = self.west("crux-pins", cwd=workspace)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertNotIn("MISMATCH", result.stdout)
        return result.stdout

    def test_template_passes_init_update_and_crux_pins(self):
        workspace = self.workspace()
        output = self.assert_pins_pass(workspace)
        self.assertIn(f"OK zephyr {self.zephyr[:12]}", output)
        self.assertRegex(output, r"(?m)^CONTRACT crux [0-9a-f]{12}$")
        for name in self.allowlist:
            self.assertIn(f"OK {name} {self.modules[name][:12]}", output)
        self.assertNotIn(OUTSIDE, output)

    def test_only_the_starter_image_stacks_are_fetched_and_the_wolf_projects_never(self):
        workspace = self.workspace()
        names = self.active_names(workspace)
        manifest = yaml.safe_load(MANIFEST.read_text())["manifest"]
        enabled = {group.lstrip("+") for group in manifest["group-filter"]}
        blocked = set(next(p for p in manifest["projects"] if p["name"] == "crux")["import"]["name-blocklist"])
        self.assertTrue(blocked)
        for entry in self.optional:
            with self.subTest(name=entry["name"]):
                if enabled & set(entry["groups"]) and entry["name"] not in blocked:
                    self.assertIn(entry["name"], names)
                    self.assertTrue((workspace / entry["path"]).exists())
                else:
                    self.assertNotIn(entry["name"], names)
                    self.assertFalse((workspace / entry["path"]).exists())

    def test_optional_stacks_stay_off_in_a_core_only_manifest(self):
        workspace = self.workspace(core_manifest())
        names = self.active_names(workspace)
        for entry in self.optional:
            with self.subTest(name=entry["name"]):
                self.assertNotIn(entry["name"], names)
                self.assertFalse((workspace / entry["path"]).exists())

    def test_the_commented_examples_work_once_uncommented(self):
        text = with_examples(MANIFEST.read_text())
        manifest = yaml.safe_load(text)["manifest"]
        remotes = {remote["name"]: remote["url-base"] for remote in manifest["remotes"]}
        for entry in manifest["projects"]:
            if entry["name"] == "crux":
                continue
            relative = remotes[entry["remote"]].removeprefix(INTERNAL_BASE) + "/" + entry["name"]
            target = self.root / "internal" / relative
            if entry.get("userdata"):
                # A real fork: it holds the commit Crux pins, plus one change.
                target.parent.mkdir(parents=True, exist_ok=True)
                upstream = self.root / "public/zephyrproject-rtos" / entry["name"]
                git(self.root, "clone", "-q", str(upstream), str(target), env=self.env)
                sha = self.commit(target, {"fix.txt": "fix"}, "[acme noup] fix")
                override = entry
            else:
                sha = self.repository(f"internal/{relative}", {"v.txt": "1"})
            text = text.replace(entry["revision"], sha)
        output = self.assert_pins_pass(self.workspace(text))
        self.assertRegex(output, r"(?m)^PRODUCT vendor-runtime [0-9a-f]{12}$")
        self.assertIn(f"OVERRIDE {override['name']} ", output)
        self.assertIn(override["userdata"]["crux-override"], output)
        # Only the groups the manifest enables are fetched, without the blocked wolf projects. A
        # group it leaves off stays absent.
        enabled = {group.lstrip("+") for group in manifest["group-filter"]}
        blocked = set(next(p for p in manifest["projects"] if p["name"] == "crux")["import"]["name-blocklist"])
        for entry in self.optional:
            with self.subTest(name=entry["name"]):
                if enabled & set(entry["groups"]) and entry["name"] not in blocked:
                    self.assertIn(f"OK {entry['name']} ", output)
                else:
                    self.assertNotIn(f"OK {entry['name']} ", output)

    def filtered(self, names):
        return core_manifest().replace(
            "      import: true\n",
            f"      import:\n        name-allowlist: [{', '.join(names)}]\n")

    def test_a_product_filter_narrows_but_cannot_widen(self):
        kept, dropped = self.allowlist[:2]
        workspace = self.workspace(self.filtered(["zephyr", kept, OUTSIDE]))
        names = self.active_names(workspace)
        self.assertIn(kept, names)
        self.assertNotIn(dropped, names)
        self.assertNotIn(OUTSIDE, names)
        self.assert_pins_pass(workspace)

    def test_a_plain_entry_adds_a_module_crux_did_not_allow(self):
        entry = (f"    - name: {OUTSIDE}\n"
                 f"      url: {PUBLIC_BASE}zephyrproject-rtos/{OUTSIDE}\n"
                 f"      revision: {self.modules[OUTSIDE]}\n"
                 f"      path: modules/{OUTSIDE}\n")
        workspace = self.workspace(
            core_manifest().replace("      import: true\n", "      import: true\n" + entry))
        names = self.active_names(workspace)
        self.assertIn(OUTSIDE, names)
        self.assertLessEqual(set(self.allowlist), set(names))
        self.assert_pins_pass(workspace)

    def test_redefining_zephyr_makes_the_product_own_the_allowlist(self):
        entry = (f"    - name: zephyr\n"
                 f"      url: {self.zephyr_url}\n"
                 f"      revision: {self.zephyr}\n"
                 f"      import:\n"
                 f"        name-allowlist: [{OUTSIDE}]\n")
        workspace = self.workspace(
            core_manifest().replace("      import: true\n", "      import: true\n" + entry))
        names = self.active_names(workspace)
        self.assertIn(OUTSIDE, names)
        self.assertEqual(set(), set(self.allowlist) & set(names))
        self.assert_pins_pass(workspace)

    def released(self, source):
        """Freeze a workspace, tag the lock on a release branch and build a fresh workspace from it."""
        frozen = self.west("manifest", "--freeze", "--active-only", cwd=source, check=True).stdout
        product = source / "product-x"
        git(product, "switch", "-q", "-c", "release/1.0", env=self.env)
        self.commit(product, {"locks/west.frozen.yml": frozen}, "build: lock the manifest")
        git(product, "tag", "-a", "product-x-1.0.0", "-m", "product-x 1.0.0", env=self.env)

        fresh = Path(tempfile.mkdtemp(dir=self.root)) / "release"
        self.west("init", "-m", product.as_uri(), "--mr", "product-x-1.0.0",
                  "--mf", "locks/west.frozen.yml", str(fresh), cwd=self.root, check=True)
        self.west("update", cwd=fresh, check=True)
        return fresh

    def captured_inputs(self, fresh):
        """Run the build record's input capture on a frozen workspace."""
        # The build record needs its build directory inside the repository, ignored.
        built = fresh / "product-x/build/app"
        built.mkdir(parents=True)
        (built / "output.txt").write_text("not a source file")
        inputs = built / "inputs.json"
        record = subprocess.run(
            [sys.executable, str(REPO / "scripts/record-build-provenance.py"),
             "--repo", str(fresh / "product-x"), "--workspace", str(fresh),
             "--capture-inputs", str(inputs)],
            cwd=fresh, env=self.env, capture_output=True, text=True)
        self.assertEqual(0, record.returncode, record.stdout + record.stderr)
        return json.loads(inputs.read_text())

    def test_a_release_runs_from_a_frozen_manifest_in_a_fresh_workspace(self):
        source = self.workspace()
        plain = self.west("manifest", "--freeze", cwd=source)
        self.assertNotEqual(0, plain.returncode, "an optional project is declared and not cloned")
        fresh = self.released(source)
        self.assertIn(f"OK zephyr {self.zephyr[:12]}", self.assert_pins_pass(fresh))
        captured = self.captured_inputs(fresh)
        self.assertFalse(captured["source"]["dirty"], captured["source"]["git_status_counts"])
        commits = {entry["name"]: entry["git_commit"] for entry in captured["west_projects"]}
        self.assertEqual(self.zephyr, commits["zephyr"])

    @staticmethod
    def recorder():
        spec = importlib.util.spec_from_file_location(
            "record_build_provenance", REPO / "scripts/record-build-provenance.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def inputs(self, fresh):
        """Return the inputs that the build record captures, as its own code computes them."""
        with mock.patch.dict(os.environ, self.env, clear=True):
            return self.recorder().workspace_inputs(fresh / "product-x", fresh)

    def accepts(self, captured, fresh):
        """Run the check that the build record makes between the capture and the record."""
        with mock.patch.dict(os.environ, self.env, clear=True):
            self.recorder().require_matching_inputs(captured, self.inputs(fresh))

    def test_west_writes_zephyr_base_at_the_first_extension_command_and_not_before(self):
        fresh = self.released(self.workspace())
        config = fresh / ".west/config"
        self.assertNotIn("[zephyr]", config.read_text())
        self.west("list", cwd=fresh, check=True)
        self.assertNotIn("[zephyr]", config.read_text(), "a built-in command must not write it")
        self.west("crux-pins", cwd=fresh, check=True)
        self.assertIn("[zephyr]\nbase = zephyr\n", config.read_text())

    def test_a_capture_before_the_first_extension_command_is_refused_at_record_time(self):
        fresh = self.released(self.workspace())
        captured = self.inputs(fresh)
        self.west("crux-pins", cwd=fresh, check=True)
        with self.assertRaisesRegex(ValueError, "inputs changed during verification"):
            self.accepts(captured, fresh)
        changed = self.inputs(fresh)
        self.assertEqual(["west_workspace_config_sha256"], [key for key in captured if captured[key] != changed[key]])

    def test_a_capture_after_crux_pins_is_accepted_after_a_later_extension_command(self):
        fresh = self.released(self.workspace())
        self.west("crux-pins", cwd=fresh, check=True)
        captured = self.inputs(fresh)
        self.west("crux-pins", cwd=fresh, check=True)
        self.accepts(captured, fresh)

    def test_west_config_writes_the_file_that_the_extension_command_writes(self):
        by_command = self.released(self.workspace())
        self.west("crux-pins", cwd=by_command, check=True)
        by_config = self.released(self.workspace())
        self.west("config", "zephyr.base", "zephyr", cwd=by_config, check=True)
        captured = self.inputs(by_config)
        self.west("crux-pins", cwd=by_config, check=True)
        self.accepts(captured, by_config)
        self.assertEqual((by_command / ".west/config").read_bytes(), (by_config / ".west/config").read_bytes())

    def internal(self, entries, crux_import="      import: true\n", header=""):
        """Return the Core-only template manifest with an internal remote and more project entries."""
        return core_manifest().replace(
            "  projects:\n",
            f"    - name: acme\n      url-base: {INTERNAL_BASE}scm/acme\n\n  projects:\n", 1
        ).replace("      import: true\n", crux_import + entries).replace(
            "  remotes:\n", header + "  remotes:\n", 1)

    @staticmethod
    def entry(name, revision, path, extra=""):
        return (f"    - name: {name}\n      remote: acme\n      revision: {revision}\n"
                f"      path: {path}\n" + extra)

    def deliver(self, repository, version, files, branch="upstream/1.x"):
        """Import a delivery as received, as the guide says, so what it dropped goes too."""
        git(repository, "switch", "-q", branch, env=self.env)
        git(repository, "rm", "-rq", ".", env=self.env)
        self.commit_delivery(repository, version, files)

    def commit_delivery(self, repository, version, files):
        for name, content in files.items():
            path = repository / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)
        git(repository, "add", "-A", "-f", env=self.env)
        git(repository, "commit", "-q", "-m", f"upstream: import delivery {version}", env=self.env)
        git(repository, "tag", "-a", f"upstream/{version}", "-m", f"delivery {version}", env=self.env)

    def test_a_vendor_branch_carries_local_changes_across_deliveries(self):
        repository = self.root / "internal/scm/acme/vendor-sdk"
        repository.mkdir(parents=True)
        git(repository, "init", "-q", env=self.env)
        git(repository, "switch", "-q", "-c", "upstream/1.x", env=self.env)
        self.commit_delivery(repository, "1.0.0", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.0.0\n",
                                                   "src/old.c": "old\n", ".gitignore": "*.a\n",
                                                   "lib/vendor.a": "binary 1.0.0\n"})
        git(repository, "switch", "-q", "-c", "work-1.x", env=self.env)
        self.commit(repository, {"src/a.c": "a 1.0.0\nlocal fix\n"}, "[acme noup] keep the local fix")
        delivery = {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.1.0\n", "src/new.c": "new\n",
                    ".gitignore": "*.a\n", "lib/vendor.a": "binary 1.1.0\n"}
        self.deliver(repository, "1.1.0", delivery)
        self.assertEqual(sorted(delivery), sorted(git(
            repository, "ls-tree", "-r", "--name-only", "upstream/1.1.0", env=self.env).splitlines()))
        git(repository, "switch", "-q", "work-1.x", env=self.env)
        git(repository, "merge", "-q", "--no-edit", "upstream/1.1.0", env=self.env)
        merge = git(repository, "rev-parse", "HEAD", env=self.env)
        self.assertEqual(2, len(git(repository, "show", "-s", "--format=%P", merge, env=self.env).split()))

        workspace = self.workspace(self.internal(self.entry("vendor-sdk", merge, "modules/vendor-sdk")))
        self.assertRegex(self.assert_pins_pass(workspace), rf"(?m)^PRODUCT vendor-sdk {merge[:12]}$")
        checkout = workspace / "modules/vendor-sdk"
        self.assertEqual("a 1.0.0\nlocal fix\n", (checkout / "src/a.c").read_text())
        self.assertEqual("b 1.1.0\n", (checkout / "src/b.c").read_text())
        self.assertEqual("new\n", (checkout / "src/new.c").read_text())
        self.assertEqual("binary 1.1.0\n", (checkout / "lib/vendor.a").read_text())
        self.assertFalse((checkout / "src/old.c").exists())
        carried = git(checkout, "log", "--no-merges", "--format=%s", "upstream/1.1.0..HEAD", env=self.env)
        self.assertEqual("[acme noup] keep the local fix", carried)
        self.assertEqual("src/a.c", git(checkout, "diff", "--name-only", "upstream/1.1.0", "HEAD", env=self.env))

    def commercial_edition(self, name):
        return self.repository(f"internal/scm/acme/{name}", {"edition.txt": "commercial"})

    def test_a_commercial_edition_under_a_new_name_with_the_group_off_is_a_product_module(self):
        revision = self.commercial_edition("wolfssl-commercial")
        workspace = self.workspace(self.internal(
            self.entry("wolfssl-commercial", revision, "modules/crypto/wolfssl-commercial")))
        output = self.assert_pins_pass(workspace)
        self.assertRegex(output, rf"(?m)^PRODUCT wolfssl-commercial {revision[:12]}$")
        self.assertNotRegex(output, r"(?m)^\w+ wolfssl ")
        self.assertFalse((workspace / "modules/crypto/wolfssl").exists())

    def test_a_commercial_edition_can_take_the_path_only_when_the_original_is_filtered_out(self):
        revision = self.commercial_edition("wolfssh-commercial")
        entry = self.entry("wolfssh-commercial", revision, "modules/crypto/wolfssh")
        taken = self.west("update", cwd=self.prepared(self.internal(entry)))
        self.assertNotEqual(0, taken.returncode, "an inactive project still holds its path")
        self.assertIn('path "modules/crypto/wolfssh" is taken', taken.stderr)

        names = ["zephyr", *self.allowlist, *(e["name"] for e in self.optional if e["name"] != "wolfssh")]
        allow = f"      import:\n        name-allowlist: [{', '.join(names)}]\n"
        workspace = self.workspace(self.internal(
            entry, allow, header="  group-filter: [+crux-secure-management]\n"))
        output = self.assert_pins_pass(workspace)
        self.assertRegex(output, rf"(?m)^PRODUCT wolfssh-commercial {revision[:12]}$")
        self.assertRegex(output, r"(?m)^OK wolfssl ")
        self.assertNotRegex(output, r"(?m)^\w+ wolfssh ")

    def test_reusing_a_crux_name_without_the_contract_commit_fails(self):
        # test_crux_pins.py covers this for zephyr, which fails earlier. This is any other project.
        revision = self.commercial_edition("wolfpsa")
        reason = '      userdata:\n        crux-override: "commercial edition"\n'
        for extra in ("", reason):
            with self.subTest(extra=extra):
                workspace = self.workspace(self.internal(
                    self.entry("wolfpsa", revision, "modules/crypto/wolfpsa", extra)))
                result = self.west("crux-pins", cwd=workspace)
                self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
                self.assertNotRegex(result.stdout, r"(?m)^OK ")
                self.assertIn("wolfpsa: cannot resolve the contract revision", result.stderr)

    def test_a_zephyr_soft_fork_is_an_override_and_restates_the_allowlist(self):
        fork = self.root / "internal/scm/acme/zephyr"
        fork.parent.mkdir(parents=True, exist_ok=True)
        git(self.root, "clone", "-q", str(self.root / "public/zephyrproject-rtos/zephyr"), str(fork), env=self.env)
        git(fork, "reset", "-q", "--hard", self.zephyr, env=self.env)
        revision = self.commit(fork, {"fix.txt": "fix"}, "[acme noup] fix")
        git(fork, "tag", "v4.4.2-acme3", env=self.env)
        entry = (f"    - name: zephyr\n      remote: acme\n      revision: {revision}\n"
                 f"      import:\n        name-allowlist: [{self.allowlist[0]}]\n"
                 '      userdata:\n        crux-override: "acme fix"\n')
        workspace = self.workspace(self.internal(entry))
        output = self.assert_pins_pass(workspace)
        self.assertIn(f"OVERRIDE zephyr {revision[:12]} (contract {self.zephyr[:12]}): acme fix", output)
        self.assertIn(f"OK {self.allowlist[0]} ", output)
        self.assertNotIn(self.allowlist[1], output, "the import through Crux is gone")

    def hand_pinned(self, zephyr=None, commands=True, name="zephyr", modules=None, crux=None, zephyr_import=None):
        """Return a product manifest that pins each project itself, importing at most Zephyr."""
        modules = [self.allowlist[0], OUTSIDE] if modules is None else modules
        pinned = "".join(f"    - name: {module}\n      remote: zephyrproject-rtos\n"
                         f"      revision: {self.modules[module]}\n      path: modules/{module}\n"
                         for module in modules)
        west_commands = "      west-commands: scripts/west-commands.yml\n" if commands else ""
        allowlist = (f"      import:\n        name-allowlist: [{', '.join(zephyr_import)}]\n"
                     if zephyr_import else "")
        return ("manifest:\n"
                '  version: "1.2"\n'
                "  remotes:\n"
                f"    - name: crux\n      url-base: {self.remote_base()}\n"
                f"    - name: zephyrproject-rtos\n      url-base: {PUBLIC_BASE}zephyrproject-rtos\n"
                "  projects:\n"
                f"    - name: crux\n      remote: crux\n      revision: {crux or self.crux}\n"
                f"{west_commands}"
                f"    - name: {name}\n      remote: zephyrproject-rtos\n      repo-path: zephyr\n"
                f"      revision: {zephyr or self.zephyr}\n"
                f"{allowlist}"
                f"{pinned}"
                "  self:\n    path: product-x\n")

    def test_a_hand_pinned_product_passes_while_its_pins_match(self):
        output = self.assert_pins_pass(self.workspace(self.hand_pinned()))
        self.assertRegex(output, rf"(?m)^CONTRACT crux {self.crux[:12]}$")
        self.assertIn(f"OK zephyr {self.zephyr[:12]}", output)
        self.assertIn(f"OK {self.allowlist[0]} {self.modules[self.allowlist[0]][:12]}", output)
        # Outside Crux's allowlist, but in Zephyr's manifest at Crux's pin.
        self.assertIn(f"OK {OUTSIDE} {self.modules[OUTSIDE][:12]}", output)
        # Only what the workspace holds is reported. A module left out says nothing.
        self.assertNotIn(self.allowlist[1], output)

    def test_a_hand_pinned_product_on_another_zephyr_is_a_mismatch(self):
        result = self.west("crux-pins", cwd=self.workspace(self.hand_pinned(self.other_zephyr)))
        self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn(f"MISMATCH zephyr {self.other_zephyr[:12]} (contract {self.zephyr[:12]})", result.stdout)

    def test_a_hand_pinned_product_gets_the_command_only_by_naming_it(self):
        result = self.west("crux-pins", cwd=self.workspace(self.hand_pinned(commands=False)))
        self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("crux-pins", result.stderr)
        self.assertNotIn("CONTRACT", result.stdout)

    def test_a_hand_pinned_zephyr_must_keep_its_name(self):
        result = self.west("crux-pins", cwd=self.workspace(self.hand_pinned(name="rtos")))
        self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("no zephyr project is pinned", result.stderr)

    def line_repository(self, name):
        """Start a vendor repository: delivery 1.0.0 on line 1.x, with one local change."""
        repository = self.root / f"internal/scm/acme/{name}"
        repository.mkdir(parents=True)
        git(repository, "init", "-q", env=self.env)
        git(repository, "switch", "-q", "-c", "upstream/1.x", env=self.env)
        self.commit_delivery(repository, "1.0.0", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.0.0\n"})
        git(repository, "switch", "-q", "-c", "work-1.x", env=self.env)
        self.commit(repository, {"src/a.c": "a 1.0.0\nlocal fix\n"}, "[acme noup] keep the local fix")
        return repository

    def merge(self, repository, branch, tag):
        git(repository, "switch", "-q", branch, env=self.env)
        git(repository, "merge", "-q", "--no-edit", tag, env=self.env)
        return git(repository, "rev-parse", "HEAD", env=self.env)

    def test_a_fix_delivery_stays_on_its_own_line(self):
        repository = self.line_repository("vendor-lines")
        git(repository, "switch", "-q", "-c", "upstream/2.x", "upstream/1.0.0", env=self.env)
        self.deliver(repository, "2.0.0", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 2.0.0\n", "src/c.c": "c 2.0.0\n"},
                     branch="upstream/2.x")
        git(repository, "switch", "-q", "-c", "work-2.x", "work-1.x", env=self.env)
        git(repository, "merge", "-q", "--no-edit", "upstream/2.0.0", env=self.env)
        line_two = git(repository, "rev-parse", "HEAD", env=self.env)

        self.deliver(repository, "1.0.1", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.0.1\n"})
        released = self.merge(repository, "work-1.x", "upstream/1.0.1")
        git(repository, "tag", "-a", "work/1.0.1-acme1", "-m", "released", released, env=self.env)

        # Line 2 is untouched.
        self.assertEqual(line_two, git(repository, "rev-parse", "work-2.x", env=self.env))
        self.assertEqual("b 2.0.0", git(repository, "show", "work-2.x:src/b.c", env=self.env))
        ancestor = subprocess.run([GIT, "-C", str(repository), "merge-base", "--is-ancestor",
                                   "upstream/1.0.1", "work-2.x"], env=self.env)
        self.assertEqual(1, ancestor.returncode)
        self.assertRegex(git(repository, "describe", "--tags", "--match", "upstream/*", "work-2.x", env=self.env),
                         r"^upstream/2\.0\.0-\d+-g[0-9a-f]+$")

        # A product pinned to line 1 passes, and the local change survives there.
        manifest = self.internal(self.entry("vendor-lines", released, "modules/vendor-lines"))
        workspace = self.workspace(manifest)
        self.assertRegex(self.assert_pins_pass(workspace), rf"(?m)^PRODUCT vendor-lines {released[:12]}$")
        checkout = workspace / "modules/vendor-lines"
        self.assertEqual("a 1.0.0\nlocal fix\n", (checkout / "src/a.c").read_text())
        self.assertEqual("b 1.0.1\n", (checkout / "src/b.c").read_text())
        self.assertFalse((checkout / "src/c.c").exists())

        # The tag on the released SHA is outside upstream/*, so describe still names the delivery.
        # The number counts the local commit and the merge, not local changes.
        self.assertRegex(git(checkout, "describe", "--tags", "--match", "upstream/*", "HEAD", env=self.env),
                         r"^upstream/1\.0\.1-2-g[0-9a-f]+$")
        self.assertEqual("upstream/1.0.1", git(checkout, "describe", "--tags", "--abbrev=0", "--match", "upstream/*",
                                             "HEAD", env=self.env))

        # With its branches gone, the durable ref alone keeps the released SHA fetchable.
        git(repository, "switch", "-q", "upstream/2.x", env=self.env)
        git(repository, "branch", "-q", "-D", "work-1.x", "upstream/1.x", env=self.env)
        self.assert_pins_pass(self.workspace(manifest))

    def test_a_line_branch_cannot_sit_under_a_branch_of_that_name(self):
        repository = Path(tempfile.mkdtemp(dir=self.root))
        git(repository, "init", "-q", env=self.env)
        self.commit(repository, {"a.c": "a"}, "first")
        git(repository, "branch", "upstream", env=self.env)
        refused = subprocess.run([GIT, "-C", str(repository), "branch", "upstream/1.x"], env=self.env,
                                 capture_output=True, text=True)
        self.assertNotEqual(0, refused.returncode)
        git(repository, "branch", "-D", "upstream", env=self.env)
        git(repository, "branch", "upstream/1.x", env=self.env)
        git(repository, "branch", "upstream/2.x", env=self.env)
        git(repository, "branch", "work-1.x", env=self.env)

    def test_a_fix_delivery_on_one_linear_branch_drags_the_tree_back(self):
        repository = self.line_repository("vendor-linear")
        git(repository, "branch", "-q", "-m", "upstream/1.x", "upstream", env=self.env)
        self.deliver(repository, "2.0.0", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 2.0.0\n", "src/c.c": "c 2.0.0\n"},
                     branch="upstream")
        self.merge(repository, "work-1.x", "upstream/2.0.0")
        self.deliver(repository, "1.0.1", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.0.1\n"}, branch="upstream")
        self.merge(repository, "work-1.x", "upstream/1.0.1")
        self.assertEqual("b 1.0.1\n", (repository / "src/b.c").read_text())
        self.assertFalse((repository / "src/c.c").exists())

    def test_the_build_record_holds_a_vendor_project_by_commit_only(self):
        repository = self.line_repository("vendor-record")
        self.deliver(repository, "1.1.0", {"src/a.c": "a 1.0.0\n", "src/b.c": "b 1.1.0\n"})
        merge = self.merge(repository, "work-1.x", "upstream/1.1.0")
        fresh = self.released(self.workspace(self.internal(
            self.entry("vendor-record", merge, "modules/vendor-record"))))
        self.assertRegex(self.assert_pins_pass(fresh), rf"(?m)^PRODUCT vendor-record {merge[:12]}$")
        captured = self.captured_inputs(fresh)
        project = next(entry for entry in captured["west_projects"] if entry["name"] == "vendor-record")
        self.assertEqual(merge, project["git_commit"])
        self.assertIs(False, project["dirty"])
        self.assertNotIn("upstream/1.", json.dumps(captured), "the record names no delivery")
        self.assertEqual("upstream/1.1.0", git(fresh / "modules/vendor-record", "describe", "--tags", "--abbrev=0",
                                             "--match", "upstream/*", "HEAD", env=self.env))

    def test_a_change_the_next_delivery_absorbs_stays_in_the_log_and_leaves_the_diff(self):
        repository = self.line_repository("vendor-absorbed")
        self.deliver(repository, "1.1.0", {"src/a.c": "a 1.0.0\nlocal fix\n", "src/b.c": "b 1.1.0\n"})
        self.merge(repository, "work-1.x", "upstream/1.1.0")
        self.assertEqual("[acme noup] keep the local fix",
                         git(repository, "log", "--no-merges", "--format=%s", "upstream/1.1.0..HEAD", env=self.env))
        self.assertEqual("", git(repository, "diff", "--name-only", "upstream/1.1.0", "HEAD", env=self.env))

    def run_guide_commands(self, marker, directory):
        return subprocess.run(["sh", "-c", guide_commands(marker)], cwd=directory, env=self.env,
                              capture_output=True, text=True)

    def import_with_hash_list(self, files, extra_in_repository=None, add_options=(), link=None):
        """Hash a delivery as received, import it, and return the output of the guide's check."""
        top = Path(tempfile.mkdtemp(dir=self.root))
        received = top / "received"
        repository = top / "repository"
        received.mkdir()
        repository.mkdir()
        for name, content in files.items():
            for base in (received, repository):
                path = base / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(content)
            if link:
                for base in (received, repository):
                    (base / link).symlink_to(name)
        self.assertEqual(0, self.run_guide_commands("sort -k 2 > ../delivery-1.1.0.sha256", received).returncode)
        for name, content in (extra_in_repository or {}).items():
            (repository / name).write_bytes(content)
        git(repository, "init", "-q", env=self.env)
        git(repository, *add_options, "add", "-A", "-f", env=self.env)
        git(repository, "commit", "-q", "-m", "upstream: import delivery 1.1.0", env=self.env)
        git(repository, "tag", "-a", "upstream/1.1.0", "-m", "delivery 1.1.0", env=self.env)
        return self.run_guide_commands("git cat-file blob", repository)

    def test_the_hash_list_check_finds_stray_files_and_changed_line_endings(self):
        files = {"src/a.c": b"a\r\nb\r\n", "src/with space.c": b"c\n", "src/caf\u00e9.c": b"d\n",
                 "lib/vendor.a": b"\x00\x01"}
        clean = self.import_with_hash_list(files)
        self.assertEqual((0, ""), (clean.returncode, clean.stdout), clean.stderr)

        stray = self.import_with_hash_list(files, extra_in_repository={"build.log": b"left behind\n"})
        self.assertNotEqual(0, stray.returncode)
        self.assertIn("build.log", stray.stdout)

        changed = self.import_with_hash_list(files, add_options=("-c", "core.autocrlf=input"))
        self.assertNotEqual(0, changed.returncode)
        self.assertIn("src/a.c", changed.stdout)

    def test_the_hash_list_check_shows_a_symlink_as_a_difference(self):
        result = self.import_with_hash_list({"a.c": b"a\n"}, link="link.c")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("link.c", result.stdout)

    def module_entry(self, name, revision, extra=""):
        return (f"    - name: {name}\n      url: {PUBLIC_BASE}zephyrproject-rtos/{name}\n"
                f"      revision: {revision}\n      path: modules/{name}\n{extra}")

    def test_a_zephyr_patch_release_needs_overrides_for_zephyr_and_each_moved_module(self):
        moved, kept = self.allowlist[:2]
        new_module = self.commit(self.root / f"public/zephyrproject-rtos/{moved}", {"m.txt": "moved"}, "module moved")
        zephyr = self.root / "public/zephyrproject-rtos/zephyr"
        git(zephyr, "switch", "-q", "-c", "v4.4-branch", self.zephyr, env=self.env)
        text = (zephyr / "west.yml").read_text().replace(self.modules[moved], new_module)
        newer = self.commit(zephyr, {"west.yml": text}, "zephyr patch release")
        git(zephyr, "switch", "-q", "main", env=self.env)

        reason = '      userdata:\n        crux-override: "zephyr patch release"\n'

        def manifest(zephyr_extra, module=""):
            entry = (f"    - name: zephyr\n      url: {self.zephyr_url}\n      revision: {newer}\n"
                     f"      import:\n        name-allowlist: [{', '.join(self.allowlist)}]\n{zephyr_extra}{module}")
            return core_manifest().replace("      import: true\n", "      import: true\n" + entry)

        plain = self.west("crux-pins", cwd=self.workspace(manifest("")))
        self.assertNotEqual(0, plain.returncode, plain.stdout + plain.stderr)
        self.assertIn(f"MISMATCH zephyr {newer[:12]} (contract {self.zephyr[:12]})", plain.stdout)
        self.assertIn(f"MISMATCH {moved} {new_module[:12]} (contract {self.modules[moved][:12]})", plain.stdout)

        declared = self.west("crux-pins", cwd=self.workspace(manifest(reason)))
        self.assertNotEqual(0, declared.returncode, declared.stdout + declared.stderr)
        self.assertIn(f"OVERRIDE zephyr {newer[:12]} (contract {self.zephyr[:12]}): zephyr patch release",
                      declared.stdout)
        self.assertIn(f"MISMATCH {moved} {new_module[:12]}", declared.stdout)

        output = self.assert_pins_pass(self.workspace(manifest(reason, self.module_entry(moved, new_module, reason))))
        self.assertIn(f"OVERRIDE zephyr {newer[:12]}", output)
        self.assertIn(f"OVERRIDE {moved} {new_module[:12]} (contract {self.modules[moved][:12]}): zephyr patch release",
                      output)
        self.assertIn(f"OK {kept} {self.modules[kept][:12]}", output)

    def test_a_moved_pin_needs_the_contract_commit_reachable_and_narrow_needs_an_ancestor(self):
        name = self.allowlist[2]
        module = self.root / f"public/zephyrproject-rtos/{name}"
        git(module, "switch", "-q", "--orphan", "sideways", env=self.env)
        sideways = self.commit(module, {"m.txt": "sideways"}, "not a descendant of the contract commit")
        git(module, "switch", "-q", "main", env=self.env)
        reason = '      userdata:\n        crux-override: "moved"\n'
        manifest = core_manifest().replace(
            "      import: true\n", "      import: true\n" + self.module_entry(name, sideways, reason))

        output = self.assert_pins_pass(self.workspace(manifest))
        self.assertIn(f"OVERRIDE {name} {sideways[:12]}", output)

        workspace = self.prepared(manifest)
        self.west("update", "--narrow", cwd=workspace, check=True)
        narrow = self.west("crux-pins", cwd=workspace)
        self.assertNotEqual(0, narrow.returncode, narrow.stdout + narrow.stderr)
        self.assertIn(f"{name}: cannot resolve the contract revision", narrow.stderr)

        # Narrow is fine when the contract commit is an ancestor of the new pin.
        descendant = self.commit(module, {"m.txt": "descendant"}, "descendant of the contract commit")
        workspace = self.prepared(core_manifest().replace(
            "      import: true\n", "      import: true\n" + self.module_entry(name, descendant, reason)))
        self.west("update", "--narrow", cwd=workspace, check=True)
        self.assertIn(f"OVERRIDE {name} {descendant[:12]}", self.assert_pins_pass(workspace))

    def test_a_product_that_imports_only_zephyr_passes_while_its_pins_match(self):
        chosen = [self.allowlist[0], OUTSIDE]
        workspace = self.workspace(self.hand_pinned(modules=[], zephyr_import=chosen))
        output = self.assert_pins_pass(workspace)
        self.assertRegex(output, rf"(?m)^CONTRACT crux {self.crux[:12]}$")
        self.assertIn(f"OK zephyr {self.zephyr[:12]}", output)
        self.assertIn(f"OK {self.allowlist[0]} {self.modules[self.allowlist[0]][:12]}", output)
        self.assertIn(f"OK {OUTSIDE} {self.modules[OUTSIDE][:12]}", output)
        self.assertNotIn(self.allowlist[1], output)
        names = self.active_names(workspace)
        for entry in self.optional:
            with self.subTest(name=entry["name"]):
                self.assertNotIn(entry["name"], names)

    def test_a_product_that_imports_only_zephyr_on_another_zephyr_is_a_mismatch(self):
        manifest = self.hand_pinned(self.other_zephyr, modules=[], zephyr_import=[self.allowlist[0], OUTSIDE])
        result = self.west("crux-pins", cwd=self.workspace(manifest))
        self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn(f"MISMATCH zephyr {self.other_zephyr[:12]} (contract {self.zephyr[:12]})", result.stdout)
        self.assertIn(f"OK {OUTSIDE} {self.modules[OUTSIDE][:12]}", result.stdout)

    def test_an_older_crux_revision_has_no_pin_command(self):
        manifest = self.hand_pinned(crux=self.older_crux, modules=[], zephyr_import=[self.allowlist[0]])
        result = self.west("crux-pins", cwd=self.workspace(manifest))
        self.assertNotEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("crux-pins", result.stderr)
        self.assertNotIn("CONTRACT", result.stdout)


if __name__ == "__main__":
    unittest.main()
