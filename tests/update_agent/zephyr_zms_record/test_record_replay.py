#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of the power-cut replay harness of the ZMS record provider. They need no build: a toy
store made with the trailer record's Recorder stands in for ZMS, and a Python reader stands in for
the program's check mode."""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', '..', 'native', 'emmc_trailer'))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'native', 'emmc_powercut'))

from replay_model import SECTOR, parse_trace  # noqa: E402
from run_record_replay import (RECOVERY_BUILD, REPORTED_MODELS, REQUIRED_MODELS,  # noqa: E402
                               Reading, allowed, classify, count_erases, evaluate, op_kind,
                               parse_check, parse_recorded, problems_of, program_args,
                               recovery, replay_start, state_after)
from write_path import Recorder, encode_trace  # noqa: E402

TOY_BYTES = 32 * SECTOR
ERASED_UNIT = 24 * SECTOR  # a 4 KiB unit that the toy erases and never reads
OPS = 9


def toy_encode(op):
    """A sector that holds the state after operation `op`: a tag, the operation number, the
    requested flag, then a check byte."""
    state = state_after(op)
    body = bytes([0xA5 if state is None else 0x5A, op, int(state is not None and state[1])])
    return body + bytes([sum(body) & 0xFF]) + b'\xff' * (SECTOR - 4)


def toy_decode(data):
    """(operation, state), or None when the sector does not check."""
    body = data[:3]
    if sum(body) & 0xFF != data[3] or body[0] not in (0x5A, 0xA5):
        return None
    return body[1], (None if body[0] == 0xA5 else (body[1], bool(body[2])))


def unit_offset(op, copies):
    return (op % copies) * 8 * SECTOR


def toy_trace(copies):
    """A toy store: each operation writes its state to one of `copies` sectors in turn, each in a
    4 KiB unit of its own, one flushed call per operation and a mark after it. Mark 1 follows the
    preparation; two erases of an unused unit stand for the erases of a real store."""
    baseline = bytes(TOY_BYTES)
    rec = Recorder(baseline, 'flush', SECTOR, 4096)
    rec.write(unit_offset(0, copies), toy_encode(0))
    rec.mark('prepared')
    for op in range(1, OPS + 1):
        rec.write(unit_offset(op, copies), toy_encode(op))
        rec.mark(f'op {op}')
        if op in (2, 3):
            rec.erase(ERASED_UNIT, 4096)
    return baseline, parse_trace(encode_trace(rec.events))


def toy_reader(copies, damaged='lost'):
    """The state of the newest copy that checks. With no copy that checks, the load fails, or with
    damaged='absent' it reports no record, as a store that loses data silently would."""
    def read(medium):
        found = [toy_decode(medium[unit_offset(op, copies):][:SECTOR]) for op in range(copies)]
        found = [entry for entry in found if entry is not None]
        if not found:
            if damaged == 'absent':
                return Reading(1, 0, 0, 0, 1, 1, 1, RECOVERY_BUILD)
            return Reading(0, 0, 0, 0, 1, 1, 1, RECOVERY_BUILD)
        _, state = max(found)
        build, requested = state if state is not None else (0, False)
        return Reading(1, int(state is not None), build, int(requested), 1, 1, 1, RECOVERY_BUILD)
    return read


class ScheduleTest(unittest.TestCase):
    def test_operations_cycle_through_store_requested_store_and_clear(self):
        self.assertEqual([op_kind(op) for op in range(1, 7)],
                         ['store', 'request', 'clear', 'store', 'request', 'clear'])

    def test_a_store_records_its_operation_number_as_build_and_a_clear_leaves_none(self):
        self.assertIsNone(state_after(0))
        self.assertEqual(state_after(1), (1, False))
        self.assertEqual(state_after(2), (2, True))
        self.assertIsNone(state_after(3))

    def test_old_or_new_state_is_allowed_while_an_operation_is_in_flight(self):
        self.assertEqual(allowed(1, OPS), {(1, False), (2, True)})
        self.assertEqual(allowed(2, OPS), {(2, True), None})
        self.assertEqual(allowed(OPS, OPS), {None})

    def test_the_program_kinds_name_each_operation(self):
        self.assertEqual([op_kind(op, 'srcd') for op in range(1, 5)],
                         ['store', 'request', 'clear', 'damage'])
        self.assertEqual([op_kind(op, 'src' * 6) for op in range(1, 7)],
                         [op_kind(op) for op in range(1, 7)])

    def test_damage_keeps_the_record_stored_before_it(self):
        kinds = 'srds'
        self.assertEqual(state_after(3, kinds), (2, True))
        self.assertEqual(state_after(4, kinds), (4, False))
        self.assertEqual(allowed(2, 4, kinds), {(2, True)})
        self.assertEqual(allowed(3, 4, kinds), {(2, True), (4, False)})


