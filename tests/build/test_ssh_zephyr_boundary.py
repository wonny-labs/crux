# SPDX-License-Identifier: Apache-2.0
"""The SSH start is a composition interface that only a platform composition reaches (ADR-0033).

`<crux/ssh_zephyr.h>` and `crux::ssh_zephyr` let a product start and stop the SSH server, with the command
line and SFTP, without a private SSH header and without a wolfSSH type. These checks run on the host without a
Zephyr SDK:

- the header compiles alone and includes no Zephyr, wolfSSL, wolfSSH, vendor, adapter or private header; a
  copy of the header that includes `<zephyr/kernel.h>` or `<wolfssh/ssh.h>` is caught, so the check is not
  vacuous;
- the native-free consumer check (cmake/CruxConsumerBoundary.cmake) rejects every use of the target, by name
  and by path, and accepts the same projects against weakened copies of the guard;
- the target adds the include root and links crux::base only (rule 2 of docs/composition-interfaces.md, with
  the departure that SSH has no portable target);
- the two images that start SSH call the public interface only.
"""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CMAKE = shutil.which("cmake")
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror"]
GUARD = ROOT / "cmake/CruxConsumerBoundary.cmake"
PORT = ROOT / "components/ssh/ports/zephyr"
PUBLIC_INCLUDE = PORT / "include"
HEADER = PUBLIC_INCLUDE / "crux/ssh_zephyr.h"
START = PORT / "crux_ssh_zephyr.c"
COMPOSITION_CMAKE = PORT / "composition.cmake"
BASE_INCLUDE = ROOT / "components/base/include"
ROOTS = [PUBLIC_INCLUDE, BASE_INCLUDE]
REJECTION = "native consumer requirement"
NATIVE_IMAGE = ROOT / "tests/native/management_composition/composition/crux_native_management_ssh.c"
MEASURE_SOURCE = NATIVE_IMAGE.with_name("crux_native_management_ssh_measure.c")
BENCH_IMAGE = ROOT / "tests/zephyr/management_rt1060_compile/src/ssh_target.c"
PUBLIC_FUNCTIONS = {"crux_ssh_start", "crux_ssh_stop", "crux_ssh_host_key_fingerprint"}

USES = """
#include <crux/ssh_zephyr.h>
crux_status_t (*start)(void) = crux_ssh_start;
crux_status_t (*stop)(void) = crux_ssh_stop;
crux_status_t (*fingerprint)(char *, size_t) = crux_ssh_host_key_fingerprint;
int main(void) { char text[CRUX_SSH_FINGERPRINT_SIZE]; return start && stop && fingerprint && text[0] ? 0 : 1; }
"""
# Paths that a header of the interface must not reach, directly or through another header.
NATIVE = re.compile(r"(^|/)(zephyr|wolfssl|wolfssh|wolfcrypt|mbedtls|psa|nxp|cmsis|mcux|fsl|boards?)(/|_|\.h$)")
PRIVATE = re.compile(r"crux_ssh_|_adapter\.h$|_port\.h$|/src/|/adapter/|/access/|/cli/|/sftp/")


def _function(text, name):
    match = re.search(rf"function\({name}\).*?endfunction\(\)", text, re.S)
    return match.group(0) if match else None


_COMPOSITION = _function(COMPOSITION_CMAKE.read_text(), "crux_ssh_zephyr_composition") \
    if COMPOSITION_CMAKE.is_file() else None


def compile_source(source, roots, extra=()):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "tu.c"
        path.write_text(source)
        command = [CC, *FLAGS, *extra, *[arg for root in roots for arg in ("-I", str(root))],
                   "-fsyntax-only", str(path)]
        return subprocess.run(command, capture_output=True, text=True)


