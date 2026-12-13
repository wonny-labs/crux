# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-assert-live.py, which keeps assert() live in every host test target.

A source under tests/ that reaches <assert.h> or <cassert> must be compiled with -UNDEBUG as the
last NDEBUG option, so a Release build (-DNDEBUG) keeps its assertions. Each case writes a small
tree and a compile_commands.json for it. Only the standard library is used.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-assert-live.py"

ASSERT_SOURCE = "#include <assert.h>\nint main(void) { assert(1); return 0; }\n"
PLAIN_SOURCE = "int main(void) { return 0; }\n"
RELEASE = ["-O3", "-DNDEBUG"]


class CheckAssertLiveTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "repo"
        self.build = self.root / "build/linux/release"
        self.build.mkdir(parents=True)
        self.entries = []

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def compile(self, name, target, flags, text=ASSERT_SOURCE, arguments=False):
        """Add one compile command, in CMake's order: definitions, build-type flags, target options."""
        source = self.write(name, text)
        output = f"tests/CMakeFiles/{target}.dir/{Path(name).name}.o"
        argv = ["/usr/bin/cc", *flags, "-o", output, "-c", str(source)]
        entry = {"directory": str(self.build), "file": str(source), "output": output}
        if arguments:
            entry["arguments"] = argv
        else:
            entry["command"] = " ".join(argv)
        self.entries.append(entry)

    def check(self, *extra):
        database = self.build / "compile_commands.json"
        database.write_text(json.dumps(self.entries))
        return subprocess.run([sys.executable, str(SCRIPT), "--root", str(self.root), *extra, str(database)],
                              capture_output=True, text=True, check=False)

    def assert_passes(self):
        result = self.check()
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def assert_fails(self, *expected):
        result = self.check()
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        for text in expected:
            self.assertIn(text, result.stdout + result.stderr)

    def test_undef_after_release_define_passes(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-Wall", "-UNDEBUG"])
        self.assert_passes()

    def test_undef_in_a_debug_build_passes(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", ["-O0", "-g", "-UNDEBUG"])
        self.assert_passes()

    def test_missing_undef_in_a_release_build_fails(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-Wall"])
        self.assert_fails("tests/gpio/host_test.c", "crux_gpio_host_tests", "-UNDEBUG")

    def test_missing_undef_in_a_debug_build_fails(self):
        """CI builds Debug, which has no -DNDEBUG; the target would still lose assert() in Release."""
        self.compile("tests/spi/src/spi_test.c", "crux_spi_tests", ["-O0", "-g"])
        self.assert_fails("tests/spi/src/spi_test.c", "crux_spi_tests")

    def test_undef_before_define_fails(self):
        self.compile("tests/i2c/src/i2c_test.c", "crux_i2c_tests", ["-UNDEBUG", *RELEASE])
        self.assert_fails("tests/i2c/src/i2c_test.c", "crux_i2c_tests")

    def test_separate_option_arguments_count(self):
        self.compile("tests/a/ok.c", "ok_test", ["-D", "NDEBUG", "-U", "NDEBUG"], arguments=True)
        self.compile("tests/b/bad.c", "bad_test", ["-U", "NDEBUG", "-DNDEBUG=1"], arguments=True)
        self.assert_fails("tests/b/bad.c", "bad_test")
        result = self.check()
        self.assertNotIn("tests/a/ok.c", result.stdout + result.stderr)

    def test_cassert_counts(self):
        self.compile("tests/x/probe.cpp", "probe_test", RELEASE, text="#include <cassert>\n")
        self.assert_fails("tests/x/probe.cpp", "probe_test")

    def test_assert_through_a_quoted_header_fails(self):
        self.write("tests/file_service/service_test.h", "#pragma once\n#include <assert.h>\n")
        self.compile("tests/file_service/paths.c", "file_service_paths", RELEASE,
                     text='#include "service_test.h"\nint main(void) { return 0; }\n')
        self.assert_fails("tests/file_service/paths.c", "file_service_paths")

    def test_assert_through_an_include_directory_fails(self):
        self.write("tests/support/include/check.h", "#include <assert.h>\n")
        self.compile("tests/web/route_test.c", "web_route", [*RELEASE, f"-I{self.root}/tests/support/include"],
                     text='#include "check.h"\n')
        self.assert_fails("tests/web/route_test.c", "web_route")

    def test_source_without_assert_is_not_checked(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-UNDEBUG"])
        self.compile("tests/gpio/fake.c", "crux_gpio_fake", RELEASE, text=PLAIN_SOURCE)
        self.assert_passes()

    def test_sources_outside_tests_are_not_checked(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-UNDEBUG"])
        self.compile("components/gpio/src/gpio.c", "crux_gpio", RELEASE)
        self.compile("build/linux/release/_deps/mbedtls-src/library/x.c", "mbedcrypto", RELEASE)
        self.assert_passes()

    def test_a_database_without_checked_sources_is_an_error(self):
        self.compile("components/gpio/src/gpio.c", "crux_gpio", RELEASE)
        self.assertEqual(2, self.check().returncode)

    def save(self, name):
        """Write the entries so far as the database of a separate build, and start a new one."""
        database = self.root / "build" / name / "compile_commands.json"
        database.parent.mkdir(parents=True, exist_ok=True)
        database.write_text(json.dumps(self.entries))
        self.entries = []
        return database

    def run_check(self, *databases):
        return subprocess.run([sys.executable, str(SCRIPT), "--root", str(self.root), *map(str, databases)],
                              capture_output=True, text=True, check=False)

    def test_a_database_without_assert_users_passes_beside_one_with_them(self):
        """The preset build and a consumer build are checked together; one consumer may use no assert()."""
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-UNDEBUG"])
        preset = self.save("linux/release")
        self.compile("tests/serial_consumer/src/stub.c", "serial_consumer_stub", RELEASE, text=PLAIN_SOURCE)
        consumer = self.save("serial-consumer")
        result = self.run_check(preset, consumer)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_a_failure_in_a_second_database_fails(self):
        self.compile("tests/gpio/host_test.c", "crux_gpio_host_tests", [*RELEASE, "-UNDEBUG"])
        preset = self.save("linux/release")
        self.compile("tests/logging_consumer/host/main.c", "logging_consumer", RELEASE)
        consumer = self.save("logging-consumer")
        result = self.run_check(preset, consumer)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("tests/logging_consumer/host/main.c (target logging_consumer)", result.stderr)

    def test_databases_without_any_assert_user_are_an_error(self):
        self.compile("tests/a/stub.c", "a_stub", RELEASE, text=PLAIN_SOURCE)
        first = self.save("a")
        self.compile("tests/b/stub.c", "b_stub", RELEASE, text=PLAIN_SOURCE)
        second = self.save("b")
        self.assertEqual(2, self.run_check(first, second).returncode)

    def test_a_missing_database_is_an_error(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "--root", str(self.root),
                                 str(self.build / "missing.json")], capture_output=True, text=True, check=False)
        self.assertEqual(2, result.returncode)


class CheckHostWiringTest(unittest.TestCase):
    def test_check_host_runs_the_check_on_the_preset_database(self):
        """CI runs scripts/check-host.sh for host-debug and host-sanitize, so the check runs on both."""
        text = (REPO / "scripts/check-host.sh").read_text()
        call = 'python3 "$repo/scripts/check-assert-live.py" "$repo/build/linux/${host_preset#host-}/compile_commands.json"'
        self.assertIn(call, text)
        self.assertGreater(text.index(call), text.index("cmake --build --preset"))


STUB = """#!/bin/sh
printf '%s\\n' "$(basename "$0") $*" >> "$STUB_LOG"
if [ "$(basename "$0")" = python3 ]; then exit "${STUB_PYTHON_STATUS:-0}"; fi
exit 0
"""


class ConsumerRunnerWiringTest(unittest.TestCase):
    """The logging, serial and system consumers build outside the preset, so their runners run the check.

    Stub cmake, ctest and python3 record each call; the runner runs in --host-only mode, as CI runs it.
    """

    RUNNERS = ("logging", "serial", "system")

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.bin = Path(folder.name) / "bin"
        self.bin.mkdir()
        for tool in ("cmake", "ctest", "python3"):
            stub = self.bin / tool
            stub.write_text(STUB)
            stub.chmod(0o755)
        self.log = Path(folder.name) / "calls.log"
        self.repo = subprocess.run(["git", "rev-parse", "--show-toplevel"], cwd=REPO, capture_output=True,
                                   text=True, check=True).stdout.strip()

    def run_runner(self, name, python_status=0):
        self.log.write_text("")
        env = {**os.environ, "PATH": f"{self.bin}{os.pathsep}{os.environ['PATH']}",
               "STUB_LOG": str(self.log), "STUB_PYTHON_STATUS": str(python_status)}
        result = subprocess.run(["bash", str(REPO / f"scripts/test-{name}.sh"), "--host-only"], cwd=REPO, env=env,
                                capture_output=True, text=True, check=False)
        return result, self.log.read_text().splitlines()

    def test_runner_checks_its_consumer_database_after_ctest(self):
        for name in self.RUNNERS:
            with self.subTest(runner=name):
                result, calls = self.run_runner(name)
                self.assertEqual(0, result.returncode, result.stdout + result.stderr)
                check = (f"python3 {self.repo}/scripts/check-assert-live.py "
                         f"{self.repo}/build/{name}-consumer/compile_commands.json")
                self.assertIn(check, calls)
                ctest = next(index for index, call in enumerate(calls) if call.startswith("ctest "))
                self.assertGreater(calls.index(check), ctest)

    def test_a_failing_check_fails_the_runner(self):
        for name in self.RUNNERS:
            with self.subTest(runner=name):
                result, calls = self.run_runner(name, python_status=1)
                self.assertTrue(any("check-assert-live.py" in call for call in calls), calls)
                self.assertNotEqual(0, result.returncode)


if __name__ == "__main__":
    unittest.main()
