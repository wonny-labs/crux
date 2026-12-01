#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail when product source includes a header outside the public boundary.

Seven trees are checked: the sources of the image of ``app``, the four trees of the controller
framework module and its interface header, the fixture application of the scenarios and the
application template.

* ``tests/framework/fixture/image/src`` holds ``main()`` of the base image and of minimal. It may include ISO C headers, public
  ``<crux/NAME.h>`` headers except the frozen ones, the interface headers of the framework and
  headers of its own tree, and nothing else: no Zephyr header, no Sockets profile, no composition
  interface and no header of ``framework/src``.
* ``framework/include`` holds the interface headers of the framework, ``<crux/framework.h>``,
  ``<crux/app.h>`` and ``<crux/app_management.h>``, that a product includes, and
  ``framework/test/include`` holds the test-only ``<crux/framework_test.h>``. They may include ISO C
  headers, public ``<crux/NAME.h>`` headers and the interface headers.
* ``framework/src`` is the portable core of the framework: ISO C headers, public ``<crux/NAME.h>``
  headers, the interface headers and headers of its own tree, and no Zephyr header and no Sockets
  profile.
* ``framework/compose`` is the composition zone of the module, which mounts a file system, binds it
  to Crux and starts the web server and the console. It may include ISO C headers, public
  ``<crux/NAME.h>`` headers, the composition interfaces ``<crux/file_zephyr.h>``,
  ``<crux/web_zephyr.h>``, ``<crux/cli_zephyr.h>``, ``<crux/service_priority_zephyr.h>`` and
  ``<crux/credential_store_zephyr.h>`` (``COMPOSITION_CRUX_HEADERS``), the explicit allow-list of
  Zephyr headers in ``COMPOSITION_ZEPHYR_HEADERS``, headers of its own tree and the header files
  (``.h``) of ``framework/src``: the port headers that the core declares and the zone implements.
  Such a header is scanned under the ``framework/src`` rules, so the zone's own includes are what the
  rule restricts. It may not include the Sockets profile, a Crux private or port header, any other
  Zephyr header or a vendor or third-party header. See ``docs/framework/composition-zone.md``.
* ``framework/ports/zephyr`` is the adapter zone of the module, where OS facilities use Zephyr directly. It may
  include ISO C headers, public ``<crux/NAME.h>`` headers except the frozen ones, headers of its own
  tree, the header files of ``framework/src`` and the Zephyr headers of
  ``FRAMEWORK_OS_ZEPHYR_HEADERS``: ``zephyr/kernel.h``, ``zephyr/net/sntp.h`` (for the library's
  string-based query, so the zone includes no socket header itself) and the headers of the
  framework's health supervision, ``zephyr/task_wdt/task_wdt.h``, ``zephyr/retention/retention.h``,
  ``zephyr/fatal.h``, ``zephyr/device.h`` and ``zephyr/devicetree.h``. It may not include the Sockets
  profile or other POSIX headers, any composition interface, any other Zephyr header, or a vendor or
  third-party header. Neither zone reaches ``tests/framework/fixture/image/src`` or the other zone. See
  ``docs/framework/composition-zone.md``.

* ``tests/framework/fixture`` is the fixture application of the scenarios. It may include ISO C
  headers, the interface headers, public ``<crux/NAME.h>`` headers and ``zephyr/kernel.h``. The
  base image (``tests/framework/fixture/image``) and the product template
  (``tests/framework/fixture/product_template``) lie inside it as test fixtures until the starter
  image change (ADR-0032 M2). Each is checked by its own rule only, and the fixture application may
  not include their headers.
* ``tests/framework/fixture/product_template`` is the application template that a product copies (specification section 7.5). It
  may include ISO C headers, the interface headers, public ``<crux/NAME.h>`` headers and headers of
  its own tree, and nothing else: no Zephyr header, no Sockets profile, no frozen Crux header and no
  Crux composition interface. A ``<crux/NAME_zephyr.h>`` or ``<crux/NAME_linux.h>`` header fails
  by its name (``COMPOSITION_NAME``), listed in ``COMPOSITION_CRUX_HEADERS`` or not, so the rule
  holds without ``--crux-root``. ``scripts/framework/check_template.py`` checks the template's build files.