def include_problems(roots):
    """Compiles a use of the header with -H and returns what it may not include, or the compiler error."""
    result = compile_source(USES, roots, ["-H"])
    if result.returncode != 0:
        return [result.stderr]
    included = [line.lstrip(". ").strip() for line in result.stderr.splitlines() if line.startswith(".")]
    problems = []
    for path in included:
        posix = Path(path).as_posix()
        if posix.startswith(str(ROOT)):
            if PRIVATE.search(posix.removeprefix(str(ROOT))):
                problems.append("private: " + posix)
        elif NATIVE.search(posix.lower()):
            problems.append("native: " + posix)
    crux = sorted(Path(path).name for path in included if "/crux/" in Path(path).as_posix())
    if crux != ["ssh_zephyr.h", "status.h"]:
        problems.append("Crux headers: " + ", ".join(crux))
    return problems


class PublicHeader(unittest.TestCase):
    def test_the_header_sits_under_the_composition_path_and_compiles_alone(self):
        self.assertEqual(HEADER.relative_to(ROOT).as_posix(),
                         "components/ssh/ports/zephyr/include/crux/ssh_zephyr.h")
        result = compile_source(USES, ROOTS)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_include_set_has_no_native_or_private_header(self):
        self.assertEqual(include_problems(ROOTS), [])
        includes = re.findall(r"^\s*#\s*include\s*(\S+)", HEADER.read_text(), re.M)
        self.assertEqual(includes, ["<crux/status.h>", "<stddef.h>"])

    def test_the_include_check_catches_a_zephyr_or_wolfssh_header(self):
        # The control: copies of the header that include a Zephyr or a wolfSSH header, through stand-ins that
        # exist, so that the copy compiles and only the include check can fail it. The private provider header
        # is the real one.
        for injected in ("zephyr/kernel.h", "wolfssh/ssh.h", "crux_ssh_provider.h"):
            with self.subTest(injected=injected), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                (root / "crux").mkdir()
                stand_in = root / "stand_in"
                (stand_in / Path(injected).parent).mkdir(parents=True, exist_ok=True)
                (stand_in / injected).write_text("/* stand-in */\n")
                if injected.startswith("crux_ssh_"):
                    stand_in = ROOT / "components/ssh/src"
                text = HEADER.read_text().replace("#include <crux/status.h>",
                                                  f"#include <crux/status.h>\n#include <{injected}>")
                self.assertNotEqual(text, HEADER.read_text())
                (root / "crux/ssh_zephyr.h").write_text(text)
                self.assertNotEqual(include_problems([root, BASE_INCLUDE, stand_in]), [], injected)

    def test_it_declares_the_start_the_stop_and_the_fingerprint_and_no_type(self):
        code = re.sub(r"/\*.*?\*/", "", HEADER.read_text(), flags=re.S)
        code = re.sub(r"^#.*$", "", code, flags=re.M)
        self.assertEqual(set(re.findall(r"\b(crux_\w+)\s*\([^;{]*\)\s*;", code)), PUBLIC_FUNCTIONS)
        self.assertNotIn("typedef", code)
        self.assertNotRegex(code, r"\bstruct\b|\bWOLFSSH|\bcrux_ssh_provider_t\b")

    def test_the_header_names_its_tier_the_order_and_the_results(self):
        self.assertRegex(HEADER.read_text().split("#include", 1)[0], r"Status:\s+Experimental")
        text = " ".join(HEADER.read_text().replace("\n *", " ").split())
        for phrase in ("composition interface", "not a portable", "crux::ssh_zephyr", "crux_access_init()",
                       "crux_cli_init()", "thread context", "CRUX_ERR_NOT_READY", "CRUX_ERR_NO_DATA",
                       "ssh.host_key_missing", "CRUX_ERR_INVALID_STATE", "CRUX_ERR_BUSY", "CRUX_ERR_IO",
                       "wipes the buffer"):
            self.assertIn(phrase, text, phrase)

    def test_the_header_states_every_busy_result_and_the_first_start_stack(self):
        text = " ".join(HEADER.read_text().replace("\n *", " ").split())
        # Each of the three calls returns BUSY when it meets any of the others, the fingerprint read included.
        self.assertEqual(text.count("@retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running."),
                         3, text)
        # The first start generates the key and saves the store on the caller's thread and stack.
        for phrase in ("first start", "calling thread", "caller's stack", "not measured"):
            self.assertIn(phrase, text, phrase)

    def test_the_header_states_that_a_later_start_can_repair_the_store(self):
        # crux_credential_key_ensure() copies the active slot over a second slot that lacks the key or is
        # damaged (components/credential/src/credential_store.c, key_acknowledge()), so a later start can write.
        text = " ".join(HEADER.read_text().replace("\n *", " ").split())
        self.assertNotIn("only reads the key", text)
        for phrase in ("A later start reads the key", "other slot", "file write", "If that repair fails"):
            self.assertIn(phrase, text, phrase)

    def test_the_header_states_the_missing_key_event_as_emitted_not_recorded(self):
        # crux_ssh_host_key_load() emits ssh.host_key_missing through crux_security_event_emit(), which drops a
        # record when the ring is full or not initialised (docs/security-event-contract.md, "Admission").
        text = " ".join(HEADER.read_text().replace("\n *", " ").split())
        self.assertNotIn("The store has recorded", text)
        for phrase in ("emits the security event ssh.host_key_missing", "crux_security_event_emit()",
                       "can drop it"):
            self.assertIn(phrase, text, phrase)

    def test_the_header_is_usable_from_c_plus_plus_and_fits_the_column_limit(self):
        text = HEADER.read_text()
        self.assertIn('extern "C" {', text)
        for path in (HEADER, START):
            for number, line in enumerate(path.read_text().splitlines(), 1):
                self.assertLessEqual(len(line), 100, f"{path.name}:{number}")

    def test_the_definition_checks_itself_against_the_declaration_and_includes_no_native_header(self):
        text = START.read_text()
        self.assertIn("#include <crux/ssh_zephyr.h>", text)
        self.assertNotRegex(text, r"#\s*include\s*[<\"](zephyr|wolfssl|wolfssh|mbedtls|psa)/")

    def test_the_public_path_is_unique(self):
        found = sorted(p.relative_to(ROOT).as_posix() for p in ROOT.glob("components/**/ssh_zephyr.h"))
        self.assertEqual(found, ["components/ssh/ports/zephyr/include/crux/ssh_zephyr.h"])