class DamageClassifyTest(unittest.TestCase):
    KINDS = 'srsrds'

    def reading(self, load=1, present=1, build=1, requested=0):
        return Reading(load, present, build, requested, 1, 1, 1, RECOVERY_BUILD)

    def test_during_the_store_after_damage_the_last_store_or_a_failed_load_is_ok(self):
        self.assertEqual(classify(self.reading(build=4, requested=1), 5, 6, self.KINDS), 'ok')
        self.assertEqual(classify(self.reading(build=6), 5, 6, self.KINDS), 'ok')
        self.assertEqual(classify(self.reading(load=0, present=0), 5, 6, self.KINDS), 'lost')

    def test_during_the_store_after_damage_an_older_store_is_stale_and_none_is_absent(self):
        self.assertEqual(classify(self.reading(build=3), 5, 6, self.KINDS), 'stale')
        self.assertEqual(classify(self.reading(present=0), 5, 6, self.KINDS), 'absent')


class ClassifyTest(unittest.TestCase):
    def reading(self, load=1, present=1, build=1, requested=0):
        return Reading(load, present, build, requested, 1, 1, 1, RECOVERY_BUILD)

    def test_the_acknowledged_or_the_new_state_is_ok(self):
        self.assertEqual(classify(self.reading(build=1), 1, OPS), 'ok')
        self.assertEqual(classify(self.reading(build=2, requested=1), 1, OPS), 'ok')
        self.assertEqual(classify(self.reading(present=0), 2, OPS), 'ok')

    def test_a_failed_load_is_lost(self):
        self.assertEqual(classify(self.reading(load=0, present=0), 1, OPS), 'lost')

    def test_no_record_where_one_must_be_is_absent(self):
        self.assertEqual(classify(self.reading(present=0), 1, OPS), 'absent')

    def test_an_older_stored_state_is_stale_even_after_a_clear(self):
        self.assertEqual(classify(self.reading(build=1), 2, OPS), 'stale')
        self.assertEqual(classify(self.reading(build=2, requested=1), 3, OPS), 'stale')

    def test_a_state_that_was_never_stored_at_that_point_is_wrong(self):
        self.assertEqual(classify(self.reading(build=4), 2, OPS), 'wrong')
        self.assertEqual(classify(self.reading(build=1, requested=1), 1, OPS), 'wrong')
        self.assertEqual(classify(self.reading(build=3), 4, OPS), 'wrong')

    def test_a_program_error_is_an_error(self):
        self.assertEqual(classify(None, 1, OPS), 'error')
        self.assertEqual(recovery(None), 'error')

    def test_recovery_needs_the_store_and_the_reload_of_the_recovery_record(self):
        self.assertEqual(recovery(self.reading()), 'ok')
        for fields in ((0, 1, 1, RECOVERY_BUILD), (1, 0, 0, 0), (1, 1, 0, 0), (1, 1, 1, 7)):
            stuck = Reading(1, 1, 1, 0, *fields)
            self.assertEqual(recovery(stuck), 'stuck', fields)


class ProgramOutputTest(unittest.TestCase):
    def test_a_check_line_is_read_among_other_output(self):
        out = ('*** Booting Zephyr ***\nRunning TESTSUITE record_replay\n'
               'RECORD_REPLAY check load=1 present=1 build=4 requested=0 store=1 reload=1 '
               f'represent=1 rebuild={RECOVERY_BUILD}\nPROJECT EXECUTION SUCCESSFUL\n')
        self.assertEqual(parse_check(out), Reading(1, 1, 4, 0, 1, 1, 1, RECOVERY_BUILD))

    def test_output_without_exactly_one_check_line_is_refused(self):
        line = ('RECORD_REPLAY check load=0 present=0 build=0 requested=0 store=0 reload=0 '
                'represent=0 rebuild=0\n')
        for out in ('', 'PROJECT EXECUTION SUCCESSFUL\n', 'RECORD_REPLAY check load=1\n',
                    line * 2):
            with self.assertRaises(ValueError):
                parse_check(out)

    def test_the_recorded_line_gives_the_operations_and_their_kinds(self):
        self.assertEqual(parse_recorded('x\nRECORD_REPLAY recorded ops=4 kinds=srcd\n'),
                         (4, 'srcd'))
        for out in ('PROJECT EXECUTION SUCCESSFUL\n', 'RECORD_REPLAY recorded ops=18\n',
                    'RECORD_REPLAY recorded ops=3 kinds=srcd\n',
                    'RECORD_REPLAY recorded ops=2 kinds=sx\n'):
            with self.assertRaises(ValueError):
                parse_recorded(out)

    def test_replay_runs_select_only_the_replay_suite(self):
        self.assertEqual(program_args('/x/zephyr.exe', 'record', '/t/m.img', '/t/m.trace'),
                         ['/x/zephyr.exe', '--emmc-image=/t/m.img', '--emmc-trace=/t/m.trace',
                          '--record-replay=record', '-test=record_replay::*'])
        self.assertEqual(program_args('/x/zephyr.exe', 'check', '/t/c.img'),
                         ['/x/zephyr.exe', '--emmc-image=/t/c.img', '--record-replay=check',
                          '-test=record_replay::*'])


