#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Replay power cuts over the update agent's ZMS record provider on the eMMC model.

The program built from this directory runs two fixed workloads (WORKLOADS) through the record port
on the eMMC simulator: it prepares the partition (trace mark 1), then runs its operations with mark
op+1 after operation op returns, and names the kind of each (KINDS). "record" follows the order of
an attempt (store, store with requested set, clear); "record-clear" turns the ZMS sectors with
stores, damages the partition so that ZMS cannot mount it, and stores again, so that the clear
that the store needs is cut too. Damage keeps the record that the operations before it stored. A
store records its operation number as the version's build number. This script reads the simulator's
trace (parse_trace of tests/native/emmc_powercut), rebuilds the medium at every cut under the
device and tear models of the trailer record (DEVICES and rebuild of
tests/native/emmc_trailer/write_path.py), starts the program again on each medium in check mode and
classifies what the provider loads:
- ok: the acknowledged state, or the new state of the operation in flight;
- lost: load() fails, so the agent starts with record_lost (fail closed);
- absent: load() reports no record where one must be, a silent loss;
- stale: a state older than the acknowledged one, including a record returned after its clear;
- wrong: a state that was never stored at that point;
- error: the program failed.
Then the program stores a recovery record and loads it again after a simulated reset: "recovery"
is ok when both succeed, and stuck otherwise.

Every model that damages no more than the 512-byte sector being written must give ok or lost, and
a recovery that is ok. "torn-native", which makes a whole 4 KiB native unit indeterminate, is
reported, not required. Every result is an observation of the simulator and of these models, not
evidence about an eMMC device.
"""
import argparse
from collections import Counter, namedtuple
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'native', 'emmc_trailer'))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'native', 'emmc_powercut'))

from replay_model import SECTOR, parse_trace  # noqa: E402
from write_path import DEVICES, NATIVE_SECTORS, rebuild, window_start  # noqa: E402

RECOVERY_BUILD = 0xABCD  # the build of the record that check mode stores after its load
REQUIRED_MODELS = ('lost', 'fifo', 'reordered', 'torn-sector', 'torn-sector-wide')
REPORTED_MODELS = ('torn-native',)
TORN = ('torn-sector', 'torn-sector-wide', 'torn-native')
REQUIRED_RECORD = ('ok', 'lost')
MIN_CASES = 1000  # a replay with a handful of cases would pass for want of a cut
MIN_ERASES = 2  # the workload must turn ZMS sectors, so that garbage collection is cut too
SELF_TESTS = 27
EXAMPLES = 4  # cases kept per device and model that are not ok

Reading = namedtuple('Reading', 'load present build requested store reload represent rebuild')
Cut = namedtuple('Cut', 'position acked device model seed')

_CHECK = re.compile(r'^RECORD_REPLAY check load=(\d) present=(\d) build=(\d+) requested=(\d) '
                    r'store=(\d) reload=(\d) represent=(\d) rebuild=(\d+)$', re.M)
_RECORDED = re.compile(r'^RECORD_REPLAY recorded ops=(\d+) kinds=([srcd]+)$', re.M)
KINDS = {'s': 'store', 'r': 'request', 'c': 'clear', 'd': 'damage'}
WORKLOADS = ('record', 'record-clear')  # the program's record modes


def op_kind(op, kinds=None):
    """Operation op (from 1) of the workload. `kinds` is the program's string, one letter per
    operation; without it, the order of an attempt: store, store with requested set, clear."""
    if kinds is None:
        return ('clear', 'store', 'request')[op % 3]
    return KINDS[kinds[op - 1]]


def state_after(op, kinds=None):
    """The record after operation op: (build, requested), or None when there is none. Damage
    leaves the record that the operations before it stored."""
    state = None
    for n in range(1, op + 1):
        kind = op_kind(n, kinds)
        if kind == 'clear':
            state = None
        elif kind != 'damage':
            state = (n, kind == 'request')
    return state


def allowed(acked, ops, kinds=None):
    """The states a load may return after `acked` acknowledged operations of `ops`."""
    states = {state_after(acked, kinds)}
    if acked < ops:
        states.add(state_after(acked + 1, kinds))
    return states


def classify(reading, acked, ops, kinds=None):
    if reading is None:
        return 'error'
    if not reading.load:
        return 'lost'
    state = (reading.build, bool(reading.requested)) if reading.present else None
    if state in allowed(acked, ops, kinds):
        return 'ok'
    if state is None:
        return 'absent'
    if 1 <= reading.build <= acked and state_after(reading.build, kinds) == state:
        return 'stale'
    return 'wrong'


def recovery(reading):
    if reading is None:
        return 'error'
    if (reading.store and reading.reload and reading.represent and
            reading.rebuild == RECOVERY_BUILD):
        return 'ok'
    return 'stuck'


def parse_check(out):
    found = _CHECK.findall(out)
    if len(found) != 1:
        raise ValueError(f'expected one check line, found {len(found)}')
    return Reading(*(int(field) for field in found[0]))


def parse_recorded(out):
    """(operations, kinds) from the record run's last line."""
    found = _RECORDED.findall(out)
    if len(found) != 1 or len(found[0][1]) != int(found[0][0]):
        raise ValueError('the program did not report the recorded operations')
    return int(found[0][0]), found[0][1]