# The mock includes the real definition, so that the target's include root is the real path, and gives the
# one target that it links: crux::base.
PROJECT = f"""cmake_minimum_required(VERSION 3.28)
project(probe LANGUAGES C)
include("@GUARD@")
add_library(crux_base INTERFACE)
add_library(crux::base ALIAS crux_base)
target_include_directories(crux_base INTERFACE "{BASE_INCLUDE}")
include("{COMPOSITION_CMAKE}")
crux_ssh_zephyr_composition()
file(WRITE "${{CMAKE_BINARY_DIR}}/main.c" "int main(void) {{ return 0; }}\\n")
"""
DIRECT_LINK = """add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE crux::base crux::ssh_zephyr)
crux_assert_portable_consumer(app)
"""
USAGE_OF_THE_TARGET = "crux_assert_portable_usage(crux::ssh_zephyr)\n"
USAGE_THROUGH_A_WRAPPER = """add_library(product_ssh INTERFACE)
target_link_libraries(product_ssh INTERFACE crux::ssh_zephyr)
add_library(product::ssh ALIAS product_ssh)
add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE product::ssh)
crux_assert_portable_usage(product::ssh)
"""
SCENARIOS = {"a direct link of a consumer": DIRECT_LINK,
             "the usage check of the target itself": USAGE_OF_THE_TARGET,
             "a transitive wrapper": USAGE_THROUGH_A_WRAPPER}
# Base alone must pass, so the rejection is about the composition target.
PORTABLE_CONSUMER = """add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE crux::base)
crux_assert_portable_consumer(app)
"""


def weaken_demoting_the_error(text):
    return text.replace('message(FATAL_ERROR "native consumer requirement',
                        'message(STATUS "native consumer requirement')