class TraceTest(unittest.TestCase):
    def test_the_replay_starts_after_the_preparation_mark(self):
        _, events = toy_trace(2)
        start = replay_start(events, OPS)
        self.assertEqual(events[start - 1].kind, 'mark')
        self.assertEqual(events[start - 1].mark, 1)

    def test_missing_or_out_of_order_marks_are_refused(self):
        _, events = toy_trace(2)
        with self.assertRaises(ValueError):
            replay_start(events, OPS + 1)
        swapped = list(events)
        marks = [i for i, e in enumerate(swapped) if e.kind == 'mark']
        swapped[marks[0]], swapped[marks[1]] = swapped[marks[1]], swapped[marks[0]]
        with self.assertRaises(ValueError):
            replay_start(swapped, OPS)

    def test_erases_are_whole_aligned_units_of_the_erased_value(self):
        _, events = toy_trace(2)
        self.assertEqual(count_erases(events, 0), 2)
        self.assertEqual(count_erases(events, len(events)), 0)


class ReplayTest(unittest.TestCase):
    def test_two_copies_hold_every_required_model_and_torn_native_is_reported(self):
        baseline, events = toy_trace(2)
        report = evaluate(baseline, events, OPS, range(2), toy_reader(2))
        self.assertEqual(problems_of(report, count_erases(events, 0), min_cases=0), [])
        for device in report['devices'].values():
            self.assertLessEqual(set(device), set(REQUIRED_MODELS + REPORTED_MODELS))
            for model in set(device) & set(REQUIRED_MODELS):
                self.assertLessEqual(set(device[model]['record']), {'ok', 'lost'}, model)
                self.assertEqual(set(device[model]['recovery']), {'ok'}, model)
        self.assertLess(report['distinct_media'], report['cases'])

    def test_one_copy_that_fails_its_load_on_damage_is_lost_not_a_problem(self):
        baseline, events = toy_trace(1)
        report = evaluate(baseline, events, OPS, range(2), toy_reader(1))
        self.assertEqual(problems_of(report, count_erases(events, 0), min_cases=0), [])
        lost = report['devices']['fifo-barrier']['torn-sector']['record'].get('lost', 0)
        self.assertGreater(lost, 0)

    def test_one_copy_that_reports_no_record_on_damage_fails_the_torn_sector_models(self):
        baseline, events = toy_trace(1)
        report = evaluate(baseline, events, OPS, range(2), toy_reader(1, damaged='absent'))
        problems = problems_of(report, count_erases(events, 0), min_cases=0)
        self.assertTrue(any('torn-sector' in p and 'absent' in p for p in problems), problems)
        self.assertFalse(any('torn-native' in p for p in problems), problems)

    def test_a_store_that_cannot_recover_is_a_problem(self):
        baseline, events = toy_trace(1)
        reader = toy_reader(1)

        def stuck(medium):
            reading = reader(medium)
            return reading._replace(store=0) if reading.load == 0 else reading

        report = evaluate(baseline, events, OPS, range(2), stuck)
        problems = problems_of(report, 2, min_cases=0)
        self.assertTrue(any('torn-sector' in p and 'recovery' in p and 'stuck' in p
                            for p in problems), problems)

    def test_too_few_cases_or_erases_is_a_problem(self):
        baseline, events = toy_trace(2)
        report = evaluate(baseline, events, OPS, range(2), toy_reader(2))
        self.assertTrue(problems_of(report, 2, min_cases=report['cases'] + 1))
        self.assertTrue(problems_of(report, 1, min_cases=0))

    def test_a_medium_without_a_cut_must_read_the_last_state(self):
        baseline, events = toy_trace(2)
        broken = Reading(0, 0, 0, 0, 1, 1, 1, RECOVERY_BUILD)
        report = evaluate(baseline, events, OPS, range(2), lambda medium: broken)
        problems = problems_of(report, 2, min_cases=0)
        self.assertTrue(any('without a cut' in p for p in problems), problems)


if __name__ == '__main__':
    unittest.main()
