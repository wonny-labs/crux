#!/usr/bin/env python3
"""Summarise gcovr JSON reports as a per-component Markdown table, or check the coverage gate.

Usage: coverage-summary.py [--title TITLE] REPORT.json [REPORT.json ...]
       coverage-summary.py --fail-under-line PERCENT --area NAME [--area NAME ...] REPORT.json ...

Several reports of the same file are merged: a line or branch counts once and is covered
when any report covers it. Paths are grouped by the directory under `components/`, or by
their first directory otherwise. Without --fail-under-line the script prints figures and never
fails on their value; it exits non-zero only when an input is missing or is not a gcovr JSON
report. With --fail-under-line it prints the line total of each named area (the first
directory of a path: components for Core, framework for the framework) and exits with status 2,
as gcovr's own --fail-under-line does, when an area is below PERCENT or has no lines.
"""
import argparse
import json
import sys
from pathlib import PurePosixPath


def component(path):
    parts = PurePosixPath(path).parts
    if len(parts) >= 3 and parts[0] == "components":
        return parts[1]
    return parts[0] if len(parts) > 1 else "(root)"


def area(path):
    """The first directory of a path: components (Core) or framework, for example."""
    return PurePosixPath(path).parts[0]


def line_states(reports):
    """Return {(file, line): covered} over all reports, without non-code or excluded lines."""
    states = {}
    for data in reports:
        for entry in data["files"]:
            for item in entry.get("lines", []):
                if item.get("gcovr/noncode") or item.get("gcovr/excluded"):
                    continue
                key = (entry["file"], item["line_number"])
                states[key] = states.get(key, False) or item.get("count", 0) > 0
    return states


def gate(reports, threshold, areas):
    """Return (Markdown text, names of the failing areas) of the line gate over the named areas."""
    totals = {name: (0, 0) for name in areas}
    for (name, _), covered in line_states(reports).items():
        if area(name) in totals:
            hit, total = totals[area(name)]
            totals[area(name)] = (hit + int(covered), total + 1)
    rows = ["### Host coverage gate", "",
            f"Each area's line total must be at least {threshold:g} percent.", "",
            "| Area | Lines | Result |", "| --- | --- | --- |"]
    failing = []
    for name in areas:
        hit, total = totals[name]
        passed = total > 0 and hit * 100 >= threshold * total
        if not passed:
            failing.append(name)
        rows.append(f"| {name} | {cell(totals[name])} | {'pass' if passed else 'FAIL'} |")
    return "\n".join(rows) + "\n", failing


def summarise(reports):
    """Return {component: {'lines': (covered, total), 'branches': (covered, total)}}."""
    lines = {}
    branches = {}
    for data in reports:
        for entry in data["files"]:
            name = entry["file"]
            for item in entry.get("lines", []):
                if item.get("gcovr/noncode") or item.get("gcovr/excluded"):
                    continue
                key = (name, item["line_number"])
                lines[key] = lines.get(key, False) or item.get("count", 0) > 0
                for index, branch in enumerate(item.get("branches", [])):
                    bkey = (name, item["line_number"], index)
                    branches[bkey] = branches.get(bkey, False) or branch.get("count", 0) > 0
    table = {}
    for source, slot in ((lines, "lines"), (branches, "branches")):
        for key, covered in source.items():
            cell = table.setdefault(component(key[0]), {"lines": (0, 0), "branches": (0, 0)})
            hit, total = cell[slot]
            cell[slot] = (hit + int(covered), total + 1)
    return table


def percent(hit, total):
    return "-" if total == 0 else f"{100.0 * hit / total:.1f}%"


def cell(value):
    hit, total = value
    return "-" if total == 0 else f"{hit} / {total} ({percent(hit, total)})"


def markdown(title, table):
    rows = [f"### {title}", "",
            "Figures for information: no threshold applies to a row (the Host gate is in tests/suites.md#test-coverage).",
            "", "| Component | Lines | Branches |", "| --- | --- | --- |"]
    totals = {"lines": (0, 0), "branches": (0, 0)}
    for name in sorted(table):
        rows.append(f"| {name} | {cell(table[name]['lines'])} | {cell(table[name]['branches'])} |")
        for slot in totals:
            totals[slot] = (totals[slot][0] + table[name][slot][0],
                            totals[slot][1] + table[name][slot][1])
    rows.append(f"| **total** | {cell(totals['lines'])} | {cell(totals['branches'])} |")
    return "\n".join(rows) + "\n"


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--title", default="Coverage")
    parser.add_argument("--fail-under-line", type=float, metavar="PERCENT",
                        help="check the line total of each --area against PERCENT")
    parser.add_argument("--area", action="append", default=[],
                        help="an area that the gate checks (repeatable)")
    parser.add_argument("reports", nargs="+")
    args = parser.parse_args(argv)
    if args.fail_under_line is not None and not args.area:
        parser.error("--fail-under-line needs at least one --area")
    loaded = []
    for path in args.reports:
        try:
            with open(path, encoding="utf-8") as handle:
                data = json.load(handle)
            if "files" not in data:
                raise ValueError("no 'files' list")
        except (OSError, ValueError) as error:
            print(f"coverage-summary: cannot read {path}: {error}", file=sys.stderr)
            return 1
        loaded.append(data)
    if args.fail_under_line is None:
        sys.stdout.write(markdown(args.title, summarise(loaded)))
        return 0
    text, failing = gate(loaded, args.fail_under_line, args.area)
    sys.stdout.write(text)
    if failing:
        print(f"coverage-summary: line coverage below {args.fail_under_line:g} percent or not "
              f"measured in: {', '.join(failing)}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
