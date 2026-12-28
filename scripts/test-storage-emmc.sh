#!/usr/bin/env bash
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
crux_board_require "$(crux_board_target 'mimxrt1060_evk@B/mimxrt1062/qspi')" 'mimxrt1060_evk@B/mimxrt1062/qspi'
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before Zephyr tests.\n' >&2
    exit 2
fi
export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
platforms=(-p native_sim/native/64)
if [[ "${CRUX_STORAGE_32BIT:-0}" == 1 ]]; then
    platforms+=(-p native_sim/native)
fi

# This gate builds Reliance Edge, so a workspace without the optional tree fails rather than
# skipping those steps.
reliance="$workspace/modules/fs/reliance-edge"
if [[ ! -f "$reliance/include/redposix.h" ]]; then
    printf 'Reliance Edge source not found at %s. Enable the optional west group crux-reliance (west config manifest.group-filter -- +crux-reliance, then west update reliance-edge).\n' \
        "$reliance" >&2
    exit 2
fi

# The MMC stack against the eMMC simulator, with and without a cache, unmodified and with the
# build-local cache flush correction; never a target board.
(cd "$workspace" && west twister -j 2 "${platforms[@]}" \
    -T "$repo/tests/native/emmc_stack" \
    -O "$repo/build/zephyr/twister-emmc-stack" --inline-logs)

# The simulator's image across separate processes, with the unmodified and the corrected stack.
restart_dir="$repo/build/zephyr/emmc-restart"
restart_flush_dir="$repo/build/zephyr/emmc-restart-flush"
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$restart_dir" \
    "$repo/tests/native/emmc_restart")
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$restart_flush_dir" \
    "$repo/tests/native/emmc_restart" -- -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
python3 "$repo/tests/native/emmc_restart/run_restart.py" --exe "$restart_dir/zephyr/zephyr.exe" \
    --flush-exe "$restart_flush_dir/zephyr/zephyr.exe"

# The preparation of the corrected source refuses drift and output inside Zephyr.
python3 "$repo/tests/native/emmc_stack/test_prepare.py"

# A filtered or build-only Twister run must not satisfy the gate. The counts are executed cases;
# cases for the other profile skip themselves, and nothing else may be left unexecuted.
python3 - "$repo/build/zephyr/twister-emmc-stack/twister.json" <<'PY'
import json
import os
from pathlib import Path
import sys

executed = {
    'crux.emmc.stack.cached': 13,
    'crux.emmc.stack.nocache': 13,
    'crux.emmc.stack.flush.cached': 21,
    'crux.emmc.stack.flush.nocache': 13,
}
platforms = ['native_sim/native/64']
if os.environ.get('CRUX_STORAGE_32BIT') == '1':
    platforms.append('native_sim/native')
expected = {(scenario, platform): count
            for scenario, count in executed.items()
            for platform in platforms}

suites = json.loads(Path(sys.argv[1]).read_text())['testsuites']
found = {(suite['name'].rsplit('/', 1)[-1], suite['platform']): suite for suite in suites}
if len(suites) != len(found) or set(found) != set(expected):
    raise RuntimeError(f'unexpected or missing simulator suites: {sorted(found)}')
for key, suite in found.items():
    cases = suite.get('testcases', [])
    passed = [c for c in cases if c.get('status') == 'passed']
    if (suite.get('status') != 'passed' or not suite.get('runnable') or
            len(passed) != expected[key] or
            any(c.get('status') not in ('passed', 'skipped') for c in cases)):
        raise RuntimeError(f'{key}: the cases did not all execute and pass')
    print(f'{key[0]} {key[1]}: {len(passed)} executed cases PASS, '
          f'{len(cases) - len(passed)} skipped for the other profile')
PY

# Power-cut replay on FatFs: the medium is rebuilt from the simulator's trace at chosen cut points
# and checked by a new process. FatFs results are observations of the model, never asserted; the
# flush and damaged-image controls must fail. fat-nofix is the unmodified stack.
fatfs="$(cd "$workspace" && west list fatfs -f '{abspath}')"
powercut_dir="$repo/build/zephyr/emmc-powercut"
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/fat-fix" \
    "$repo/tests/native/emmc_powercut" -- -DZEPHYR_MODULES="$fatfs" \
    -DEXTRA_CONF_FILE=fatfs.conf -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/fat-nofix" \
    "$repo/tests/native/emmc_powercut" -- -DZEPHYR_MODULES="$fatfs" \
    -DEXTRA_CONF_FILE=fatfs.conf -DCONFIG_CRUX_MMC_CACHE_FLUSH=n)
python3 "$repo/tests/native/emmc_powercut/test_replay_model.py" -v 2>&1 |
    tee "$powercut_dir/test_replay_model.log"
grep -Eq '^Ran 21 tests in ' "$powercut_dir/test_replay_model.log"
# 64 samples took about 25 s in an emulated amd64 container. The bound is 5 minutes on one CI
# runner.
python3 "$repo/tests/native/emmc_powercut/run_replay.py" \
    --exe-fix "$powercut_dir/fat-fix/zephyr/zephyr.exe" \
    --exe-nofix "$powercut_dir/fat-nofix/zephyr/zephyr.exe" \
    --fs fatfs --seed 1 --samples 64 --max-seconds 300 --out "$powercut_dir/replay"

# The replay must not pass with fewer cases or a missing profile. The case count is exact for seed
# 1 and 64 samples. It depends on the traces, so on the pinned Zephyr and FatFs, and on the
# algorithms of Python's random module, which draw the sampled positions.
python3 - "$powercut_dir/replay/fatfs.json" <<'PY'
import json
from pathlib import Path
import sys

report = json.loads(Path(sys.argv[1]).read_text())
models = {'cached': {'lost', 'prefix', 'reordered', 'torn'}, 'nocache': {'prefix', 'torn'}}
for workload in ('W1', 'W2', 'W3'):
    for profile, expected in models.items():
        groups = report['observations'][workload][profile]
        if set(groups) != expected or any(group['cases'] == 0 for group in groups.values()):
            raise RuntimeError(f'{workload} {profile}: missing observations')
controls = {control['name']: control['failed_as_required'] for control in report['controls']}
if controls != {'flush': True, 'damaged image': True}:
    raise RuntimeError(f'controls: {controls}')
if report['counts']['cases'] != 1182 or report['failures']:
    raise RuntimeError(f'counts {report["counts"]}, failures {report["failures"]}')
print(f'replay fatfs: {report["counts"]["cases"]} cases, '
      f'{report["counts"]["observed_failures"]} observed failures, '
      'both controls failed as required')
PY

# Power-cut replay on Reliance Edge: the invariants are asserted on red-fix for W1 to W3 on both
# profiles, and four controls must fail. red-nofix is the unmodified stack, allowed by the
# native_sim-only control variable. The images link the GPLv2 source and are test images only.
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-fix" \
    "$repo/tests/native/emmc_powercut" -- -DEXTRA_CONF_FILE=reliance.conf \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-nofix" \
    "$repo/tests/native/emmc_powercut" -- -DEXTRA_CONF_FILE=reliance.conf \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=n -DCRUX_EMMC_FLUSH_CONTROL=ON)