A C or C++ source or header file under ``app``, ``framework``, ``include``, ``zephyr``, the fixture
application or the template that no rule covers
fails, so a source of the module cannot escape the check by its place (``MODULE_TREES``).

Every tree but ``framework/compose`` also fails on the three frozen Crux headers, ``crux/thread.h``,
``crux/sync.h`` and ``crux/serial.h`` (``FROZEN_CRUX_HEADERS``), although they are public headers.
The framework uses Zephyr directly for threads, in ``framework/ports/zephyr`` behind a port header of
``framework/src``, so the check keeps a later change from bringing the Crux contracts back. Crux no
longer publishes ``crux/queue.h``, so it is not on the list: with ``--crux-root`` it fails in every
tree as a name that is not a public Crux header.

Anything else fails: Zephyr, vendor and POSIX headers outside the profile, nested
or unknown ``<crux/...>`` paths, and quoted headers that do not resolve inside the
checked tree (a Crux port header reached through a private include directory is
the case this catches). The check reads every file under each tree, whatever its suffix, and every
``#include``, ``#include_next`` and ``#import`` directive, after joining lines that end in a
backslash (as C joins them, with nothing in between), reading CRLF line ends, the digraph
``%:`` and the trigraph ``??=`` as ``#``, and removing comments. An operand that is not a literal ``<name>`` or ``"name"``
(a macro, for example) fails, because it cannot be checked. The check does not see include
paths added by CMake, so the build must not add any; ``tests/framework/tooling/test_boundary.py`` checks
``tests/framework/fixture/image/CMakeLists.txt`` for that.
"""

import argparse
import dataclasses
import pathlib
import re
import sys

ISO_C = frozenset(
    "assert.h complex.h ctype.h errno.h fenv.h float.h inttypes.h iso646.h limits.h "
    "locale.h math.h setjmp.h signal.h stdalign.h stdarg.h stdatomic.h stdbool.h "
    "stddef.h stdint.h stdio.h stdlib.h stdnoreturn.h string.h tgmath.h threads.h "
    "time.h uchar.h wchar.h wctype.h".split()
)

# The headers that docs/framework/networking-contract.md of Crux lists for the profile, besides ISO C. No
# tree may include them; the list names them so that the message says why one fails.
SOCKET_PROFILE = frozenset(
    "sys/socket.h netinet/in.h arpa/inet.h poll.h fcntl.h unistd.h errno.h time.h".split()
)

# The composition zone's exact allow-list of Zephyr headers (docs/framework/composition-zone.md justifies
# each one). There are no wildcards: a name is a header or it is not. Adding a name is a reviewed
# change of this file, of tests/framework/tooling/test_boundary.py and of that document.
COMPOSITION_ZEPHYR_HEADERS = frozenset(
    {"zephyr/fs/fs.h", "zephyr/devicetree.h", "zephyr/net/tls_credentials.h"}
)

# The exact allow-list of Zephyr headers of the adapter zone of the framework module, framework/ports/zephyr
# (docs/framework/composition-zone.md justifies each one): the kernel, the SNTP library, and the headers of the
# framework's health supervision: the task watchdog, the retention API over the retained region, the
# fatal error handler, and the devicetree lookup of the retained region. There are no wildcards: a
# name is a header or it is not. Adding a name is a reviewed change of this file, of
# tests/framework/tooling/test_boundary.py and of that document.
FRAMEWORK_OS_ZEPHYR_HEADERS = frozenset(
    {
        "zephyr/kernel.h",
        "zephyr/net/sntp.h",
        "zephyr/task_wdt/task_wdt.h",
        "zephyr/retention/retention.h",
        "zephyr/fatal.h",
        "zephyr/device.h",
        "zephyr/devicetree.h",
    }
)

# The public Crux headers that the product no longer uses. Threads come from Zephyr directly, in
# framework/ports/zephyr behind a port header of framework/src (ADR-0002 of Crux), so every tree but the
# composition zone fails on these headers and the migration cannot be undone silently. Crux removed
# crux/queue.h, so it is not listed: --crux-root refuses it as a name that Crux does not publish.
# Adding or removing a name is a reviewed change of this file and of tests/framework/tooling/test_boundary.py.
FROZEN_CRUX_HEADERS = frozenset({"crux/thread.h", "crux/sync.h", "crux/serial.h"})

# The composition interfaces of Crux that the zone may include. A composition header is
# <crux/NAME.h> that names a provider; Crux publishes it under components/*/ports/*/include/crux,
# beside the public headers under components/*/include/crux. Any header of that kind is out of
# reach of every tree but the composition zone, whether or not it is listed here. A name listed here is
# denied outside the zone by name even without --crux-root, when the check cannot see which
# headers Crux publishes as composition interfaces: file_zephyr.h binds the File root,
# web_zephyr.h binds the Web server for the HTTPS management composition, cli_zephyr.h starts
# the serial console with its first-account setup on the UART of the alias crux-serial0, and
# service_priority_zephyr.h registers the one progress function of the Crux service threads, which
# the supervision of those threads feeds its task watchdog channels from (gap C8), and
# credential_store_zephyr.h erases the accounts of the credential store for the factory reset
# (gap C9).
COMPOSITION_CRUX_HEADERS = frozenset(
    {"crux/file_zephyr.h", "crux/web_zephyr.h", "crux/cli_zephyr.h",
     "crux/service_priority_zephyr.h", "crux/credential_store_zephyr.h"}
)

CRUX_PUBLIC = re.compile(r"^crux/[A-Za-z0-9_]+\.h$")

# A Crux composition interface by its name: <crux/NAME_zephyr.h> or <crux/NAME_linux.h>, the names of
# the composition interfaces of Crux's providers (Crux templates/product/README.md at the pin, "Zones
# and the domain include check"). A rule with deny_composition_names fails on any of them, whether
# COMPOSITION_CRUX_HEADERS lists it or not.
COMPOSITION_NAME = re.compile(r"^crux/[A-Za-z0-9_]+_(?:zephyr|linux)\.h$")

# The interface headers of the framework: <crux/framework*.h> and <crux/app*.h> (the framework's two
# area words), each a file of framework/include/crux, or of framework/test/include/crux for the
# test-only header, in this repository. A rule names whether its tree may include them.
FRAMEWORK_API_ROOT = "framework/include"
FRAMEWORK_TEST_API_ROOT = "framework/test/include"
FRAMEWORK_API_ROOTS = (FRAMEWORK_API_ROOT, FRAMEWORK_TEST_API_ROOT)
FRAMEWORK_API = re.compile(r"^crux/(?:framework|app)(?:_[A-Za-z0-9_]+)?\.h$")

# The top-level trees whose C and C++ sources and headers must each sit in a checked tree. A
# source of the module or of the image of app that no rule covers fails.
# The fixture application of the scenarios (tests/framework/fixture) and the one Zephyr header that
# it may include for its threads.
FIXTURE_ROOT = "tests/framework/fixture"
FIXTURE_ZEPHYR_HEADERS = frozenset({"zephyr/kernel.h"})
# The application template (specification section 7.5): every file of the folder is a template
# source, its tests included.
TEMPLATE_ROOT = "tests/framework/fixture/product_template"
MODULE_TREES = ("tests/framework/fixture/image", "framework", FIXTURE_ROOT, TEMPLATE_ROOT)
SOURCE_SUFFIXES = frozenset(
    ".c .h .inc .cc .cpp .cxx .hh .hpp .hxx .s .S".split()
)
DIRECTIVE = re.compile(r"^[ \t\f\v]*#[ \t\f\v]*(include_next|include|import)\b(.*)$", re.DOTALL)
OPERAND = re.compile(r'^\s*(?:<([^>\n]+)>|"([^"\n]+)")')


@dataclasses.dataclass(frozen=True)
class Rule:
    directory: str
    allow_sockets: bool
    allow_crux: bool
    # Other trees of this repository whose headers a quoted include may name.
    extra_roots: tuple = ()
    # Zephyr headers this tree may include, by exact name. Empty: no Zephyr header.
    zephyr_allow: frozenset = frozenset()
    # Composition interfaces <crux/NAME.h> this tree may include, by exact name.
    composition_crux: frozenset = frozenset()
    # True: a quoted include may name only a header file (suffix .h) of an extra root.
    extra_roots_headers_only: bool = False
    # Public <crux/NAME.h> headers this tree may not include, by exact name.
    deny_crux: frozenset = frozenset()
    # True: the tree may include the interface headers of the framework, <crux/framework*.h> and
    # <crux/app*.h>.
    framework_api: bool = False
    # True: every <crux/NAME_zephyr.h> and <crux/NAME_linux.h> fails by its name (COMPOSITION_NAME).
    deny_composition_names: bool = False


RULES = (
    # main() of the base image and of minimal (specification section 7.3, the tests/framework/fixture/image/ tree): ISO C,
    # public Crux headers (minimal reads the Crux Time clock) and the interface headers of the
    # framework; no Sockets profile, no header of framework/src and no composition interface.
    Rule(
        "tests/framework/fixture/image/src",
        allow_sockets=False,
        allow_crux=True,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
        deny_composition_names=True,
    ),
    # The interface headers of the framework, which a product includes, and the test-only header:
    # ISO C and public Crux headers, and no Zephyr, Sockets profile or framework source header.
    Rule(
        FRAMEWORK_API_ROOT,
        allow_sockets=False,
        allow_crux=True,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
    ),
    Rule(
        FRAMEWORK_TEST_API_ROOT,
        allow_sockets=False,
        allow_crux=True,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
    ),
    # The portable core of the framework: ISO C, public Crux headers and the interface headers,
    # with no Sockets profile. It implements the interface header.
    Rule(
        "framework/src",
        allow_sockets=False,
        allow_crux=True,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
    ),
    # The composition zone of the module. framework/src is an extra root, headers only, so that the
    # zone can implement the port headers that the core declares; such a header is scanned under the
    # rules of framework/src, so it cannot carry a Zephyr or composition include back into the core.
    Rule(
        "framework/compose",
        allow_sockets=False,
        allow_crux=True,
        extra_roots=("framework/src",),
        extra_roots_headers_only=True,
        zephyr_allow=COMPOSITION_ZEPHYR_HEADERS,
        composition_crux=COMPOSITION_CRUX_HEADERS,
    ),
    # The adapter zone of the module: threads, the task watchdog, the retained region and the SNTP
    # query use Zephyr directly here, behind the port headers of the core (header files only). No
    # composition interface and no Sockets profile.
    Rule(
        "framework/ports/zephyr",
        allow_sockets=False,
        allow_crux=True,
        extra_roots=("framework/src",),
        extra_roots_headers_only=True,
        zephyr_allow=FRAMEWORK_OS_ZEPHYR_HEADERS,
        deny_crux=FROZEN_CRUX_HEADERS,
    ),
    # The fixture application of the native_sim scenarios (specification section 7.3): ISO C, the
    # interface headers of the framework, public Crux headers and the Zephyr kernel header that its
    # threads need, as a product's application has; no framework source header, no composition
    # interface and no Sockets profile.
    Rule(
        FIXTURE_ROOT,
        allow_sockets=False,
        allow_crux=True,
        zephyr_allow=FIXTURE_ZEPHYR_HEADERS,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
    ),
    # The application template (specification sections 7.3 and 7.5, criterion 48): the rules of a
    # product's main(), ISO C, the interface headers and public Crux headers, and nothing that holds
    # framework or composition logic. No Zephyr header, so a copy starts with no OS call in its
    # sources; a product that adds threads changes its own rules.
    Rule(
        TEMPLATE_ROOT,
        allow_sockets=False,
        allow_crux=True,
        deny_crux=FROZEN_CRUX_HEADERS,
        framework_api=True,
        deny_composition_names=True,
    ),
)


@dataclasses.dataclass(frozen=True)
class Violation:
    path: str
    line: int
    include: str
    reason: str


def strip_comments(text):
    """Blank out comments, keep string and character literals, and keep every newline."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        pair = text[i : i + 2]
        if pair == "//":
            while i < n and text[i] != "\n":
                out.append(" ")
                i += 1
        elif pair == "/*":
            end = text.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append("".join("\n" if ch == "\n" else " " for ch in text[i:end]))
            i = end
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i : j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def normalise(text):
    """Line ends as LF, and the digraph and trigraph for # as #, before any other reading."""
    return text.replace("\r\n", "\n").replace("\r", "\n").replace("??=", "#").replace("%:", "#")


