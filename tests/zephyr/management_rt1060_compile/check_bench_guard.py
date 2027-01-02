#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The bench guards of the RT1060-EVKB bench image refuse every build that is not the declared bench image (C1).

Three levels, as docs/rt1060-management-image-feasibility.md describes: bench_guard.cmake at configuration,
src/bench_guard.h at compilation, and Kconfig.bench at configuration of Kconfig. This script breaks each guard in
turn and shows that the build refuses, as tests/native/management_composition/check_ssh_guard.py does for native_sim:

  * CMake: bench_guard.cmake runs in script mode, with no Zephyr, once with a good bench and then with each
    setting broken, and must refuse with that setting's reason. The good bench must pass.
  * C: bench_guard.h and every source of the image that holds a test form are compiled with each definition removed.
  * Kconfig: Kconfig.bench is loaded with Kconfiglib over a stub of the few Zephyr symbols it names, and every
    symbol assigned under a broken condition must drop to n. Zephyr only warns about a dropped assignment, so
    bench_guard.cmake is what refuses it in a build.
  * Mutation (default; --no-mutants skips it): each guard is weakened in a copy of the files, one at a time, and the
    checks above must then fail. A guard that no check exercises would survive and fail this script.

It needs cmake, cc, and for the Kconfig level Kconfiglib (pip's `kconfiglib`, or Zephyr's scripts/kconfig found
through ZEPHYR_BASE, CRUX_WORKSPACE or the folder beside the repository). It touches no board and no network.
"""
import argparse
import concurrent.futures
import contextlib
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
KCONFIGLIB_SUBDIR = Path("scripts") / "kconfig"
# The symbols that Kconfig.bench names, with prompts so that the script can assign them, as a conf file does.
STUB_KCONFIG = """
config BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI
	bool "stub"
config BOARD_REVISION
	string "stub"
config ENTROPY_MCUX_TRNG
	bool "stub"
config TEST_RANDOM_GENERATOR
	bool "stub"
config FAKE_ENTROPY_NATIVE_SIM
	bool "stub"
config NET_DHCPV4
	bool "stub"
config NET_IPV6
	bool "stub"
config RTC
	bool "stub"
config DISK_DRIVER_RAM
	bool "stub"
config DISK_DRIVER_SDMMC
	bool "stub"
config WOLFSSL_RSA
	bool "stub"
config WOLFSSL_HAS_SETTINGS_FILE
	bool "stub"
config NET_TCP_ISN_RFC6528
	bool "stub"
source "{kconfig_bench}"
"""


# What each refusal said, for --verbose: (level, case, the line of the refusal).
TRANSCRIPT = []


def refused_for(result, reason):
    """The build failed, and the reason is in an error line: a #warning or a note with that text does not count."""
    error_lines = [line for line in result.stderr.splitlines() if "error" in line]
    return result.returncode != 0 and any(reason in line for line in error_lines)


def squeeze(text):
    """CMake wraps its messages, so a reason is looked for with the line breaks removed."""
    return " ".join(text.split())


class Tree:
    """The files of the image that the guards live in, either the real ones or a mutated copy."""

    def __init__(self, root):
        self.root = Path(root)
        self.declaration = json.loads((self.root / "bench_declaration.json").read_text())

    @property
    def board(self):
        return self.declaration["board"]

    @property
    def address(self):
        return self.declaration["network"]["address"]

    def form(self, name):
        return self.declaration["test_forms"][name]

    def selected_forms(self):
        return [f["symbol"] for f in self.declaration["test_forms"].values() if f["state"] == "selected"]

    def reserved_forms(self):
        return [f["symbol"] for f in self.declaration["test_forms"].values() if f["state"] != "selected"]


# ---- CMake level -----------------------------------------------------------------------------------------------


ZEPHYR_REASON = "is not the build-local Zephyr copy with the declared patches"


def sha256_text(text):
    return hashlib.sha256(text.encode()).hexdigest()


def declared_hashes(tree):
    return [patch["sha256"] for patch in tree.declaration["patched_zephyr"]["patches"]]


def marker_of(declaration_block, hashes=None, pin=None):
    """The text of the one marker of the copy: the pin and the hashes of the patches in order of application."""
    hashes = [p["sha256"] for p in declaration_block["patches"]] if hashes is None else hashes
    return f"{pin or declaration_block['zephyr_pin']} {' '.join(hashes)}\n"


def make_zephyr_base(tree, directory, marker=None, pin=None, states=None, edits=None, texts=None, missing=(),
                     declaration_change=None, stray=()):
    """A stand-in for the build-local Zephyr copy with every declared patch applied (D8, row C11): the one marker, and a file
    for each patched file (none for a deleted one), plus a declaration copy that names the hashes of those files.

    ``texts`` gives the copy's content for a path that differs from the declared one (or exists, for a deleted file),
    ``missing`` the paths that are not made, ``stray`` the names of other markers, and ``declaration_change`` edits the
    declaration copy first (a third patch, a deleted file)."""
    base = Path(directory) / "zephyr"
    base.mkdir(parents=True, exist_ok=True)
    declaration = declared_with(tree, states)
    for (section, key), value in (edits or {}).items():
        declaration[section][key] = value
    if declaration_change is not None:
        declaration_change(declaration)
    block = declaration["patched_zephyr"]
    texts = texts or {}
    for entry in block["patched_files"]:
        path = entry["path"]
        declared_text = f"patched {path}"
        if entry["change"] != "deleted":
            entry["sha256"] = sha256_text(declared_text)
        if path in missing or (entry["change"] == "deleted" and path not in texts):
            continue
        target = base / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(texts.get(path, declared_text))
    if marker is not False:
        (base / block["marker_file"]).write_text(marker if marker is not None else marker_of(block, pin=pin))
    for name in stray:
        (base / name).write_text("another marker\n")
    declared = Path(directory) / "declaration.json"
    declared.write_text(json.dumps(declaration))
    return base, declared


def declared_with(tree, states=None):
    """A copy of the declaration, with the state of some test forms changed: {form name: state}."""
    declaration = json.loads(json.dumps(tree.declaration))
    for name, state in (states or {}).items():
        declaration["test_forms"][name]["state"] = state
    return declaration


def backend_settings(declaration):
    """The File provider and disk drivers that the declared file backend goes with (row C3, D2)."""
    forms = declaration["test_forms"]
    if forms["microsd_card"]["state"] == "selected":
        return {"CONFIG_CRUX_FILE_FATFS_RT1060": "y", "CONFIG_DISK_DRIVER_SDMMC": "y"}
    return {"CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": "y", "CONFIG_DISK_DRIVER_RAM": "y"}


# The settings that the buffer and heap rule of row C6 reads (bench_guard.cmake, step 10). They come from the real
# target.conf, so that the control also shows that the image's own configuration meets the rule.
BUFFER_SETTINGS = ("NET_BUF_DATA_SIZE", "NET_BUF_RX_COUNT", "NET_BUF_TX_COUNT", "NET_PKT_RX_COUNT",
                   "NET_PKT_TX_COUNT", "NET_TCP_MAX_RECV_WINDOW_SIZE", "NET_TCP_MAX_SEND_WINDOW_SIZE",
                   "ETH_NXP_ENET_RX_BUFFERS", "CRUX_SSH_MAX_CONNECTIONS", "HTTP_SERVER_MAX_CLIENTS",
                   "CRUX_WEB_BACKLOG", "CRUX_SSH_WINDOW_BYTES", "COMMON_LIBC_MALLOC_ARENA_SIZE")


def target_conf_values():
    """CONFIG_ settings of target.conf, by name without the prefix. The mutants change the guards and not this file."""
    values = {}
    for line in (HERE / "target.conf").read_text().splitlines():
        match = re.match(r"^CONFIG_([A-Z0-9_]+)=(.*)$", line)
        if match:
            values[match.group(1)] = match.group(2).strip('"')
    return values