def replay_start(events, ops):
    """The first cut position: just after mark 1, once the partition is prepared."""
    ids = [event.mark for event in events if event.kind == 'mark']
    if ids != list(range(1, ops + 2)):
        raise ValueError(f'expected marks 1 to {ops + 1} in order, found {ids}')
    return next(index for index, event in enumerate(events) if event.kind == 'mark') + 1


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


def cuts(events, start, seeds):
    """Every cut position from `start` under each model of each device; random models once per
    seed, and "fifo" once per drain position of the window since the last flush. `acked` counts
    the operations acknowledged before the cut."""
    mark_at = [index for index, event in enumerate(events) if event.kind == 'mark']
    for position in range(start, len(events) + 1):
        acked = sum(1 for index in mark_at if index < position) - 1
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


def evaluate(baseline, events, ops, seeds, check, executor=None, in_flight=64, kinds=None):
    """Start `check` once on every distinct cut medium (it returns a Reading or None) and count
    the outcomes per device and model. With an executor the checks run in parallel."""
    start = replay_start(events, ops)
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
        reading = readings[key]
        record = classify(reading, cut.acked, ops, kinds)
        recovered = recovery(reading)
        entry = devices.setdefault(cut.device.name, {}).setdefault(
            cut.model, {'cases': 0, 'record': Counter(), 'recovery': Counter()})
        entry['cases'] += 1
        entry['record'][record] += 1
        entry['recovery'][recovered] += 1
        if (record, recovered) != ('ok', 'ok') and kept[cut.device.name, cut.model] < EXAMPLES:
            kept[cut.device.name, cut.model] += 1
            examples.append({'device': cut.device.name, 'model': cut.model,
                             'position': cut.position, 'seed': cut.seed, 'acked': cut.acked,
                             'record': record, 'recovery': recovered,
                             'reading': reading._asdict() if reading else None,
                             'event': describe(events, cut.position)})
    uncut = hashlib.sha256(rebuild(baseline, events, len(events), 'lost', 0)).digest()
    final = (classify(readings[uncut], ops, ops, kinds), recovery(readings[uncut]))
    for device in devices.values():
        for entry in device.values():
            entry['record'] = dict(entry['record'])
            entry['recovery'] = dict(entry['recovery'])
    return {'cases': len(cases), 'distinct_media': len(readings), 'events': len(events),
            'start': start, 'ops': ops, 'final': list(final), 'devices': devices,
            'examples': examples}


def problems_of(report, erases, min_cases=MIN_CASES):
    problems = []
    if tuple(report['final']) != ('ok', 'ok'):
        problems.append(f'the medium without a cut does not read the last state: '
                        f'{report["final"]}')
    if report['cases'] < min_cases:
        problems.append(f'only {report["cases"]} cases')
    if erases < MIN_ERASES:
        problems.append(f'only {erases} sector erases after the start: the workload did not '
                        'turn the ZMS sectors')
    for device, models in sorted(report['devices'].items()):
        for model, entry in sorted(models.items()):
            if model not in REQUIRED_MODELS:
                continue
            bad = {k: n for k, n in sorted(entry['record'].items()) if k not in REQUIRED_RECORD}
            if bad:
                problems.append(f'{device}/{model} record: {bad}')
            stuck = {k: n for k, n in sorted(entry['recovery'].items()) if k != 'ok'}
            if stuck:
                problems.append(f'{device}/{model} recovery: {stuck}')
    return problems


