#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of the ZMS power-cut replay harness. They need no build: a toy store made with the
trailer record's Recorder stands in for ZMS, and a Python reader stands in for the program."""
import os
import struct
import sys
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'emmc_trailer'))
sys.path.insert(0, os.path.join(HERE, '..', 'emmc_powercut'))

from replay_model import SECTOR, parse_trace  # noqa: E402
from run_zms_replay import (COUNTER_SIZE, MIN_TURNS, RECORD_SIZE, REPORTED_MODELS,  # noqa: E402
                            REQUIRED_MODELS, Reading, classify, count_erases, count_turns,
                            decode_counter,
                            decode_record, encode_counter, encode_record, evaluate, expectation,
                            outcomes, parse_check, parse_recorded, problems_of, program_args,
                            replay_start)
from write_path import Recorder, encode_trace  # noqa: E402

TOY_BYTES = 32 * SECTOR
ERASED_UNIT = 24 * SECTOR  # a 4 KiB unit the toy erases and never reads


def toy_trace(stores, copies):
    """A toy store: each value goes to one of `copies` sectors in turn, record copies from
    sector 0 and counter copies from sector 8, each in a 4 KiB unit of its own. One flushed
    call per store and a mark after it, as the program does. Two erases of an unused unit."""
    baseline = bytes(TOY_BYTES)
    rec = Recorder(baseline, 'flush', SECTOR, 4096)

    def put(first, number, data):
        rec.write((first + number % copies) * SECTOR, data + b'\xff' * (SECTOR - len(data)))

    for number in range(1, stores + 1):
        put(0, number, encode_record(number))
        rec.mark('record')
        put(8, number, encode_counter(number))
        rec.mark('counter')
        if number in (2, 3):
            rec.erase(ERASED_UNIT, 4096)
    return baseline, parse_trace(encode_trace(rec.events))


def toy_reader(medium):
    """The newest valid copy of each value, as a store's mount and read would return it."""
    def newest(first, size, decode):
        best = None
        for sector in range(first, first + 2):
            data = medium[sector * SECTOR:sector * SECTOR + size]
            if decode(data) is not None and (best is None or decode(data) > decode(best)):
                best = data
        return (size, best) if best is not None else (-2, b'')

    record_rc, record = newest(0, RECORD_SIZE, decode_record)
    counter_rc, counter = newest(8, COUNTER_SIZE, decode_counter)
    return Reading(0, record_rc, record, counter_rc, counter)


class EncodingTest(unittest.TestCase):
    def test_record_layout_is_sequence_fill_and_crc32_as_the_program_writes_it(self):
        data = encode_record(0x01020304)
        self.assertEqual(len(data), RECORD_SIZE)
        self.assertEqual(data[:4], struct.pack('<I', 0x01020304))
        self.assertEqual(data[4:16], bytes([0x04]) * 12)
        self.assertEqual(data[16:], struct.pack('<I', zlib.crc32(data[:16])))
        self.assertEqual(decode_record(data), 0x01020304)

    def test_counter_layout_is_value_inverse_and_crc32_outside_the_entry(self):
        data = encode_counter(7)
        self.assertEqual(len(data), COUNTER_SIZE)
        self.assertGreater(COUNTER_SIZE, 8, 'ZMS keeps 8 bytes or less inside the entry')
        self.assertEqual(data[:8], struct.pack('<II', 7, 0xFFFFFFF8))
        self.assertEqual(data[8:], struct.pack('<I', zlib.crc32(data[:8])))
        self.assertEqual(decode_counter(data), 7)

    def test_a_changed_byte_or_a_wrong_length_does_not_decode(self):
        for encode, decode in ((encode_record, decode_record), (encode_counter, decode_counter)):
            data = bytearray(encode(5))
            data[1] ^= 0x40
            self.assertIsNone(decode(bytes(data)))
            self.assertIsNone(decode(encode(5)[:-1]))
            self.assertIsNone(decode(b''))


class ExpectationTest(unittest.TestCase):
    def test_after_a_record_store_the_counter_store_is_in_flight(self):
        self.assertEqual(expectation(3, 12), ((2, None), (1, 2)))

    def test_after_a_counter_store_the_next_record_store_is_in_flight(self):
        self.assertEqual(expectation(4, 12), ((2, 3), (2, None)))

    def test_after_the_last_mark_nothing_is_in_flight(self):
        self.assertEqual(expectation(24, 12), ((12, None), (12, None)))

    def test_before_both_values_exist_there_is_no_expectation(self):
        with self.assertRaises(ValueError):
            expectation(1, 12)