def ceil_div(numerator, denominator):
    return -(-numerator // denominator)


def buffer_needs(declaration, values):
    """What the declared load needs, with the rule of row C6 written again here, apart from bench_guard.cmake.

    Network: a connection holds at most one window of received data that its application has not read, each segment
    in its own packet, and the driver's ring may hold frames beside. Every pool is the load plus a margin."""
    b = declaration["network_buffers"]
    h = declaration["heap"]
    data = int(values["NET_BUF_DATA_SIZE"])
    ssh = int(values["CRUX_SSH_MAX_CONNECTIONS"])
    http = int(values["HTTP_SERVER_MAX_CLIENTS"])
    ring = int(values["ETH_NXP_ENET_RX_BUFFERS"])
    window = b["window_segments"] * b["mss_bytes"]
    frame_bufs = ceil_div(b["frame_bytes"], data)
    served = ssh + http
    connections = served + int(values["CRUX_WEB_BACKLOG"])
    typical_segments = ceil_div(window, b["typical_segment_bytes"])
    typical_bufs = ceil_div(b["typical_segment_bytes"] + b["segment_header_bytes"], data)
    held_bufs = max(b["window_segments"] * frame_bufs, typical_segments * typical_bufs)
    held_pkts = max(b["window_segments"], typical_segments)
    senders = ssh + 1 + b["sender_threads_beyond_slots"]
    margin = b["margin_percent"]
    ssh_each = max(h["ssh_connection_floor_bytes"], 2 * int(values["CRUX_SSH_WINDOW_BYTES"]) + h["ssh_window_extra_bytes"])
    tls_each = 2 * (h["tls_record_bytes"] + h["tls_record_overhead_bytes"]) + h["tls_connection_object_bytes"]
    paper_peak = ssh * ssh_each + http * tls_each + h["tls_handshake_bytes"] + h["other_users_bytes"]
    return {
        "window": window,
        "ring_min": b["window_segments"] + b["ring_spare_frames"],
        "rx_bufs": ceil_div(margin * (connections * held_bufs + ring * frame_bufs), 100),
        "tx_bufs": ceil_div(margin * (served * ceil_div(window, data) + senders * (frame_bufs + b["header_buffers_per_sender"])), 100),
        "rx_pkts": ceil_div(margin * (connections * held_pkts + ring), 100),
        "tx_pkts": ceil_div(margin * senders * b["packets_per_sender"], 100),
        "paper_peak": paper_peak,
        "arena": ceil_div(paper_peak * 100, h["paper_peak_limit_percent"]),
    }


def good_cmake_settings(tree, declaration=None):
    declaration = declaration or tree.declaration
    net = declaration["network"]
    listeners = declaration["listeners"]
    settings = {
        "CRUX_MANAGEMENT_BENCH_IMAGE": "ON",
        "CONFIG_BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI": "y",
        "CONFIG_BOARD_TARGET": tree.board["kconfig_target"],
        "CONFIG_BOARD_REVISION": tree.board["revision"],
        "CONFIG_CRUX_MANAGEMENT_BENCH_IMAGE": "y",
        "CONFIG_ENTROPY_MCUX_TRNG": "y",
        "CONFIG_WOLFPSA": "y",
        "CONFIG_NET_TCP_ISN_RFC6528": "y",
        "CONFIG_CRUX_SSH": "y",
        "CONFIG_CRUX_SSH_CLI": "y",
        "CONFIG_CRUX_SSH_SFTP": "y",
        "CONFIG_CRUX_WEB": "y",
        "CONFIG_CRUX_LOGGING": "y",
        "CONFIG_CRUX_WEB_BIND_ADDRESS": net["address"],
        "CONFIG_CRUX_SSH_BIND_ADDRESS": net["address"],
        "CONFIG_CRUX_WEB_PORT": str(listeners["https_port"]),
        "CONFIG_CRUX_SSH_PORT": str(listeners["ssh_port"]),
    }
    for form in declaration["test_forms"].values():
        if form["state"] == "selected":
            settings[f"CONFIG_{form['symbol']}"] = "y"
    settings.update(backend_settings(declaration))
    values = target_conf_values()
    for name in BUFFER_SETTINGS:
        settings[f"CONFIG_{name}"] = values.get(name, "")
    return settings


def cmake_cases(tree):
    """(name, how to break the good settings, the reason of the refusal)."""
    net = tree.declaration["network"]
    cases = [
        ("no declaration", {"CRUX_MANAGEMENT_BENCH_IMAGE": None}, "not a declared RT1060-EVKB bench image"),
        ("a native test image's declaration only", {"CRUX_MANAGEMENT_BENCH_IMAGE": None,
                                                    "CRUX_NATIVE_MANAGEMENT_TEST_IMAGE": "ON"},
         "not a declared RT1060-EVKB bench image"),
        ("native_sim", {"CONFIG_BOARD_NATIVE_SIM": "y"}, "is restricted to"),
        ("another board", {"CONFIG_BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI": None}, "is restricted to"),
        ("another target of this board", {"CONFIG_BOARD_TARGET": "mimxrt1060_evk@B/mimxrt1062/hyperflash"},
         "is restricted to"),
        ("revision A", {"CONFIG_BOARD_REVISION": "A"}, "is restricted to"),
        ("no Kconfig declaration", {"CONFIG_CRUX_MANAGEMENT_BENCH_IMAGE": None},
         "Kconfig declaration CONFIG_CRUX_MANAGEMENT_BENCH_IMAGE is not set"),
        ("a test random generator", {"CONFIG_TEST_RANDOM_GENERATOR": "y"}, "over the TRNG driver"),
        ("fake entropy", {"CONFIG_FAKE_ENTROPY_NATIVE_SIM": "y"}, "over the TRNG driver"),
        ("no TRNG driver", {"CONFIG_ENTROPY_MCUX_TRNG": None}, "over the TRNG driver"),
        ("no wolfPSA", {"CONFIG_WOLFPSA": None}, "needs the Wolf profile"),
        ("the Mbed profile", {"CONFIG_MBEDTLS": "y"}, "needs the Wolf profile"),
        ("the Mbed PSA provider", {"CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS": "y"}, "needs the Wolf profile"),
        # wolfCrypt without RSA (row C9, D11): the setting that drops it, and the setting that would hide it.
        ("RSA in wolfCrypt", {"CONFIG_WOLFSSL_RSA": "y"}, "has no RSA"),
        ("a wolfSSL settings file", {"CONFIG_WOLFSSL_HAS_SETTINGS_FILE": "y"},
         "takes wolfSSL's settings from the module's Kconfig options only"),
        ("no SSH", {"CONFIG_CRUX_SSH": None}, "HTTPS only, and SSH with CLI and SFTP"),
        ("no command line", {"CONFIG_CRUX_SSH_CLI": None}, "HTTPS only, and SSH with CLI and SFTP"),
        ("no SFTP", {"CONFIG_CRUX_SSH_SFTP": None}, "HTTPS only, and SSH with CLI and SFTP"),
        ("no web", {"CONFIG_CRUX_WEB": None}, "HTTPS only, and SSH with CLI and SFTP"),
        ("plain HTTP", {"CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS": "y"}, "HTTPS only, and SSH with CLI and SFTP"),
        ("no Crux Logging", {"CONFIG_CRUX_LOGGING": None}, "CONFIG_CRUX_LOGGING is required"),
        ("DHCP", {"CONFIG_NET_DHCPV4": "y"}, "DHCP, IPv6 and automatic address configuration are refused"),
        ("IPv6", {"CONFIG_NET_IPV6": "y"}, "DHCP, IPv6 and automatic address configuration are refused"),
        ("automatic address configuration", {"CONFIG_NET_CONFIG_SETTINGS": "y"},
         "DHCP, IPv6 and automatic address configuration are refused"),
        ("HTTPS on every address", {"CONFIG_CRUX_WEB_BIND_ADDRESS": ""}, "HTTPS listener must listen on the bench address only"),
        ("HTTPS on 0.0.0.0", {"CONFIG_CRUX_WEB_BIND_ADDRESS": "0.0.0.0"},
         "HTTPS listener must listen on the bench address only"),
        ("HTTPS on another address", {"CONFIG_CRUX_WEB_BIND_ADDRESS": "192.168.77.3"},
         "HTTPS listener must listen on the bench address only"),
        ("SSH on every address", {"CONFIG_CRUX_SSH_BIND_ADDRESS": ""}, "SSH listener must listen on the bench address only"),
        ("SSH on 0.0.0.0", {"CONFIG_CRUX_SSH_BIND_ADDRESS": "0.0.0.0"},
         "SSH listener must listen on the bench address only"),
        ("SSH on the peer's address", {"CONFIG_CRUX_SSH_BIND_ADDRESS": tree.declaration["network"]["peer"]},
         "SSH listener must listen on the bench address only"),
        ("another HTTPS port", {"CONFIG_CRUX_WEB_PORT": "8443"}, "listener ports are the declared ones"),
        ("another SSH port", {"CONFIG_CRUX_SSH_PORT": "2222"}, "listener ports are the declared ones"),
        ("a time source", {"CONFIG_RTC": "y"}, "has no time source"),
        ("mkfs on mount", {"CONFIG_FS_FATFS_MOUNT_MKFS": "y"}, "never formats a card"),
        ("an unknown bench test form", {"CONFIG_CRUX_BENCH_INVENTED_FORM": "y"},
         "does not list"),
        # The file backend (row C3, D2): the provider, the disk drivers and the form agree, and no card is reachable.
        ("no RAM disk provider", {"CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": None},
         "needs the RAM disk File provider and the RAM disk driver"),
        ("no RAM disk driver", {"CONFIG_DISK_DRIVER_RAM": None},
         "needs the RAM disk File provider and the RAM disk driver"),
        ("the SD card driver in the RAM disk image", {"CONFIG_DISK_DRIVER_SDMMC": "y"}, "has no card"),
        ("the USDHC host in the RAM disk image", {"CONFIG_IMX_USDHC": "y"}, "has no card"),
        ("the microSD provider in the RAM disk image", {"CONFIG_CRUX_FILE_FATFS_RT1060": "y"}, "has no card"),
        ("a flash disk in the RAM disk image", {"CONFIG_DISK_DRIVER_FLASH": "y"}, "has no card"),
        ("both file forms declared selected and set",
         {"DECLARATION_STATES": {"microsd_card": "selected"}, "CONFIG_CRUX_BENCH_FILE_MICROSD": "y"},
         "has exactly one file backend"),
        ("no file form declared selected and none set",
         {"DECLARATION_STATES": {"ram_disk": "reserved"}, "CONFIG_CRUX_BENCH_FILE_RAM_DISK": None,
          "CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": None, "CONFIG_DISK_DRIVER_RAM": None},
         "needs a file backend"),
        ("the microSD form declared selected, with no microSD provider",
         {"DECLARATION_STATES": {"ram_disk": "reserved", "microsd_card": "selected"},
          "CONFIG_CRUX_FILE_FATFS_RT1060": None}, "needs the microSD File provider and the SD card driver"),
        ("the microSD form declared selected, with no SD card driver",
         {"DECLARATION_STATES": {"ram_disk": "reserved", "microsd_card": "selected"},
          "CONFIG_DISK_DRIVER_SDMMC": None}, "needs the microSD File provider and the SD card driver"),
        ("the microSD form declared selected, with the RAM disk provider",
         {"DECLARATION_STATES": {"ram_disk": "reserved", "microsd_card": "selected"},
          "CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": "y"}, "has no RAM disk"),
        ("the microSD form declared selected, with the RAM disk driver",
         {"DECLARATION_STATES": {"ram_disk": "reserved", "microsd_card": "selected"},
          "CONFIG_DISK_DRIVER_RAM": "y"}, "has no RAM disk"),
    ]
    cases.extend(buffer_cases(tree))
    for name, form in tree.declaration["test_forms"].items():
        symbol = f"CONFIG_{form['symbol']}"
        if form["state"] == "selected":
            cases.append((f"the test form {name} not set", {symbol: None}, "is declared selected"))
        else:
            cases.append((f"the reserved test form {name} set", {symbol: "y"}, "is reserved and nothing implements it"))
    # T11 and row C11, D-c: the patch list of the build-local copy; the setting that makes the stack use the second patch's key; and
    # the test stack that skips it.
    cases.extend(patch_cases(tree))
    cases.extend([
        ("no RFC 6528 initial sequence number", {"CONFIG_NET_TCP_ISN_RFC6528": None},
         "CONFIG_NET_TCP_ISN_RFC6528 is required, because without it Zephyr takes the number from sys_rand32_get()"),
        ("the test network stack", {"CONFIG_NET_TEST": "y"}, "skip tcp_init_isn() and are refused"),
        ("the test TCP protocol", {"CONFIG_NET_TEST_PROTOCOL": "y"}, "skip tcp_init_isn() and are refused"),
    ])
    return cases


def patched_files(tree):
    return tree.declaration["patched_zephyr"]["patched_files"]


def with_a_deleted_file_and_a_third_patch(declaration):
    """A declaration with a third patch that deletes subsys/removed.c, which the first patch touched before: the shapes the
    guard must read generally, and that the real declaration does not have."""
    block = declaration["patched_zephyr"]
    block["patches"].append({"name": "third.patch", "sha256": "7" * 64})
    block["patched_files"].append({"path": "subsys/removed.c", "change": "deleted", "sha256": None, "patches": ["third.patch"]})
    block["patched_files"][0]["patches"].append("third.patch")


def patch_controls(tree):
    """Declarations that the guard accepts, with the copy made to match."""
    return [
        ("a third patch, a file that it deletes (absent) and a file that two patches touch",
         {"DECLARATION_CHANGE": with_a_deleted_file_and_a_third_patch}),
    ]


def patch_cases(tree):
    """The patch list of the build-local copy (T11 of docs/rt1060-bench-freeze-and-capture-design.md): a missing, an extra, a
    changed and a reordered patch, a patched file that differs or is missing, an unpatched tree, a marker that is wrong in any
    part, another marker, and a deleted file that is still there. Each is a copy that the guard must refuse for its own reason."""
    block = tree.declaration["patched_zephyr"]
    hashes = declared_hashes(tree)
    marker_name = block["marker_file"]
    differs = f"the marker {marker_name} differs from the pin and the hashes of the patches in the declared order"
    cases = [
        ("no build-local Zephyr copy", {"COPY": dict(marker=False)}, f"the marker {marker_name} is missing"),
        ("a Zephyr copy on another pin", {"COPY": dict(pin="0" * 40)}, differs),
        ("an empty marker", {"COPY": dict(marker="\n")}, differs),
        ("a marker with the pin only", {"COPY": dict(marker=f"{block['zephyr_pin']}\n")}, differs),
        ("a missing patch: the marker of the first step only", {"COPY": dict(marker=marker_of(block, hashes[:1]))}, differs),
        ("a missing patch: the marker of the second patch only", {"COPY": dict(marker=marker_of(block, hashes[1:]))}, differs),
        ("an extra patch: one more hash", {"COPY": dict(marker=marker_of(block, hashes + ["7" * 64]))}, differs),
        ("a changed patch: the last hash replaced", {"COPY": dict(marker=marker_of(block, hashes[:-1] + ["0" * 64]))}, differs),
        ("a changed patch: the first hash replaced", {"COPY": dict(marker=marker_of(block, ["0" * 64] + hashes[1:]))}, differs),
        ("a reordered patch list: the hashes in the other order", {"COPY": dict(marker=marker_of(block, list(reversed(hashes))))}, differs),
        ("a marker on another pin and without its newline", {"COPY": dict(marker=marker_of(block, pin="1" * 40).rstrip("\n"))}, differs),
        ("the marker of the earlier version of the second script beside the one marker", {"COPY": dict(stray=[".crux-isn-fail-closed"])},
         "is a marker that the declaration does not name"),
        ("another marker beside the one marker", {"COPY": dict(stray=[".crux-another-patch"])},
         "is a marker that the declaration does not name"),
        ("an unpatched tree with the right marker", {"COPY": dict(texts={f["path"]: "stock text" for f in patched_files(tree)})},
         "differs from its declared final hash"),
    ]
    for entry in patched_files(tree):
        cases.append((f"the patched file {entry['path']} missing", {"COPY": dict(missing={entry["path"]})}, f"{entry['path']} is missing"))
        cases.append((f"the patched file {entry['path']} not the patched one", {"COPY": dict(texts={entry["path"]: "another file"})},
                      f"{entry['path']} differs from its declared final hash"))
    cases.append(("a file that the patches delete and that is still there",
                  {"DECLARATION_CHANGE": with_a_deleted_file_and_a_third_patch,
                   "COPY": dict(texts={"subsys/removed.c": "still here"})},
                  "subsys/removed.c must be deleted by them and is there"))
    cases.append(("a third patch declared and the marker of two", {"DECLARATION_CHANGE": with_a_deleted_file_and_a_third_patch,
                                                                    "COPY": dict(marker=marker_of(block))}, differs))
    return cases


def buffer_cases(tree):
    """Row C6: the buffers, the windows and the arena must meet the declared load. A pool one below its need is
    refused and the need itself is accepted, so that a changed formula is seen on both sides of the line."""
    values = target_conf_values()
    needs = buffer_needs(tree.declaration, values)
    cases = []
    for name in BUFFER_SETTINGS:
        cases.append((f"{name} not set", {f"CONFIG_{name}": None}, "is not set to a number"))
        cases.append((f"{name} not a number", {f"CONFIG_{name}": "auto"}, "is not set to a number"))
    cases += [
        ("the receive window left to Zephyr (0)", {"CONFIG_NET_TCP_MAX_RECV_WINDOW_SIZE": "0"},
         "receive window must be the declared"),
        ("a receive window one byte over the declared", {"CONFIG_NET_TCP_MAX_RECV_WINDOW_SIZE": str(needs["window"] + 1)},
         "receive window must be the declared"),
        ("a receive window one byte under the declared", {"CONFIG_NET_TCP_MAX_RECV_WINDOW_SIZE": str(needs["window"] - 1)},
         "receive window must be the declared"),
        ("the send window left to Zephyr (0)", {"CONFIG_NET_TCP_MAX_SEND_WINDOW_SIZE": "0"},
         "send window must be the declared"),
        ("a send window of 8 segments", {"CONFIG_NET_TCP_MAX_SEND_WINDOW_SIZE": str(8 * 1460)},
         "send window must be the declared"),
        ("a driver ring one frame short of the window and its spare frames",
         {"CONFIG_ETH_NXP_ENET_RX_BUFFERS": str(needs["ring_min"] - 1)}, "receive ring"),
    ]
    # Pools: at the need accepted (the good settings below are the real ones, which are above), one under refused.
    for label, symbol, need, reason in (
            ("the receive data buffers", "NET_BUF_RX_COUNT", needs["rx_bufs"], "NET_BUF_RX_COUNT"),
            ("the transmit data buffers", "NET_BUF_TX_COUNT", needs["tx_bufs"], "NET_BUF_TX_COUNT"),
            ("the receive packets", "NET_PKT_RX_COUNT", needs["rx_pkts"], "NET_PKT_RX_COUNT"),
            ("the transmit packets", "NET_PKT_TX_COUNT", needs["tx_pkts"], "NET_PKT_TX_COUNT"),
            ("the arena", "COMMON_LIBC_MALLOC_ARENA_SIZE", needs["arena"], "COMMON_LIBC_MALLOC_ARENA_SIZE")):
        cases.append((f"{label} one under the need ({need - 1})", {f"CONFIG_{symbol}": str(need - 1)},
                      f"CONFIG_{reason} {need - 1} is under the {need}"))
    edited = copy_declaration_edit(tree, {("network_buffers", "margin_percent"): 130,
                                          ("heap", "paper_peak_limit_percent"): 60})
    rounded = buffer_needs(edited, values)
    for symbol, key in (("NET_BUF_RX_COUNT", "rx_bufs"), ("NET_BUF_TX_COUNT", "tx_bufs"),
                        ("NET_PKT_RX_COUNT", "rx_pkts"), ("NET_PKT_TX_COUNT", "tx_pkts"),
                        ("COMMON_LIBC_MALLOC_ARENA_SIZE", "arena")):
        cases.append((f"a 130 percent margin and a 60 percent paper peak, {symbol} one under its need",
                      {f"CONFIG_{symbol}": str(rounded[key] - 1), "DECLARATION_EDITS": {
                          ("network_buffers", "margin_percent"): 130, ("heap", "paper_peak_limit_percent"): 60}},
                      f"CONFIG_{symbol} {rounded[key] - 1} is under the {rounded[key]}"))
    cases.append(("a count with letters after its digits", {"CONFIG_NET_BUF_RX_COUNT": "1024k"}, "is not set to a number"))
    # The load is read from the session sizes of D9: more connections or a bigger SSH window raise every need. The
    # pools have headroom over the need of the declared sizes, so the raise that trips them is larger than one.
    cases += [
        ("eight SSH connections, the pools as they are", {"CONFIG_CRUX_SSH_MAX_CONNECTIONS": "8"},
         "CONFIG_NET_BUF_RX_COUNT"),
        ("eight HTTPS clients, the pools as they are", {"CONFIG_HTTP_SERVER_MAX_CLIENTS": "8"},
         "CONFIG_NET_BUF_RX_COUNT"),
        ("a web listener backlog of 8, the pools as they are", {"CONFIG_CRUX_WEB_BACKLOG": "8"},
         "CONFIG_NET_BUF_RX_COUNT"),
        ("a 128 KiB SSH window, the arena as it is", {"CONFIG_CRUX_SSH_WINDOW_BYTES": "131072"},
         "CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE"),
        ("a data buffer of 64 B, the counts as they are", {"CONFIG_NET_BUF_DATA_SIZE": "64"}, "is under the"),
    ]
    return cases


def copy_declaration_edit(tree, edits):
    declaration = json.loads(json.dumps(tree.declaration))
    for (section, key), value in edits.items():
        declaration[section][key] = value
    return declaration


def buffer_controls(tree):
    """Row C6, the other side of the line: each pool and the arena exactly at its need is accepted, and so is a
    configuration with 256 B data buffers whose counts are exactly the (smaller) need of that size. A guard that
    refused the need itself, or that ignored the size of a buffer, fails here."""
    values = target_conf_values()
    needs = buffer_needs(tree.declaration, values)
    controls = [
        ("every pool and the arena exactly at its need", {
            "CONFIG_NET_BUF_RX_COUNT": str(needs["rx_bufs"]), "CONFIG_NET_BUF_TX_COUNT": str(needs["tx_bufs"]),
            "CONFIG_NET_PKT_RX_COUNT": str(needs["rx_pkts"]), "CONFIG_NET_PKT_TX_COUNT": str(needs["tx_pkts"]),
            "CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE": str(needs["arena"]),
            "CONFIG_ETH_NXP_ENET_RX_BUFFERS": str(needs["ring_min"])}),
    ]
    for data in ("256", "64"):
        sized = dict(values, NET_BUF_DATA_SIZE=data)
        small = buffer_needs(tree.declaration, sized)
        controls.append((f"{data} B data buffers with the counts exactly at their need for that size", {
            "CONFIG_NET_BUF_DATA_SIZE": data, "CONFIG_NET_BUF_RX_COUNT": str(small["rx_bufs"]),
            "CONFIG_NET_BUF_TX_COUNT": str(small["tx_bufs"]), "CONFIG_NET_PKT_RX_COUNT": str(small["rx_pkts"]),
            "CONFIG_NET_PKT_TX_COUNT": str(small["tx_pkts"])}))
    # A declaration with another margin and another paper-peak share, so that the needs have fractions and the rounding
    # up is seen: the declared 125 and 50 percent give whole numbers at every size above.
    edited = copy_declaration_edit(tree, {("network_buffers", "margin_percent"): 130,
                                          ("heap", "paper_peak_limit_percent"): 60})
    rounded = buffer_needs(edited, values)
    controls.append(("a declaration of a 130 percent margin and a 60 percent paper peak, exactly at its needs", {
        "CONFIG_NET_BUF_RX_COUNT": str(rounded["rx_bufs"]), "CONFIG_NET_BUF_TX_COUNT": str(rounded["tx_bufs"]),
        "CONFIG_NET_PKT_RX_COUNT": str(rounded["rx_pkts"]), "CONFIG_NET_PKT_TX_COUNT": str(rounded["tx_pkts"]),
        "CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE": str(rounded["arena"]),
        "DECLARATION_EDITS": {("network_buffers", "margin_percent"): 130, ("heap", "paper_peak_limit_percent"): 60}}))
    # Bigger windows of SSH and bigger sessions: the needs are those of the raised sizes, and exactly them is accepted.
    for ssh, http, window, backlog in (("6", "5", "32768", "8"), ("2", "1", "8192", "1")):
        sized = dict(values, CRUX_SSH_MAX_CONNECTIONS=ssh, HTTP_SERVER_MAX_CLIENTS=http, CRUX_SSH_WINDOW_BYTES=window,
                     CRUX_WEB_BACKLOG=backlog)
        more = buffer_needs(tree.declaration, sized)
        controls.append((f"{ssh} SSH connections, {http} HTTPS clients, a web backlog of {backlog} and an SSH window of {window} B, exactly at their need", {
            "CONFIG_CRUX_SSH_MAX_CONNECTIONS": ssh, "CONFIG_HTTP_SERVER_MAX_CLIENTS": http, "CONFIG_CRUX_WEB_BACKLOG": backlog,
            "CONFIG_CRUX_SSH_WINDOW_BYTES": window, "CONFIG_NET_BUF_RX_COUNT": str(more["rx_bufs"]),
            "CONFIG_NET_BUF_TX_COUNT": str(more["tx_bufs"]), "CONFIG_NET_PKT_RX_COUNT": str(more["rx_pkts"]),
            "CONFIG_NET_PKT_TX_COUNT": str(more["tx_pkts"]),
            "CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE": str(more["arena"])}))
    return controls


def run_cmake(tree, settings, zephyr_base, declaration):
    with tempfile.NamedTemporaryFile("w", suffix=".cmake", delete=False) as script:
        # The version of the image's CMakeLists.txt, so that policies are as in a build and not as CMake defaults them
        # in script mode, which differs between CMake versions.
        script.write("cmake_minimum_required(VERSION 3.20.0)\n")
        for name, value in settings.items():
            script.write(f'set({name} "{value}")\n')
        script.write(f'set(ZEPHYR_BASE "{zephyr_base}")\n')
        script.write(f'set(CRUX_BENCH_DECLARATION_OVERRIDE "{declaration}")\n')
        script.write(f'include("{tree.root / "bench_guard.cmake"}")\n')
        script.write("crux_bench_guard()\n")
        script.write('message(STATUS "bench guard passed")\n')
    result = subprocess.run(["cmake", "-P", script.name], capture_output=True, text=True, check=False)
    Path(script.name).unlink()
    return result


def cmake_failures(tree):
    """Yield each failure of the CMake level as it is found, so that a mutant need not run the cases after its first."""
    with tempfile.TemporaryDirectory() as scratch:
        good_dir = Path(scratch) / "good"
        good_dir.mkdir()
        zephyr, declaration = make_zephyr_base(tree, good_dir)
        control = run_cmake(tree, good_cmake_settings(tree), zephyr, declaration)
        if control.returncode != 0 or "bench guard passed" not in control.stderr + control.stdout:
            yield f"bench_guard.cmake refused the declared bench: {squeeze(control.stderr)}"
        # The microSD state of the declaration, which a later run would take, is accepted by the same guard with
        # the card's provider and driver, and is what the RAM disk settings above are refused under.
        card_dir = Path(scratch) / "card"
        card_dir.mkdir()
        card_states = {"ram_disk": "reserved", "microsd_card": "selected"}
        zephyr, declaration = make_zephyr_base(tree, card_dir, states=card_states)
        card = run_cmake(tree, good_cmake_settings(tree, declared_with(tree, card_states)), zephyr, declaration)
        if card.returncode != 0 or "bench guard passed" not in card.stderr + card.stdout:
            yield f"bench_guard.cmake refused the microSD state of the declaration: {squeeze(card.stderr)}"
        else:
            TRANSCRIPT.append(("CMake", "control: the microSD state of the declaration, with the card's provider and driver", "accepted"))
        zephyr, declaration = make_zephyr_base(tree, card_dir, states=card_states)
        under_card = run_cmake(tree, good_cmake_settings(tree), zephyr, declaration)
        if under_card.returncode == 0 or "is declared selected" not in squeeze(under_card.stderr):
            yield ("bench_guard.cmake accepted the RAM disk settings under the microSD state: "
                   f"{squeeze(under_card.stderr)}")
        for index, (name, change) in enumerate(buffer_controls(tree)):
            control_dir = Path(scratch) / f"buffer-control{index}"
            control_dir.mkdir()
            edits = change.get("DECLARATION_EDITS")
            zephyr, declaration = make_zephyr_base(tree, control_dir, edits=edits)
            result = run_cmake(tree, dict(good_cmake_settings(tree),
                                          **{k: v for k, v in change.items() if k != "DECLARATION_EDITS"}),
                               zephyr, declaration)
            if result.returncode != 0 or "bench guard passed" not in result.stderr + result.stdout:
                yield f"bench_guard.cmake refused {name}: {squeeze(result.stderr)}"
            else:
                TRANSCRIPT.append(("CMake", f"control: {name}", "accepted"))
        for index, (name, change) in enumerate(patch_controls(tree)):
            control_dir = Path(scratch) / f"patch-control{index}"
            control_dir.mkdir()
            zephyr, declaration = make_zephyr_base(tree, control_dir, declaration_change=change["DECLARATION_CHANGE"])
            result = run_cmake(tree, good_cmake_settings(tree), zephyr, declaration)
            if result.returncode != 0 or "bench guard passed" not in result.stderr + result.stdout:
                yield f"bench_guard.cmake refused {name}: {squeeze(result.stderr)}"
            else:
                TRANSCRIPT.append(("CMake", f"control: {name}", "accepted"))
        for index, (name, change, reason) in enumerate(cmake_cases(tree)):
            states = change.get("DECLARATION_STATES")
            settings = good_cmake_settings(tree, declared_with(tree, states))
            case_dir = Path(scratch) / f"case{index}"
            case_dir.mkdir()
            zephyr, declaration = make_zephyr_base(tree, case_dir, states=states, edits=change.get("DECLARATION_EDITS"),
                                                   declaration_change=change.get("DECLARATION_CHANGE"), **change.get("COPY", {}))
            for key, value in change.items():
                if key in ("COPY", "DECLARATION_CHANGE", "DECLARATION_STATES", "DECLARATION_EDITS"):
                    continue
                if value is None:
                    settings.pop(key, None)
                else:
                    settings[key] = value
            result = run_cmake(tree, settings, zephyr, declaration)
            if result.returncode == 0 or reason not in squeeze(result.stderr):
                yield (f"bench_guard.cmake, {name}: not refused for its reason ({reason}): "
                       f"rc={result.returncode} {squeeze(result.stderr)}")
            else:
                said = squeeze(result.stderr).split("CMake Error at", 1)[-1]
                TRANSCRIPT.append(("CMake", name, said.split(":", 1)[-1].split("(message):", 1)[-1].split(" Call Stack")[0].strip()))
    yield from manifest_failures(tree)


def expected_zephyr_block(declaration):
    """The block of the manifest that the design asks for (schema 2), written here from the declaration, apart from
    bench_guard.cmake: the declaration's keys of the same names, and the pin as "pin". Nothing of the declaration-only keys."""
    block = declaration["patched_zephyr"]
    return {"schema": 2, "decision": block["decision"], "marker_file": block["marker_file"], "pin": block["zephyr_pin"],
            "patches": [{"name": p["name"], "sha256": p["sha256"]} for p in block["patches"]],
            "patched_files": [{"path": f["path"], "change": f["change"], "sha256": f["sha256"], "patches": list(f["patches"])}
                              for f in block["patched_files"]],
            "tree": {"algorithm": block["tree"]["algorithm"], "sha256": block["tree"]["sha256"],
                     "file_count": block["tree"]["file_count"]}}


def run_manifest(tree, directory, hash_value, declaration=None):
    """crux_bench_manifest() in script mode, with the first account's hash recorded as prepare would, or not."""
    root = HERE.parents[2]
    declaration = declaration or tree.root / "bench_declaration.json"
    with tempfile.NamedTemporaryFile("w", suffix=".cmake", delete=False) as script:
        script.write("cmake_minimum_required(VERSION 3.20.0)\n")
        script.write(f'set(CRUX_ROOT "{root}")\nset(CMAKE_BINARY_DIR "{directory}")\n')
        script.write(f'set(CRUX_BENCH_DECLARATION_OVERRIDE "{declaration}")\n')
        for symbol in tree.selected_forms():
            script.write(f'set(CONFIG_{symbol} "y")\n')
        script.write('set(CONFIG_NET_TCP_ISN_RFC6528 "y")\n')
        if hash_value is not None:
            script.write(f'set_property(GLOBAL PROPERTY CRUX_BENCH_FIRST_ACCOUNT_SHA256 "{hash_value}")\n')
        script.write(f'include("{tree.root / "bench_guard.cmake"}")\ncrux_bench_manifest()\n')
    result = subprocess.run(["cmake", "-P", script.name], capture_output=True, text=True, check=False)
    Path(script.name).unlink()
    return result


def manifest_failures(tree):
    """The manifest records the first account's file hash, and refuses to be written without one (row C4)."""
    expected = "ab" * 32
    with tempfile.TemporaryDirectory() as scratch:
        good = Path(scratch) / "good"
        good.mkdir()
        result = run_manifest(tree, good, expected)
        manifest = good / "bench-manifest.json"
        if result.returncode != 0 or not manifest.is_file():
            yield f"crux_bench_manifest() failed with the first account's hash recorded: {squeeze(result.stderr)}"
            return
        record = json.loads(manifest.read_text())
        account = record.get("first_account", {})
        declared = tree.declaration["first_account"]
        if (account.get("file_sha256"), account.get("user"), account.get("role")) != (expected, declared["user"],
                                                                                      declared["role"]):
            yield f"the manifest does not record the first account's file hash, name and role: {account}"
        if account.get("plaintext_in_image") is not True:
            yield "the manifest does not say that the first account's plaintext is in the image"
        if record["test_forms"]["first_account_file"].get("set") is not True:
            yield "the manifest does not show the first account form as set"
        # The patched Zephyr copy: the block of the design, with the lists, in order, and nothing of the declaration-only keys.
        recorded = record.get("patched_zephyr")
        if recorded != expected_zephyr_block(tree.declaration):
            yield f"the manifest does not record the patched Zephyr copy as the block of the design: {recorded}"
        for requirement in tree.declaration["patched_zephyr"]["requires_settings"]:
            if record.get("settings", {}).get("CONFIG_" + requirement["symbol"]) != "y":
                yield f"the manifest does not record CONFIG_{requirement['symbol']}, which {requirement['patch']} relies on"
        # The same for shapes that the real declaration does not have: a third patch, a deleted file (a null hash), a derived digest.
        shaped = json.loads(json.dumps(tree.declaration))
        with_a_deleted_file_and_a_third_patch(shaped)
        shaped["patched_zephyr"]["tree"] = {"algorithm": "crux-zephyr-tree-v1", "sha256": "c" * 64, "file_count": 12}
        shaped_path = Path(scratch) / "shaped-declaration.json"
        shaped_path.write_text(json.dumps(shaped))
        shaped_dir = Path(scratch) / "shaped"
        shaped_dir.mkdir()
        result = run_manifest(tree, shaped_dir, expected, shaped_path)
        if result.returncode != 0:
            yield f"crux_bench_manifest() failed for a declaration with a third patch and a deleted file: {squeeze(result.stderr)}"
        elif json.loads((shaped_dir / "bench-manifest.json").read_text()).get("patched_zephyr") != expected_zephyr_block(shaped):
            yield "the manifest does not record a third patch, a deleted file and a derived tree digest as declared"
        bare = Path(scratch) / "bare"
        bare.mkdir()
        result = run_manifest(tree, bare, None)
        if result.returncode == 0 or "was not checked before the manifest" not in squeeze(result.stderr):
            yield ("crux_bench_manifest() was written without a checked first account password file: "
                   f"rc={result.returncode} {squeeze(result.stderr)}")
        else:
            TRANSCRIPT.append(("CMake", "a manifest with no checked first account file", "was not checked before the manifest"))


# ---- C level ---------------------------------------------------------------------------------------------------

C_GUARD_MESSAGES = (
    "did not declare as the RT1060-EVKB bench image",
    "Kconfig does not declare the RT1060-EVKB bench image",
    "restricted to RT1060-EVKB revision B",
    "over the TRNG driver",
    "did not reach the compiler",
    "sets both listener bind addresses",
    "HTTPS listener must listen on the bench address only",
    "SSH listener must listen on the bench address only",
    "declared only with CONFIG_CRUX_BENCH_TEST_HOST_KEY",
    "declared only with CONFIG_CRUX_BENCH_FIRST_ACCOUNT_FILE",
    "did not reach the compiler: the first account's name and role",
    "has no RSA",
    "takes wolfSSL's settings from the module's Kconfig options only",
    "A mount never formats a card",
    "has exactly one file backend",
    "needs the RAM disk File provider and the RAM disk driver",
    "The RAM disk image has no card",
    "needs the microSD File provider and the SD card driver",
    "The microSD image has no RAM disk",
    "needs the RFC 6528 initial sequence number",
    "CONFIG_NET_TEST and CONFIG_NET_TEST_PROTOCOL are refused",
)


def good_c_definitions(tree):
    net = tree.declaration["network"]
    return {
        "CRUX_MANAGEMENT_BENCH_IMAGE": "1",
        "CONFIG_CRUX_MANAGEMENT_BENCH_IMAGE": "1",
        "CONFIG_BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI": "1",
        "CONFIG_BOARD_REVISION_B": "1",
        "CONFIG_ENTROPY_MCUX_TRNG": "1",
        "CONFIG_NET_TCP_ISN_RFC6528": "1",
        "CRUX_BENCH_ADDRESS": f'"{net["address"]}"',
        "CRUX_BENCH_NETMASK": f'"{net["netmask"]}"',
        "CRUX_BENCH_IMAGE_ID": f'"{tree.declaration["image_id"]}"',
        "CONFIG_CRUX_WEB_BIND_ADDRESS": f'"{net["address"]}"',
        "CONFIG_CRUX_SSH_BIND_ADDRESS": f'"{net["address"]}"',
        "CONFIG_CRUX_BENCH_TEST_HOST_KEY": "1",
        # The file backend of the declared bench: the RAM disk (row C3, D2).
        "CONFIG_CRUX_BENCH_FILE_RAM_DISK": "1",
        "CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": "1",
        "CONFIG_DISK_DRIVER_RAM": "1",
        "CONFIG_CRUX_BENCH_FIRST_ACCOUNT_FILE": "1",
        "CRUX_BENCH_FIRST_ACCOUNT_USER": f'"{tree.declaration["first_account"]["user"]}"',
        "CRUX_BENCH_FIRST_ACCOUNT_ROLE": f'"{tree.declaration["first_account"]["role"]}"',
    }


def c_cases(tree):
    net = tree.declaration["network"]
    return [
        ("no CMake declaration", {"CRUX_MANAGEMENT_BENCH_IMAGE": None}, "did not declare as the RT1060-EVKB bench image"),
        ("no Kconfig declaration", {"CONFIG_CRUX_MANAGEMENT_BENCH_IMAGE": None},
         "Kconfig does not declare the RT1060-EVKB bench image"),
        ("native_sim", {"CONFIG_BOARD_NATIVE_SIM": "1"}, "restricted to RT1060-EVKB revision B"),
        ("another board", {"CONFIG_BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI": None}, "restricted to RT1060-EVKB revision B"),
        ("another revision", {"CONFIG_BOARD_REVISION_B": None}, "restricted to RT1060-EVKB revision B"),
        ("a test random generator", {"CONFIG_TEST_RANDOM_GENERATOR": "1"}, "over the TRNG driver"),
        ("fake entropy", {"CONFIG_FAKE_ENTROPY_NATIVE_SIM": "1"}, "over the TRNG driver"),
        ("no TRNG driver", {"CONFIG_ENTROPY_MCUX_TRNG": None}, "over the TRNG driver"),
        ("no RFC 6528 initial sequence number", {"CONFIG_NET_TCP_ISN_RFC6528": None},
         "needs the RFC 6528 initial sequence number"),
        ("the test network stack", {"CONFIG_NET_TEST": "1"}, "CONFIG_NET_TEST and CONFIG_NET_TEST_PROTOCOL are refused"),
        ("the test TCP protocol", {"CONFIG_NET_TEST_PROTOCOL": "1"},
         "CONFIG_NET_TEST and CONFIG_NET_TEST_PROTOCOL are refused"),
        ("no bench address", {"CRUX_BENCH_ADDRESS": None}, "did not reach the compiler"),
        ("no bench netmask", {"CRUX_BENCH_NETMASK": None}, "did not reach the compiler"),
        ("no image identity", {"CRUX_BENCH_IMAGE_ID": None}, "did not reach the compiler"),
        ("no HTTPS bind address", {"CONFIG_CRUX_WEB_BIND_ADDRESS": None}, "sets both listener bind addresses"),
        ("no SSH bind address", {"CONFIG_CRUX_SSH_BIND_ADDRESS": None}, "sets both listener bind addresses"),
        ("HTTPS on every address", {"CONFIG_CRUX_WEB_BIND_ADDRESS": '""'},
         "HTTPS listener must listen on the bench address only"),
        ("HTTPS on another address", {"CONFIG_CRUX_WEB_BIND_ADDRESS": '"192.168.77.3"'},
         "HTTPS listener must listen on the bench address only"),
        ("SSH on every address", {"CONFIG_CRUX_SSH_BIND_ADDRESS": '""'},
         "SSH listener must listen on the bench address only"),
        ("SSH on 0.0.0.0", {"CONFIG_CRUX_SSH_BIND_ADDRESS": '"0.0.0.0"'},
         "SSH listener must listen on the bench address only"),
        ("RSA in wolfCrypt", {"CONFIG_WOLFSSL_RSA": "1"}, "has no RSA"),
        ("a wolfSSL settings file", {"CONFIG_WOLFSSL_HAS_SETTINGS_FILE": "1"},
         "takes wolfSSL's settings from the module's Kconfig options only"),
        ("mkfs on mount", {"CONFIG_FS_FATFS_MOUNT_MKFS": "1"}, "A mount never formats a card"),
        ("both file forms", {"CONFIG_CRUX_BENCH_FILE_MICROSD": "1"}, "has exactly one file backend"),
        ("the RAM disk form without its provider", {"CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": None},
         "needs the RAM disk File provider and the RAM disk driver"),
        ("the RAM disk form without its driver", {"CONFIG_DISK_DRIVER_RAM": None},
         "needs the RAM disk File provider and the RAM disk driver"),
        ("the SD card driver in the RAM disk image", {"CONFIG_DISK_DRIVER_SDMMC": "1"}, "The RAM disk image has no card"),
        ("the USDHC host in the RAM disk image", {"CONFIG_IMX_USDHC": "1"}, "The RAM disk image has no card"),
        ("the microSD provider in the RAM disk image", {"CONFIG_CRUX_FILE_FATFS_RT1060": "1"},
         "The RAM disk image has no card"),
        ("a flash disk in the RAM disk image", {"CONFIG_DISK_DRIVER_FLASH": "1"}, "The RAM disk image has no card"),
    ] + microsd_c_cases()


def card_definitions(good):
    """The definitions of a build that took the microSD state of the declaration, as a later run would."""
    card = dict(good)
    card.update({"CONFIG_CRUX_BENCH_FILE_RAM_DISK": None, "CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": None,
                 "CONFIG_DISK_DRIVER_RAM": None, "CONFIG_CRUX_BENCH_FILE_MICROSD": "1",
                 "CONFIG_CRUX_FILE_FATFS_RT1060": "1", "CONFIG_DISK_DRIVER_SDMMC": "1"})
    return card


def microsd_c_cases():
    """Cases that break the microSD state: a change to the card definitions, and the reason."""
    return [
        ("the microSD form without its provider", {"CONFIG_CRUX_FILE_FATFS_RT1060": None, "__card": True},
         "needs the microSD File provider and the SD card driver"),
        ("the microSD form without the SD card driver", {"CONFIG_DISK_DRIVER_SDMMC": None, "__card": True},
         "needs the microSD File provider and the SD card driver"),
        ("the microSD form with the RAM disk provider", {"CONFIG_CRUX_FILE_FATFS_RT1060_RAM_DISK": "1", "__card": True},
         "The microSD image has no RAM disk"),
        ("the microSD form with the RAM disk driver", {"CONFIG_DISK_DRIVER_RAM": "1", "__card": True},
         "The microSD image has no RAM disk"),
    ]


def compile_c(tree, path, definitions, header_only=False):
    command = ["cc", "-std=c17", "-fsyntax-only", "-x", "c", str(path), f"-I{tree.root / 'src'}",
               f"-I{tree.root / 'first_account'}"]
    command += [f"-D{name}={value}" for name, value in definitions.items() if value is not None]
    return subprocess.run(command, capture_output=True, text=True, check=False)


def bench_sources(tree):
    return sorted((tree.root / "src").glob("*.c"))


def c_failures(tree):
    """Yield each failure of the C level as it is found, as cmake_failures() does."""
    guard = tree.root / "src" / "bench_guard.h"
    good = good_c_definitions(tree)
    control = compile_c(tree, guard, good)
    if control.returncode != 0:
        yield f"bench_guard.h refused the declared bench: {control.stderr}"
    card = compile_c(tree, guard, card_definitions(good))
    if card.returncode != 0:
        yield f"bench_guard.h refused the microSD state of the declaration: {card.stderr}"
    for name, change, reason in c_cases(tree):
        change = dict(change)
        definitions = dict(card_definitions(good) if change.pop("__card", False) else good)
        definitions.update(change)
        result = compile_c(tree, guard, definitions)
        if not refused_for(result, reason):
            yield f"bench_guard.h, {name}: not refused for its reason ({reason}): {result.stderr}"
        else:
            said = next(line for line in result.stderr.splitlines() if "error" in line and reason in line)
            TRANSCRIPT.append(("C", name, said.split("error:", 1)[-1].strip()))
    # Every source of the image includes the guard, and is refused by it without the declaration and not with it. A
    # source also stops at a Zephyr or Crux header that this host lacks: that is how the allowed case ends.
    for source in bench_sources(tree):
        if '#include "bench_guard.h"' not in source.read_text():
            yield f"{source.name} does not include bench_guard.h"
            continue
        refused = compile_c(tree, source, {k: v for k, v in good.items() if k != "CRUX_MANAGEMENT_BENCH_IMAGE"})
        if not refused_for(refused, C_GUARD_MESSAGES[0]):
            yield (f"{source.name} on a build that is not a declared bench image: not refused by the guard: "
                   f"{refused.stderr}")
        allowed = compile_c(tree, source, good)
        seen = [m for m in C_GUARD_MESSAGES if m in allowed.stderr]  # a warning counts here too
        if seen:
            yield f"{source.name} in the declared bench image: refused by the guard ({seen}): {allowed.stderr}"
    # The test host key form is refused without its symbol, in the one source that holds it.
    for form_name, source, message in (("test_host_key", "ssh_target.c", "declared only with CONFIG_CRUX_BENCH_TEST_HOST_KEY"),
                                       ("first_account_file", "bench_first_account.c",
                                        "declared only with CONFIG_CRUX_BENCH_FIRST_ACCOUNT_FILE")):
        form = tree.form(form_name)["symbol"]
        without = {k: v for k, v in good.items() if k != f"CONFIG_{form}"}
        refused = compile_c(tree, tree.root / "src" / source, without)
        if not refused_for(refused, message):
            yield f"{source} without CONFIG_{form}: not refused: {refused.stderr}"
        else:
            TRANSCRIPT.append(("C", f"{source} without its form symbol", message))
    # The first account's name and role come from the declaration, and a source that lacks them is refused.
    for name in ("CRUX_BENCH_FIRST_ACCOUNT_USER", "CRUX_BENCH_FIRST_ACCOUNT_ROLE"):
        refused = compile_c(tree, tree.root / "src" / "bench_first_account.c",
                            {k: v for k, v in good.items() if k != name})
        if not refused_for(refused, "did not reach the compiler: the first account's name and role"):
            yield f"bench_first_account.c without {name}: not refused: {refused.stderr}"


# ---- Kconfig level ---------------------------------------------------------------------------------------------


def load_kconfiglib():
    try:
        import kconfiglib  # noqa: PLC0415
        return kconfiglib
    except ImportError:
        pass
    candidates = []
    for variable in ("ZEPHYR_BASE",):
        if os.environ.get(variable):
            candidates.append(Path(os.environ[variable]))
    if os.environ.get("CRUX_WORKSPACE"):
        candidates.append(Path(os.environ["CRUX_WORKSPACE"]) / "zephyr")
    candidates.append(HERE.parents[3].parent / "zephyr")
    for base in candidates:
        path = base / KCONFIGLIB_SUBDIR
        if (path / "kconfiglib.py").is_file():
            sys.path.insert(0, str(path))
            import kconfiglib  # noqa: PLC0415
            return kconfiglib
    return None


def kconfig_sym(kconf, name):
    return kconf.syms[name]


def check_kconfig(tree, kconfiglib):
    failures = []
    bench = tree.root / "Kconfig.bench"
    declared = {f["symbol"] for f in tree.declaration["test_forms"].values()}

    def load():
        directory = tempfile.mkdtemp()
        stub = Path(directory) / "Kconfig"
        stub.write_text(STUB_KCONFIG.format(kconfig_bench=bench))
        return kconfiglib.Kconfig(str(stub), warn=False), directory

    def good_board(kconf):
        kconf.syms["BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI"].set_value("y")
        kconf.syms["BOARD_REVISION"].set_value(tree.board["revision"])
        kconf.syms["ENTROPY_MCUX_TRNG"].set_value("y")
        kconf.syms["NET_TCP_ISN_RFC6528"].set_value("y")  # Zephyr's default, which the image's second patch relies on
        kconf.syms["DISK_DRIVER_RAM"].set_value("y")  # the RAM disk's driver, which the declared file backend needs

    def card_board(kconf):
        good_board(kconf)
        kconf.syms["DISK_DRIVER_RAM"].set_value("n")
        kconf.syms["DISK_DRIVER_SDMMC"].set_value("y")

    kconf, directory = load()
    defined = {name for name in kconf.syms if name.startswith("CRUX_BENCH_")}
    if defined != declared:
        failures.append(f"Kconfig.bench and bench_declaration.json disagree on the test forms: only in Kconfig "
                        f"{sorted(defined - declared)}, only in the declaration {sorted(declared - defined)}")
    # The control: the declared bench accepts the declaration and every test form.
    good_board(kconf)
    kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].set_value("y")
    for name in sorted(declared):
        kconf.syms[name].set_value("y")
    if kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].str_value != "y":
        failures.append("Kconfig.bench refuses the declaration on the declared board")
    for name in sorted(declared):
        # The microSD form excludes the RAM disk form: with both set it drops, which is the rule (checked below).
        if kconf.syms[name].str_value != "y" and name != "CRUX_BENCH_FILE_MICROSD":
            failures.append(f"Kconfig.bench refuses {name} under the declaration")
    if kconf.syms["CRUX_BENCH_FILE_MICROSD"].str_value != "n":
        failures.append("Kconfig.bench accepts the microSD form beside the RAM disk form")
    shutil.rmtree(directory)

    # Each broken condition: the declaration drops to n, and so does every test form with it.
    broken = [
        ("another board", lambda k: k.syms["BOARD_MIMXRT1060_EVK_MIMXRT1062_QSPI"].set_value("n")),
        ("revision A", lambda k: k.syms["BOARD_REVISION"].set_value("A")),
        ("no TRNG driver", lambda k: k.syms["ENTROPY_MCUX_TRNG"].set_value("n")),
        ("a test random generator", lambda k: k.syms["TEST_RANDOM_GENERATOR"].set_value("y")),
        ("fake entropy", lambda k: k.syms["FAKE_ENTROPY_NATIVE_SIM"].set_value("y")),
        ("DHCP", lambda k: k.syms["NET_DHCPV4"].set_value("y")),
        ("IPv6", lambda k: k.syms["NET_IPV6"].set_value("y")),
        ("RSA in wolfCrypt", lambda k: k.syms["WOLFSSL_RSA"].set_value("y")),
        ("a wolfSSL settings file", lambda k: k.syms["WOLFSSL_HAS_SETTINGS_FILE"].set_value("y")),
        ("no RFC 6528 initial sequence number", lambda k: k.syms["NET_TCP_ISN_RFC6528"].set_value("n")),
    ]
    for name, apply in broken:
        kconf, directory = load()
        good_board(kconf)
        apply(kconf)
        kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].set_value("y")
        for form in sorted(declared):
            kconf.syms[form].set_value("y")
        if kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].str_value != "n":
            failures.append(f"Kconfig.bench, {name}: the declaration is not refused")
        for form in sorted(declared):
            if kconf.syms[form].str_value != "n":
                failures.append(f"Kconfig.bench, {name}: {form} is accepted without the declaration")
        shutil.rmtree(directory)
    # Every test form alone, with the declaration not set on a board that would allow it.
    for form in sorted(declared):
        kconf, directory = load()
        (card_board if form == "CRUX_BENCH_FILE_MICROSD" else good_board)(kconf)
        kconf.syms[form].set_value("y")
        if kconf.syms[form].str_value != "n":
            failures.append(f"Kconfig.bench: {form} is accepted without the declaration")
        shutil.rmtree(directory)
    # The file backend (row C3, D2). Each pair is the board and what is broken, and the form that must drop.
    def under_declaration(board, forms, change):
        kconf, directory = load()
        board(kconf)
        change(kconf)
        kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].set_value("y")
        for form in forms:
            kconf.syms[form].set_value("y")
        values = {name: kconf.syms[name].str_value for name in declared}
        shutil.rmtree(directory)
        return values

    ram, card = "CRUX_BENCH_FILE_RAM_DISK", "CRUX_BENCH_FILE_MICROSD"
    if under_declaration(card_board, [card], lambda k: None)[card] != "y":
        failures.append("Kconfig.bench refuses the microSD form on the card's drivers: the state a later run takes")
    for name, board, forms, change, dropped in (
            ("the RAM disk form with the SD card driver", good_board, [ram],
             lambda k: k.syms["DISK_DRIVER_SDMMC"].set_value("y"), ram),
            ("the RAM disk form without the RAM disk driver", good_board, [ram],
             lambda k: k.syms["DISK_DRIVER_RAM"].set_value("n"), ram),
            ("the microSD form with the RAM disk driver", card_board, [card],
             lambda k: k.syms["DISK_DRIVER_RAM"].set_value("y"), card),
            ("the microSD form without the SD card driver", card_board, [card],
             lambda k: k.syms["DISK_DRIVER_SDMMC"].set_value("n"), card),
            ("the microSD form beside the RAM disk form", good_board, [ram, card], lambda k: None, card)):
        values = under_declaration(board, forms, change)
        if values[dropped] != "n":
            failures.append(f"Kconfig.bench, {name}: {dropped} is not dropped")
    # A time source and the no-time-source form exclude each other.
    kconf, directory = load()
    good_board(kconf)
    kconf.syms["CRUX_MANAGEMENT_BENCH_IMAGE"].set_value("y")
    kconf.syms["RTC"].set_value("y")
    kconf.syms["CRUX_BENCH_NO_TIME_SOURCE"].set_value("y")
    if kconf.syms["CRUX_BENCH_NO_TIME_SOURCE"].str_value != "n":
        failures.append("Kconfig.bench: the no-time-source form is accepted with CONFIG_RTC")
    shutil.rmtree(directory)
    return failures


