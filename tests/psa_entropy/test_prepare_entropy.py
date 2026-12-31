#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the generated Mbed TLS entropy source against the pinned Zephyr source, the CMake
function that puts it in place of the original, and the images that the Crux module applies it to."""
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
ZEPHYR = Path(os.environ.get("ZEPHYR_BASE", ROOT.parent / "zephyr"))
SPEC = importlib.util.spec_from_file_location("prepare_entropy", ROOT / "scripts/prepare-mbedtls-entropy.py")
PREPARE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PREPARE)
CALL = "get_random_data(output, output_size, "


class GeneratedEntropySourceTests(unittest.TestCase):
    def test_only_the_fallback_flag_changes(self):
        original = (ZEPHYR / PREPARE.RELATIVE_SOURCE).read_text()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "zephyr_entropy.c"
            metadata = PREPARE.prepare(ZEPHYR, output)
            generated = output.read_text()
        self.assertEqual(metadata["generated_sha256"], PREPARE.PATCHED_SHA256)
        self.assertEqual(original.count(CALL + "true)"), 1)
        self.assertEqual(generated.count(CALL + "false)"), 1)
        self.assertNotIn(CALL + "true)", generated)
        # The external-RNG route keeps its Kconfig-controlled flag, which refuses the sys_rand_get() fallback.
        self.assertIn("IS_ENABLED(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG)", generated)
        removed = [line for line in original.splitlines() if line not in generated.splitlines()]
        self.assertEqual(removed, ["\tif (get_random_data(output, output_size, true) < 0) {"])

    def test_a_drifted_upstream_source_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            drifted = work / "zephyr" / PREPARE.RELATIVE_SOURCE
            drifted.parent.mkdir(parents=True)
            drifted.write_text((ZEPHYR / PREPARE.RELATIVE_SOURCE).read_text() + "/* drift */\n")
            output = work / "generated" / "zephyr_entropy.c"
            with self.assertRaisesRegex(ValueError, "Unsupported upstream"):
                PREPARE.prepare(work / "zephyr", output)
            self.assertFalse(output.exists())

    def test_output_inside_the_zephyr_checkout_is_refused(self):
        with self.assertRaisesRegex(ValueError, "outside the Zephyr checkout"):
            PREPARE.prepare(ZEPHYR, ZEPHYR / "build" / "zephyr_entropy.c")


# A stand-in for a Zephyr image: a copy of the pinned source in <zephyr>/modules/mbedtls, compiled
# by stand-in libraries there, and an application that calls crux_mbedtls_fail_closed_entropy()
# from its own directory and from a module directory. Only configuration runs, so no Zephyr headers
# are needed.
MBEDTLS_CMAKE = """\
foreach(library IN LISTS STANDIN_OWNERS)
    add_library(${library} STATIC other.c)
    if(NOT STANDIN_NO_OWNER)
        target_sources(${library} PRIVATE zephyr_entropy.c)
    endif()
endforeach()
"""
MODULE_CMAKE = """\
include("${CRUX_ROOT}/cmake/CruxMbedtlsEntropy.cmake")
crux_mbedtls_fail_closed_entropy()
"""
APP_CMAKE = """\
cmake_minimum_required(VERSION 3.20)
project(standin C)
add_subdirectory("${ZEPHYR_BASE}/modules/mbedtls" mbedtls)
include("${CRUX_ROOT}/cmake/CruxMbedtlsEntropy.cmake")
set(module 0)
foreach(caller IN LISTS STANDIN_CALLS)
    if(caller STREQUAL "app")
        crux_mbedtls_fail_closed_entropy()
    else()
        math(EXPR module "${module} + 1")
        add_subdirectory(module module-${module})
    endif()
endforeach()
foreach(library IN LISTS STANDIN_OWNERS)
    get_target_property(sources ${library} SOURCES)
    get_target_property(source_dir ${library} SOURCE_DIR)
    foreach(source IN LISTS sources)
        get_filename_component(absolute "${source}" ABSOLUTE BASE_DIR "${source_dir}")
        file(APPEND "${CMAKE_BINARY_DIR}/sources.txt" "${library} ${absolute}\\n")
    endforeach()