def weaken_dropping_the_zephyr_patterns(text):
    text = text.replace("(zephyr|boards?|soc|", "(boards?|soc|")
    return text.replace('               OR lower MATCHES "(^|/)components/[^/]+/(src|ports|host|zephyr|tests?)(/|$)"\n', "")


WEAKENINGS = {"the error is demoted to a status line": weaken_demoting_the_error,
              "the Zephyr name and port directory patterns are dropped": weaken_dropping_the_zephyr_patterns}


@unittest.skipUnless(CMAKE, "CMake is required")
class CompositionTargetIsRejected(unittest.TestCase):
    def configure(self, body, guard=GUARD):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "CMakeLists.txt").write_text(PROJECT.replace("@GUARD@", str(guard)) + body)
            result = subprocess.run([CMAKE, "-S", str(root), "-B", str(root / "build")],
                                    capture_output=True, text=True)
        return result, result.stdout + result.stderr

    def test_the_mock_carries_the_real_definition_of_the_target(self):
        self.assertIsNotNone(_COMPOSITION)
        result, output = self.configure("")
        self.assertEqual(result.returncode, 0, output)

    def test_a_consumer_of_base_alone_passes(self):
        result, output = self.configure(PORTABLE_CONSUMER)
        self.assertEqual(result.returncode, 0, output)
        self.assertNotIn(REJECTION, output)

    def test_the_guard_rejects_every_use_of_the_composition_target(self):
        for name, body in SCENARIOS.items():
            with self.subTest(scenario=name):
                result, output = self.configure(body)
                self.assertNotEqual(result.returncode, 0, output)
                self.assertIn(REJECTION, output)
                self.assertRegex(output, r"ssh_zephyr|components/ssh/ports/zephyr")

    def test_the_rejection_can_fail_against_a_weakened_guard(self):
        original = GUARD.read_text()
        for weakening, transform in WEAKENINGS.items():
            weakened = transform(original)
            self.assertNotEqual(weakened, original, "the weakening changed nothing: " + weakening)
            with tempfile.TemporaryDirectory() as temporary:
                guard = Path(temporary) / "CruxConsumerBoundary.cmake"
                guard.write_text(weakened)
                for name, body in SCENARIOS.items():
                    with self.subTest(weakening=weakening, scenario=name):
                        result, output = self.configure(body, guard)
                        self.assertEqual(result.returncode, 0, output)


class Target(unittest.TestCase):
    def test_the_target_adds_the_include_root_and_links_base_only(self):
        text = _COMPOSITION or ""
        self.assertIn("add_library(crux_ssh_zephyr_composition INTERFACE)", text)
        self.assertIn("add_library(crux::ssh_zephyr ALIAS crux_ssh_zephyr_composition)", text)
        self.assertIn('"${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"', text)
        linked = {word for entry in re.findall(r"target_link_libraries\(\w+ INTERFACE ([^)]*)\)", text)
                  for word in entry.split()}
        self.assertEqual(linked, {"crux::base"})
        for forbidden in ("zephyr_interface", "wolf", "/src", "/access", "/cli", "/sftp", "PUBLIC",
                          "target_sources", "target_compile", "target_link_options"):
            self.assertNotIn(forbidden, text, forbidden)

    def test_the_server_is_built_only_for_an_image_that_selects_ssh(self):
        text = (PORT / "wolf_ssh_settings.cmake").read_text()
        body = _function(text, "crux_ssh_wolf_settings") or ""
        call = body.find("crux_ssh_zephyr_composition()")
        self.assertGreater(call, 0)
        opening = body.rfind("if(CONFIG_CRUX_SSH)", 0, call)
        self.assertGreater(opening, 0)
        self.assertNotIn("endif()", body[opening:call])
        for needle in ("crux_ssh_server.c", "crux_ssh_zephyr.c", "target_link_libraries(app PRIVATE crux::ssh_zephyr)"):
            index = body.find(needle)
            self.assertGreater(index, opening, needle)