# ---- Mutation --------------------------------------------------------------------------------------------------


def copy_tree(source_root, destination):
    # ram_disk.overlay is read by crux_bench_manifest(), so a copy without it fails manifest_failures() whatever the
    # mutant is, and every CMake mutant would then be "killed" for that reason and not for its own. Found in row C6:
    # since row C3 the CMake group of mutants was vacuous.
    for name in ("bench_declaration.json", "bench_guard.cmake", "Kconfig.bench", "ram_disk.overlay"):
        shutil.copy(Path(source_root) / name, destination / name)
    shutil.copytree(Path(source_root) / "src", destination / "src")
    shutil.copytree(Path(source_root) / "first_account", destination / "first_account")


def replace_nth(text, needle, replacement, n):
    positions = [m.start() for m in re.finditer(re.escape(needle), text)]
    if n >= len(positions):
        return None
    at = positions[n]
    return text[:at] + replacement + text[at + len(needle):]


# The rule of row C6 in bench_guard.cmake with one term of its arithmetic or one comparison changed. Each must be seen
# by a case of cmake_failures: the one-under cases and the controls at the need, which come from the Python rule.
ARITHMETIC_MUTANTS = (
    ("the receive buffers take no margin", 'math(EXPR rx_bufs "(${margin} * (', 'math(EXPR rx_bufs "(100 * ('),
    ("the receive buffers leave out the driver's ring", "${connections} * ${held_bufs} + ${ring} * ${frame_bufs}",
     "${connections} * ${held_bufs}"),
    ("the receive buffers are not rounded up", "${ring} * ${frame_bufs}) + 99) / 100", "${ring} * ${frame_bufs}) + 0) / 100"),
    ("the web backlog is left out of the connections", 'math(EXPR connections "${served} + ${CONFIG_CRUX_WEB_BACKLOG}")',
     'math(EXPR connections "${served}")'),
    ("a connection holds full frames only, never the typical segments", "if(typical_window_bufs GREATER held_bufs)", "if(0)"),
    ("a connection holds as many packets as full frames only", "if(typical_segments GREATER held_pkts)", "if(0)"),
    ("a frame is 12 buffers whatever the buffer size", 'math(EXPR frame_bufs "(${BENCH_NB_FRAME_BYTES} + ${data} - 1) / ${data}")',
     'math(EXPR frame_bufs "12")'),
    ("a typical segment is 5 buffers whatever the buffer size",
     'math(EXPR typical_bufs "(${BENCH_NB_TYPICAL_SEGMENT_BYTES} + ${BENCH_NB_SEGMENT_HEADER_BYTES} + ${data} - 1) / ${data}")',
     'math(EXPR typical_bufs "5")'),
    ("the transmit buffers leave out the senders' segments",
     "${senders} * (${frame_bufs} + ${BENCH_NB_HEADER_BUFFERS_PER_SENDER})) + 99) / 100", "0) + 99) / 100"),
    ("the senders' header buffer is not counted", " + ${BENCH_NB_HEADER_BUFFERS_PER_SENDER})) + 99) / 100", ")) + 99) / 100"),
    ("the transmit packets count one packet per sender", "${senders} * ${BENCH_NB_PACKETS_PER_SENDER} + 99) / 100",
     "${senders} + 99) / 100"),
    ("the transmit buffers leave out the queued windows", "(${margin} * (${served} * ${window_data_bufs} +",
     "(${margin} * (0 +"),
    ("the HTTP server thread is not a sender", 'math(EXPR senders "${ssh} + 1 + ${BENCH_NB_SENDER_THREADS_BEYOND_SLOTS}")',
     'math(EXPR senders "${ssh} + ${BENCH_NB_SENDER_THREADS_BEYOND_SLOTS}")'),
    ("the receive packets leave out the ring", "(${margin} * (${connections} * ${held_pkts} + ${ring}) + 99) / 100",
     "(${margin} * (${connections} * ${held_pkts}) + 99) / 100"),
    ("the transmit packets take no margin", 'math(EXPR tx_pkts "(${margin} * ${senders}', 'math(EXPR tx_pkts "(100 * ${senders}'),
    ("the ring needs no spare frames", 'math(EXPR ring_min "${BENCH_NB_WINDOW_SEGMENTS} + ${BENCH_NB_RING_SPARE_FRAMES}")',
     'math(EXPR ring_min "${BENCH_NB_WINDOW_SEGMENTS}")'),
    ("the window is one segment", 'math(EXPR window "${BENCH_NB_WINDOW_SEGMENTS} * ${BENCH_NB_MSS_BYTES}")',
     'math(EXPR window "${BENCH_NB_MSS_BYTES}")'),
    ("an SSH connection never costs less than the floor is ignored", "if(BENCH_HEAP_SSH_CONNECTION_FLOOR_BYTES GREATER ssh_each)",
     "if(0)"),
    ("an SSH connection costs the floor whatever its window", 'math(EXPR ssh_each "2 * ${CONFIG_CRUX_SSH_WINDOW_BYTES} + ${BENCH_HEAP_SSH_WINDOW_EXTRA_BYTES}")',
     'math(EXPR ssh_each "0")'),
    ("a TLS connection holds one record buffer", 'math(EXPR tls_each "2 * (${BENCH_HEAP_TLS_RECORD_BYTES}',
     'math(EXPR tls_each "1 * (${BENCH_HEAP_TLS_RECORD_BYTES}'),
    ("the handshake is not counted", "${http} * ${tls_each} + ${BENCH_HEAP_TLS_HANDSHAKE_BYTES} +", "${http} * ${tls_each} +"),
    ("the other users are not counted", "+ ${BENCH_HEAP_OTHER_USERS_BYTES}\")", '+ 0")'),
    ("the arena is the paper peak itself",
     'math(EXPR arena "(${paper_peak} * 100 + ${BENCH_HEAP_PAPER_PEAK_LIMIT_PERCENT} - 1) / ${BENCH_HEAP_PAPER_PEAK_LIMIT_PERCENT}")',
     'math(EXPR arena "${paper_peak}")'),
    ("the arena is not rounded up", "${paper_peak} * 100 + ${BENCH_HEAP_PAPER_PEAK_LIMIT_PERCENT} - 1)", "${paper_peak} * 100 + 0)"),
    ("the receive buffers are refused only above their need", "if(CONFIG_NET_BUF_RX_COUNT LESS BENCH_NEED_RX_BUFS)",
     "if(CONFIG_NET_BUF_RX_COUNT LESS_EQUAL BENCH_NEED_RX_BUFS)"),
    ("the transmit buffers are refused only above their need", "if(CONFIG_NET_BUF_TX_COUNT LESS BENCH_NEED_TX_BUFS)",
     "if(CONFIG_NET_BUF_TX_COUNT LESS_EQUAL BENCH_NEED_TX_BUFS)"),
    ("the receive packets are refused only above their need", "if(CONFIG_NET_PKT_RX_COUNT LESS BENCH_NEED_RX_PKTS)",
     "if(CONFIG_NET_PKT_RX_COUNT LESS_EQUAL BENCH_NEED_RX_PKTS)"),
    ("the transmit packets are refused only above their need", "if(CONFIG_NET_PKT_TX_COUNT LESS BENCH_NEED_TX_PKTS)",
     "if(CONFIG_NET_PKT_TX_COUNT LESS_EQUAL BENCH_NEED_TX_PKTS)"),
    ("the arena is refused only above its need", "if(CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE LESS BENCH_NEED_ARENA)",
     "if(CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE LESS_EQUAL BENCH_NEED_ARENA)"),
    ("the ring is refused only above its need", "if(CONFIG_ETH_NXP_ENET_RX_BUFFERS LESS BENCH_NEED_RING)",
     "if(CONFIG_ETH_NXP_ENET_RX_BUFFERS LESS_EQUAL BENCH_NEED_RING)"),
    ("a pool over its need is refused", "if(CONFIG_NET_BUF_RX_COUNT LESS BENCH_NEED_RX_BUFS)",
     "if(CONFIG_NET_BUF_RX_COUNT GREATER BENCH_NEED_RX_BUFS)"),
    ("a number is accepted with letters after it", 'MATCHES "^[0-9]+$")', 'MATCHES "^[0-9]+")'),
)