endforeach()
"""


class FailClosedEntropyFunctionTests(unittest.TestCase):
    def configure(self, calls=("app",), owners=("mbedtls_standin",), route=True, no_owner=False,
                  drift=False):
        """Configure the stand-in image.

        Return the CMake result, {library: [source paths]} and the original source's path."""
        work = Path(tempfile.mkdtemp(prefix="crux-entropy-cmake-")).resolve()
        self.addCleanup(shutil.rmtree, work, ignore_errors=True)
        mbedtls = work / "zephyr" / "modules" / "mbedtls"
        mbedtls.mkdir(parents=True)
        original = (ZEPHYR / PREPARE.RELATIVE_SOURCE).read_text()
        (mbedtls / "zephyr_entropy.c").write_text(original + ("/* drift */\n" if drift else ""))
        (mbedtls / "other.c").write_text("int standin_other;\n")
        (mbedtls / "CMakeLists.txt").write_text(MBEDTLS_CMAKE)
        app = work / "app"
        (app / "module").mkdir(parents=True)
        (app / "CMakeLists.txt").write_text(APP_CMAKE)
        (app / "module" / "CMakeLists.txt").write_text(MODULE_CMAKE)
        build = work / "build"
        command = [
            "cmake", "-S", str(app), "-B", str(build),
            f"-DZEPHYR_BASE={work / 'zephyr'}",
            f"-DCRUX_ROOT={ROOT}",
            f"-DPYTHON_EXECUTABLE={sys.executable}",
            f"-DSTANDIN_CALLS={';'.join(calls)}",
            f"-DSTANDIN_OWNERS={';'.join(owners)}",
            f"-DSTANDIN_NO_OWNER={'ON' if no_owner else 'OFF'}",
        ]
        if route:
            command.append("-DCONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY=y")
        result = subprocess.run(command, capture_output=True, text=True)
        sources = {}
        listing = build / "sources.txt"
        if listing.exists():
            for line in listing.read_text().splitlines():
                library, path = line.split(" ", 1)
                sources.setdefault(library, []).append(Path(path))
        return result, sources, (mbedtls / "zephyr_entropy.c").resolve()

    def assert_one_corrected_copy(self, result, sources, original):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        compiled = sources["mbedtls_standin"]
        entropy = [path for path in compiled if path.name == "zephyr_entropy.c"]
        self.assertEqual(len(entropy), 1, compiled)
        self.assertNotEqual(entropy[0].resolve(), original)
        corrected = entropy[0].read_text()
        self.assertEqual(corrected.count(CALL + "false)"), 1)
        self.assertNotIn(CALL + "true)", corrected)
        self.assertIn("other.c", [path.name for path in compiled])

    def test_a_single_call_compiles_one_corrected_copy(self):
        self.assert_one_corrected_copy(*self.configure(calls=("app",)))

    def test_a_second_call_in_the_same_directory_configures(self):
        self.assert_one_corrected_copy(*self.configure(calls=("app", "app")))

    def test_a_second_call_from_a_module_directory_configures(self):
        self.assert_one_corrected_copy(*self.configure(calls=("app", "module")))

    def test_a_first_call_from_a_module_directory_and_a_second_from_the_application_configure(self):
        self.assert_one_corrected_copy(*self.configure(calls=("module", "app")))

    def test_another_route_fails_configuration(self):
        result, _, _ = self.configure(route=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY", result.stderr)

    def test_a_drifted_upstream_source_fails_configuration(self):
        result, _, _ = self.configure(drift=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Unsupported upstream", result.stderr)

    def test_no_owning_library_fails_configuration(self):
        result, _, _ = self.configure(no_owner=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("No library compiles", result.stderr)

    def test_two_owning_libraries_fail_configuration(self):
        result, _, _ = self.configure(owners=("mbedtls_standin", "mbedtls_second"))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Expected exactly one library", result.stderr)


# A stand-in for a Zephyr image with the repository's own module file, zephyr/CMakeLists.txt. As in
# Zephyr, the modules are subdirectories of the Zephyr directory, which the application adds, and
# their order follows the workspace. The application itself never names the correction, and no Crux
# service is selected, so only the random source decides. tests/zephyr/web_compile checks a real image.
MODULE_ZEPHYR_CMAKE = """\
foreach(name IN LISTS STANDIN_MODULES)
    if(name STREQUAL "crux")
        add_subdirectory("${CRUX_ROOT}/zephyr" "${CMAKE_BINARY_DIR}/modules/crux")
    else()
        add_subdirectory(modules/mbedtls "${CMAKE_BINARY_DIR}/modules/mbedtls")
    endif()
endforeach()
"""
MODULE_APP_CMAKE = """\
cmake_minimum_required(VERSION 3.20)
project(standin C)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/sources.txt"
    CONTENT "$<JOIN:$<TARGET_PROPERTY:mbedtls_standin,SOURCES>,\\n>\\n")
add_subdirectory("${ZEPHYR_BASE}" zephyr)
"""


class ModuleAppliesTheCorrectionTests(unittest.TestCase):
    def configure(self, *settings, modules=("mbedtls", "crux"), drift=False):
        """Configure the stand-in image. Return the CMake result, the sources and the original's path."""
        work = Path(tempfile.mkdtemp(prefix="crux-entropy-module-")).resolve()
        self.addCleanup(shutil.rmtree, work, ignore_errors=True)
        mbedtls = work / "zephyr" / "modules" / "mbedtls"
        mbedtls.mkdir(parents=True)
        (work / "zephyr" / "CMakeLists.txt").write_text(MODULE_ZEPHYR_CMAKE)
        original = (ZEPHYR / PREPARE.RELATIVE_SOURCE).read_text()
        (mbedtls / "zephyr_entropy.c").write_text(original + ("/* drift */\n" if drift else ""))
        (mbedtls / "other.c").write_text("int standin_other;\n")
        (mbedtls / "CMakeLists.txt").write_text(MBEDTLS_CMAKE)
        app = work / "app"
        app.mkdir()
        (app / "CMakeLists.txt").write_text(MODULE_APP_CMAKE)
        build = work / "build"
        result = subprocess.run([
            "cmake", "-S", str(app), "-B", str(build),
            f"-DZEPHYR_BASE={work / 'zephyr'}",
            f"-DCRUX_ROOT={ROOT}",
            f"-DPYTHON_EXECUTABLE={sys.executable}",
            f"-DSTANDIN_MODULES={';'.join(modules)}",
            "-DSTANDIN_OWNERS=mbedtls_standin",
            *(f"-D{setting}" for setting in settings),
        ], capture_output=True, text=True)
        listing = build / "sources.txt"
        sources = [mbedtls / line for line in listing.read_text().split()] if listing.exists() else []
        return result, sources, mbedtls / "zephyr_entropy.c"

    def entropy_source(self, result, sources):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("other.c", [path.name for path in sources])
        entropy = [path for path in sources if path.name == "zephyr_entropy.c"]
        self.assertEqual(len(entropy), 1, sources)
        return entropy[0]

    def assert_corrected(self, result, sources, original):
        source = self.entropy_source(result, sources)
        self.assertNotEqual(source, original)
        self.assertEqual(source.read_text().count(CALL + "false)"), 1)
        self.assertNotIn(CALL + "true)", source.read_text())

    ROUTE = "CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY=y"

    def test_an_image_with_no_crux_service_compiles_the_corrected_copy(self):
        self.assert_corrected(*self.configure(self.ROUTE))

    def test_an_image_with_no_entropy_driver_configures_with_a_warning(self):
        result, sources, original = self.configure(self.ROUTE)
        self.assert_corrected(result, sources, original)
        self.assertIn("CMake Warning", result.stderr)
        self.assertIn("The image has no entropy driver", result.stderr)

    def test_an_image_with_an_entropy_driver_configures_without_a_warning(self):
        result, sources, original = self.configure(self.ROUTE, "CONFIG_ENTROPY_HAS_DRIVER=y")
        self.assert_corrected(result, sources, original)
        self.assertNotIn("The image has no entropy driver", result.stderr)

    def test_the_order_of_the_modules_does_not_matter(self):
        # A west workspace whose manifest repository is Crux adds the Crux module before Mbed TLS.
        self.assert_corrected(*self.configure(self.ROUTE, modules=("crux", "mbedtls")))

    def test_a_drifted_upstream_source_fails_configuration(self):
        result, _, _ = self.configure(self.ROUTE, drift=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Unsupported upstream", result.stderr)

    def test_an_image_on_another_route_keeps_the_original(self):
        result, sources, original = self.configure("CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y")
        self.assertEqual(self.entropy_source(result, sources), original)

    def test_the_control_keeps_the_original_on_native_sim(self):
        result, sources, original = self.configure(
            self.ROUTE, "CRUX_MBEDTLS_ENTROPY_CONTROL=ON", "CONFIG_BOARD_NATIVE_SIM=y")
        self.assertEqual(self.entropy_source(result, sources), original)

    def test_the_control_is_refused_on_any_other_board(self):
        result, _, _ = self.configure(self.ROUTE, "CRUX_MBEDTLS_ENTROPY_CONTROL=ON")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("CRUX_MBEDTLS_ENTROPY_CONTROL", result.stderr)


if __name__ == "__main__":
    unittest.main()