MODULE_CMAKE = ROOT / "zephyr/CMakeLists.txt"
_MODULE_BLOCK = re.search(r"^if\(CONFIG_CRUX_SSH\)\n.*?^endif\(\)\n", MODULE_CMAKE.read_text(), re.M | re.S)

# A stand-in for a Zephyr build: the app target, the interface and generated-header targets and the Kconfig
# values come first, then the module's SSH block, which is the real one, then the wolfSSH module, which adds
# its sources to the application after the Crux module, and last the application's own CMake code.
MODULE_PROJECT = """cmake_minimum_required(VERSION 3.28)
project(module_probe LANGUAGES C)
file(WRITE "${CMAKE_BINARY_DIR}/main.c" "int main(void) { return 0; }\\n")
add_executable(app "${CMAKE_BINARY_DIR}/main.c")
add_library(zephyr_interface INTERFACE)
add_custom_target(zephyr_generated_headers)
add_library(crux_base INTERFACE)
add_library(crux::base ALIAS crux_base)
@SETTINGS@
add_subdirectory(module)
add_library(wolfSSL INTERFACE)
file(WRITE "${CMAKE_BINARY_DIR}/wolfssh/src/ssh.c" "int stand_in;\\n")
target_sources(app PRIVATE "${CMAKE_BINARY_DIR}/wolfssh/src/ssh.c")
@APPLICATION@
function(probe_report)
  get_target_property(links app LINK_LIBRARIES)
  foreach(name crux_ssh_zephyr_composition crux_ssh_start crux_ssh_entries)
    if(TARGET ${name})
      message(STATUS "PROBE target ${name}")
    endif()
  endforeach()
  if(TARGET crux_ssh_start)
    get_target_property(sources crux_ssh_start SOURCES)
    message(STATUS "PROBE start ${sources}")
    get_target_property(definitions crux_ssh_start COMPILE_DEFINITIONS)
    message(STATUS "PROBE start definitions ${definitions}")
  endif()
  get_target_property(wolfcrypt wolfSSL INTERFACE_COMPILE_DEFINITIONS)
  message(STATUS "PROBE wolfcrypt definitions ${wolfcrypt}")
  message(STATUS "PROBE links ${links}")
endfunction()
cmake_language(DEFER CALL probe_report)
"""
SSH_SETTINGS = """set(CONFIG_CRUX_SSH y)
set(CONFIG_CRUX_SSH_CLI y)
set(CONFIG_CRUX_SSH_SFTP y)
set(CONFIG_WOLFSSL y)
set(CONFIG_WOLFSSH y)
set(CONFIG_WOLFSSH_SETTINGS_FILE crux_wolfssh_settings.h)
set(CONFIG_CRUX_SSH_WORKER_STACK_BYTES 8192)
set(CONFIG_CRUX_SSH_LISTENER_STACK_BYTES 4096)
set(CONFIG_CRUX_SSH_WINDOW_BYTES 4096)
set(CONFIG_CRUX_SSH_LISTENER_PRIORITY -1)
set(CONFIG_CRUX_SSH_WORKER_PRIORITY -1)
"""
# Mbed TLS for PSA and TLS, with wolfCrypt for SSH only (ADR-0034), on a secure generator of Zephyr.
# tests/build/test_ssh_crypto_profile.py has the cases of each condition.
MBED_SETTINGS = """set(CONFIG_MBEDTLS y)
set(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS y)
set(CONFIG_WOLFSSL_BUILTIN y)
set(CONFIG_WOLFSSL_CRYPTO_ONLY y)
set(CONFIG_WOLFSSL_AES_CONSTANT_TIME y)
set(CONFIG_TF_PSA_CRYPTO_USER_CONFIG y)
set(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG y)
"""
# What wolfCrypt needs only beside a PSA core of Mbed TLS.
MBED_WOLFCRYPT = {"CUSTOM_RAND_GENERATE_BLOCK=wc_psa_get_random", "WOLFSSL_PSA_NO_AES", "WOLFSSL_PSA_NO_HASH"}
# What tests/native/management_composition/composition/ssh.cmake does: it composes SSH itself, in a function,
# and adds the host key sources to the application.
SELF_COMPOSING_APPLICATION = f"""function(compose_like_the_test_images)
  include("{PORT / 'wolf_ssh_settings.cmake'}")
  crux_ssh_wolf_settings()
  message(STATUS "PROBE application host key sources [${{CRUX_SSH_HOST_KEY_SOURCES}}]")
endfunction()
compose_like_the_test_images()
"""