def logical_lines(text):
    """Yield (first line number, text) with backslash-continued lines joined, as C joins them."""
    lines = text.split("\n")
    index = 0
    while index < len(lines):
        first = index
        joined = lines[index]
        while joined.endswith("\\") and index + 1 < len(lines):
            index += 1
            joined = joined[:-1] + lines[index]
        yield first + 1, joined
        index += 1


def public_crux_headers(crux_root):
    names = {
        f"crux/{path.name}"
        for path in pathlib.Path(crux_root).glob("components/*/include/crux/*.h")
    }
    if not names:
        raise ValueError(f"no public Crux headers found under {crux_root}")
    return names


def composition_crux_headers(crux_root):
    """The <crux/NAME.h> composition interfaces that Crux publishes at this revision."""
    return {
        f"crux/{path.name}"
        for path in pathlib.Path(crux_root).glob("components/*/ports/*/include/crux/*.h")
    }


def resolves_locally(include, source, tree, extra_roots, headers_only=False, nested=()):
    """True when the quoted header is a file inside the tree, or inside an allowed extra root.

    With headers_only, an extra root counts only for a file whose suffix is .h. A file inside a
    nested tree, a checked tree that lies inside this one, is not inside this tree.
    """
    pairs = [(source.parent, tree, False), (tree, tree, False), (tree / "include", tree, False)]
    pairs += [(root, root, headers_only) for root in extra_roots]
    # A source may also name an extra root's header relative to its own folder ("../../src/x.h"
    # from framework/ports/zephyr); the header must still lie inside that root.
    pairs += [(source.parent, root, headers_only) for root in extra_roots]
    for base, root, only_headers in pairs:
        candidate = (base / include).resolve()
        try:
            candidate.relative_to(root.resolve())
        except ValueError:
            continue
        if any(candidate.is_relative_to(inner.resolve()) for inner in nested):
            continue
        if candidate.is_file() and (not only_headers or candidate.suffix == ".h"):
            return True
    return False


