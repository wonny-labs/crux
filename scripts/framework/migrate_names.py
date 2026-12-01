#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Rename the framework's names from crux-controller to Crux, driven by rename-map.tsv.

Every renamed name is one row of the map, public (kinds c, kconfig, cmake, dts, twister, header) or
internal (kind internal): no pattern decides what a name becomes. Names a map marks "keep" are
counted before and after; a run that would change one writes nothing. Retained records (docs/evidence, docs/history, docs/framework/findings,
docs/framework/history, docs/framework/changelog.md, CHANGELOG.md) are never touched.

Products: migrate_names.py PRODUCT_DIR. The Crux tree: migrate_names.py --layout CRUX_DIR also
moves the public headers to framework/include/crux/, splits framework.h into framework.h and
app.h, moves the test-only framework_test.h to framework/test/include/crux/ and removes the
framework's version.h. --check writes nothing and exits 1 when a change
is pending. --report FILE lists leftovers for hand edits, collisions and protected files.
"""

from __future__ import annotations

import argparse
import re
import sys
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

DEFAULT_MAP = Path(__file__).resolve().with_name("rename-map.tsv")

RETAINED_PREFIXES = (
    "docs/evidence/",
    "docs/history/",
    "docs/framework/findings/",
    "docs/framework/history/",
    "docs/framework/changelog.md",
)
RETAINED_NAMES = ("CHANGELOG.md",)
# Core's tag registry uses the fwk tag as its example; PR 5 rewrites it by hand (plan 3.1).
REGISTRY = ("docs/naming-registry.md",)
SELF_PATHS = (
    "scripts/framework/rename-map.tsv",
    "scripts/framework/migrate_names.py",
    "tests/framework/tooling/test_migrate_names.py",
    "tests/framework/tooling/fixtures/migrate_names/",
    # Check B-4 and its test spell the old names to find them.
    "scripts/framework/check_retired_prefix.py",
    "tests/framework/tooling/test_check_retired_prefix.py",
)
PROTECTED = (
    "AGENTS.md", "CLAUDE.md", ".claude/", "CONTRIBUTING.md", ".github/", "scripts/",
    "CMakePresets.json", ".clang-format", ".clang-tidy", "doc-links.toml", "lychee.toml",
    "cmake/CruxConsumerBoundary.cmake", "docs/evidence/", "docs/baseline.md", "tools/",
)

OLD_HEADER_DIR = "framework/include/crux/fwk/"
NEW_HEADER_DIR = "framework/include/crux/"
# Destinations relative to the repository root. framework_test.h holds test controls, so it sits
# outside the public include root (CONTRIBUTING.md, "Public headers and module dependencies").
HEADER_MOVES = {
    "framework_management.h": NEW_HEADER_DIR + "app_management.h",
    "framework_test.h": "framework/test/include/crux/framework_test.h",
}

# Kinds of map rows and where they apply.
GLOBAL_KINDS = ("c", "internal", "kconfig", "cmake", "dts", "twister", "header")
CMAKE_KINDS = ("cmake-only", "cmake-host")
INFO_KINDS = ("keep", "unchanged", "guard-removed", "twister-tag-removed", "kconfig-glob")
KINDS = GLOBAL_KINDS + CMAKE_KINDS + INFO_KINDS

WORD = r"A-Za-z0-9_"
LEFTOVER_RE = re.compile(r"(?<![A-Za-z0-9_])(?:crux_fwk\w*|CRUX_FWK\w*|crux-fwk[\w-]*|crux::fwk\w*|crux/fwk/)")
INTERNAL_RE = re.compile(r"(?<![A-Za-z0-9_])(?:crux_fwk|CRUX_FWK)\w*")


class MapError(Exception):
    """The map is inconsistent."""


class KeepError(Exception):
    """A run would change an internal name."""


class LayoutError(Exception):
    """The header layout step cannot run."""


@dataclass(frozen=True)
class Row:
    kind: str
    old: str
    new: str
    paths: tuple
    note: str


@dataclass
class RenameMap:
    rows: list
    keep: set
    unchanged: set
    tag_removed: list
    glob: list
    _cache: dict = field(default_factory=dict)

    def renames(self):
        return [r for r in self.rows if r.kind in GLOBAL_KINDS + CMAKE_KINDS]


def load_map(path) -> RenameMap:
    rows = []
    for number, line in enumerate(Path(path).read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        cols = line.split("\t")
        if len(cols) < 3:
            raise MapError(f"{path}:{number}: expected kind, old, new")
        cols += [""] * (5 - len(cols))
        kind, old, new, paths, note = cols[:5]
        if kind not in KINDS:
            raise MapError(f"{path}:{number}: unknown kind {kind!r}")
        rows.append(Row(kind, old, new, tuple(p for p in paths.split(",") if p), note))
    keep = {r.old for r in rows if r.kind == "keep"}
    unchanged = {r.old for r in rows if r.kind == "unchanged"}
    seen = {}
    targets = {}
    for r in rows:
        if r.kind in INFO_KINDS:
            continue
        if r.old in seen:
            raise MapError(f"{r.old}: renamed twice ({seen[r.old]} and {r.kind})")
        seen[r.old] = r.kind
        if r.kind != "header" and r.new in targets:
            raise MapError(f"{r.new}: new name of both {targets[r.new]} and {r.old}")
        targets[r.new] = r.old
        if r.old in keep or r.new in keep or r.old in unchanged:
            raise MapError(f"{r.old}: a rename row touches an internal or unchanged name")
    return RenameMap(
        rows=rows,
        keep=keep,
        unchanged=unchanged,
        tag_removed=[r.old for r in rows if r.kind == "twister-tag-removed"],
        glob=[r for r in rows if r.kind == "kconfig-glob"],
    )


def _is_cmake(path: str) -> bool:
    name = path.rsplit("/", 1)[-1]
    return name == "CMakeLists.txt" or name.endswith(".cmake")


def _is_twister_yaml(path: str) -> bool:
    return path.rsplit("/", 1)[-1] in ("testcase.yaml", "sample.yaml")


def _row_pattern(r: Row) -> str:
    old = re.escape(r.old)
    if r.kind == "header":
        return rf'(?<=[<"]){old}(?=[>"])'
    if r.kind in CMAKE_KINDS:
        return rf"(?<![{WORD}/.$-]){old}(?![{WORD}/.-])"
    if r.kind == "twister":
        return rf"(?<![{WORD}.]){old}(?![{WORD}.])"
    if "-" in r.old:
        return rf"(?<![{WORD}-]){old}(?![{WORD}-])"
    if r.kind == "kconfig" and r.old.startswith("CONFIG_"):
        # Also a CMake or compiler definition option: -DCONFIG_CRUX_FWK_X=y.
        return rf"(?:(?<![{WORD}])|(?<=-D)){old}(?![{WORD}])"
    return rf"(?<![{WORD}]){old}(?![{WORD}])"


def _applies(r: Row, path: str) -> bool:
    if r.kind in CMAKE_KINDS and not _is_cmake(path):
        return False
    return not r.paths or any(path.startswith(p) for p in r.paths)


def _rules_for(path: str, rmap: RenameMap):
    key = (_is_cmake(path), tuple(p for r in rmap.rows for p in r.paths if path.startswith(p)))
    if key in rmap._cache:
        return rmap._cache[key]
    rows = [r for r in rmap.renames() if _applies(r, path)]
    rows.sort(key=lambda r: -len(r.old))
    parts = [_row_pattern(r) for r in rows]
    for g in rmap.glob:
        parts.append(rf"(?<![{WORD}]){re.escape(g.old)}[A-Z0-9_]*(?=\*|\$\{{|##)")
    regex = re.compile("|".join(parts)) if parts else None
    table = {r.old: r.new for r in rows}
    anchors = tuple(table) + tuple(g.old for g in rmap.glob)
    rmap._cache[key] = (regex, table, anchors)
    return regex, table, anchors


def rewrite_text(text: str, path: str, rmap: RenameMap) -> str:
    """Return text with every public name of the map renamed for a file at path."""
    if _is_twister_yaml(path) and rmap.tag_removed:
        tags = "|".join(re.escape(t) for t in rmap.tag_removed)
        text = re.sub(rf"(?m)^[ \t]*-[ \t]*(?:{tags})[ \t]*\n", "", text)
    regex, table, anchors = _rules_for(path, rmap)
    if regex is None or not any(a in text for a in anchors):
        return text

    def replace(m):
        found = m.group(0)
        if found in table:
            return table[found]
        for g in rmap.glob:
            if found.startswith(g.old):
                return g.new + found[len(g.old):]
        raise AssertionError(found)

    return regex.sub(replace, text)


# Header split -------------------------------------------------------------------------------

_COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)


def _declared(block: str) -> list:
    code = _COMMENT.sub("", block)
    names = re.findall(r"\}\s*(\w+)\s*;", code)
    names += re.findall(r"typedef\s+struct\s+\w+\s+(\w+)\s*;", code)
    names += re.findall(r"\b(crux_\w+)\s*\(", code)
    return names


def _area(names: list) -> str:
    areas = set()
    for n in names:
        if n.startswith(("crux_app_", "CRUX_APP_")):
            areas.add("app")
        elif n.startswith(("crux_framework_", "CRUX_FRAMEWORK_")):
            areas.add("framework")
    if len(areas) != 1:
        raise LayoutError(f"cannot place a block declaring {names}")
    return areas.pop()


APP_PREAMBLE = """/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_APP_H
#define CRUX_APP_H