# 64 samples took about 97 s in an emulated amd64 container, most of it the mandatory positions.
python3 "$repo/tests/native/emmc_powercut/run_replay.py" \
    --exe-fix "$powercut_dir/red-fix/zephyr/zephyr.exe" \
    --exe-nofix "$powercut_dir/red-nofix/zephyr/zephyr.exe" \
    --fs reliance --seed 1 --samples 64 --max-seconds 300 --out "$powercut_dir/replay"

# The counts are exact for seed 1 and 64 samples. They depend on the traces, so on the pinned
# Zephyr and Reliance Edge, and on the algorithms of Python's random module.
python3 - "$powercut_dir/replay/reliance.json" <<'PY'
import json
from pathlib import Path
import sys

report = json.loads(Path(sys.argv[1]).read_text())
models = {'cached': {'lost', 'prefix', 'reordered', 'torn'}, 'nocache': {'prefix', 'torn'}}
for workload in ('W1', 'W2', 'W3'):
    for profile, expected in models.items():
        groups = report['observations'][workload][profile]
        if (set(groups) != expected or
                any(group['cases'] == 0 or group['passed'] != group['cases']
                    for group in groups.values())):
            raise RuntimeError(f'{workload} {profile}: missing or failing cases')
        trace = report['traces'][workload][profile]
        if trace['metaroot_positions'] == 0 or (profile == 'cached' and trace['commits'] == 0):
            raise RuntimeError(f'{workload} {profile}: no metaroot write was recognised')
controls = {control['name']: control['failed_as_required'] for control in report['controls']}
expected_controls = {'flush': True, 'barrier': True, 'early acknowledgement': True,
                     'damaged image': True}
if controls != expected_controls:
    raise RuntimeError(f'controls: {controls}')
barrier = next(control for control in report['controls'] if control['name'] == 'barrier')
observed = sorted(entry['workload'] for entry in report['barrier_observations'])
created = report['created_empty']
staged = created['staged']
if (barrier['workload'] != 'W2' or observed != ['W1', 'W3'] or created['cases'] != 253 or
        sorted(created['steps']) != ['11', '2', '4', '6'] or
        not created['acknowledged_intact'] or len(created['checks']) != 16 or
        not created['checks_failed_as_required'] or not staged['as_required'] or
        (staged['cases'], staged['accepted_empty'], staged['refused_empty']) != (67, 4, 51)):
    raise RuntimeError(f'barrier on {barrier["workload"]}, created-empty {created["cases"]}, '
                       f'staged {staged["cases"]}')
if report['counts']['cases'] != 4947 or report['failures']:
    raise RuntimeError(f'counts {report["counts"]}, failures {report["failures"]}')
print(f'replay reliance: {report["counts"]["cases"]} cases, invariants held on red-fix, '
      f'{created["cases"]} W3 cases with a created, still empty file, all four controls '
      'failed as required')
PY

# Reliance Edge behind the Zephyr VFS, and the File provider on it, on a RAM disk named MMC. The
# images link the GPLv2 source and are test images only.
(cd "$workspace" && west twister -j 2 "${platforms[@]}" \
    -T "$repo/tests/native/file_reliance" \
    -O "$repo/build/zephyr/twister-file-reliance" --inline-logs)
python3 - "$repo/build/zephyr/twister-file-reliance/twister.json" <<'PY'
import json
import os
from pathlib import Path
import sys

# 25 adapter cases and 34 File cases in each of the first two scenarios; the offset scenario runs the
# same cases on a volume that starts 128 sectors into the disk. The others are one case each: the bytes
# of a volume with its first sector added by the adapter and by the file system's volume table, and two
# files of 16 MiB on a volume of 64 MiB.
executed = {'crux.file.reliance': 59, 'crux.file.reliance.offset': 59, 'crux.file.reliance.layout': 1,
            'crux.file.reliance.layout_volume_table': 1, 'crux.file.reliance.large_file': 1}
platforms = ['native_sim/native/64']
if os.environ.get('CRUX_STORAGE_32BIT') == '1':
    platforms.append('native_sim/native')
expected = {(scenario, platform): count
            for scenario, count in executed.items()
            for platform in platforms}

suites = json.loads(Path(sys.argv[1]).read_text())['testsuites']
found = {(suite['name'].rsplit('/', 1)[-1], suite['platform']): suite for suite in suites}
if len(suites) != len(found) or set(found) != set(expected):
    raise RuntimeError(f'unexpected or missing Reliance Edge suites: {sorted(found)}')
for key, suite in found.items():
    cases = suite.get('testcases', [])
    passed = [c for c in cases if c.get('status') == 'passed']
    if (suite.get('status') != 'passed' or not suite.get('runnable') or
            len(passed) != expected[key] or len(cases) != expected[key]):
        raise RuntimeError(f'{key}: the cases did not all execute and pass')
    print(f'{key[0]} {key[1]}: {len(passed)} executed cases PASS')
PY

# A volume made before the adapter added the first sector mounts after it: the two layout scenarios made
# the same medium, byte for byte. Each platform is compared on its own.
python3 - "$repo/build/zephyr/twister-file-reliance" <<'PY'
import os
from pathlib import Path
import re
import sys

platforms = ['native_sim_native_64']
if os.environ.get('CRUX_STORAGE_32BIT') == '1':
    platforms.append('native_sim_native')
digests = {}
for log in Path(sys.argv[1]).rglob('handler.log'):
    found = re.findall(r'volume layout digest ([0-9a-f]{16})', log.read_text(errors='replace'))
    if found:
        parts = log.relative_to(sys.argv[1]).parts
        digests[parts[0], log.parent.name] = found
for platform in platforms:
    of_platform = {name: found for (place, name), found in digests.items() if place == platform}
    if (set(of_platform) != {'crux.file.reliance.layout', 'crux.file.reliance.layout_volume_table'} or
            any(len(found) != 1 for found in of_platform.values()) or
            len({found[0] for found in of_platform.values()}) != 1):
        raise RuntimeError(f'{platform}: the volume lies elsewhere than before: {of_platform}, of {sorted(digests)}')
    print(f'Reliance Edge volume layout {platform}: the same bytes as with the volume table')
PY

# The File provider on Reliance Edge links no FatFs: no image of the suite holds f_mount, and each
# holds the File provider, so the check looks at the right images. One image per scenario and
# platform; platforms holds a "-p name" pair per platform.
images=()
while IFS= read -r image; do
    images+=("$image")
done < <(find "$repo/build/zephyr/twister-file-reliance" -type f -path '*/zephyr/zephyr.exe' \
    -path '*crux.file.reliance*' | sort)