def classify(
    include, angle, source, tree, extra_roots, rule, crux_headers, composition_headers=None, repo=None,
    nested=(),
):
    """Return a reason when the include is not allowed, otherwise None."""
    if not angle:
        if resolves_locally(include, source, tree, extra_roots, rule.extra_roots_headers_only, nested):
            return None
        return "quoted header is not in this tree (private or port header?)"
    if include in rule.zephyr_allow:
        return None
    if include.startswith("zephyr/") or include == "zephyr.h":
        if rule.zephyr_allow:
            return "Zephyr header that is not on this zone's allow-list"
        return "Zephyr header"
    if include in ISO_C:
        return None
    if FRAMEWORK_API.match(include):
        if not rule.framework_api:
            return "framework interface header, outside the trees that may include it"
        root = pathlib.Path(repo) if repo is not None else tree.parent
        if not any((root / api_root / include).is_file() for api_root in FRAMEWORK_API_ROOTS):
            return "not an interface header of framework/include/crux or framework/test/include/crux"
        return None
    if include.startswith("crux/"):
        if not rule.allow_crux:
            return "Crux header in portable code"
        if include in rule.deny_crux:
            return (
                "frozen Crux header (Thread, Sync and Serial are not used by the product): "
                "use Zephyr directly in framework/ports/zephyr behind a port header of framework/src"
            )
        if rule.deny_composition_names and COMPOSITION_NAME.match(include):
            return "Crux composition interface (<crux/NAME_zephyr.h> or <crux/NAME_linux.h>), not for this tree"
        known_composition = COMPOSITION_CRUX_HEADERS | (composition_headers or set())
        if include in known_composition:
            if include not in rule.composition_crux:
                if rule.composition_crux:
                    return "composition interface that is not on the composition allow-list"
                return "composition interface, for the composition zone only"
            if composition_headers is not None and include not in composition_headers:
                return "not a composition interface that Crux publishes at the pinned revision"
            return None
        if not CRUX_PUBLIC.match(include):
            return "nested Crux path, not a public <crux/NAME.h> header"
        if crux_headers is not None and include not in crux_headers:
            return "not a public Crux header at the pinned revision"
        return None
    if include in SOCKET_PROFILE:
        if rule.allow_sockets:
            return None
        return "Sockets profile header in portable code"
    return "not an ISO C, Sockets profile or public Crux header"


