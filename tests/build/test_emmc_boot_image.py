#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the eMMC first-stage image tool and the eMMC boot composition files.

docs/boot-emmc-boot-path.md is the design. zephyr/boot/make_emmc_boot_image.py turns the binary
of a non-XIP MCUboot, whose Zephyr boot header has its IVT at 0x400, into the device image that the
boot ROM reads from an eMMC. Every image here is built in memory in the layout that the pinned
Zephyr writes (soc/nxp/imxrt/imxrt10xx/soc.c, soc/nxp/imxrt/boot_header.ld): it is not an image
from a build, and nothing here shows what a boot ROM accepts. The output is checked with
tests/target/check_hab_structure.py, which shares this file's reading of the HAB structures.

The composition file rules read the four files of the eMMC composition with the standard library,
because host.yml runs this directory without west. The cross-build is
scripts/test-boot-composition-emmc.sh.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/make_emmc_boot_image.py"
CHECKER = REPO / "tests/target/check_hab_structure.py"
FILES = REPO / "zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc"
PAGE = REPO / "docs/boot-emmc-boot-path.md"
SCRIPT = REPO / "scripts/test-boot-composition-emmc.sh"

BASE = 0x20210000
IVT_OFFSET = 0x400
ROM_START_OFFSET = 0x2000
SECTOR = 512


def load_module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def zephyr_image(base=BASE, ivt_offset=IVT_OFFSET, program=12345, ram_size=0x3940, dcd_length=256,
                 dcd_offset=None, self_ptr=None, csf=0, entry=None):
    """A binary in the layout of a non-XIP Zephyr build with the i.MX RT boot header.

    Bytes 0 to 0x1ff hold a FlexSPI configuration block, the IVT is at ivt_offset, the boot data
    and the DCD follow it, and the vector table is at ROM_START_OFFSET. The boot data length is
    ram_size, standing in for Zephyr's _image_ram_size, which does not cover the code.
    """
    size = ROM_START_OFFSET + program
    data = bytearray(size)
    data[0:4] = b"FCFB"
    data[4:SECTOR] = bytes((i * 7) & 0xFF for i in range(4, SECTOR))
    boot_data = ivt_offset + 0x20
    dcd = boot_data + 0x10 if dcd_offset is None else dcd_offset
    struct.pack_into(">BHB", data, ivt_offset, 0xD1, 0x20, 0x41)
    struct.pack_into("<IIIIIII", data, ivt_offset + 4,
                     base + ROM_START_OFFSET if entry is None else entry, 0, base + dcd, base + boot_data,
                     base + ivt_offset if self_ptr is None else self_ptr, csf, 0)
    struct.pack_into("<IIII", data, boot_data, base, ram_size, 0, 0xFFFFFFFF)
    struct.pack_into(">BHB", data, dcd, 0xD2, dcd_length, 0x41)
    data[ROM_START_OFFSET:ROM_START_OFFSET + 8] = struct.pack("<II", base + 0x8000, base + ROM_START_OFFSET + 0x101)
    return bytes(data)


def zephyr_config(**overrides):
    values = {
        "CONFIG_NXP_IMXRT_BOOT_HEADER": "y",
        "CONFIG_DEVICE_CONFIGURATION_DATA": "y",
        "CONFIG_IMAGE_VECTOR_TABLE_OFFSET": "0x400",
        "CONFIG_ROM_START_OFFSET": "0x2000",
        "CONFIG_SRAM_BASE_ADDRESS": "0x20210000",
        "CONFIG_SRAM_SIZE": "447",
    }
    values.update(overrides)
    lines = ["# CONFIG_XIP is not set"]
    lines += [f"{key}={value}" for key, value in values.items() if value is not None]
    return "\n".join(lines) + "\n"


def app_config(**overrides):
    values = {
        "CONFIG_SRAM_BASE_ADDRESS": "0x80000000",
        "CONFIG_SRAM_SIZE": "32768",
    }
    values.update(overrides)
    return "\n".join(f"{key}={value}" for key, value in values.items()) + "\n"