# T11 and row C11 (D-c): the checks of the patch list of the build-local Zephyr copy and of the settings that a patch relies on, in
# bench_guard.cmake, each weakened once. Each must be seen by a case or a control of cmake_failures.
ISN_MUTANTS = (
    ("the marker need not exist", 'if(NOT EXISTS "${marker}")', "if(0)"),
    ("the marker is not compared", 'if(NOT "${marker_text}" STREQUAL "${expected_marker}")', "if(0)"),
    ("the marker is compared with the first patch's hash only", 'string(APPEND expected_marker " ${patch_hash}")',
     'if("${patch_names}" STREQUAL "")\n            string(APPEND expected_marker " ${patch_hash}")\n        endif()'),
    ("the marker is compared with the hashes of the patches in the other order", 'string(APPEND expected_marker " ${patch_hash}")',
     'string(PREPEND expected_marker "${patch_hash} ")'),
    # The next two keep the good copy passing, so that the extra-patch and the pin cases are needed on their own.
    ("the marker is matched as a prefix", 'if(NOT "${marker_text}" STREQUAL "${expected_marker}")',
     'if(NOT "${marker_text}" MATCHES "^${expected_marker}")'),
    ("the marker's pin is not compared", 'if(NOT "${marker_text}" STREQUAL "${expected_marker}")',
     'string(REPLACE "${BENCH_ZEPHYR_PIN}" "" expected_tail "${expected_marker}")\n    if(NOT "${marker_text}" MATCHES "^[0-9a-f]+${expected_tail}$")'),
    ("another marker is allowed", 'if(NOT "${stray}" STREQUAL "${BENCH_PATCH_MARKER}")', "if(0)"),
    ("a patched file need not exist", 'if(NOT EXISTS "${patched}")', "if(0)"),
    ("a patched file's hash is not compared", 'if(NOT "${patched_hash}" STREQUAL "${file_hash}")', "if(0)"),
    ("a deleted file may stay", 'if(EXISTS "${patched}")', "if(0)"),
    ("a deleted file is read as a modified one", 'if("${file_change}" STREQUAL "deleted")', "if(0)"),
    ("only the first patched file is checked", "foreach(entry IN LISTS BENCH_PATCHED_FILES)\n        string(REPLACE \"|\" \";\" parts \"${entry}\")\n        list(GET parts 0 file_path)\n        list(GET parts 1 file_change)\n        list(GET parts 2 file_hash)\n        set(patched",
     "foreach(entry IN LISTS BENCH_PATCHED_FILES)\n        if(NOT first_done)\n        set(first_done 1)\n        string(REPLACE \"|\" \";\" parts \"${entry}\")\n        list(GET parts 0 file_path)\n        list(GET parts 1 file_change)\n        list(GET parts 2 file_hash)\n        set(patched"),
    ("the RFC 6528 setting is not required", "if(NOT CONFIG_${required_symbol})", "if(0)"),
    ("the test network stack is allowed", "if(CONFIG_NET_TEST OR CONFIG_NET_TEST_PROTOCOL)", "if(CONFIG_NET_TEST_PROTOCOL)"),
    ("the test TCP protocol is allowed", "if(CONFIG_NET_TEST OR CONFIG_NET_TEST_PROTOCOL)", "if(CONFIG_NET_TEST)"),
    ("the manifest leaves out the patches", 'string(JSON zephyr SET "${zephyr}" patches "${listed_patches}")', ""),
    ("the manifest leaves out the patched files", 'string(JSON zephyr SET "${zephyr}" patched_files "${listed_files}")', ""),
    ("the manifest leaves out the tree", 'string(JSON zephyr SET "${zephyr}" tree', "set(unused"),
    ("the manifest leaves out the marker", 'string(JSON zephyr SET "${zephyr}" marker_file "\\"${BENCH_PATCH_MARKER}\\"")', ""),
    ("the manifest records a deleted file with an empty hash", 'set(shown_hash "null")', 'set(shown_hash "\\"\\"")'),
    ("the manifest records the patches in the other order", 'string(JSON listed_patches SET "${listed_patches}" ${count}',
     'string(JSON listed_patches SET "${listed_patches}" 0'),
    ("the manifest does not record the setting", "NET_TCP_MAX_|NET_TCP_ISN_RFC6528|", "NET_TCP_MAX_|"),
)