@unittest.skipUnless(CMAKE and _MODULE_BLOCK, "CMake and the module's SSH block are required")
class ModuleWiring(unittest.TestCase):
    def configure(self, settings, application=""):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "module").mkdir()
            block = _MODULE_BLOCK.group(0).replace("${CMAKE_CURRENT_LIST_DIR}/..", str(ROOT))
            (root / "module/CMakeLists.txt").write_text(block)
            (root / "CMakeLists.txt").write_text(
                MODULE_PROJECT.replace("@SETTINGS@", settings).replace("@APPLICATION@", application))
            result = subprocess.run([CMAKE, "-S", str(root), "-B", str(root / "build")],
                                    capture_output=True, text=True)
        return result, result.stdout + result.stderr

    def test_without_ssh_the_module_builds_nothing_for_it(self):
        result, output = self.configure("")
        self.assertEqual(result.returncode, 0, output)
        self.assertNotIn("PROBE target", output)
        self.assertNotIn("ssh", re.search(r"PROBE links ([^\n]*)", output).group(1).lower())

    def test_an_image_that_selects_ssh_gets_the_start_once_after_every_source(self):
        result, output = self.configure(SSH_SETTINGS)
        self.assertEqual(result.returncode, 0, output)
        for name in ("crux_ssh_zephyr_composition", "crux_ssh_start", "crux_ssh_entries"):
            self.assertIn(f"PROBE target {name}", output)
        start = re.search(r"PROBE start ([^\n]*)", output).group(1)
        for source in ("crux_ssh_server.c", "crux_ssh_zephyr.c", "crux_ssh_host_key.c"):
            self.assertEqual(start.count(source), 1, source)
        self.assertIn("crux::ssh_zephyr", re.search(r"PROBE links ([^\n]*)", output).group(1))

    def test_an_image_that_composes_ssh_itself_is_not_composed_twice(self):
        result, output = self.configure(SSH_SETTINGS, SELF_COMPOSING_APPLICATION)
        self.assertEqual(result.returncode, 0, output)
        # The host key source is built once, in the start, and not again in the application.
        self.assertIn("PROBE application host key sources []", output)
        self.assertEqual(re.search(r"PROBE start ([^\n]*)", output).group(1).count("crux_ssh_host_key.c"), 1)

    def probe(self, output, name):
        return set(re.search(rf"PROBE {name} definitions ([^\n]*)", output).group(1).split(";"))

    def test_the_wolf_profile_creates_ed25519_host_keys_and_keeps_wolfcrypts_own_generator(self):
        result, output = self.configure(SSH_SETTINGS)
        self.assertEqual(result.returncode, 0, output)
        self.assertEqual(self.probe(output, "start"), {"CRUX_SSH_START_HOST_KEY_TYPE=CRUX_SSH_KEY_ED25519"})
        self.assertEqual(self.probe(output, "wolfcrypt") & MBED_WOLFCRYPT, set())

    def test_mbed_tls_with_wolfcrypt_for_ssh_creates_p256_host_keys_and_takes_random_numbers_from_psa(self):
        result, output = self.configure(SSH_SETTINGS + MBED_SETTINGS)
        self.assertEqual(result.returncode, 0, output)
        self.assertEqual(self.probe(output, "start"), {"CRUX_SSH_START_HOST_KEY_TYPE=CRUX_SSH_KEY_ECDSA_P256"})
        self.assertLessEqual(MBED_WOLFCRYPT, self.probe(output, "wolfcrypt"))

    def test_the_settings_apply_the_failing_entropy_source_on_the_driver_route(self):
        # The provider suites include the settings themselves, so the correction does not rest on the module's own
        # call. This project has no Zephyr, so a call that is made stops at its first step, and one that finds the
        # correction applied changes nothing. tests/psa_entropy/test_prepare_entropy.py checks what the call does.
        driver = SSH_SETTINGS + MBED_SETTINGS.replace("CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG",
                                                      "CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY")
        result, output = self.configure(driver)
        self.assertNotEqual(result.returncode, 0, output)
        self.assertIn("crux_mbedtls_fail_closed_entropy", output)
        applied = "set_property(GLOBAL PROPERTY CRUX_MBEDTLS_FAIL_CLOSED_ENTROPY_SOURCE applied)\n"
        result, output = self.configure(driver + applied)
        self.assertEqual(result.returncode, 0, output)

    def test_the_block_refuses_a_plain_mbed_tls_image(self):
        result, output = self.configure(SSH_SETTINGS + "set(CONFIG_MBEDTLS y)\n")
        self.assertNotEqual(result.returncode, 0, output)
        text = " ".join(output.split())
        self.assertIn("SSH needs the Wolf profile, or Mbed TLS as the only TLS stack", text)
        self.assertIn("CONFIG_WOLFSSL_CRYPTO_ONLY=y", text)

    def test_an_image_that_only_adds_the_provider_sources_is_checked_too(self):
        # A test image without CONFIG_CRUX_SSH does not reach the module's block (tests/zephyr/ssh_provider).
        settings = SSH_SETTINGS.replace("set(CONFIG_CRUX_SSH y)\n", "")
        for mbed, accepted in ((MBED_SETTINGS, True), ("set(CONFIG_MBEDTLS y)\n", False)):
            with self.subTest(accepted=accepted):
                result, output = self.configure(settings + mbed, SELF_COMPOSING_APPLICATION)
                self.assertEqual(result.returncode == 0, accepted, output)
                if not accepted:
                    self.assertIn("CONFIG_WOLFSSL_CRYPTO_ONLY=y", " ".join(output.split()))