def mcuboot_layout_config(**overrides):
    values = {
        "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START": "0x80000000",
        "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE": "33554432",
    }
    values.update(overrides)
    extra = "\n".join(f"{key}={value}" for key, value in values.items())
    return zephyr_config() + extra + "\n"


class ToolCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_module(TOOL, "make_emmc_boot_image")
        cls.checker = load_module(CHECKER, "check_hab_structure_for_emmc")

    def make(self, data, config=None, **kwargs):
        parsed = self.tool.parse_config(config) if config is not None else None
        return self.tool.make_image(data, config=parsed, **kwargs)

    def refused(self, data, config=None, **kwargs):
        with self.assertRaises(self.tool.ImageError) as caught:
            self.make(data, config, **kwargs)
        return str(caught.exception)


class MakeImageTest(ToolCase):
    def test_the_output_passes_the_structure_checker_for_emmc(self):
        image = self.make(zephyr_image(), zephyr_config())
        report = self.checker.check_hab_structure(image, "emmc", "absent", dcd="present")
        self.assertTrue(report["ok"], self.checker.format_report(report))

    def test_the_boot_data_length_covers_the_whole_padded_image(self):
        image = self.make(zephyr_image())
        self.assertEqual(0, len(image) % SECTOR)
        self.assertGreaterEqual(len(image), len(zephyr_image()))
        start, length, plugin = struct.unpack_from("<III", image, IVT_OFFSET + 0x20)
        self.assertEqual((BASE, len(image), 0), (start, length, plugin))

    def test_the_bytes_before_the_ivt_are_cleared(self):
        image = self.make(zephyr_image())
        self.assertEqual(bytes(IVT_OFFSET), image[:IVT_OFFSET])

    def test_everything_from_the_ivt_on_is_kept(self):
        source = zephyr_image()
        image = self.make(source)
        boot_data_length = slice(IVT_OFFSET + 0x24, IVT_OFFSET + 0x28)
        unchanged = bytearray(source)
        unchanged[boot_data_length] = image[boot_data_length]
        self.assertEqual(bytes(unchanged[IVT_OFFSET:]), image[IVT_OFFSET:len(source)])
        self.assertEqual(bytes(len(image) - len(source)), image[len(source):])

    def test_running_the_tool_twice_gives_the_same_image(self):
        once = self.make(zephyr_image())
        self.assertEqual(once, self.make(once))

    def test_an_image_already_on_a_sector_boundary_is_not_padded(self):
        source = zephyr_image(program=SECTOR * 10)
        self.assertEqual(len(source), len(self.make(source)))

    def test_a_nor_image_with_its_ivt_at_0x1000_is_refused(self):
        message = self.refused(zephyr_image(ivt_offset=0x1000))
        self.assertIn("0x400", message)

    def test_a_self_pointer_that_disagrees_with_the_boot_data_start_is_refused(self):
        self.assertIn("self", self.refused(zephyr_image(self_ptr=BASE + 0x1400)))

    def test_a_dcd_that_ends_beyond_the_first_4_kb_is_refused(self):
        self.assertIn("4 KB", self.refused(zephyr_image(dcd_offset=0xF00, dcd_length=0x200)))

    def test_a_dcd_over_the_documented_maximum_is_refused(self):
        self.assertIn("1768", self.refused(zephyr_image(dcd_length=1772)))

    def test_an_image_that_already_carries_a_csf_is_refused(self):
        self.assertIn("CSF", self.refused(zephyr_image(csf=BASE + 0x3000)))

    def test_an_entry_outside_the_image_is_refused(self):
        self.assertIn("entry", self.refused(zephyr_image(entry=BASE + 0x100000)))

    def test_an_image_over_the_boot_partition_size_is_refused(self):
        source = zephyr_image()
        self.assertIn("--max-size", self.refused(source, max_size=len(source) - 1))
        self.make(source, max_size=len(self.make(source)))

    def test_an_image_over_the_rom_maximum_of_32_mib_is_refused(self):
        source = zephyr_image(program=32 * 1024 * 1024)
        self.assertIn("32 MiB", self.refused(source))