class ClassifyTest(unittest.TestCase):
    def test_old_or_new_is_ok(self):
        self.assertEqual(classify(2, 2, 3), 'ok')
        self.assertEqual(classify(3, 2, 3), 'ok')
        self.assertEqual(classify(2, 2, None), 'ok')

    def test_nothing_readable_is_lost(self):
        self.assertEqual(classify(None, 2, 3), 'lost')

    def test_an_older_value_than_the_acknowledged_one_is_stale(self):
        self.assertEqual(classify(1, 2, 3), 'stale')

    def test_a_value_never_written_at_that_point_is_wrong(self):
        self.assertEqual(classify(4, 2, 3), 'wrong')
        self.assertEqual(classify(3, 2, None), 'wrong')

    def test_a_failed_mount_loses_both_and_a_program_error_is_an_error(self):
        expect = expectation(4, 12)
        self.assertEqual(outcomes(Reading(-5, 0, b'', 0, b''), expect), ('lost', 'lost'))
        self.assertEqual(outcomes(None, expect), ('error', 'error'))
        good = Reading(0, RECORD_SIZE, encode_record(3), COUNTER_SIZE, encode_counter(2))
        self.assertEqual(outcomes(good, expect), ('ok', 'ok'))
        rollback = Reading(0, RECORD_SIZE, encode_record(2), COUNTER_SIZE, encode_counter(1))
        self.assertEqual(outcomes(rollback, expect), ('ok', 'stale'))


class ProgramOutputTest(unittest.TestCase):
    def test_a_check_line_is_read_among_other_output(self):
        out = ('*** Booting Zephyr ***\nRunning TESTSUITE zms_replay\n'
               f'ZMS_REPLAY check mount=0 record=20:{encode_record(3).hex()} '
               f'counter=12:{encode_counter(2).hex()}\nPROJECT EXECUTION SUCCESSFUL\n')
        reading = parse_check(out)
        self.assertEqual(reading, Reading(0, 20, encode_record(3), 12, encode_counter(2)))

    def test_a_failed_mount_or_read_has_no_data(self):
        reading = parse_check('ZMS_REPLAY check mount=-22 record=0: counter=0:\n')
        self.assertEqual(reading.mount, -22)
        reading = parse_check('ZMS_REPLAY check mount=0 record=-2: counter=-5:\n')
        self.assertEqual((reading.record_rc, reading.record, reading.counter_rc),
                         (-2, b'', -5))

    def test_output_without_exactly_one_check_line_is_refused(self):
        for out in ('', 'PROJECT EXECUTION SUCCESSFUL\n', 'ZMS_REPLAY check mount=0\n',
                    'ZMS_REPLAY check mount=0 record=0: counter=0:\n' * 2):
            with self.assertRaises(ValueError):
                parse_check(out)

    def test_replay_runs_select_only_the_replay_suite(self):
        record = program_args('/x/zephyr.exe', 'record', '/t/m.img', '/t/m.trace')
        self.assertEqual(record, ['/x/zephyr.exe', '--emmc-image=/t/m.img',
                                  '--emmc-trace=/t/m.trace', '--zms-replay=record',
                                  '-test=zms_replay::*'])
        check = program_args('/x/zephyr.exe', 'check', '/t/c.img')
        self.assertEqual(check, ['/x/zephyr.exe', '--emmc-image=/t/c.img', '--zms-replay=check',
                                 '-test=zms_replay::*'])

    def test_the_no_explicit_erase_variant_selects_the_shim_device(self):
        check = program_args('/x/zephyr.exe', 'check', '/t/c.img', flash='noerase')
        self.assertEqual(check, ['/x/zephyr.exe', '--emmc-image=/t/c.img', '--zms-replay=check',
                                 '--zms-flash=noerase', '-test=zms_replay::*'])

    def test_the_recorded_line_gives_the_number_of_stores(self):
        self.assertEqual(parse_recorded('x\nZMS_REPLAY recorded stores=12\n'), 12)
        with self.assertRaises(ValueError):
            parse_recorded('PROJECT EXECUTION SUCCESSFUL\n')