def nested_trees(repo, directory):
    """The checked trees and module trees that lie inside the tree of one rule.

    The base image and the product template lie inside the fixture folder until the starter image
    change (ADR-0032 M2). Each is checked by its own rule only: the outer rule neither scans nor
    covers its files, and the outer tree's quoted includes may not name its headers.
    """
    names = [rule.directory for rule in RULES] + list(MODULE_TREES)
    return [repo / name for name in dict.fromkeys(names) if name.startswith(directory + "/")]


def check(repo, crux_root=None):
    repo = pathlib.Path(repo)
    crux_headers = public_crux_headers(crux_root) if crux_root else None
    composition_headers = composition_crux_headers(crux_root) if crux_root else None
    violations = []
    if not any((repo / rule.directory).is_dir() for rule in RULES):
        raise ValueError(
            f"no checked tree under {repo.resolve()}; run from the repository root or pass --repo"
        )
    for rule in RULES:
        tree = repo / rule.directory
        if not tree.is_dir():
            continue
        extra_roots = [repo / name for name in rule.extra_roots]
        nested = nested_trees(repo, rule.directory)
        for source in sorted(p for p in tree.rglob("*") if p.is_file()):
            if any(source.is_relative_to(inner) for inner in nested):
                continue
            relative = source.relative_to(repo).as_posix()
            text = strip_comments(normalise(source.read_bytes().decode("utf-8", errors="replace")))
            for line, logical in logical_lines(text):
                directive = DIRECTIVE.match(logical)
                if not directive:
                    continue
                operand = OPERAND.match(directive.group(2))
                if not operand:
                    violations.append(
                        Violation(
                            relative,
                            line,
                            directive.group(2).strip() or "(empty)",
                            "include operand is not a literal <name> or \"name\", so it cannot be checked",
                        )
                    )
                    continue
                angle = operand.group(1) is not None
                include = operand.group(1) if angle else operand.group(2)
                reason = classify(
                    include, angle, source, tree, extra_roots, rule, crux_headers,
                    composition_headers, repo, nested,
                )
                if reason:
                    violations.append(Violation(relative, line, include, reason))
    violations.extend(uncovered_sources(repo))
    return violations