# The same in src/bench_guard.h.
ISN_HEADER_MUTANTS = (
    ("the setting is not required", "#if !defined(CONFIG_NET_TCP_ISN_RFC6528)", "#if 0"),
    ("the test network stack is allowed", "#if defined(CONFIG_NET_TEST) || defined(CONFIG_NET_TEST_PROTOCOL)",
     "#if defined(CONFIG_NET_TEST_PROTOCOL)"),
    ("the test TCP protocol is allowed", "#if defined(CONFIG_NET_TEST) || defined(CONFIG_NET_TEST_PROTOCOL)",
     "#if defined(CONFIG_NET_TEST)"),
)


def mutants(root):
    """Yield (description, relative file, mutated text, group). Each weakens one guard."""
    root = Path(root)
    cmake = (root / "bench_guard.cmake").read_text()
    count = cmake.count("message(FATAL_ERROR")
    for index in range(count):
        line = cmake[:[m.start() for m in re.finditer(re.escape("message(FATAL_ERROR"), cmake)][index]].count("\n") + 1
        yield (f"bench_guard.cmake: the refusal at line {line} only logs", "bench_guard.cmake",
               replace_nth(cmake, "message(FATAL_ERROR", "message(STATUS", index), "cmake")
    for description, old_text, new_text in ARITHMETIC_MUTANTS:
        mutated = cmake.replace(old_text, new_text, 1) if old_text in cmake else None
        yield (f"bench_guard.cmake, row C6 rule: {description}", "bench_guard.cmake", mutated, "cmake")
    for description, old_text, new_text in ISN_MUTANTS:
        mutated = cmake.replace(old_text, new_text, 1) if old_text in cmake else None
        yield (f"bench_guard.cmake, row C11 rule: {description}", "bench_guard.cmake", mutated, "cmake")
    header = (root / "src" / "bench_guard.h").read_text()
    for description, old_text, new_text in ISN_HEADER_MUTANTS:
        mutated = header.replace(old_text, new_text, 1) if old_text in header else None
        yield (f"bench_guard.h, row C11 rule: {description}", "src/bench_guard.h", mutated, "c")
    directives = [m.start() for m in re.finditer(r"^#error", header, re.MULTILINE)]
    for index, at in enumerate(directives):
        line = header[:at].count("\n") + 1
        yield (f"bench_guard.h: the #error at line {line} only warns", "src/bench_guard.h",
               header[:at] + "#warning" + header[at + len("#error"):], "c")
    for index in range(header.count("_Static_assert(")):
        yield (f"bench_guard.h: static assertion {index + 1} always holds", "src/bench_guard.h",
               replace_nth(header, "_Static_assert(", "_Static_assert(1 || ", index), "c")
    for source in sorted((root / "src").glob("*.c")):
        text = source.read_text()
        yield (f"{source.name}: the include of bench_guard.h is removed", f"src/{source.name}",
               text.replace('#include "bench_guard.h"\n', "", 1), "c")
    for name, label in (("ssh_target.c", "the test host key form"), ("bench_first_account.c", "the first account form")):
        text = (root / "src" / name).read_text()
        for index, found in enumerate(re.finditer(r"^#error", text, re.MULTILINE)):
            at = found.start()
            yield (f"{name}: {label} #error {index + 1} only warns", f"src/{name}",
                   text[:at] + "#warning" + text[at + len("#error"):], "c")
    kconfig = (root / "Kconfig.bench").read_text().splitlines(keepends=True)
    for number, line in enumerate(kconfig):
        if line.strip().startswith("depends on"):
            text = "".join(kconfig[:number] + kconfig[number + 1:])
            yield (f"Kconfig.bench: line {number + 1} ({line.strip()}) is removed", "Kconfig.bench", text, "kconfig")
    # The block that puts every test form under the declaration: its `if` and its `endif` go together.
    opening = next(i for i, line in enumerate(kconfig) if line.strip() == "if CRUX_MANAGEMENT_BENCH_IMAGE")
    closing = next(i for i, line in enumerate(kconfig) if line.startswith("endif"))
    text = "".join(line for i, line in enumerate(kconfig) if i not in (opening, closing))
    yield ("Kconfig.bench: the block that puts the test forms under the declaration is removed", "Kconfig.bench",
           text, "kconfig")