def program_args(exe, mode, image, trace=None):
    """The program in a replay mode. -test selects the record_replay suite only: ztest counts a
    suite left out by the filter as run, so its check that every suite ran still holds."""
    return ([exe, f'--emmc-image={image}'] + ([f'--emmc-trace={trace}'] if trace else []) +
            [f'--record-replay={mode}', '-test=record_replay::*'])


def run_record(exe, workdir, mode='record'):
    image = os.path.join(workdir, f'{mode}.img')
    trace = os.path.join(workdir, f'{mode}.trace')
    result = subprocess.run(program_args(exe, mode, image, trace), capture_output=True,
                            text=True, timeout=300)
    if result.returncode != 0:
        raise RuntimeError(f'the {mode} run exited {result.returncode}: '
                           f'{result.stdout[-2000:]}{result.stderr[-1000:]}')
    ops, kinds = parse_recorded(result.stdout)
    with open(trace, 'rb') as handle:
        events = parse_trace(handle.read())
    # The simulator creates the medium file from its zero-filled memory, so the baseline of the
    # trace is zeros of the file's size.
    return bytes(os.path.getsize(image)), events, ops, kinds


def checker(exe, workdir):
    def check(medium):
        handle, path = tempfile.mkstemp(dir=workdir, suffix='.img')
        try:
            with os.fdopen(handle, 'wb') as out:
                out.write(medium)
            result = subprocess.run(program_args(exe, 'check', path), capture_output=True,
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
    suite = unittest.defaultTestLoader.loadTestsFromName('test_record_replay')
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if not result.wasSuccessful() or result.testsRun != SELF_TESTS:
        return [f'harness self-test: {result.testsRun} run (expected {SELF_TESTS}), '
                f'{len(result.failures)} failed, {len(result.errors)} errors']
    return []


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--exe', required=True, help='the program, zephyr.exe')
    parser.add_argument('--seeds', type=int, default=2)
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    parser.add_argument('--out', help='JSON file to write')
    args = parser.parse_args(argv)

    sys.path.insert(0, HERE)
    problems = self_test()
    reports = {}
    workdir = tempfile.mkdtemp(prefix='zms-record-replay-')
    try:
        for mode in WORKLOADS:
            baseline, events, ops, kinds = run_record(args.exe, workdir, mode)
            start = replay_start(events, ops)
            erases = count_erases(events, start)
            with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as executor:
                report = evaluate(baseline, events, ops, range(args.seeds),
                                  checker(args.exe, workdir), executor, kinds=kinds)
            report['erases'] = erases
            report['kinds'] = kinds
            reports[mode] = report
            problems += [f'{mode}: {p}' for p in problems_of(report, erases)]
            print(f"{mode}: ops={ops} kinds={kinds} events={report['events']} start={start} "
                  f"erases={erases} cases={report['cases']} "
                  f"distinct media={report['distinct_media']}")
            for device, models in sorted(report['devices'].items()):
                for model, entry in sorted(models.items()):
                    print(f"{mode}: {device:13} {model:17} cases={entry['cases']:6} "
                          f"record={dict(sorted(entry['record'].items()))} "
                          f"recovery={dict(sorted(entry['recovery'].items()))}")
            for example in report['examples']:
                print(f'{mode}: example: {json.dumps(example, sort_keys=True)}')
    finally:
        shutil.rmtree(workdir, ignore_errors=True)
    if args.out:
        with open(args.out, 'w', encoding='utf-8') as handle:
            json.dump({'reports': reports, 'problems': problems}, handle, indent=1,
                      sort_keys=True)
            handle.write('\n')
    print('all required outcomes hold' if not problems else 'PROBLEMS: ' + '; '.join(problems))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