def uncovered_sources(repo):
    """A violation for each C or C++ source or header of MODULE_TREES that no rule covers."""
    checked = [(repo / rule.directory, nested_trees(repo, rule.directory)) for rule in RULES]
    found = []
    for name in MODULE_TREES:
        top = repo / name
        if not top.is_dir():
            continue
        for path in sorted(p for p in top.rglob("*") if p.is_file()):
            if path.suffix not in SOURCE_SUFFIXES:
                continue
            # A module tree inside another (the base image inside the fixture folder) is read once.
            if any(path.is_relative_to(inner) for inner in nested_trees(repo, name)):
                continue
            if any(path.is_relative_to(tree) and not any(path.is_relative_to(n) for n in nested)
                   for tree, nested in checked):
                continue
            found.append(
                Violation(
                    path.relative_to(repo).as_posix(),
                    1,
                    "(source file)",
                    "source of the module in no checked tree: no rule covers it",
                )
            )
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--repo", default=".", help="repository root (default: current directory)")
    parser.add_argument(
        "--crux-root",
        help="Crux checkout; when given, <crux/NAME.h> must be one of its public headers",
    )
    args = parser.parse_args(argv)
    repo = pathlib.Path(args.repo)
    if not repo.is_dir():
        print(f"error: {repo} is not a directory", file=sys.stderr)
        return 2
    try:
        violations = check(repo, args.crux_root)
    except ValueError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    for v in violations:
        print(f"{v.path}:{v.line}: {v.include}: {v.reason}")
    if violations:
        print(f"{len(violations)} boundary violation(s)")
        return 1
    print("boundary check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