def group_failures(tree, group, kconfiglib):
    if group == "cmake":
        yield from cmake_failures(tree)
    elif group == "c":
        yield from c_failures(tree)
    else:
        yield from check_kconfig(tree, kconfiglib)


def first_failure(tree, groups, kconfiglib):
    """The first failure of the checks of these groups on a tree, or None when every check passes."""
    for group in groups:
        with contextlib.closing(group_failures(tree, group, kconfiglib)) as failures:
            for failure in failures:
                return failure
    return None


def check_mutant(root, mutant, kconfiglib):
    """What became of one mutant, made in its own copy of the files. One failed check kills it, so the checks after that
    one do not run. A survivor has passed every check of its group."""
    description, relative, text, group = mutant
    if group == "kconfig" and kconfiglib is None:
        return "skipped: no Kconfiglib"
    try:
        with tempfile.TemporaryDirectory() as scratch:
            copy = Path(scratch)
            copy_tree(root, copy)
            (copy / relative).write_text(text)
            return "SURVIVED" if first_failure(Tree(copy), (group,), kconfiglib) is None else "killed"
    except Exception as error:
        raise RuntimeError(f"the check of this mutation did not finish: {description}") from error


def check_mutants(tree, kconfiglib, jobs):
    failures = []
    # The control of the mutation check: an unmutated copy must pass every check. Without it a copy that fails for any
    # other reason "kills" every mutant, which is how the CMake group was vacuous from row C3 to row C6.
    with tempfile.TemporaryDirectory() as scratch:
        copy = Path(scratch)
        copy_tree(tree.root, copy)
        found = first_failure(Tree(copy), ("cmake", "c") + (("kconfig",) if kconfiglib is not None else ()), kconfiglib)
        if found is not None:
            return [f"the control of the mutation check failed: an unmutated copy does not pass: {found}"], []
    applicable = []
    for mutant in mutants(tree.root):
        if mutant[2] is None:
            failures.append(f"mutation not applicable: {mutant[0]}")
        else:
            applicable.append(mutant)
    # Threads are enough: a check waits for cmake or cc nearly all of its time. map() keeps the order of the mutants.
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        states = list(pool.map(lambda mutant: check_mutant(tree.root, mutant, kconfiglib), applicable))
    results = [(mutant[0], state) for mutant, state in zip(applicable, states)]
    failures += [f"mutation survived: {description}" for description, state in results if state == "SURVIVED"]
    return failures, results


