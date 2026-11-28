#!/usr/bin/env python3
"""Check that a built Zephyr image is a release image without SEGGER RTT.

An RTT shell has no login: anyone with a debug probe on the board gets a shell. RTT buffers also
take RAM. Crux keeps RTT to development images: an image that sets CONFIG_USE_SEGGER_RTT, or any
RTT symbol, must also set CONFIG_CRUX_DEVELOPMENT_IMAGE. HAS_SEGGER_RTT only says that the SoC could
support RTT, so it does not count.

By default this is a release check: it also fails on an image with CONFIG_CRUX_DEVELOPMENT_IMAGE,
so a release pipeline cannot pass a development image. --allow-development lets a marked image pass,
for development CI; it never allows RTT in an image without the mark.

With --elf or --nm-output, it also inspects an image that is not marked: the RTT control block
_SEGGER_RTT must not be defined. The kernel entry z_cstart must be listed, because a stripped image
or an empty listing would otherwise pass having shown nothing.

cmake/CruxDevelopmentRtt.cmake applies the RTT rule at configuration, to every Crux Zephyr build.
See docs/rtt-development-console.md.

Usage: check-release-rtt.py --config <build>/zephyr/.config [--elf <build>/zephyr/zephyr.elf]
                            [--allow-development]
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

DEVELOPMENT = "CRUX_DEVELOPMENT_IMAGE"
CAPABILITY_ONLY = ("HAS_SEGGER_RTT",)
RTT_SYMBOL = re.compile(r"(^|_)RTT(_|$)")
SETTING = re.compile(r"^CONFIG_([A-Za-z0-9_]+)=(.*)$")
CONTROL_BLOCK = "_SEGGER_RTT"
KERNEL_ENTRY = "z_cstart"


def read_config(text):
    """The symbols a .config sets. A symbol that is not set has no CONFIG_X= line, or says =n."""
    settings = {}
    for line in text.splitlines():
        match = SETTING.match(line.strip())
        if match and match.group(2) != "n":
            settings[match.group(1)] = match.group(2)
    return settings


def rtt_symbols(settings):
    return sorted(symbol for symbol in settings
                  if RTT_SYMBOL.search(symbol) and symbol not in CAPABILITY_ONLY)


def config_errors(settings, allow_development=False):
    # Zephyr always sets something, so this is the wrong file, and it would otherwise pass.
    if not settings:
        return ["the .config holds no settings"]
    if DEVELOPMENT in settings:
        if allow_development:
            return []
        return [f"CONFIG_{DEVELOPMENT} is set: this is a development image, never a release image "
                "(pass --allow-development only in development CI)"]
    return [f"CONFIG_{symbol} is set: only an image with CONFIG_{DEVELOPMENT}=y may use RTT"
            for symbol in rtt_symbols(settings)]


def read_symbols(text):
    """Defined symbol names from `nm` output. Undefined references (type U) do not count."""
    names = set()
    for line in text.splitlines():
        fields = line.split()
        if len(fields) >= 3 and fields[-2].upper() != "U":
            names.add(fields[-1])
    return names


def image_errors(names):
    if KERNEL_ENTRY not in names:
        return [f"the symbol listing has no {KERNEL_ENTRY}: pass an unstripped zephyr.elf"]
    if CONTROL_BLOCK in names:
        return [f"the image defines the RTT control block {CONTROL_BLOCK}"]
    return []


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--config", required=True, type=Path, help="the image's zephyr/.config")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--elf", type=Path, help="the image's unstripped zephyr.elf, read with nm")
    group.add_argument("--nm-output", type=Path, help="a saved `nm` listing of the image")
    parser.add_argument("--allow-development", action="store_true",
                        help=f"pass an image with CONFIG_{DEVELOPMENT}=y (development CI only, never release)")
    args = parser.parse_args(argv)

    try:
        settings = read_config(args.config.read_text(encoding="utf-8"))
    except OSError as error:
        print(f"error: cannot read {args.config}: {error.strerror}", file=sys.stderr)
        return 1
    errors = config_errors(settings, args.allow_development)
    if not errors and DEVELOPMENT not in settings and (args.elf or args.nm_output):
        try:
            if args.elf:
                nm = os.environ.get("NM", "nm")
                listing = subprocess.run([nm, str(args.elf)], check=True, text=True,
                                         stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout
            else:
                listing = args.nm_output.read_text(encoding="utf-8")
        except (OSError, subprocess.CalledProcessError) as error:
            print(f"error: cannot list the image's symbols: {error}", file=sys.stderr)
            return 1
        errors = image_errors(read_symbols(listing))
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if errors:
        print("A release image must not use RTT. See docs/rtt-development-console.md.", file=sys.stderr)
        return 1
    if DEVELOPMENT in settings:
        print("OK: development image, allowed by --allow-development")
    else:
        print("OK: release image without RTT")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
