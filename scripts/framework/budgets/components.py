#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Print the ROM and RAM bytes of one build per area, as an advisory Markdown table.

Reads ``rom.json`` and ``ram.json``, which Zephyr's ``rom_report`` and ``ram_report`` targets
write into the build folder (Zephyr ``cmake/reports/CMakeLists.txt``, ``--json <report>.json``).
Each holds ``{"symbols": <tree>, "total_size": N}``; the tree comes from ``generate_any_tree()``
in ``scripts/footprint/size_report``. Its top nodes are ``(no paths)``, ``ZEPHYR_BASE``,
``OUTPUT_DIR``, ``/``, ``WORKSPACE`` and ``(hidden)``; below them the node names follow the source
path, then the symbol.

Areas:

* each ``<crux>/components/<name>``, ``<crux>/framework`` and the rest of Crux (``<crux> (other)``);
* every other workspace folder by its top folders: three under ``modules/`` (the layout of
  Zephyr's own west.yml, such as ``modules/crypto/mbedtls``), else two (``bootloader/mcuboot``);
* Zephyr, the build folder, files outside the workspace, ``(no paths)`` and ``(hidden)``.

Each terminal node (a node without children) counts once, in one area. The script reads and
prints only; it always exits 0, because the table is advisory. No image, ELF or map file is read
or uploaded.
"""

import argparse
import json
import pathlib
import sys

ZEPHYR = "Zephyr (ZEPHYR_BASE)"
OUTPUT = "Build folder (OUTPUT_DIR)"
OUTSIDE = "Outside the workspace (/)"
NO_PATHS = "(no paths)"
HIDDEN = "(hidden)"
TOP_NODES = {"ZEPHYR_BASE": ZEPHYR, "OUTPUT_DIR": OUTPUT, "/": OUTSIDE, NO_PATHS: NO_PATHS, HIDDEN: HIDDEN}


def _leaves(node, path=()):
    """Yield (path of names below node, size) for every terminal node under node."""
    children = node.get("children")
    if not children:
        yield path, node["size"]
        return
    for child in children:
        yield from _leaves(child, path + (child["name"],))


def _workspace_area(parts, crux_dir):
    # parts ends with the source file and the symbol name.
    if parts and parts[0] == crux_dir:
        rest = parts[1:]
        if len(rest) > 3 and rest[0] == "components":
            return "components/" + rest[1]
        if len(rest) > 2 and rest[0] == "framework":
            return "framework"
        return crux_dir + " (other)"
    depth = 3 if parts and parts[0] == "modules" else 2
    return "/".join(parts[:min(depth, max(len(parts) - 2, 1))])


def areas(report, crux_dir="crux"):
    """Return {area: bytes} for one size_report JSON document."""
    root = report["symbols"]
    names = {child["name"] for child in root.get("children", [])}
    # size_report hangs the paths from the root when every source is under ZEPHYR_BASE.
    collapsed = not names & {"ZEPHYR_BASE", "OUTPUT_DIR", "/", "WORKSPACE"}
    result = {}
    for top in root.get("children", []):
        for parts, size in _leaves(top):
            name = top["name"]
            if name in (NO_PATHS, HIDDEN):
                area = name
            elif collapsed:
                area = ZEPHYR
            elif name == "WORKSPACE":
                area = _workspace_area(parts, crux_dir)
            else:
                area = TOP_NODES.get(name, OUTSIDE)
            result[area] = result.get(area, 0) + size
    return result


def _order(area, rom, ram, crux_dir):
    if area.startswith("components/"):
        rank = 0
    elif area == "framework":
        rank = 1
    elif area == crux_dir + " (other)":
        rank = 2
    else:
        rank = 3
    return rank, -rom.get(area, 0), -ram.get(area, 0), area


def table(rom_report, ram_report, crux_dir="crux"):
    """Return the Markdown table of both reports, with their totals and any difference."""
    rom = areas(rom_report, crux_dir)
    ram = areas(ram_report, crux_dir)
    lines = ["| Area | ROM (B) | RAM (B) |", "|---|---:|---:|"]
    for area in sorted(set(rom) | set(ram), key=lambda a: _order(a, rom, ram, crux_dir)):
        lines.append(f"| {area} | {rom.get(area, 0)} | {ram.get(area, 0)} |")
    lines.append(f"| Total | {sum(rom.values())} | {sum(ram.values())} |")
    for label, sums, report in (("ROM", rom, rom_report), ("RAM", ram, ram_report)):
        if sum(sums.values()) != report["total_size"]:
            lines.append(f"\n{label}: the areas sum to {sum(sums.values())} B, "
                         f"size_report total_size is {report['total_size']} B.")
    return "\n".join(lines)


def _load(path):
    report = json.loads(path.read_text())
    if not isinstance(report.get("symbols"), dict) or not isinstance(report.get("total_size"), int):
        raise ValueError("no symbol tree or total_size")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--build-dir", required=True, help="the build folder that holds rom.json and ram.json")
    parser.add_argument("--crux-dir", default="crux", help="the Crux folder in the west workspace (default: crux)")
    args = parser.parse_args(argv)
    reports = []
    for name in ("rom.json", "ram.json"):
        path = pathlib.Path(args.build_dir) / name
        try:
            reports.append(_load(path))
        except (OSError, ValueError, AttributeError, KeyError, TypeError) as error:
            print(f"warning: footprint per area skipped: cannot read {path} ({error})")
            return 0
    try:
        text = table(reports[0], reports[1], args.crux_dir)
    except (KeyError, TypeError) as error:
        print(f"warning: footprint per area skipped: unexpected size_report tree ({error})")
        return 0
    print("Footprint per area (advisory; symbol view of rom_report and ram_report):\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