/*
 * The application interface of the framework: the descriptor that a product passes to the
 * framework's start function and the calls an application makes. The rules for the entries, threads
 * and deadlines are in <crux/framework.h>; status items and the parameter table are registered
 * through <crux/app_management.h>.
 */

#include <stddef.h>
#include <stdint.h>

#include <crux/framework.h>
"""

FORWARD = """/* The application descriptor, completed in <crux/app.h>. */
struct crux_app;
"""


def split_framework_header(text: str):
    """Split the renamed framework.h into (framework.h, app.h) by the area each block declares."""
    lines = text.splitlines(keepends=True)
    last_include = max(i for i, l in enumerate(lines) if l.startswith("#include"))
    end = max(i for i, l in enumerate(lines) if l.startswith("#endif"))
    preamble = "".join(lines[: last_include + 1])
    body = "".join(lines[last_include + 1 : end])
    blocks = [b.strip("\n") for b in re.split(r"\n[ \t]*\n", body) if b.strip()]
    framework, app = [], []
    pending = []
    for block in blocks:
        names = _declared(block)
        if not names:
            pending.append(block)
            continue
        block = "\n\n".join(pending + [block])
        pending = []
        if "crux_framework_start" in names:
            framework.append(FORWARD.rstrip("\n"))
            framework.append(re.sub(r"\bconst crux_app_t\b", "const struct crux_app", block))
            continue
        if _area(names) == "app":
            if re.search(r"\}\s*crux_app_t\s*;", block):
                block = re.sub(r"typedef struct \{", "typedef struct crux_app {", block, count=1)
            app.append(block)
        else:
            framework.append(block)
    if pending:
        raise LayoutError("trailing comment without a declaration")
    framework_h = preamble + "\n" + "\n\n".join(framework) + "\n\n#endif\n"
    app_h = APP_PREAMBLE + "\n" + "\n\n".join(app) + "\n\n#endif\n"
    return framework_h, app_h


# Tree run -----------------------------------------------------------------------------------


def check_keep_counts(before: dict, after: dict, rmap: RenameMap) -> None:
    def count(files):
        c = Counter()
        for text in files.values():
            c.update(t for t in INTERNAL_RE.findall(text) if t in rmap.keep)
        return c

    b, a = count(before), count(after)
    changed = sorted(n for n in set(b) | set(a) if b[n] != a[n])
    if changed:
        raise KeepError("internal names would change: " + ", ".join(changed))


def _skipped(rel: str, extra: tuple) -> bool:
    if rel.rsplit("/", 1)[-1] in RETAINED_NAMES:
        return True
    return rel.startswith(RETAINED_PREFIXES + SELF_PATHS + REGISTRY + extra)


def _text_files(root: Path, extra: tuple) -> dict:
    files = {}
    for p in sorted(root.rglob("*")):
        if not p.is_file() or p.is_symlink() or ".git" in p.relative_to(root).parts:
            continue
        rel = p.relative_to(root).as_posix()
        if _skipped(rel, extra):
            continue
        data = p.read_bytes()
        if b"\0" in data:
            continue
        try:
            files[rel] = data.decode("utf-8")
        except UnicodeDecodeError:
            continue
    return files


def _layout(after: dict) -> tuple:
    """Header moves on the renamed texts. Returns (after, removed paths)."""
    removed = []
    olds = [k for k in after if k.startswith(OLD_HEADER_DIR)]
    if not olds:
        return after, removed
    out = dict(after)
    for rel in olds:
        name = rel[len(OLD_HEADER_DIR):]
        text = out.pop(rel)
        removed.append(rel)
        if name == "framework.h":
            targets = dict(zip(("framework.h", "app.h"), split_framework_header(text)))
        elif name in HEADER_MOVES:
            targets = {HEADER_MOVES[name]: text}
        elif name == "version.h":
            targets = {}
        else:
            raise LayoutError(f"{rel}: no rule in the header layout")
        for target, content in targets.items():
            dest = target if "/" in target else NEW_HEADER_DIR + target
            if dest in out:
                raise LayoutError(f"{dest} exists already")
            out[dest] = content
    return out, removed


def _protected(rel: str) -> bool:
    return any(rel == p or (p.endswith("/") and rel.startswith(p)) for p in PROTECTED)


def run(root: Path, rmap: RenameMap, layout=False, check=False, extra_excludes=()):
    root = Path(root)
    extra = tuple(extra_excludes)
    before = _text_files(root, extra)
    version_h = OLD_HEADER_DIR + "version.h"
    after = {
        rel: (text if (layout and rel == version_h) else rewrite_text(text, rel, rmap))
        for rel, text in before.items()
    }
    removed = []
    if layout:
        after, removed = _layout(after)
    check_keep_counts(before, after, rmap)

    changed = sorted(rel for rel in after if before.get(rel) != after[rel])
    report = []
    # Collisions: a new name already present while its old name is still in use.
    pending = [r for r in rmap.renames() if "existing" not in r.note]
    everything = "\n\0\n".join(before.values())
    for r in pending:
        if r.old not in everything or r.new not in everything:
            continue
        old = re.compile(_row_pattern(r))
        if not any(old.search(t) for rel, t in before.items() if r.old in t and _applies(r, rel)):
            continue
        pat = re.compile(_row_pattern(Row("c" if r.kind in CMAKE_KINDS else r.kind, r.new, "", (), "")))
        for rel, text in before.items():
            if pat.search(text):
                report.append(f"collision {rel}: {r.new}")
    for rel in sorted(after):
        if not LEFTOVER_RE.search(after[rel]):
            continue
        for number, line in enumerate(after[rel].splitlines(), 1):
            for token in LEFTOVER_RE.findall(line):
                if token in rmap.keep or token in rmap.unchanged:
                    continue
                report.append(f"leftover {rel}:{number}: {token}")
    for rel in sorted(set(changed) | set(removed)):
        if _protected(rel):
            report.append(f"protected {rel}")

    if not check:
        for rel in removed:
            (root / rel).unlink()
        for rel in changed:
            dest = root / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(after[rel])
        old_dir = root / OLD_HEADER_DIR
        if removed and old_dir.is_dir() and not any(old_dir.iterdir()):
            old_dir.rmdir()
    return changed, removed, report


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("root", type=Path)
    parser.add_argument("--map", type=Path, default=DEFAULT_MAP)
    parser.add_argument("--layout", action="store_true", help="also move and split the public headers")
    parser.add_argument("--check", action="store_true", help="write nothing; exit 1 if a change is pending")
    parser.add_argument("--report", type=Path, help="write leftovers, collisions and protected files here")
    parser.add_argument("--exclude", action="append", default=[], help="extra path prefix to leave unchanged")
    args = parser.parse_args(argv)
    try:
        rmap = load_map(args.map)
        changed, removed, report = run(args.root, rmap, args.layout, args.check, args.exclude)
    except (MapError, KeepError, LayoutError) as error:
        print(f"migrate_names: {error}", file=sys.stderr)
        return 2
    verb = "would change" if args.check else "changed"
    for rel in changed:
        print(f"{verb} {rel}")
    for rel in removed:
        print(f"{'would remove' if args.check else 'removed'} {rel}")
    kinds = Counter(line.split(" ", 1)[0] for line in report)
    print(f"{len(changed)} files {verb}, {len(removed)} removed; "
          f"{kinds['leftover']} leftovers, {kinds['collision']} collisions, {kinds['protected']} protected")
    if args.report:
        args.report.write_text("".join(line + "\n" for line in report))
    if args.check and (changed or removed):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