class TraceTest(unittest.TestCase):
    def test_the_replay_starts_after_both_values_exist(self):
        _, events = toy_trace(4, 2)
        start = replay_start(events, 4)
        self.assertEqual(events[start - 1].kind, 'mark')
        self.assertEqual(events[start - 1].mark, 2)

    def test_missing_or_out_of_order_marks_are_refused(self):
        _, events = toy_trace(4, 2)
        with self.assertRaises(ValueError):
            replay_start(events, 5)
        swapped = list(events)
        marks = [i for i, e in enumerate(swapped) if e.kind == 'mark']
        swapped[marks[0]], swapped[marks[1]] = swapped[marks[1]], swapped[marks[0]]
        with self.assertRaises(ValueError):
            replay_start(swapped, 4)

    def test_turns_count_changes_of_the_native_unit_being_written(self):
        _, events = toy_trace(4, 2)
        # units written: 0 1 | 0 1 3 | 0 1 3 | 0 1, the erases of unit 3 counting once each
        self.assertEqual(count_turns(events, 0), 9)
        self.assertEqual(count_turns(events, len(events)), 0)

    def test_erases_are_whole_aligned_units_of_the_erased_value(self):
        _, events = toy_trace(4, 2)
        self.assertEqual(count_erases(events, 0), 2)
        self.assertEqual(count_erases(events, len(events)), 0)


class ReplayTest(unittest.TestCase):
    def test_a_store_with_two_copies_holds_every_required_model_and_loses_data_torn_native(self):
        baseline, events = toy_trace(6, 2)
        report = evaluate(baseline, events, 6, range(2), toy_reader)
        self.assertEqual(problems_of(report, count_erases(events, 0), min_cases=0), [])
        for device in report['devices'].values():
            self.assertEqual(len(device), 5)
            self.assertLessEqual(set(device), set(REQUIRED_MODELS + REPORTED_MODELS))
            for model in set(device) & set(REQUIRED_MODELS):
                for kind in ('record', 'counter'):
                    self.assertEqual(set(device[model][kind]), {'ok'}, (model, kind))
            self.assertGreater(device['torn-native']['record'].get('lost', 0), 0)
        self.assertLess(report['distinct_media'], report['cases'])

    def test_a_store_with_one_copy_fails_the_torn_sector_models(self):
        baseline, events = toy_trace(6, 1)
        report = evaluate(baseline, events, 6, range(2), toy_reader)
        problems = problems_of(report, count_erases(events, 0), min_cases=0)
        self.assertTrue(any('torn-sector' in p for p in problems), problems)
        self.assertFalse(any('torn-native' in p for p in problems), problems)

    def test_examples_name_the_return_codes_and_the_write_being_cut_per_model(self):
        baseline, events = toy_trace(6, 1)
        report = evaluate(baseline, events, 6, range(2), toy_reader)
        torn = [e for e in report['examples'] if e['model'] == 'torn-sector' and
                e['device'] == 'fifo-barrier']
        self.assertTrue(torn)
        self.assertLessEqual(len(torn), 4)
        example = torn[0]
        self.assertEqual((example['mount'], example['record_rc']), (0, -2))
        self.assertEqual(example['event']['kind'], 'write')
        self.assertIn(example['event']['sector'], (0, 8))
        self.assertFalse(example['event']['erased'])

    def test_too_few_cases_or_erases_is_a_problem(self):
        baseline, events = toy_trace(6, 2)
        report = evaluate(baseline, events, 6, range(2), toy_reader)
        self.assertTrue(problems_of(report, 2, min_cases=report['cases'] + 1))
        self.assertTrue(problems_of(report, 1, min_cases=0))

    def test_too_few_turns_is_a_problem_when_turns_are_given(self):
        baseline, events = toy_trace(6, 2)
        report = evaluate(baseline, events, 6, range(2), toy_reader)
        self.assertTrue(any('turns' in p for p in
                            problems_of(report, 2, min_cases=0, turns=MIN_TURNS - 1)))
        self.assertEqual(problems_of(report, 2, min_cases=0, turns=MIN_TURNS), [])

    def test_a_medium_without_a_cut_must_read_the_last_values(self):
        baseline, events = toy_trace(6, 2)
        report = evaluate(baseline, events, 6, range(2), lambda medium: Reading(-5, 0, b'', 0, b''))
        problems = problems_of(report, 2, min_cases=0)
        self.assertTrue(any('without a cut' in p for p in problems), problems)


if __name__ == '__main__':
    unittest.main()