expected_images=$((5 * (${#platforms[@]} / 2)))
if (( ${#images[@]} != expected_images )); then
    printf 'Expected %d Reliance Edge images, found %d\n' "$expected_images" "${#images[@]}" >&2
    exit 1
fi
for image in "${images[@]}"; do
    symbols="$(nm "$image")"
    if grep -q 'f_mount' <<<"$symbols"; then
        printf 'FatFs is linked into %s\n' "$image" >&2
        exit 1
    fi
    grep -Eq '[[:space:]]crux_file_open$' <<<"$symbols" || {
        printf 'The File provider is not in %s\n' "$image" >&2
        exit 1
    }
done
printf 'Reliance Edge images: %d without FatFs, each with the File provider\n' "${#images[@]}"

# Negative builds, configuration only. Reliance Edge on an MMC disk without the cache flush
# correction must fail, naming the option; the correction or the fixture-only control lets it
# configure, so the failure is the guard's.
guard_dir="$repo/build/zephyr/reliance-guard"
guard_log="$guard_dir.log"
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$guard_dir" \
        "$repo/tests/native/emmc_stack" -- -DCONFIG_FILE_SYSTEM=y \
        -DCONFIG_CRUX_FS_RELIANCE_EDGE=y) >"$guard_log" 2>&1; then
    printf 'Reliance Edge on an MMC disk configured without CONFIG_CRUX_MMC_CACHE_FLUSH\n' >&2
    exit 1
fi
# CMake wraps a message over lines, so whitespace is folded before matching.
folded="$(tr -s '[:space:]' ' ' <"$guard_log")"
[[ "$folded" == *'Reliance Edge on an MMC disk requires CONFIG_CRUX_MMC_CACHE_FLUSH=y'* ]] || {
    printf 'The MMC guard did not fail for the stated reason; see %s\n' "$guard_log" >&2
    exit 1
}
for allowed in -DCONFIG_CRUX_MMC_CACHE_FLUSH=y -DCRUX_EMMC_FLUSH_CONTROL=ON; do
    (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$guard_dir" \
        "$repo/tests/native/emmc_stack" -- -DCONFIG_FILE_SYSTEM=y \
        -DCONFIG_CRUX_FS_RELIANCE_EDGE=y "$allowed") >"$guard_log" 2>&1 || {
        printf 'The MMC guard refused %s; see %s\n' "$allowed" "$guard_log" >&2
        exit 1
    }
done
printf 'Reliance Edge MMC guard: refused without the correction, allowed with it or the control\n'

# The same guard for every File composition on an MMC disk, here FatFs: a File sync is the provider's
# flush, which does not reach the medium past a turned-on eMMC cache without the correction. The
# fat-nofix replay image with the FatFs simulator File provider added (and the RAM disk of
# file_fatfs, only for that provider's dependency) must fail naming the option, and configure with
# the correction or the fixture-only control. The fat-nofix image itself, without File, still
# configures. A Reliance Edge image is refused by the adapter's guard above.
file_guard_dir="$repo/build/zephyr/file-mmc-guard"
file_guard_log="$file_guard_dir.log"
file_guard_args=(-DZEPHYR_MODULES="$fatfs" -DEXTRA_CONF_FILE=fatfs.conf
    -DCONFIG_CRUX_FILE_FATFS_SIMULATOR=y -DCONFIG_DISK_DRIVER_RAM=y
    -DEXTRA_DTC_OVERLAY_FILE="$repo/tests/native/file_fatfs/app.overlay")
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$file_guard_dir" \
        "$repo/tests/native/emmc_powercut" -- "${file_guard_args[@]}") >"$file_guard_log" 2>&1; then
    printf 'A FatFs File composition on an MMC disk configured without CONFIG_CRUX_MMC_CACHE_FLUSH\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$file_guard_log")"
[[ "$folded" == *'A Crux File composition on an MMC disk requires CONFIG_CRUX_MMC_CACHE_FLUSH=y'* ]] || {
    printf 'The File MMC guard did not fail for the stated reason; see %s\n' "$file_guard_log" >&2
    exit 1
}
for allowed in -DCONFIG_CRUX_MMC_CACHE_FLUSH=y -DCRUX_EMMC_FLUSH_CONTROL=ON; do
    (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$file_guard_dir" \
        "$repo/tests/native/emmc_powercut" -- "${file_guard_args[@]}" "$allowed") \
        >"$file_guard_log" 2>&1 || {
        printf 'The File MMC guard refused %s; see %s\n' "$allowed" "$file_guard_log" >&2
        exit 1
    }
    grep -q '^CONFIG_CRUX_FILE_FATFS_SIMULATOR=y$' "$file_guard_dir/zephyr/.config" &&
        grep -q '^CONFIG_DISK_DRIVER_MMC=y$' "$file_guard_dir/zephyr/.config" || {
        printf 'The File MMC guard case with %s lost the FatFs File provider or the MMC disk\n' \
            "$allowed" >&2
        exit 1
    }
done
printf 'File MMC guard (FatFs): refused without the correction, allowed with it or the control\n'

# A tree that is not there is a configuration error that names the west group.
missing_dir="$repo/build/zephyr/reliance-missing"
missing_log="$missing_dir.log"
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$missing_dir" \
        "$repo/tests/native/file_reliance" -- -DCRUX_RELIANCE_EDGE_DIR=/nonexistent) \
        >"$missing_log" 2>&1; then
    printf 'A build without the Reliance Edge tree configured\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$missing_log")"
[[ "$folded" == *'Enable the optional west group crux-reliance'* ]] || {
    printf 'A missing Reliance Edge tree did not name the west group; see %s\n' "$missing_log" >&2
    exit 1
}
printf 'Reliance Edge missing tree: refused, naming the west group crux-reliance\n'

# The File provider's build checks on Reliance Edge. Each build must fail for its own reason: a
# handle count below the File pools, and a VFS name limit below the File name limit. The build
# keeps going after the first error, so that every check that fires is in the log.
selection_dir="$repo/build/zephyr/reliance-file-checks"
selection_log="$selection_dir.log"
check_refused_build() {
    local reason="$1"
    shift
    if (cd "$workspace" && west build -p always -b native_sim/native/64 -d "$selection_dir" \
            -o=-k0 "$repo/tests/native/file_reliance" -- "$@") >"$selection_log" 2>&1; then
        printf 'The File provider on Reliance Edge built with %s\n' "$*" >&2
        exit 1
    fi
    folded="$(tr -s '[:space:]' ' ' <"$selection_log")"
    [[ "$folded" == *"$reason"* ]] || {
        printf 'The build with %s did not fail for the stated reason; see %s\n' "$*" \
            "$selection_log" >&2
        exit 1
    }
}
check_refused_build 'CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT must cover the File handle pools' \
    -DCONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT=5
check_refused_build 'set CONFIG_FILE_SYSTEM_MAX_FILE_NAME to at least the File name limit' \
    -DCONFIG_FILE_SYSTEM_MAX_FILE_NAME=62
printf 'Reliance Edge File checks: refused below the File pools and below the File name limit\n'

# A replaced configuration folder that loses data without a message does not build, here against the
# file system's own names: a removal without a commit, and a rename that is not atomic. The host test
# tests/build/test_reliance_edge_adapter.py has every value.
wrong_config="$repo/build/zephyr/reliance-wrong-config"
check_wrong_config() {
    local reason="$1" from="$2" to="$3"
    rm -rf "$wrong_config"
    cp -R "$repo/zephyr/fs/reliance_edge/config" "$wrong_config"
    sed -i "s/$from/$to/" "$wrong_config/redconf.h"
    if cmp -s "$wrong_config/redconf.h" "$repo/zephyr/fs/reliance_edge/config/redconf.h"; then
        printf 'redconf.h has no %s to replace\n' "$from" >&2
        exit 1
    fi
    check_refused_build "$reason" -DCRUX_RELIANCE_EDGE_CONFIG_DIR="$wrong_config"
}
check_wrong_config 'REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_UNLINK' \
    '| RED_TRANSACT_UNLINK' ''
check_wrong_config 'REDCONF_RENAME_ATOMIC must be 1' \
    '#define REDCONF_RENAME_ATOMIC 1' '#define REDCONF_RENAME_ATOMIC 0'
printf 'Reliance Edge configuration: refused without a commit on removal and without atomic rename\n'

# A volume without a devicetree entry, in an image with a flash disk device: refused when it runs to the
# end of the disk or shares a sector with an image slot, and accepted beside the slot.
flash_disk=(-DEXTRA_DTC_OVERLAY_FILE=flash_disk.overlay)
check_refused_build 'the Reliance Edge volume runs to the end of its disk' "${flash_disk[@]}"
check_refused_build 'of the Reliance Edge volume' "${flash_disk[@]}" \
    -DCONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET=2040 -DCONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT=4096
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$selection_dir" \
    "$repo/tests/native/file_reliance" -- "${flash_disk[@]}" \
    -DCONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET=2048 -DCONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT=4096) \
    >"$selection_log" 2>&1 || {
    printf 'A volume beside the image slot did not build; see %s\n' "$selection_log" >&2
    exit 1
}
printf 'Reliance Edge volume without an entry: refused over an image slot, built beside it\n'

# The selection excludes the other File selections in Kconfig, which drops the Reliance Edge
# selection with a warning naming the dependency. With the flash simulator alone the selection
# stays, so the drop with the VFS simulator selection is the exclusion's.
flash=(-DCONFIG_FLASH=y -DCONFIG_FLASH_SIMULATOR=y)
selection_config="$selection_dir/zephyr/.config"
(cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$selection_dir" \
    "$repo/tests/native/file_reliance" -- "${flash[@]}") >"$selection_log" 2>&1 || {
    printf 'The Reliance Edge suite did not configure with the flash simulator; see %s\n' \
        "$selection_log" >&2
    exit 1
}
grep -qx 'CONFIG_CRUX_FILE_RELIANCE_EDGE=y' "$selection_config" || {
    printf 'The flash simulator alone dropped the Reliance Edge selection; see %s\n' \
        "$selection_log" >&2
    exit 1
}
(cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 \
    -d "$selection_dir" "$repo/tests/native/file_reliance" -- "${flash[@]}" \
    -DCONFIG_CRUX_FILE_SIMULATOR=y) >"$selection_log" 2>&1 || true
if [[ ! -f "$selection_config" ]] || grep -qx 'CONFIG_CRUX_FILE_RELIANCE_EDGE=y' \
        "$selection_config"; then
    printf 'The Reliance Edge selection was kept together with CONFIG_CRUX_FILE_SIMULATOR\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$selection_log")"
[[ "$folded" == *"CRUX_FILE_RELIANCE_EDGE"*"was assigned the value 'y' but got the value 'n'"*'(!CRUX_FILE_SIMULATOR)'* ]] || {
    printf 'The Reliance Edge selection was not dropped by the exclusion; see %s\n' \
        "$selection_log" >&2
    exit 1
}
printf 'Reliance Edge File selection: dropped together with another File selection\n'

# The eMMC reference composition, samples/boards/nxp/mimxrt1060_evk/emmc_file, on the eMMC simulator with Reliance Edge and
# the cache flush: the microSD composition's cases, a File sync that must send a flush command, and
# a card that fails its first initialisation. The images link the GPLv2 source and are test images
# only.
(cd "$workspace" && west twister -j 2 "${platforms[@]}" \
    -T "$repo/tests/native/file_emmc_composition" \
    -O "$repo/build/zephyr/twister-file-emmc-composition" --inline-logs)
python3 - "$repo/build/zephyr/twister-file-emmc-composition/twister.json" <<'PY'
import json
import os
from pathlib import Path
import sys

# The init_failure scenario must be a process of its own, so its one case is the only one that
# executes there and every other case skips itself; the main scenario skips that case instead.
executed = {'crux.file.emmc_composition': 9, 'crux.file.emmc_composition.init_failure': 1}
init_failure_case = 'h_card_init_failure_reports_no_media'
platforms = ['native_sim/native/64']
if os.environ.get('CRUX_STORAGE_32BIT') == '1':
    platforms.append('native_sim/native')
expected = {(scenario, platform): count
            for scenario, count in executed.items()
            for platform in platforms}

suites = json.loads(Path(sys.argv[1]).read_text())['testsuites']
found = {(suite['name'].rsplit('/', 1)[-1], suite['platform']): suite for suite in suites}
if len(suites) != len(found) or set(found) != set(expected):
    raise RuntimeError(f'unexpected or missing eMMC composition suites: {sorted(found)}')
for key, suite in found.items():
    cases = suite.get('testcases', [])
    passed = [c for c in cases if c.get('status') == 'passed']
    ran_init_failure = [c for c in passed if c['identifier'].endswith('.' + init_failure_case)]
    if (suite.get('status') != 'passed' or not suite.get('runnable') or
            len(passed) != expected[key] or len(cases) != 10 or
            any(c.get('status') not in ('passed', 'skipped') for c in cases) or
            bool(ran_init_failure) != key[0].endswith('.init_failure')):
        raise RuntimeError(f'{key}: the cases did not all execute and pass')
    print(f'{key[0]} {key[1]}: {len(passed)} executed cases PASS, '
          f'{len(cases) - len(passed)} skipped for the other scenario')
PY

# Configuration on the Settings File backend over Reliance Edge, through the target provider
# (CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE) and not through the provider copy of the FatFs suite. The
# cases of tests/native/configuration_settings_file run here on a RAM disk named MMC, with the
# corrected backend that the module stages, and so do the cases of the target provider. 64-bit
# native_sim only, as the FatFs suite. The images link the GPLv2 source and are test images only.
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 \
    -T "$repo/tests/native/configuration_settings_reliance" \
    -O "$repo/build/zephyr/twister-settings-reliance" --inline-logs)
python3 - "$repo/build/zephyr/twister-settings-reliance" <<'PY'
import json
from pathlib import Path
import subprocess
import sys

output = Path(sys.argv[1])
# Twister scans only the cases of extra_cases.c. The others are in the shared main.c, and the exact
# names are required here, so that a case dropped from either source cannot go unnoticed.
shared = {
    'a_callback_error_is_returned_by_the_load', 'a_missing_settings_file_reads_as_missing',
    'callback_short_count_preserves_active', 'compaction_close_error_is_not_success',
    'compaction_read_error_keeps_other_records', 'compaction_read_fault_never_loses_a_record',
    'each_load_read_fault_preserves_active', 'full_volume_never_acknowledges_a_lost_save',
    'interrupted_save_never_yields_a_wrong_value', 'malformed_records_are_rejected',
    'many_saves_keep_every_key_across_compactions', 'missing_and_valid_roundtrip',
    'missing_file_with_a_compaction_leftover_is_an_error', 'name_write_error_is_failure',
    'read_fault_never_yields_a_stale_value', 'roundtrip_survives_remount_for_u32_and_bool',
    'save_after_a_torn_tail_records_the_outcome', 'save_scan_error_is_not_success',
    'scan_read_error_is_not_missing', 'short_write_is_failure', 'staging_limit_boundary',
    'string_roundtrip_survives_remount',
    'truncated_tail_keeps_earlier_records', 'value_only_corruption_is_not_detected',
    'zero_write_is_failure',
}
extra = {
    'compaction_leaves_no_cmp_file',
    'start_on_a_medium_without_settings_dir_does_not_init_settings',
    'start_on_a_provisioned_medium_inits_settings_once',
}
init_failure = {'a_failed_settings_init_is_reported'}
# The main scenario skips the case of the other one, and that scenario skips the other cases, because
# the File root binds once per process.
expected = {
    'crux.configuration.settings_reliance': (shared | extra, init_failure),
    'crux.configuration.settings_reliance.init_failure': (init_failure, extra),
}

suites = json.loads((output / 'twister.json').read_text())['testsuites']
found = {suite['name'].rsplit('/', 1)[-1]: suite for suite in suites}
if len(suites) != len(found) or set(found) != set(expected):
    raise RuntimeError(f'unexpected or missing Settings File suites: {sorted(found)}')
for name, suite in found.items():
    prefix = name + '.configuration_settings_reliance.'
    cases = {c['identifier'][len(prefix):]: c['status'] for c in suite.get('testcases', [])}
    passed = {case for case, status in cases.items() if status == 'passed'}
    skipped = {case for case, status in cases.items() if status == 'skipped'}
    if (suite.get('platform') != 'native_sim/native/64' or suite.get('status') != 'passed' or
            not suite.get('runnable') or (passed, skipped) != expected[name] or
            len(cases) != len(passed) + len(skipped)):
        raise RuntimeError(f'{name}: passed {sorted(passed)}, skipped {sorted(skipped)}')
    print(f'{name}: {len(passed)} executed cases PASS, {len(skipped)} skipped for the other scenario')

# The main image holds the real provider and not the probe copy, no FatFs, and was built from the
# corrected copies of the Settings File sources and not from the pinned originals.
builds = [p for p in output.rglob('compile_commands.json')
          if p.parent.name == 'crux.configuration.settings_reliance']
if len(builds) != 1:
    raise RuntimeError(f'expected one main build, found {len(builds)}')
build = builds[0].parent
commands = json.loads(builds[0].read_text())
files = {str(Path(entry['directory'], entry['file']).resolve()) for entry in commands}
staged = {name for name in ('settings_file.c', 'settings_line.c', 'settings_store.c')
          if str((build / 'settings-file-candidate' / name).resolve()) in files}
originals = [f for f in files if f.endswith(('subsys/settings/src/settings_file.c',
                                                'subsys/settings/src/settings_line.c',
                                                'subsys/settings/src/settings_store.c'))]
if staged != {'settings_file.c', 'settings_line.c', 'settings_store.c'} or originals:
    raise RuntimeError(f'staged copies {sorted(staged)}, pinned originals built {originals}')
symbols = subprocess.run(['nm', str(build / 'zephyr/zephyr.exe')], check=True, capture_output=True,
                         text=True).stdout.split()
for wanted in ('crux_config_zephyr_init', 'crux_config_save', 'emmc_configuration_start'):
    if wanted not in symbols:
        raise RuntimeError(f'{wanted} is not in the image')
for unwanted in ('crux_probe_read_back', 'f_mount'):
    if unwanted in symbols:
        raise RuntimeError(f'{unwanted} is in the image of the target provider')
print('Settings File on Reliance Edge: the real provider with the staged corrections, no FatFs, '
      'no probe copy')
PY

# Negative control: the same suite on the unpatched upstream backend (the native_sim-only
# CRUX_SETTINGS_FILE_CONTROL, which the module refuses on any other board) must fail exactly the
# cases that characterise its defects on this file system, and pass the rest. It is not a Twister
# scenario, because a scenario that must fail would stop the gate.
control="$repo/build/zephyr/settings-reliance-control"
(cd "$workspace" && west build -b native_sim/native/64 -d "$control" -p always \
    "$repo/tests/native/configuration_settings_reliance" -- \
    -DCRUX_SETTINGS_FILE_CONTROL=ON > "$control.build.log" 2>&1)
if timeout 180 "$control/zephyr/zephyr.exe" > "$control.run.log" 2>&1; then
    echo "settings-reliance control unexpectedly passed on the unpatched backend" >&2
    exit 1
fi
python3 - "$control.run.log" <<'PY'
import re
import sys

# The 11 cases that fail on the FatFs RAM disk (scripts/test-storage-simulators.sh) less one. The
# 10 below fail here for the same reason: the unpatched backend turns an I/O fault that the fixture
# injects into success, into a missing key or into a lost record, and the injection is the same.
# test_full_volume_never_acknowledges_a_lost_save fails on FatFs and passes here. The backend's
# write handler returns a negative result and turns a byte count into success. FatFs answers a
# write that finds no room with a short or a zero count, which is lost without an error. Reliance
# Edge answers a write that finds no free block with -ENOSPC, which the unpatched backend returns,
# so on this file system the case ends in an error that reaches the caller. The unpatched handler
# still hides a short count here, which test_short_write_is_failure shows with an injected one. The
# set is exact, so a change in what this file system does at a full volume shows up as a
# difference to review. The ones that skip are the init-failure case, which has a scenario of its
# own.
expected = {
    'test_a_callback_error_is_returned_by_the_load',
    'test_compaction_read_error_keeps_other_records',
    'test_compaction_read_fault_never_loses_a_record',
    'test_each_load_read_fault_preserves_active',
    'test_interrupted_save_never_yields_a_wrong_value',
    'test_missing_file_with_a_compaction_leftover_is_an_error',
    'test_save_scan_error_is_not_success',
    'test_scan_read_error_is_not_missing',
    'test_short_write_is_failure',
    'test_zero_write_is_failure',
}
log = open(sys.argv[1], errors='replace').read()
failed = set(re.findall(r'^ - FAIL - \[configuration_settings_reliance\.(\w+)\]', log, re.M))
if failed != expected or 'pass = 18, fail = 10, skip = 1, total = 29' not in log:
    raise RuntimeError(f'settings-reliance control differs: unexpected {sorted(failed - expected)}, '
                       f'missing {sorted(expected - failed)}')
print(f'settings-reliance control (unpatched backend): {len(failed)} of 29 cases fail as expected, '
      '18 pass and 1 skips')
PY

# Power-cut replay of W4: three keys saved through the Settings File backend, which compacts its
# file through a temporary and a rename. The images are built from reliance.conf and settings.conf,
# so they hold the corrected backend that the module stages. The invariants are asserted on
# red-fix-settings for both profiles, and three controls must fail as required. W4 is a run of its
# own with its own JSON, so the counts and the controls of the W1 to W3 run above do not move.
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-fix-settings" \
    "$repo/tests/native/emmc_powercut" -- "-DEXTRA_CONF_FILE=reliance.conf;settings.conf" \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-nofix-settings" \
    "$repo/tests/native/emmc_powercut" -- "-DEXTRA_CONF_FILE=reliance.conf;settings.conf" \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=n -DCRUX_EMMC_FLUSH_CONTROL=ON)
# 8 samples took about 32 s in an emulated amd64 container, most of it the mandatory positions.
python3 "$repo/tests/native/emmc_powercut/run_replay.py" \
    --exe-fix "$powercut_dir/red-fix-settings/zephyr/zephyr.exe" \
    --exe-nofix "$powercut_dir/red-nofix-settings/zephyr/zephyr.exe" \
    --fs reliance --workload W4 --seed 1 --samples 8 --max-seconds 300 --out "$powercut_dir/replay"

# The counts are exact for seed 1 and 8 samples. They depend on the traces, so on the pinned Zephyr
# and Reliance Edge, and on the algorithms of Python's random module. A cut that leaves the
# backend's temporary behind is counted, and is not a failure. A missing active file would be.
python3 - "$powercut_dir/replay/reliance-w4.json" <<'PY'
import json
from pathlib import Path
import sys

report = json.loads(Path(sys.argv[1]).read_text())
if report.get('workload') != 'W4' or list(report['observations']) != ['W4']:
    raise RuntimeError(f'not a W4 report: {sorted(report)}')
models = {'cached': {'lost', 'prefix', 'reordered', 'torn'}, 'nocache': {'prefix', 'torn'}}
leftovers = 0
for profile, expected in models.items():
    groups = report['observations']['W4'][profile]
    if (set(groups) != expected or
            any(group['cases'] == 0 or group['passed'] != group['cases'] for group in groups.values())):
        raise RuntimeError(f'W4 {profile}: missing or failing cases')
    leftovers += sum(group.get('cmp_leftover', 0) for group in groups.values())
    trace = report['traces']['W4'][profile]
    if trace['metaroot_positions'] == 0 or (profile == 'cached' and trace['commits'] == 0):
        raise RuntimeError(f'W4 {profile}: no metaroot write was recognised')
if leftovers == 0:
    raise RuntimeError('no W4 cut left a temporary behind, so none reached the compaction')
controls = {control['name']: control['failed_as_required'] for control in report['controls']}
if controls != {'flush': True, 'early acknowledgement': True, 'damaged image': True}:
    raise RuntimeError(f'controls: {controls}')
staged = report['staged_w4']
if (not staged['as_required'] or
        sorted(case['damage'] for case in staged['cases']) != ['leftover', 'missing', 'none']):
    raise RuntimeError(f'staged W4 states: {staged}')
if report['counts']['cases'] != 2232 or report['failures']:
    raise RuntimeError(f'counts {report["counts"]}, failures {report["failures"]}')
print(f'replay reliance W4: {report["counts"]["cases"]} cases, invariants held on red-fix-settings, '
      f'{leftovers} cases with a temporary left behind, all three controls failed as required')
PY

# Power-cut replay of W8 and W8C (W8-control): a file replaced through the Crux File provider. Both
# write a temporary through File; W8 puts it in place with the VFS rename, W8C with File's remove and
# rename. On red-fix-file the invariants are asserted for W8 on both profiles, and W8C must lose the
# target at a cached lost cut inside every generation's replace (the window control), with no other
# violation and only inside that generation's unlink-to-rename span. The flush, early acknowledgement and damaged image controls must fail. On fat-fix-file
# both workloads are observations. The run has its own JSON, so the runs above do not move.
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-fix-file" \
    "$repo/tests/native/emmc_powercut" -- "-DEXTRA_CONF_FILE=reliance.conf;file.conf" \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/red-nofix-file" \
    "$repo/tests/native/emmc_powercut" -- "-DEXTRA_CONF_FILE=reliance.conf;file.conf" \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=n -DCRUX_EMMC_FLUSH_CONTROL=ON)
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$powercut_dir/fat-fix-file" \
    "$repo/tests/native/emmc_powercut" -- -DZEPHYR_MODULES="$fatfs" \
    "-DEXTRA_CONF_FILE=fatfs.conf;fatfs-file.conf" -DEXTRA_DTC_OVERLAY_FILE=fatfs-file.overlay \
    -DCONFIG_CRUX_MMC_CACHE_FLUSH=y)
# 64 samples took 52 to 95 s (Reliance Edge) and 20 to 29 s (FatFs) in an emulated amd64 container.
python3 "$repo/tests/native/emmc_powercut/run_replay.py" \
    --exe-fix "$powercut_dir/red-fix-file/zephyr/zephyr.exe" \
    --exe-nofix "$powercut_dir/red-nofix-file/zephyr/zephyr.exe" \
    --fs reliance --workload W8 --seed 1 --samples 64 --max-seconds 300 --out "$powercut_dir/replay"
python3 "$repo/tests/native/emmc_powercut/run_replay.py" \
    --exe-fix "$powercut_dir/fat-fix-file/zephyr/zephyr.exe" \
    --fs fatfs --workload W8 --seed 1 --samples 64 --max-seconds 300 --out "$powercut_dir/replay"

# The counts are exact for seed 1 and 64 samples. They depend on the traces, so on the pinned Zephyr,
# Reliance Edge and FatFs, and on the algorithms of Python's random module.
python3 - "$powercut_dir/replay/reliance-w8.json" "$powercut_dir/replay/fatfs-w8.json" <<'PY'
import json
from pathlib import Path
import sys

models = {'cached': {'lost', 'prefix', 'reordered', 'torn'}, 'nocache': {'prefix', 'torn'}}
red = json.loads(Path(sys.argv[1]).read_text())
if red.get('workload') != 'W8' or sorted(red['observations']) != ['W8', 'W8C']:
    raise RuntimeError(f'not a W8 report: {sorted(red)}')
for workload in ('W8', 'W8C'):
    for profile, expected in models.items():
        groups = red['observations'][workload][profile]
        if set(groups) != expected or any(
                group['cases'] == 0 or
                group['passed'] + (group.get('window', 0) if workload == 'W8C' else 0) !=
                group['cases'] for group in groups.values()):
            raise RuntimeError(f'{workload} {profile}: missing or failing cases')
        trace = red['traces'][workload][profile]
        if trace['metaroot_positions'] == 0 or (profile == 'cached' and trace['commits'] == 0):
            raise RuntimeError(f'{workload} {profile}: no metaroot write was recognised')
controls = {control['name']: control['failed_as_required'] for control in red['controls']}
if controls != {'flush': True, 'early acknowledgement': True, 'window': True,
                'damaged image': True}:
    raise RuntimeError(f'controls: {controls}')
window = next(control for control in red['controls'] if control['name'] == 'window')
if window['generations_with_missing_target'] != list(range(1, 9)):
    raise RuntimeError(f'window control: {window["generations_with_missing_target"]}')
if (red['counts']['cases'], red['window']['cases']) != (3546, 496) or red['failures']:
    raise RuntimeError(f'counts {red["counts"]}, window {red["window"]["cases"]}, '
                       f'failures {red["failures"]}')
fat = json.loads(Path(sys.argv[2]).read_text())
for workload in ('W8', 'W8C'):
    for profile, expected in models.items():
        groups = fat['observations'][workload][profile]
        if set(groups) != expected or any(group['cases'] == 0 for group in groups.values()):
            raise RuntimeError(f'fatfs {workload} {profile}: missing observations')
if ({c['name']: c['failed_as_required'] for c in fat['controls']} != {'damaged image': True} or
        fat['counts']['cases'] != 897 or fat['failures']):
    raise RuntimeError(f'fatfs W8: counts {fat["counts"]}, failures {fat["failures"]}')
print(f'replay reliance W8: {red["counts"]["cases"]} cases, invariants held for W8 on red-fix-file, '
      f'W8C lost the target in every generation ({red["window"]["cases"]} cases), all four controls '
      f'failed as required; replay fatfs W8: {fat["counts"]["cases"]} cases, '
      f'{fat["window"]["cases"]} W8C cases with the target missing, recorded')
PY

# CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE exists on Reliance Edge only. Without the file system, Kconfig
# drops the selection and warns, naming the dependency, and the build is refused because the assignment
# of the suite is not honoured. A selection that did not depend on Reliance Edge would configure. The
# selection for other file systems is CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS, which
# scripts/test-storage-simulators.sh runs on LittleFS.
selection_dir="$repo/build/zephyr/settings-selection"
selection_log="$selection_dir.log"
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$selection_dir" \
        "$repo/tests/native/configuration_settings_reliance" -- -DCONFIG_CRUX_FS_RELIANCE_EDGE=n) \
        >"$selection_log" 2>&1; then
    printf 'The Settings File selection configured without CONFIG_CRUX_FS_RELIANCE_EDGE\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$selection_log")"
[[ "$folded" == *"warning: CRUX_CONFIGURATION_SETTINGS_FILE (defined at"*"was assigned the value 'y' but got the value 'n'. Check these unsatisfied dependencies: CRUX_FS_RELIANCE_EDGE (=n)"* ]] || {
    printf 'The Settings File selection was not dropped for the missing file system; see %s\n' \
        "$selection_log" >&2
    exit 1
}
printf 'Settings File selection: dropped without Reliance Edge, naming the dependency\n'

# Link only: an RT1060-EVKB Rev B image with Configuration over the Settings File selection that does
# not depend on Reliance Edge (CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS), on LittleFS over the
# MMC disk of the link overlay, and a consumer that saves a parameter, so that crux_config_save and
# the provider's write path are linked together. The configuration and the symbols must show neither
# Reliance Edge nor FatFs. The EVKB has no eMMC: nothing is programmed, reset or run, and the image is
# not kept. It needs the Zephyr SDK, as scripts/test-file-emmc-compile.sh does.
settings_link="$repo/build/zephyr/settings-link-rt1060"
settings_board='mimxrt1060_evk@B/mimxrt1062/qspi'
(cd "$workspace" && ZEPHYR_TOOLCHAIN_VARIANT=zephyr west twister -p "$settings_board" \
    -T "$repo/tests/zephyr/configuration_settings_link" --build-only -O "$settings_link" \
    --inline-logs)
python3 - "$settings_link" "$settings_board" <<'PY'
import json
import subprocess
import sys
from pathlib import Path

output, board = Path(sys.argv[1]), sys.argv[2]
name = 'crux.configuration.settings_link_rt1060'
suites = json.loads((output / 'twister.json').read_text())['testsuites']
if (len(suites) != 1 or suites[0]['name'].rsplit('/', 1)[-1] != name or
        suites[0]['platform'] != board or suites[0].get('status') != 'not run' or
        suites[0].get('runnable')):
    raise RuntimeError(f'the RT1060 Settings File link check did not build: '
                       f"{[(s['name'], s['platform'], s.get('status')) for s in suites]}")
configs = list(output.rglob('zephyr/.config'))
if len(configs) != 1:
    raise RuntimeError(f'expected one build configuration, found {len(configs)}')
build = configs[0].parent.parent
lines = configs[0].read_text().splitlines()
for line in ('CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS=y',
             'CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER=y', 'CONFIG_FS_LITTLEFS_BLK_DEV=y',
             'CONFIG_DISK_DRIVER_MMC=y', 'CONFIG_CRUX_MMC_CACHE_FLUSH=y', 'CONFIG_SETTINGS_FILE=y',
             'CONFIG_SETTINGS_FILE_PATH="/MMC:/settings/cfg"'):
    if line not in lines:
        raise RuntimeError(f'{line} is missing from {configs[0]}')
for symbol in ('CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE', 'CONFIG_CRUX_FS_RELIANCE_EDGE',
               'CONFIG_FAT_FILESYSTEM_ELM'):
    if any(line.startswith(symbol + '=') for line in lines):
        raise RuntimeError(f'{symbol} is set in {configs[0]}')
nm = next(line.split('=', 1)[1] for line in (build / 'CMakeCache.txt').read_text().splitlines()
          if line.startswith('CMAKE_NM:'))
elf = build / 'zephyr/zephyr.elf'
present = {line.split()[-1] for line in subprocess.run(
    [nm, str(elf)], check=True, capture_output=True, text=True).stdout.splitlines()
    if len(line.split()) >= 3}
# crux_config_record_write is the provider's write path; the no-provider port is not compiled, so a
# symbol of that name can only be the provider's.
for symbol in ('main', 'crux_config_save', 'crux_config_record_write', 'crux_config_zephyr_init',
               'settings_backend_init', 'littlefs_mount', 'mmc_ioctl'):
    if symbol not in present:
        raise RuntimeError(f'{symbol} is not linked into {elf}')
for symbol in ('f_mount', 'red_mount2'):
    if symbol in present:
        raise RuntimeError(f'{symbol} is linked into {elf}')
files = {str(Path(entry['directory'], entry['file']).resolve())
         for entry in json.loads((build / 'compile_commands.json').read_text())}
if any(f.endswith('configuration_no_provider.c') for f in files):
    raise RuntimeError('the no-provider port is compiled into the RT1060 Settings File image')
staged = {source for source in ('settings_file.c', 'settings_line.c', 'settings_store.c')
          if str((build / 'settings-file-candidate' / source).resolve()) in files}
if staged != {'settings_file.c', 'settings_line.c', 'settings_store.c'}:
    raise RuntimeError(f'staged copies {sorted(staged)}')
print(f'{name} {board}: crux_config_save linked with the Settings File provider on LittleFS, '
      'no FatFs, no Reliance Edge')
PY

# The Stage A images of tests/board_images/sd_card_power_cut_sequence, rehearsed on the eMMC simulator. This exercises
# the application logic of the images, the File provider and Reliance Edge on a model. It does not
# exercise the SD host driver, the SD layer or a real card, and it is not evidence about the EVKB.
# The rehearsal and its judging helpers are tests/native/reliance_stage_a.
python3 "$repo/tests/native/reliance_stage_a/test_rehearsal.py"
rehearsal_dir="$repo/build/zephyr/reliance-stage-a-native"
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 \
    -T "$repo/tests/board_images/sd_card_power_cut_sequence" --build-only -O "$rehearsal_dir" --inline-logs)
python3 - "$rehearsal_dir/twister.json" <<'PY'
import json
from pathlib import Path
import sys

# All five images must have been built for native_sim: a filtered scenario must not be skipped.
suites = json.loads(Path(sys.argv[1]).read_text())['testsuites']
built = sorted(suite['name'].rsplit('/', 1)[-1] for suite in suites
               if suite['platform'] == 'native_sim/native/64' and suite.get('status') == 'not run')
expected = sorted(f'crux.file.sd_card_power_cut_sequence.native{suffix}'
                  for suffix in ('', '.start', '.append', '.replace', '.format'))
if built != expected or len(suites) != len(expected):
    raise RuntimeError(f'the Stage A rehearsal images were not all built: {built}')
print(f'Stage A rehearsal images built for native_sim: {len(built)}')
PY
rehearsal_exe() {
    local found
    found="$(find "$rehearsal_dir" -type f -path "*/crux.file.sd_card_power_cut_sequence.native$1/zephyr/zephyr.exe")"
    if [[ -z "$found" || "$(wc -l <<<"$found")" -ne 1 ]]; then
        printf 'Expected one Stage A rehearsal image for "%s", found: %s\n' "$1" "$found" >&2
        exit 1
    fi
    printf '%s\n' "$found"
}
python3 "$repo/tests/native/reliance_stage_a/run_rehearsal.py" \
    --default-exe "$(rehearsal_exe '')" --start-exe "$(rehearsal_exe .start)" \
    --append-exe "$(rehearsal_exe .append)" --replace-exe "$(rehearsal_exe .replace)" \
    --format-exe "$(rehearsal_exe .format)" --image "$rehearsal_dir/medium.bin"

# The framework with its volume on Reliance Edge, on a partition of the eMMC simulator beside two image
# slots: the framework mounts it, as it mounts one on LittleFS. The images need Mbed TLS, TF-PSA-Crypto and
# picolibc, which are in optional west groups. They are chosen by name here, at the end, so that no check
# above sees them and no other project of their groups is fetched. The images link the GPLv2 source and are
# test images only.
projects="$(cd "$workspace" && west config manifest.project-filter 2>/dev/null || true)"
framework_projects='+mbedtls,+tf-psa-crypto,+picolibc'
if [[ "$projects" != *"$framework_projects"* ]]; then
    (cd "$workspace" && west config manifest.project-filter -- "${projects:+$projects,}$framework_projects")
fi
(cd "$workspace" && west update mbedtls tf-psa-crypto picolibc)
framework_dir="$repo/build/zephyr/twister-framework-reliance"
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 -T "$repo/tests/native/framework_reliance_volume" \
    -O "$framework_dir" --inline-logs)
python3 - "$framework_dir/twister.json" <<'PY'
import json
from pathlib import Path
import sys

# Cases that executed and passed. The restart case of services skips itself on a new volume.
prefix = 'crux.framework.native_sim.reliance_volume.'
expected = {prefix + name: count for name, count in
            {'power_cut': 3, 'blank': 1, 'damaged': 1, 'unreadable': 1, 'prepare': 1, 'services': 5}.items()}
suites = json.loads(Path(sys.argv[1]).read_text())['testsuites']
found = {suite['name'].rsplit('/', 1)[-1]: suite for suite in suites}
if set(found) != set(expected) or len(suites) != len(expected):
    raise RuntimeError(f'framework on Reliance Edge ran {sorted(found)}')
for name, count in expected.items():
    cases = found[name].get('testcases', [])
    passed = [case for case in cases if case.get('status') == 'passed']
    others = [(case['identifier'], case.get('status')) for case in cases if case.get('status') != 'passed']
    skipped = [other for other in others if other[1] == 'skipped' and other[0].endswith('survive_a_restart')]
    if len(passed) != count or others != skipped or len(skipped) != (name == prefix + 'services'):
        raise RuntimeError(f'{name}: {len(passed)} cases passed, expected {count}; others: {others}')
    print(f'{name}: {len(passed)} executed cases PASS')
PY
services_exe="$(find "$framework_dir" -type f -path '*reliance_volume.services/zephyr/zephyr.exe')"
if [[ -z "$services_exe" || "$(wc -l <<<"$services_exe")" -ne 1 ]]; then
    printf 'Expected one services image, found: %s\n' "$services_exe" >&2
    exit 1
fi
python3 "$repo/tests/native/framework_reliance_volume/run_restart.py" --exe "$services_exe"
# What the documentation states about this image, in the log of the check.
grep -rhE '(threads that use|thread [0-9]+ of) the volume|an account on a full volume' \
    "$framework_dir" --include=handler.log

# An entry whose partition is not the range of the options stops the configuration.
entry_dir="$repo/build/zephyr/framework-reliance-entry"
entry_log="$entry_dir.log"
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$entry_dir" \
        "$repo/tests/native/framework_reliance_volume" -- -DCRUX_RELIANCE_VOLUME_SCENARIO=blank \
        -DCONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT=4096) >"$entry_log" 2>&1; then
    printf 'A volume with another size than its partition configured\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$entry_log")"
[[ "$folded" == *'Leave both out of the configuration'* ]] || {
    printf 'The entry check did not fail for the stated reason; see %s\n' "$entry_log" >&2
    exit 1
}
printf 'Reliance Edge entry: refused when the options differ from the partition\n'
# An entry on an image slot stops it too. The options follow the partition, and no partition overlaps.
printf '&crux_framework_storage { partition = <&emmc_slot0>; };\n' >"$entry_dir.overlay"
if (cd "$workspace" && west build --cmake-only -p always -b native_sim/native/64 -d "$entry_dir" \
        "$repo/tests/native/framework_reliance_volume" -- -DCRUX_RELIANCE_VOLUME_SCENARIO=blank \
        -DEXTRA_DTC_OVERLAY_FILE="$entry_dir.overlay") >"$entry_log" 2>&1; then
    printf 'A volume on an image slot configured\n' >&2
    exit 1
fi
folded="$(tr -s '[:space:]' ' ' <"$entry_log")"
[[ "$folded" == *'is not for a file system'* ]] || {
    printf 'The entry check did not refuse the image slot; see %s\n' "$entry_log" >&2
    exit 1
}
printf 'Reliance Edge entry: refused on an image slot\n'
