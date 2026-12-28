#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Make image.elf.xz.b64 and crux_cli_commands.tsv, the saved image of tests/build/test_cli_commands.py.

    CRUX_ELF_CC=<sdk>/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-gcc \\
        python3 tests/build/fixtures/cli_commands/make_image.py

The image is a small Arm ELF file with debug information. It holds the command registry and the built-in
commands of components/cli and the two modules below, linked by tests/build/cli_commands_support.py. It is no
Zephyr image and cannot run. It is compressed text because it is only test data. Read the new list in the
diff before you commit it. The saved files were made with GCC 14.3.0 of Zephyr SDK 1.0.1.
"""
import base64
import lzma
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
import cli_commands_support as support  # noqa: E402

BOTH = "CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH"


def main():
    compiler = support.elf_compiler()
    if compiler is None:
        raise SystemExit("set CRUX_ELF_CC to a compiler that links ELF files")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp).resolve() / "image"
        # No path of this machine goes into the image.
        toolchain = Path(compiler).resolve().parents[1]
        flags = ["-g", f"-ffile-prefix-map={support.ROOT}=.", f"-ffile-prefix-map={folder}=.",
                 f"-ffile-prefix-map={toolchain}=toolchain"]
        project = support.Project(folder, compiler, flags=flags)
        project.module("pump", project.product, "pump",
                       support.command("pump show", 'CRUX_CLI_PERMISSION("app.read")', 1, 1, BOTH),
                       support.command("pump start", 'CRUX_CLI_PERMISSION("app.write")', 1, 2))
        project.module("sample", project.crux / "components/cli", "crux_sample",
                       support.command("sample show", flags=f"{BOTH} | CRUX_CLI_FLAG_FORCED_CHANGE_OK"),
                       support.command("sample set", 'CRUX_CLI_PERMISSION("sample.write")', 0, 8,
                                       "CRUX_CLI_CHANNEL_SSH | CRUX_CLI_FLAG_INTERACTIVE"))
        image = project.image(whole=["pump", "sample"]).read_bytes()
        if any(str(path).encode() in image for path in (support.ROOT, folder, toolchain, Path.home())):
            raise SystemExit("the image holds a path of this machine")
        check = support.load_check()
        status = check.main(project.arguments("--ssh"))
        if status != 0:
            raise SystemExit(status)
        listed = (project.build / "crux_cli_commands.tsv").read_bytes()
    text = base64.encodebytes(lzma.compress(image, preset=9 | lzma.PRESET_EXTREME)).decode("ascii")
    (HERE / "image.elf.xz.b64").write_text(text, encoding="ascii")
    (HERE / "crux_cli_commands.tsv").write_bytes(listed)


if __name__ == "__main__":
    main()
