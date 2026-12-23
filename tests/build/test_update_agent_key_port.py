# SPDX-License-Identifier: Apache-2.0
"""The key port of the update agent, a public header that the product implements (ADR-0004 decision C3).

Crux declares two functions in <crux/update_agent_key_port.h>, and the product defines them to supply the
public keys that verify an image. The target crux::update_agent_key_port gives the header alone, without
the agent's own interface. These checks run on the host. They compile the header and a product's
definitions against it, and configure the real port definition over stand-ins for Zephyr's targets.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
COMPONENT = ROOT / "components/update_agent"
INCLUDE = COMPONENT / "ports/zephyr/include"
PUBLIC = INCLUDE / "crux/update_agent_key_port.h"
PRIVATE = COMPONENT / "ports/zephyr/update_agent_zephyr.h"
CC = os.environ.get("CC", "cc")
CMAKE = shutil.which("cmake")
FLAGS = ["-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Wmissing-prototypes"]
FUNCTIONS = ["crux_update_zephyr_public_key", "crux_update_zephyr_standby_public_key"]
# A product's source: the public header and nothing else of the agent.
PRODUCT = """
#include <crux/update_agent_key_port.h>

static const uint8_t active[CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE] = {0x04};

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    *key = active;
    *length = sizeof(active);
    return true;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    (void)key;
    (void)length;
    return false;
}
"""
CONSUMER = f"""cmake_minimum_required(VERSION 3.28)
project(update_agent_key_port_consumer LANGUAGES C)
foreach(name IN ITEMS crux_image_state_api crux_image_state_zephyr zephyr_interface MCUBOOT_BOOTUTIL
        crux_service_priority_placement)
    add_library(${{name}} INTERFACE)
endforeach()
add_library(crux::image_state ALIAS crux_image_state_api)
function(zephyr_append_cmake_library)
endfunction()
set(CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS y)
add_subdirectory("{COMPONENT}/ports/zephyr" update_agent)
add_library(product OBJECT product.c)
target_link_libraries(product PRIVATE @TARGET@)
target_compile_options(product PRIVATE -Wall -Wextra -Wmissing-prototypes -Werror)
"""


def code(text):
    """C text without its comments and preprocessor lines."""
    return re.sub(r"^#.*$", "", re.sub(r"/\*.*?\*/", "", text, flags=re.S), flags=re.M)


def compile_source(source, *extra):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "tu.c"
        path.write_text(source)
        return subprocess.run([CC, *FLAGS, *extra, "-I", str(INCLUDE), "-fsyntax-only", str(path)],
                              capture_output=True, text=True)


class Header(unittest.TestCase):
    def test_a_product_defines_both_functions_with_this_header_only(self):
        result = compile_source(PRODUCT)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_a_definition_with_another_signature_is_refused(self):
        for name in FUNCTIONS:
            with self.subTest(function=name):
                wrong = PRODUCT.replace(f"bool {name}(", f"int {name}(")
                self.assertNotEqual(wrong, PRODUCT)
                result = compile_source(wrong)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("conflicting types", result.stderr)

    def test_it_declares_the_two_functions_and_nothing_else(self):
        declared = re.findall(r"\b(crux_\w+)\s*\([^;{]*\)\s*;", code(PUBLIC.read_text()))
        self.assertEqual(declared, FUNCTIONS)

    def test_it_includes_only_standard_headers(self):
        self.assertEqual(re.findall(r"^#include\s+(\S+)", PUBLIC.read_text(), re.M),
                         ["<stdbool.h>", "<stddef.h>", "<stdint.h>"])

    def test_it_names_its_tier_and_works_from_cxx(self):
        text = PUBLIC.read_text()
        self.assertRegex(text.split("*/\n#ifndef", 1)[0], r"Status:\s+Experimental")
        self.assertIn('extern "C" {', text)

    def test_the_private_header_takes_the_functions_from_the_public_one(self):
        text = PRIVATE.read_text()
        self.assertIn("#include <crux/update_agent_key_port.h>", text)
        self.assertEqual(re.findall(r"\b(crux_\w+)\s*\([^;{]*\)\s*;", code(text)),
                         ["crux_update_zephyr_record_reset"])
        self.assertNotIn("define CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE", text)


@unittest.skipUnless(CMAKE, "cmake is not installed")
class Target(unittest.TestCase):
    def build(self, target, source):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path / "CMakeLists.txt").write_text(CONSUMER.replace("@TARGET@", target))
            (path / "product.c").write_text(source)
            result = subprocess.run([CMAKE, "-S", folder, "-B", str(path / "build")],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            return subprocess.run([CMAKE, "--build", str(path / "build"), "--target", "product"],
                                  capture_output=True, text=True)

    def test_a_product_that_links_the_target_defines_the_functions(self):
        result = self.build("crux::update_agent_key_port", PRODUCT)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_the_target_does_not_give_the_agents_own_interface(self):
        result = self.build("crux::update_agent_key_port", "#include <crux/update_agent.h>\n" + PRODUCT)
        self.assertNotEqual(result.returncode, 0)
        self.assertRegex(result.stdout + result.stderr, r"crux/update_agent\.h' file not found|"
                                                        r"crux/update_agent\.h: No such file")

    def test_the_agent_target_does_not_give_the_key_port(self):
        result = self.build("crux::update_agent", PRODUCT)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("update_agent_key_port.h", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
