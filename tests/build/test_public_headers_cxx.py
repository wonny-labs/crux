"""Every public C header that declares functions gives them C language linkage in C++.

A C++ translation unit includes each public header under framework/include/crux/,
components/*/include/crux/ and components/*/ports/*/include/crux/, then declares each of the
header's functions again with extern "C". C++ refuses a second declaration with a different
language linkage ([dcl.link]), so a header without the extern "C" guard fails here. The check runs
on the host with `c++ -fsyntax-only` and needs no Zephyr build.
"""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CXX = os.environ.get("CXX", "c++")
FLAGS = ["-std=c++17", "-Wall", "-Wextra", "-Werror"]

HEADERS = sorted([*ROOT.glob("framework/include/crux/*.h"),
                  *ROOT.glob("components/*/include/crux/*.h"),
                  *ROOT.glob("components/*/ports/*/include/crux/*.h")])
# The include roots, and the Linux ports that hold the native types some headers include.
ROOTS = sorted({path.parents[1] for path in HEADERS}
               | {path.parent for path in ROOT.glob("components/*/ports/linux/*_native_types.h")})
# The definition that a header's usage target gives its consumers, and that the header requires.
DEFINITIONS = {"update_agent_service.h": ["-DCRUX_UPDATE_AGENT_SERVICE=1"]}
# Headers that include native Zephyr headers, which a host compiler cannot read.
NATIVE = re.compile(r"#\s*include\s*<(zephyr|wolf|mbedtls|psa)/")


def declared_functions(text):
    """The names of the functions a header declares, without comments and preprocessor lines."""
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    code = re.sub(r"^\s*#(?:[^\n]*\\\n)*[^\n]*$", "", code, flags=re.M)
    # A name, its parameters and a semicolon; "type (*name)(...)" is a function pointer, not a call.
    return sorted(set(re.findall(r"\b(crux_\w+)\s*\((?!\s*\*)[^;{}]*\)\s*;", code)))


def compile_cxx(source, definitions=()):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "tu.cpp"
        path.write_text(source)
        command = [CXX, *FLAGS, *definitions, *[arg for root in ROOTS for arg in ("-I", str(root))],
                   "-fsyntax-only", str(path)]
        return subprocess.run(command, capture_output=True, text=True)


class PublicHeadersFromCxx(unittest.TestCase):
    def test_the_glob_finds_the_framework_headers(self):
        names = {path.name for path in HEADERS}
        self.assertTrue({"app.h", "app_management.h", "framework.h"} <= names, names)

    def test_each_declared_function_has_c_language_linkage(self):
        checked = 0
        for header in HEADERS:
            text = header.read_text()
            functions = declared_functions(text)
            if not functions or NATIVE.search(text):
                continue
            include = header.relative_to(header.parents[1]).as_posix()
            redeclared = "".join(f'extern "C" decltype({name}) {name};\n' for name in functions)
            with self.subTest(header=header.relative_to(ROOT).as_posix()):
                result = compile_cxx(f"#include <{include}>\n{redeclared}",
                                     DEFINITIONS.get(header.name, ()))
                self.assertEqual(result.returncode, 0, result.stderr)
            checked += 1
        self.assertGreater(checked, 0)


if __name__ == "__main__":
    unittest.main()
