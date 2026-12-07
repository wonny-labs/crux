#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail when the resolved west workspace would activate a GPL stack of the Crux manifest.

The Crux manifest puts Mbed TLS and TF-PSA-Crypto in the same optional group as wolfSSL,
wolfSSH and wolfPSA (``crux-secure-management``). The group is off by default. A product that
enables it would activate (and so fetch) all five unless its manifest narrows the Crux import. This repository
narrows the import with ``import: name-blocklist`` on the ``crux`` project, so the three
wolf projects are not in the resolved manifest at all. This script checks that on two inputs:

* ``--mode default`` reads ``west list --all -f '{name} {active}'`` of the workspace as it is
  used by every job. No wolf project is listed, the Mbed pair is not active (the group is
  off) and Reliance Edge (GPLv2, group ``crux-reliance``) is not active.
* ``--mode mbed`` reads the same listing after ``crux-secure-management`` is switched on in the
  runner. No wolf project is listed, the Mbed pair is active and Reliance Edge is not active.

``check_manifest`` is the static counterpart over the parsed ``west.yml``: the Crux import must
be narrowed by name so that no wolf project passes, and no optional group of the Crux manifest
(``OPTIONAL_GROUPS``) is enabled. Only name
filters are understood. The listing is the evidence, the static check is the quick guard that
runs without west. With ``--baseline`` (the default listing) in ``--mode mbed``, the projects
that become active when the group is switched on must be exactly the Mbed pair, so a project
that Crux adds to the group later fails the check.

Exit status: 0 when the check passes, 1 when it finds a problem, 2 when the input cannot be read.
"""

import argparse
import sys

WOLF_PROJECTS = ("wolfssl", "wolfssh", "wolfpsa")
MBED_PROJECTS = ("mbedtls", "tf-psa-crypto")
RELIANCE_PROJECT = "reliance-edge"
OPTIONAL_GROUPS = ("crux-secure-management", "crux-reliance", "crux-boot", "crux-rtt", "crux-framework-test")
# A listing that lacks these did not resolve the Crux and Zephyr manifests, so it proves nothing.
REQUIRED_ACTIVE = ("crux", "zephyr")
MODES = ("default", "mbed")


def parse_listing(text):
    """Return {name: active} from lines of ``<name> <active|inactive>``, the way ``west list``
    prints ``{active}``. Raise ValueError for any other line."""
    projects = {}
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        fields = line.split()
        if len(fields) != 2 or fields[1] not in ("active", "inactive"):
            raise ValueError(f"line {number} is not '<name> <active|inactive>': {line!r}")
        projects[fields[0]] = fields[1] == "active"
    return projects


def check_listing(text, mode, crux_is_manifest=False):
    """Return a list of problems with a `west list --all` listing, empty when it passes.

    With crux_is_manifest, Crux is the manifest repository of the workspace (the framework's CI
    workspace, ADR-0032), which west lists as `manifest`, not as a project `crux`."""
    if mode not in MODES:
        raise ValueError(f"unknown mode {mode!r}, expected one of {MODES}")
    projects = parse_listing(text)
    problems = []
    required = tuple("manifest" if name == "crux" and crux_is_manifest else name for name in REQUIRED_ACTIVE)
    for name in required:
        if projects.get(name) is not True:
            problems.append(f"{name} is not an active project: the manifest did not resolve")
    for name in WOLF_PROJECTS:
        if name in projects:
            state = "active" if projects[name] else "inactive"
            problems.append(f"{name} is in the resolved manifest ({state}): the import is not narrowed")
    if projects.get(RELIANCE_PROJECT):
        problems.append(f"{RELIANCE_PROJECT} is active: its group must stay off")
    for name in MBED_PROJECTS:
        active = projects.get(name, False)
        if mode == "mbed" and not active:
            problems.append(f"{name} is not active with the Mbed TLS group on")
        if mode == "default" and active:
            problems.append(f"{name} is active in the default workspace: the group must stay off")
    return problems


def check_group_delta(default_text, mbed_text):
    """Return problems when the projects that the group activates are not exactly the Mbed pair.

    Compares the active projects of the group-on listing with those of the default listing. A
    project that Crux later adds to the group shows up here even if it is not a known GPL stack.
    """
    active = {
        mode: {name for name, on in parse_listing(text).items() if on}
        for mode, text in (("default", default_text), ("mbed", mbed_text))
    }
    added = active["mbed"] - active["default"]
    problems = []
    for name in sorted(added - set(MBED_PROJECTS)):
        problems.append(f"{name} becomes active with the Mbed TLS group on, and it is not an Mbed module")
    for name in MBED_PROJECTS:
        if name not in added:
            problems.append(f"{name} does not become active with the Mbed TLS group on")
    return problems


def check_manifest(manifest):
    """Return a list of problems with the parsed `manifest:` mapping of west.yml."""
    problems = []
    for entry in manifest.get("group-filter") or []:
        entry = str(entry)
        if entry.startswith("+") and entry[1:] in OPTIONAL_GROUPS:
            problems.append(f"{entry[1:]} is enabled in the manifest: optional groups stay off")
    crux = next((p for p in manifest.get("projects", []) if p.get("name") == "crux"), None)
    if crux is None:
        # The framework's CI workspace has Crux as its manifest repository and imports Crux's own
        # west.yml from self (ADR-0032).
        own = manifest.get("self") or {}
        if "import" not in own:
            return problems + ["the manifest has no crux project and no self import of Crux's west.yml"]
        crux = own
    imported = crux.get("import")
    if not isinstance(imported, dict):
        return problems + ["the crux import is not narrowed: it has no name filter"]
    blocklist = imported.get("name-blocklist")
    allowlist = imported.get("name-allowlist")
    if blocklist is None and allowlist is None:
        return problems + [
            "the crux import is not narrowed: it has no name-blocklist or name-allowlist"
        ]
    for name in WOLF_PROJECTS:
        if blocklist is not None and name not in blocklist:
            problems.append(f"the crux import does not block {name}")
        if allowlist is not None and name in allowlist:
            problems.append(f"the crux import allows {name}")
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--mode", choices=MODES, required=True)
    parser.add_argument(
        "--baseline",
        help="with --mode mbed: the default listing; the projects that become active must be "
        "exactly the Mbed pair",
    )
    parser.add_argument(
        "--listing", help="file with `west list --all -f '{name} {active}'`; default stdin"
    )
    parser.add_argument(
        "--crux-is-manifest", action="store_true",
        help="Crux is the manifest repository of the workspace, listed as `manifest`",
    )
    args = parser.parse_args(argv)
    if args.baseline and args.mode != "mbed":
        print("check_mbed_only: --baseline needs --mode mbed", file=sys.stderr)
        return 2
    try:
        if args.listing:
            with open(args.listing) as handle:
                text = handle.read()
        else:
            text = sys.stdin.read()
        problems = check_listing(text, args.mode, args.crux_is_manifest)
        if args.baseline:
            with open(args.baseline) as handle:
                problems += check_group_delta(handle.read(), text)
    except (OSError, ValueError) as error:
        print(f"check_mbed_only: {error}", file=sys.stderr)
        return 2
    for problem in problems:
        print(f"PROBLEM {problem}")
    if problems:
        return 1
    print(f"Mbed-only check passed ({args.mode})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
