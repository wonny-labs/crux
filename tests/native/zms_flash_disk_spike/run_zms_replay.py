#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Replay power cuts over ZMS stores made through the flash-disk driver on native_sim.

Spike only. The spike program built from this directory records a fixed workload of ZMS stores
(an attempt record of 20 bytes and a counter of 12 bytes, each with its own CRC-32, stored in
turn) on the eMMC simulator, with a trace mark after each store returns. This script reads the
simulator's trace (parse_trace of tests/native/emmc_powercut), rebuilds the medium at every cut
under the device and tear models of the trailer record (DEVICES and rebuild of
tests/native/emmc_trailer/write_path.py), mounts ZMS again on each medium with the same program
and checks what it reads:
- ok: the acknowledged value, or the new value of the store in flight;
- lost: the mount fails or the value is unreadable, which the update agent reports as a lost
  record and a counter consumer must treat as fail closed;
- stale: a value older than the acknowledged one (for the counter, a rollback);
- wrong: a value that was not stored at that point;
- error: the program failed.
Every model that damages no more than the 512-byte sector being written must give ok only.
"torn-native", which makes a whole 4 KiB native unit indeterminate, is reported, not required.

Two driver variants run in turn, each with its own record run:
- explicit-erase: ZMS on the flash-disk driver as built, which emulates erase by writing 0xFF;
- no-explicit-erase: ZMS on a test-only device in the spike program that forwards to the same
  driver but reports no explicit erase, so ZMS uses its cycle counter instead of erasing.

Every result is an observation of the simulator and of these models. None of it is evidence
about an eMMC device, and none of it is a ZMS implementation in Crux.
"""
import argparse
from collections import Counter, namedtuple
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'emmc_trailer'))
sys.path.insert(0, os.path.join(HERE, '..', 'emmc_powercut'))

from replay_model import SECTOR, parse_trace  # noqa: E402
from write_path import DEVICES, NATIVE_SECTORS, rebuild, window_start  # noqa: E402

RECORD_SIZE = 20
COUNTER_SIZE = 12  # above 8 bytes, so ZMS stores it outside the entry with the data CRC
REQUIRED_MODELS = ('lost', 'fifo', 'reordered', 'torn-sector', 'torn-sector-wide')
REPORTED_MODELS = ('torn-native',)
TORN = ('torn-sector', 'torn-sector-wide', 'torn-native')
MIN_CASES = 1000  # a replay with a handful of cases would pass for want of a cut
MIN_ERASES = 2  # the workload must turn ZMS sectors, so that garbage collection is cut too
MIN_TURNS = 8  # without erases, the written native unit must change this often
SELF_TESTS = 28
EXAMPLES = 4  # cases kept per device and model that are not ok

Reading = namedtuple('Reading', 'mount record_rc record counter_rc counter')
Cut = namedtuple('Cut', 'position acked device model seed')

_CHECK = re.compile(r'^ZMS_REPLAY check mount=(-?\d+) record=(-?\d+):([0-9a-f]*) '
                    r'counter=(-?\d+):([0-9a-f]*)$', re.M)
_RECORDED = re.compile(r'^ZMS_REPLAY recorded stores=(\d+)$', re.M)


def _crc(body):
    return body + struct.pack('<I', zlib.crc32(body))


def encode_record(seq):
    """The record as the program writes it: sequence, 12 fill bytes, CRC-32 of the 16 bytes."""
    return _crc(struct.pack('<I', seq) + bytes([seq & 0xFF]) * 12)


def encode_counter(value):
    """The counter as the program writes it: value, its inverse, CRC-32 of the 8 bytes."""
    return _crc(struct.pack('<II', value, ~value & 0xFFFFFFFF))


def decode_record(data):
    if len(data) != RECORD_SIZE or encode_record(struct.unpack_from('<I', data)[0]) != data:
        return None
    return struct.unpack_from('<I', data)[0]


def decode_counter(data):
    if len(data) != COUNTER_SIZE or encode_counter(struct.unpack_from('<I', data)[0]) != data:
        return None
    return struct.unpack_from('<I', data)[0]


def expectation(acked, stores):
    """(acknowledged, in flight or None) for the record and the counter after `acked` marks.
    Mark 2i-1 follows record store i and mark 2i counter store i."""
    if acked < 2:
        raise ValueError('both values exist only after the second mark')
    record, counter = (acked + 1) // 2, acked // 2
    if acked >= 2 * stores:
        return (record, None), (counter, None)
    if acked % 2 == 0:
        return (record, record + 1), (counter, None)
    return (record, None), (counter, counter + 1)


def classify(value, acked, new):
    if value is None:
        return 'lost'
    if value == acked or (new is not None and value == new):
        return 'ok'
    return 'stale' if value < acked else 'wrong'


def outcomes(reading, expect):
    """The outcomes of the record and the counter for one mount."""
    if reading is None:
        return 'error', 'error'
    if reading.mount != 0:
        return 'lost', 'lost'
    record = decode_record(reading.record) if reading.record_rc == RECORD_SIZE else None
    counter = decode_counter(reading.counter) if reading.counter_rc == COUNTER_SIZE else None
    return classify(record, *expect[0]), classify(counter, *expect[1])


def parse_check(out):
    found = _CHECK.findall(out)
    if len(found) != 1:
        raise ValueError(f'expected one check line, found {len(found)}')
    mount, record_rc, record, counter_rc, counter = found[0]
    return Reading(int(mount), int(record_rc), bytes.fromhex(record), int(counter_rc),
                   bytes.fromhex(counter))


def parse_recorded(out):
    found = _RECORDED.findall(out)
    if len(found) != 1:
        raise ValueError('the program did not report the recorded stores')
    return int(found[0])


def replay_start(events, stores):
    """The first cut position: just after the second mark, once both values exist."""
    marks = [index for index, event in enumerate(events) if event.kind == 'mark']
    ids = [events[index].mark for index in marks]
    if ids != list(range(1, 2 * stores + 1)):
        raise ValueError(f'expected marks 1 to {2 * stores} in order, found {ids}')
    return marks[1] + 1


def count_erases(events, start):
    """Whole native units written with the erased value after `start`: the driver's erase."""
    erased = b'\xff' * SECTOR
    count = 0
    index = start
    while index < len(events):
        run = events[index:index + NATIVE_SECTORS]
        if (len(run) == NATIVE_SECTORS and run[0].kind == 'write' and
                run[0].sector % NATIVE_SECTORS == 0 and
                all(e.kind == 'write' and e.data == erased and e.sector == run[0].sector + n
                    for n, e in enumerate(run))):
            count += 1
            index += NATIVE_SECTORS
        else:
            index += 1
    return count