class ConfigCrossCheckTest(ToolCase):
    def test_an_xip_build_is_refused(self):
        config = zephyr_config().replace("# CONFIG_XIP is not set", "CONFIG_XIP=y")
        self.assertIn("CONFIG_XIP", self.refused(zephyr_image(), config))

    def test_another_ivt_offset_in_the_configuration_is_refused(self):
        config = zephyr_config(CONFIG_IMAGE_VECTOR_TABLE_OFFSET="0x1000")
        self.assertIn("CONFIG_IMAGE_VECTOR_TABLE_OFFSET", self.refused(zephyr_image(), config))

    def test_a_build_without_the_boot_header_is_refused(self):
        config = zephyr_config(CONFIG_NXP_IMXRT_BOOT_HEADER=None)
        self.assertIn("CONFIG_NXP_IMXRT_BOOT_HEADER", self.refused(zephyr_image(), config))

    def test_a_build_without_a_dcd_is_refused(self):
        config = zephyr_config(CONFIG_DEVICE_CONFIGURATION_DATA=None)
        self.assertIn("CONFIG_DEVICE_CONFIGURATION_DATA", self.refused(zephyr_image(), config))

    def test_a_ram_base_that_differs_from_the_boot_data_start_is_refused(self):
        config = zephyr_config(CONFIG_SRAM_BASE_ADDRESS="0x20200000")
        self.assertIn("CONFIG_SRAM_BASE_ADDRESS", self.refused(zephyr_image(), config))

    def test_an_image_larger_than_the_ram_region_is_refused(self):
        config = zephyr_config(CONFIG_SRAM_SIZE="8")
        self.assertIn("CONFIG_SRAM_SIZE", self.refused(zephyr_image(), config))


class LayoutTest(ToolCase):
    def layout(self, mcuboot=None, app=None, image_size=None):
        return self.tool.check_layout(self.tool.parse_config(mcuboot or mcuboot_layout_config()),
                                      self.tool.parse_config(app or app_config()), image_size)

    def test_the_reference_layout_has_no_problem(self):
        self.assertEqual([], self.layout(image_size=0x10000))

    def test_an_executable_window_over_the_bootloader_ram_is_a_problem(self):
        mcuboot = mcuboot_layout_config(CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START="0x20200000",
                                        CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE="131072")
        problems = self.layout(mcuboot, app_config(CONFIG_SRAM_BASE_ADDRESS="0x20200000", CONFIG_SRAM_SIZE="128"))
        self.assertTrue(any("overlap" in problem for problem in problems), problems)

    def test_an_application_outside_the_executable_window_is_a_problem(self):
        problems = self.layout(app=app_config(CONFIG_SRAM_BASE_ADDRESS="0x20000000", CONFIG_SRAM_SIZE="128"))
        self.assertTrue(any("window" in problem for problem in problems), problems)

    def test_an_image_larger_than_the_bootloader_ram_is_a_problem(self):
        problems = self.layout(image_size=448 * 1024)
        self.assertTrue(any("image" in problem for problem in problems), problems)

    def test_a_missing_value_is_a_problem_and_not_a_crash(self):
        problems = self.layout(app="CONFIG_SRAM_SIZE=1\n")
        self.assertTrue(any("CONFIG_SRAM_BASE_ADDRESS" in problem for problem in problems), problems)


