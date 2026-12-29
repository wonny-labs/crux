# SPDX-License-Identifier: Apache-2.0
"""Check scripts/ci/jenkins/build-dev-image.sh, which builds the development images that the Publish
stage of the root Jenkinsfile sends to Azure Artifacts (docs/ci.md#azure-artifacts).

The rules held here:

- it builds the starter image with the steps of tests/framework/template/run.sh, which also verify the
  signature, and installs the Zephyr SDK before the board build,
- it hands on the signed application, the MCUboot image and a README only: no key, ELF or map,
- the README names the commit and the board and says that the images must not be programmed,
- a failed step hands on nothing.

The script runs in a temporary copy with stubs for the build steps; nothing is compiled.
"""
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/build-dev-image.sh"
OUT = "build/publish/images"

RUN = """\
#!/usr/bin/env bash
set -eu
echo "run.sh $1 $2 board=${CRUX_TEMPLATE_BOARD:-} cc=${CC:-unset} python=$(command -v python3)" >> "$STUB_LOG"
[[ "$1" != "${STUB_FAIL:-}" ]] || exit 1
if [[ "$1" == board ]]; then
    mkdir -p "$2/build/signed/app/zephyr" "$2/build/signed/mcuboot/zephyr"
    echo app > "$2/build/signed/app/zephyr/zephyr.signed.bin"
    echo elf > "$2/build/signed/app/zephyr/zephyr.elf"
    echo boot > "$2/build/signed/mcuboot/zephyr/zephyr.bin"
fi
"""
SDK = '#!/usr/bin/env bash\necho "install-sdk.sh $1" >> "$STUB_LOG"\n'
# python3 -m venv FOLDER makes a folder with a pip that only logs.
PYTHON = """\
#!/usr/bin/env bash
set -eu
mkdir -p "$3/bin"
printf '#!/usr/bin/env bash\\necho "pip $*" >> "$STUB_LOG"\\n' > "$3/bin/pip"
printf '#!/usr/bin/env bash\\n' > "$3/bin/python3"
chmod +x "$3/bin/pip" "$3/bin/python3"
"""


def executable(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(path.stat().st_mode | stat.S_IEXEC)


class BuildDevImageTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.repo = self.root / "crux"
        target = self.repo / "scripts/ci/jenkins/build-dev-image.sh"
        target.parent.mkdir(parents=True)
        shutil.copy(SCRIPT, target)
        executable(self.repo / "tests/framework/template/run.sh", RUN)
        executable(self.repo / "scripts/ci/install-sdk.sh", SDK)
        executable(self.root / "bin/python3", PYTHON)
        self.log = self.root / "log"
        self.log.write_text("")
        self.git("init", "--quiet")
        self.git("add", "scripts", "tests")
        self.git("-c", "user.name=t", "-c", "user.email=t@localhost", "commit", "--quiet", "-m", "x")

    def git(self, *args):
        return subprocess.run(["git", "-C", str(self.repo), *args], check=True, capture_output=True, text=True).stdout

    def run_script(self, *args, **env):
        full = {key: value for key, value in os.environ.items() if not key.startswith("CRUX_")}
        full.update(PATH=f"{self.root / 'bin'}:/usr/bin:/bin", STUB_LOG=str(self.log), CC="clang-18", CXX="clang++-18")
        full.update(env)
        return subprocess.run(["bash", "scripts/ci/jenkins/build-dev-image.sh", *args], cwd=self.repo, env=full,
                              capture_output=True, text=True)

    def test_the_steps_run_in_order_with_the_pinned_tools_and_the_default_compiler(self):
        result = self.run_script(OUT)
        self.assertEqual(0, result.returncode, result.stderr)
        folder = self.root / "dev-image"
        python = self.root / ".crux-tools/bin/python3"
        board = "mimxrt1060_evk@B/mimxrt1062/qspi"
        self.assertEqual(["pip install --disable-pip-version-check -r scripts/ci/requirements-tools.txt",
                          f"run.sh workspace {folder} board={board} cc=unset python={python}",
                          f"install-sdk.sh {folder}/zephyr",
                          f"run.sh board {folder} board={board} cc=unset python={python}"],
                         self.log.read_text().splitlines())

    def test_only_the_two_images_and_the_readme_are_handed_on(self):
        stale = self.repo / OUT / "old.bin"
        stale.parent.mkdir(parents=True)
        stale.write_text("old\n")
        self.assertEqual(0, self.run_script(OUT).returncode)
        self.assertEqual(["README.txt", "app.signed.bin", "mcuboot.bin"],
                         sorted(path.name for path in (self.repo / OUT).iterdir()))
        self.assertEqual("app\n", (self.repo / OUT / "app.signed.bin").read_text())
        self.assertEqual("boot\n", (self.repo / OUT / "mcuboot.bin").read_text())

    def test_the_readme_names_the_build_and_forbids_programming(self):
        self.assertEqual(0, self.run_script(OUT, CRUX_TEMPLATE_BOARD="other_board").returncode)
        text = (self.repo / OUT / "README.txt").read_text()
        self.assertIn(self.git("rev-parse", "HEAD").strip(), text)
        self.assertIn("other_board", text)
        self.assertIn("Never program", text)
        self.assertIn("published development key", text)

    def test_a_failed_step_hands_on_nothing(self):
        for step in ["workspace", "board"]:
            with self.subTest(step=step):
                self.assertNotEqual(0, self.run_script(OUT, STUB_FAIL=step).returncode)
                self.assertFalse((self.repo / OUT).exists())

    def test_usage(self):
        for args in [(), ("a", "b")]:
            with self.subTest(args=args):
                result = self.run_script(*args)
                self.assertEqual(2, result.returncode)
                self.assertIn("Usage:", result.stderr)


if __name__ == "__main__":
    unittest.main()