def count_turns(events, start):
    """Changes of the native unit written, from one write to the next, after `start`."""
    units = [event.sector // NATIVE_SECTORS for event in events[start:] if event.kind == 'write']
    return sum(1 for previous, unit in zip(units, units[1:]) if unit != previous)


def cuts(events, start, seeds):
    """Every cut position from `start` under each model of each device; random models once per
    seed, and "fifo" once per drain position of the window since the last flush."""
    mark_at = [index for index, event in enumerate(events) if event.kind == 'mark']
    for position in range(start, len(events) + 1):
        acked = sum(1 for index in mark_at if index < position)
        for device in DEVICES:
            for model in ('lost', device.order) + TORN:
                if model == 'fifo':
                    draws = range(window_start(events, position), position + 1)
                elif model == 'lost':
                    draws = (0,)
                else:
                    draws = seeds
                for seed in draws:
                    yield Cut(position, acked, device, model, seed)


def describe(events, position):
    """The event at a cut: the write that a torn model tears, or what else comes next."""
    if position >= len(events):
        return {'kind': 'end'}
    event = events[position]
    if event.kind != 'write':
        return {'kind': event.kind}
    return {'kind': 'write', 'sector': event.sector, 'erased': event.data == b'\xff' * SECTOR}


def evaluate(baseline, events, stores, seeds, check, executor=None, in_flight=64):
    """Mount every distinct cut medium once with `check`, which returns a Reading or None, and
    count the outcomes per device and model. With an executor the mounts run in parallel."""
    start = replay_start(events, stores)
    readings = {}
    pending = {}
    cases = []
    for cut in cuts(events, start, seeds):
        medium = rebuild(baseline, events, cut.position, cut.model, cut.seed,
                         order=cut.device.order)
        key = hashlib.sha256(medium).digest()
        cases.append((cut, key))
        if key in readings or key in pending:
            continue
        if executor is None:
            readings[key] = check(medium)
            continue
        pending[key] = executor.submit(check, medium)
        if len(pending) >= in_flight:
            done, _ = concurrent.futures.wait(pending.values(),
                                              return_when=concurrent.futures.FIRST_COMPLETED)
            for done_key in [k for k, f in pending.items() if f in done]:
                readings[done_key] = pending.pop(done_key).result()
    for key, future in pending.items():
        readings[key] = future.result()

    devices = {}
    examples = []
    kept = Counter()
    for cut, key in cases:
        expect = expectation(cut.acked, stores)
        reading = readings[key]
        record, counter = outcomes(reading, expect)
        entry = devices.setdefault(cut.device.name, {}).setdefault(
            cut.model, {'cases': 0, 'record': Counter(), 'counter': Counter()})
        entry['cases'] += 1
        entry['record'][record] += 1
        entry['counter'][counter] += 1
        if (record, counter) != ('ok', 'ok') and kept[cut.device.name, cut.model] < EXAMPLES:
            kept[cut.device.name, cut.model] += 1
            examples.append({'device': cut.device.name, 'model': cut.model,
                             'position': cut.position, 'seed': cut.seed, 'acked': cut.acked,
                             'record': record, 'counter': counter,
                             'mount': reading.mount if reading else None,
                             'record_rc': reading.record_rc if reading else None,
                             'counter_rc': reading.counter_rc if reading else None,
                             'event': describe(events, cut.position)})
    uncut = hashlib.sha256(rebuild(baseline, events, len(events), 'lost', 0)).digest()
    final = outcomes(readings[uncut], expectation(2 * stores, stores))
    for device in devices.values():
        for entry in device.values():
            entry['record'] = dict(entry['record'])
            entry['counter'] = dict(entry['counter'])
    return {'cases': len(cases), 'distinct_media': len(readings), 'events': len(events),
            'start': start, 'stores': stores, 'final': list(final), 'devices': devices,
            'examples': examples}


def _not_ok(counts):
    return {outcome: n for outcome, n in sorted(counts.items()) if outcome != 'ok' and n}


def problems_of(report, erases, min_cases=MIN_CASES, turns=None):
    """Problems of one variant. Without `turns`, the workload must erase at least MIN_ERASES
    units; with `turns`, for a device without erase, the written unit must change MIN_TURNS
    times."""
    problems = []
    if tuple(report['final']) != ('ok', 'ok'):
        problems.append(f'the medium without a cut does not read the last values: '
                        f'{report["final"]}')
    if report['cases'] < min_cases:
        problems.append(f'only {report["cases"]} cases')
    if turns is None and erases < MIN_ERASES:
        problems.append(f'only {erases} sector erases after the start: the workload did not '
                        'turn the ZMS sectors')
    if turns is not None and turns < MIN_TURNS:
        problems.append(f'only {turns} unit turns after the start: the workload did not turn '
                        'the ZMS sectors')
    for device, models in sorted(report['devices'].items()):
        for model, entry in sorted(models.items()):
            if model not in REQUIRED_MODELS:
                continue
            for kind in ('record', 'counter'):
                bad = _not_ok(entry[kind])
                if bad:
                    problems.append(f'{device}/{model} {kind}: {bad}')
    return problems


def lossy_models(report):
    """The models under which any record or counter was not ok, per device."""
    return {device: sorted(model for model, entry in models.items()
                           if _not_ok(entry['record']) or _not_ok(entry['counter']))
            for device, models in sorted(report['devices'].items())}


def program_args(exe, mode, image, trace=None, flash=None):
    """The spike program in a replay mode. -test selects the zms_replay suite only: ztest counts
    a suite left out by the filter as run, so its check that every suite ran still holds.
    flash='noerase' mounts ZMS on the device that reports no explicit erase."""
    return ([exe, f'--emmc-image={image}'] + ([f'--emmc-trace={trace}'] if trace else []) +
            [f'--zms-replay={mode}'] + ([f'--zms-flash={flash}'] if flash else []) +
            ['-test=zms_replay::*'])


def run_record(exe, workdir, flash=None):
    image = os.path.join(workdir, 'record.img')
    trace = os.path.join(workdir, 'record.trace')
    result = subprocess.run(program_args(exe, 'record', image, trace, flash), capture_output=True,
                            text=True, timeout=300)
    if result.returncode != 0:
        raise RuntimeError(f'the record run exited {result.returncode}: '
                           f'{result.stdout[-2000:]}{result.stderr[-1000:]}')
    stores = parse_recorded(result.stdout)
    with open(trace, 'rb') as handle:
        events = parse_trace(handle.read())
    # The simulator creates the medium file from its zero-filled memory, so the baseline of the
    # trace is zeros of the file's size.
    return bytes(os.path.getsize(image)), events, stores


def checker(exe, workdir, flash=None):
    def check(medium):
        handle, path = tempfile.mkstemp(dir=workdir, suffix='.img')
        try:
            with os.fdopen(handle, 'wb') as out:
                out.write(medium)
            result = subprocess.run(program_args(exe, 'check', path, flash=flash),
                                    capture_output=True,
                                    text=True, timeout=120)
            if result.returncode != 0:
                return None
            return parse_check(result.stdout)
        except (ValueError, subprocess.TimeoutExpired):
            return None
        finally:
            os.remove(path)
    return check


def self_test():
    """The harness tests, run before the replay so that the one runner line covers both."""
    suite = unittest.defaultTestLoader.loadTestsFromName('test_zms_replay')
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if not result.wasSuccessful() or result.testsRun != SELF_TESTS:
        return [f'harness self-test: {result.testsRun} run (expected {SELF_TESTS}), '
                f'{len(result.failures)} failed, {len(result.errors)} errors']
    return []


VARIANTS = (('explicit-erase', None), ('no-explicit-erase', 'noerase'))


def replay_variant(args, flash):
    """Record and replay one driver variant."""
    workdir = tempfile.mkdtemp(prefix='zms-replay-')
    try:
        baseline, events, stores = run_record(args.exe, workdir, flash)
        start = replay_start(events, stores)
        erases = count_erases(events, start)
        turns = count_turns(events, start)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as executor:
            report = evaluate(baseline, events, stores, range(args.seeds),
                              checker(args.exe, workdir, flash), executor)
    finally:
        shutil.rmtree(workdir, ignore_errors=True)
    report.update({'erases': erases, 'turns': turns,
                   'problems': problems_of(report, erases, turns=turns if flash else None),
                   'lossy_models': lossy_models(report),
                   'required_models': list(REQUIRED_MODELS),
                   'reported_models': list(REPORTED_MODELS)})
    return report


def print_variant(variant, report):
    print(f"variant={variant} stores={report['stores']} events={report['events']} "
          f"start={report['start']} erases={report['erases']} turns={report['turns']} "
          f"cases={report['cases']} distinct media={report['distinct_media']}")
    for device, models in sorted(report['devices'].items()):
        for model, entry in sorted(models.items()):
            print(f"{variant} {device:13} {model:17} cases={entry['cases']:6} "
                  f"record={dict(sorted(entry['record'].items()))} "
                  f"counter={dict(sorted(entry['counter'].items()))}")
    print(f"{variant} models that lose or change data: {report['lossy_models']}")
    for example in report['examples']:
        print(f"{variant} example: {json.dumps(example, sort_keys=True)}")
    print(f"{variant}: " + ('required outcomes hold' if not report['problems'] else
                            'PROBLEMS: ' + '; '.join(report['problems'])))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--exe', required=True, help='the spike program, zephyr.exe')
    parser.add_argument('--seeds', type=int, default=2)
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    parser.add_argument('--out', help='JSON file to write')
    parser.add_argument('--skip-self-test', action='store_true')
    args = parser.parse_args(argv)

    sys.path.insert(0, HERE)
    problems = [] if args.skip_self_test else self_test()
    reports = {}
    for variant, flash in VARIANTS:
        report = replay_variant(args, flash)
        problems += [f'{variant}: {problem}' for problem in report['problems']]
        reports[variant] = report
        print_variant(variant, report)
    if args.out:
        with open(args.out, 'w', encoding='utf-8') as handle:
            json.dump({'variants': reports, 'problems': problems}, handle, indent=1,
                      sort_keys=True)
            handle.write('\n')
    print('all required outcomes hold' if not problems else 'PROBLEMS: ' + '; '.join(problems))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