class CommandLineTest(ToolCase):
    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = self.tool.main(argv)
        return code, out.getvalue() + err.getvalue()

    def test_make_writes_an_image_that_the_checker_accepts(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, config, output = Path(tmp, "zephyr.bin"), Path(tmp, ".config"), Path(tmp, "out.bin")
            source.write_bytes(zephyr_image())
            config.write_text(zephyr_config())
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output)])
            self.assertEqual(0, code, text)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(0, self.checker.main(["check", str(output), "--medium", "emmc", "--csf", "absent",
                                                       "--dcd", "present"]))

    def test_make_exits_1_and_writes_nothing_on_a_refused_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, output = Path(tmp, "zephyr.bin"), Path(tmp, "out.bin")
            source.write_bytes(zephyr_image(ivt_offset=0x1000))
            code, text = self.run_main(["make", str(source), "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertFalse(output.exists())

    def test_layout_exits_0_on_the_reference_values_and_1_on_an_overlap(self):
        with tempfile.TemporaryDirectory() as tmp:
            mcuboot, app = Path(tmp, "mcuboot.config"), Path(tmp, "app.config")
            mcuboot.write_text(mcuboot_layout_config())
            app.write_text(app_config())
            argv = ["layout", "--mcuboot-config", str(mcuboot), "--app-config", str(app)]
            self.assertEqual(0, self.run_main(argv)[0])
            app.write_text(app_config(CONFIG_SRAM_BASE_ADDRESS="0x20210000", CONFIG_SRAM_SIZE="64"))
            self.assertEqual(1, self.run_main(argv)[0])

    def test_an_unreadable_file_is_a_usage_error(self):
        self.assertEqual(2, self.run_main(["make", "/nonexistent/zephyr.bin", "-o", "/nonexistent/out"])[0])


def read(name):
    return (FILES / name).read_text(encoding="utf-8")


def conf_lines(name):
    return [line.strip() for line in read(name).splitlines() if line.strip() and not line.startswith("#")]


def node_reg(text, label):
    match = re.search(r"\b%s:\s*[\w@-]+\s*\{[^}]*?reg\s*=\s*<\s*(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s*>" % label, text)
    if not match:
        raise AssertionError(f"no reg for {label}")
    return int(match.group(1), 16), int(match.group(2), 16)


class CompositionFilesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_module(TOOL, "make_emmc_boot_image")

    def test_the_four_files_exist(self):
        for name in ("mcuboot.conf", "mcuboot.overlay", "app.conf", "app.overlay"):
            self.assertTrue((FILES / name).is_file(), name)

    def test_mcuboot_is_built_to_run_from_ram_with_the_emmc_ivt_offset_and_a_dcd(self):
        lines = conf_lines("mcuboot.conf")
        for line in ("CONFIG_XIP=n", "CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400",
                     "CONFIG_DEVICE_CONFIGURATION_DATA=y", "CONFIG_NXP_IMX_EXTERNAL_SDRAM=y"):
            self.assertIn(line, lines)

    def test_mcuboot_reads_its_slots_through_the_flash_disk_driver(self):
        lines = conf_lines("mcuboot.conf")
        for line in ("CONFIG_CRUX_FLASH_DISK=y", "CONFIG_CRUX_MMC_CACHE_FLUSH=y", "CONFIG_DISK_DRIVER_MMC=y",
                     "CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512"):
            self.assertIn(line, lines)
        self.assertNotIn("CONFIG_CRUX_FLASH_DISK_READ_ONLY=y", lines)
        overlay = read("mcuboot.overlay")
        self.assertRegex(overlay, r"zephyr,flash-controller\s*=\s*&emmc_flash\s*;")

    def test_both_images_put_the_same_slots_on_the_flash_disk_node(self):
        slots = []
        for name in ("mcuboot.overlay", "app.overlay"):
            text = read(name)
            disk = text.index('compatible = "crux,flash-disk"')
            for label in ("slot0_partition", "slot1_partition"):
                self.assertGreater(text.index(f"{label}:"), disk, f"{label} is not under the flash-disk node in {name}")
                self.assertIn(f"/delete-node/ &{label};", text, name)
            slots.append((node_reg(text, "slot0_partition"), node_reg(text, "slot1_partition")))
        self.assertEqual(slots[0], slots[1])
        page = int(re.search(r"erase-block-size\s*=\s*<(\d+)>", read("mcuboot.overlay")).group(1))
        (start0, size0), (start1, size1) = slots[0]
        for value in (start0, size0, start1, size1):
            self.assertEqual(0, value % page)
        self.assertLessEqual(start0 + size0, start1)

    def test_mcuboot_names_the_flash_disk_as_its_flash_so_that_xip_is_not_selected(self):
        # FLASH_MCUX_FLEXSPI_XIP selects XIP whenever zephyr,flash sits under FlexSPI
        # (soc/nxp/common/Kconfig.flexspi_xip), which would override CONFIG_XIP=n.
        self.assertRegex(read("mcuboot.overlay"), r"zephyr,flash\s*=\s*&emmc_flash\s*;")
        # The application keeps the NOR: imgtool takes --align from its zephyr,flash.
        self.assertNotRegex(read("app.overlay"), r"zephyr,flash\s*=")

    def test_the_sector_count_is_set_for_the_slot_size_and_page(self):
        # MCUboot derives it only from a soc-nv-flash ancestor, which the driver node is not.
        conf = dict(line.split("=", 1) for line in conf_lines("mcuboot.conf"))
        overlay = read("mcuboot.overlay")
        page = int(re.search(r"erase-block-size\s*=\s*<(\d+)>", overlay).group(1))
        slot = max(node_reg(overlay, "slot0_partition")[1], node_reg(overlay, "slot1_partition")[1])
        self.assertEqual("n", conf["CONFIG_BOOT_MAX_IMG_SECTORS_AUTO"])
        self.assertEqual(slot // page, int(conf["CONFIG_BOOT_MAX_IMG_SECTORS"]))

    def test_the_flash_disk_node_has_address_0_like_a_device_that_is_not_memory_mapped(self):
        # MCUboot's flash_device_base() adds the partition's reg to the reg of the partition's
        # grandparent (DT_FIXED_PARTITION_ADDR), so the driver node needs an address. As for an
        # SPI NOR on its chip select, it is 0 under a parent with #size-cells = <0>.
        for name in ("mcuboot.overlay", "app.overlay"):
            text = read(name)
            self.assertRegex(text, r"#size-cells = <0>;\s*\n\s*emmc_flash: flash-disk@0 \{\s*\n\s*reg = <0>;", name)

    def test_the_bootloader_ram_window_and_retained_region_are_disjoint(self):
        overlay = read("mcuboot.overlay")
        conf = dict(line.split("=", 1) for line in conf_lines("mcuboot.conf"))
        ram = node_reg(overlay, "mcuboot_sram")
        retained = node_reg(overlay, "retained_sram")
        window = (int(conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START"], 16),
                  int(conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE"]))
        self.assertEqual([], self.tool.find_overlaps({"bootloader RAM": ram, "retained region": retained,
                                                       "executable window": window}))
        self.assertRegex(overlay, r"zephyr,sram\s*=\s*&mcuboot_sram\s*;")
        self.assertGreaterEqual(ram[0], 0x20210000, "the low 64 KiB of OCRAM2 must stay free")

    def test_the_application_shares_the_retained_region_and_writes_no_confirmed_image(self):
        self.assertEqual(node_reg(read("mcuboot.overlay"), "retained_sram"),
                         node_reg(read("app.overlay"), "retained_sram"))
        lines = conf_lines("app.conf")
        self.assertIn("CONFIG_MCUBOOT_GENERATE_CONFIRMED_IMAGE=n", lines)
        self.assertIn("CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT=y", lines)

    def test_the_overlays_say_the_image_must_not_be_programmed_to_an_evkb(self):
        for name in ("mcuboot.overlay", "app.overlay"):
            self.assertIn("must not be programmed", read(name), name)


class PageAndScriptTest(unittest.TestCase):
    def test_the_page_names_the_tool_the_files_and_the_script_that_exist(self):
        page = PAGE.read_text(encoding="utf-8")
        for path in (TOOL, FILES, SCRIPT, CHECKER):
            self.assertIn(str(path.relative_to(REPO)), page)
            self.assertTrue(path.exists(), path)

    def test_the_script_runs_the_tool_the_checker_and_imgtool(self):
        script = SCRIPT.read_text(encoding="utf-8")
        for needle in ("make_emmc_boot_image.py", " make ", " layout ", "check_hab_structure.py",
                       "--medium emmc", "imgtool.py\" verify", "-p always"):
            self.assertIn(needle, script)


if __name__ == "__main__":
    unittest.main()