# ---- Main ------------------------------------------------------------------------------------------------------


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--no-mutants", action="store_true", help="skip the mutation checks")
    parser.add_argument("--skip-kconfig", action="store_true", help="skip the Kconfig level (it is reported as skipped)")
    parser.add_argument("--verbose", action="store_true", help="list every mutant and its result")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1, help="mutants to check at the same time (default: the CPU count)")
    args = parser.parse_args()
    tree = Tree(HERE)
    kconfiglib = None if args.skip_kconfig else load_kconfiglib()
    failures = []
    levels = []
    for name, check in (("CMake", cmake_failures), ("C", c_failures)):
        found = list(check(tree))
        failures += found
        levels.append(f"{name}: {'ok' if not found else 'FAILED'}")
    if kconfiglib is None:
        levels.append("Kconfig: SKIPPED (no Kconfiglib" + ("; --skip-kconfig" if args.skip_kconfig else "") + ")")
    else:
        found = check_kconfig(tree, kconfiglib)
        failures += found
        levels.append(f"Kconfig: {'ok' if not found else 'FAILED'}")
    if args.verbose:
        for level, case, said in TRANSCRIPT:
            print(f"  refused  {level:5} {case}: {said}")
    TRANSCRIPT.clear()
    if not args.no_mutants:
        found, results = check_mutants(tree, kconfiglib, max(1, args.jobs))
        failures += found
        killed = sum(1 for _, state in results if state == "killed")
        skipped = sum(1 for _, state in results if state.startswith("skipped"))
        levels.append(f"mutants: {killed} of {len(results)} killed" + (f", {skipped} skipped" if skipped else ""))
        if args.verbose:
            for description, state in results:
                print(f"  {state:8} {description}")
    for failure in failures:
        print(failure, file=sys.stderr)
    print("; ".join(levels))
    if failures:
        return 1
    if kconfiglib is None and not args.skip_kconfig:
        print("Kconfiglib was not found: the Kconfig level did not run", file=sys.stderr)
        return 2
    levels_run = "in CMake, in C and in Kconfig" if kconfiglib is not None else "in CMake and in C (Kconfig skipped)"
    print(f"control ok: the bench image refuses every build that is not the declared RT1060-EVKB bench, {levels_run}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