class Images(unittest.TestCase):
    """The two images that start SSH reach it through the public interface only."""

    def code(self, path):
        return re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)

    def test_the_images_include_the_public_header_and_no_private_start_header(self):
        for path in (NATIVE_IMAGE, BENCH_IMAGE):
            with self.subTest(image=path.name):
                code = self.code(path)
                self.assertIn("#include <crux/ssh_zephyr.h>", code)
                for private in ("crux_ssh_access.h", "crux_ssh_callbacks.h", "crux_ssh_cli.h",
                                "crux_ssh_provider.h", "crux_ssh_server.h", "crux_ssh_wolf_provider.h",
                                "wolfssh/"):
                    self.assertNotIn(private, code, private)

    def test_the_images_call_only_the_public_functions(self):
        for path in (NATIVE_IMAGE, BENCH_IMAGE):
            with self.subTest(image=path.name):
                called = set(re.findall(r"\b(crux_ssh_\w+)\s*\(", self.code(path)))
                self.assertTrue(called, path)
                self.assertLessEqual(called, PUBLIC_FUNCTIONS)
                self.assertIn("crux_ssh_start", called)

    def test_the_native_sim_measurement_is_a_separate_test_only_source(self):
        # The SSH-MEASURE line reads the provider's stack probe, a private test hook. It lives in its own
        # source, which only the declared native_sim test image adds, so the start stays on the public
        # interface.
        self.assertTrue(MEASURE_SOURCE.is_file(), MEASURE_SOURCE)
        self.assertIn("crux_ssh_wolf_test_stack_used(", self.code(MEASURE_SOURCE))
        self.assertIn("crux_native_management_ssh_measure.c", (MEASURE_SOURCE.parent / "ssh.cmake").read_text())


if __name__ == "__main__":
    unittest.main()
