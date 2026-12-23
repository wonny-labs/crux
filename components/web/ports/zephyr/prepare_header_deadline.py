#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the pinned HTTP server core with a header deadline, send timeout and timed close, not in Zephyr.

patches/zephyr/README.md describes the correction. It follows scripts/prepare-mmc-cache-flush.py:
an exact source hash, the patch applied to a copy in a temporary directory, and an exact result
hash. It sits beside the web adapter, the one component that builds it.

Two sources are accepted, each with its own patch and result: the file at the pinned Zephyr v4.5.0,
and the file at Zephyr v4.4.2, which the wolfSSL TLS socket runs still build on. Any other file is
refused.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

PATCHES = Path(__file__).resolve().parents[4] / "patches/zephyr"
# upstream SHA-256: (patch, SHA-256 of the patched file)
SOURCES = {
    # Zephyr v4.5.0, the pin of west.yml.
    "db56e2d173caed14e3b5e463b2a3e98bf40944ad6aab1a95f789b9ed04dabb9b": (
        PATCHES / "http-header-deadline.patch",
        "974968df863ea194a548ee6d738eb9efe7cdf46711ac0b0d9ddfa77942082e85"),
    # Zephyr v4.4.2, the line of the wolfSSL TLS socket patch.
    "f0d0ce9123bb2b07fd512c04a8f94d8b0142e80c54894adddd83b61e0e1e5150": (
        PATCHES / "http-header-deadline-v4.4.2.patch",
        "74eed6fde2ef0ef5e3768f5bdd8a29ca4ae86e57ae0377b28f03796df9e5c076"),
}
RELATIVE_SOURCE = Path("subsys/net/lib/http/http_server_core.c")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def prepare(zephyr, output):
    zephyr = zephyr.resolve()
    output = output.resolve()
    if output.is_relative_to(zephyr):
        raise ValueError("Generated source must remain outside the Zephyr checkout")
    source = (zephyr / RELATIVE_SOURCE).resolve()
    original = source.read_bytes()
    if digest(original) not in SOURCES:
        raise ValueError("Unsupported upstream HTTP server source; no generated source written")
    patch_file, patched_sha256 = SOURCES[digest(original)]
    patch = patch_file.read_bytes()
    # --no-index isolates application from any enclosing Git worktree.
    with tempfile.TemporaryDirectory(prefix="crux-http-") as directory:
        work = Path(directory)
        copied = work / RELATIVE_SOURCE
        copied.parent.mkdir(parents=True)
        copied.write_bytes(original)
        frozen_patch = work / "correction.patch"
        frozen_patch.write_bytes(patch)
        for check in (["--check"], []):
            subprocess.run(["git", "apply", "--no-index", *check, "--whitespace=error-all",
                            str(frozen_patch)], cwd=work, check=True)
        corrected = copied.read_bytes()
    if digest(corrected) != patched_sha256:
        raise ValueError("Unexpected patched HTTP server source; no generated source written")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(corrected)
    metadata = {
        "upstream_source": str(source),
        "upstream_sha256": digest(original),
        "patch_sha256": digest(patch),
        "generated_sha256": digest(corrected),
        "scope": ("an HTTP/1 request head, and a request that no route has until the server has "
                  "answered all of it, are under CONFIG_CRUX_WEB_HEADER_DEADLINE_MS, also when the "
                  "send of an answer times out, a client that starts another request after such a lost "
                  "answer is closed, every accepted socket sends under "
                  "CONFIG_CRUX_WEB_SEND_TIMEOUT_MS, and a client whose time is up, by the header "
                  "deadline or the inactivity timer, is closed with a reset"),
    }
    output.with_suffix(".json").write_text(json.dumps(metadata, indent=2) + "\n")
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("zephyr", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.zephyr.resolve(), args.output.resolve())


if __name__ == "__main__":
    main()
