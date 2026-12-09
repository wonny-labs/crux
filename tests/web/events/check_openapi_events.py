#!/usr/bin/env python3
"""Hold what GET /api/v1/events answers to the management API specification.

The fixture prints real answers of the real route. This script reads the schemas and the declared statuses
from the merged specification on every run, so a change to either reaches the check. It reuses the reader,
the validator and the record check of the configuration routes' script, which use the standard library only
and cover the subset of YAML and JSON Schema that the specification's schemas use, and it fails loudly on
anything else. The negative controls show that the check can fail.

    check_openapi_events.py --fixture EXECUTABLE --root REPOSITORY
"""
import argparse
import importlib.util
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CONFIG_CHECK = HERE.parent / "management" / "check_openapi_config.py"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


config_check = load("config_check", CONFIG_CHECK)
status_check = config_check.status_check
config_check.SUCCESS_SCHEMA.update({("GET", "/api/v1/events", 200): "SecurityEventPage"})
OPERATION = ("GET", "/api/v1/events")
SERVER_STATUS = {409}

RECORD = {"seq": 1, "event": "access.login_failed", "result": "denied", "uptime_ms": "1000",
          "clock": "none", "channel": "web", "source": "192.0.2.7"}


def page(*events, next_cursor=2, more=False):
    return {"events": list(events), "next": next_cursor, "more": more}


def changed(**changes):
    record = dict(RECORD)
    for name, value in changes.items():
        if value is None:
            record.pop(name, None)
        else:
            record[name] = value
    return record


# What a mistake would produce. Each must be refused, or this check proves nothing.
NEGATIVE_CONTROLS = {
    "a page with no events": ("SecurityEventPage", {"next": 1, "more": False}),
    "a page with no next": ("SecurityEventPage", {"events": [], "more": False}),
    "a page with no more": ("SecurityEventPage", {"events": [], "next": 1}),
    "a page with an extra member": ("SecurityEventPage", dict(page(), dropped=0)),
    "a next past 32 bits": ("SecurityEventPage", page(next_cursor=4294967296)),
    "a next below zero": ("SecurityEventPage", page(next_cursor=-1)),
    "more as text": ("SecurityEventPage", page(more="false")),
    "a record with no seq": ("SecurityEvent", changed(seq=None)),
    "a record with no event": ("SecurityEvent", changed(event=None)),
    "a record with no result": ("SecurityEvent", changed(result=None)),
    "a record with no clock": ("SecurityEvent", changed(clock=None)),
    "a seq of zero": ("SecurityEvent", changed(seq=0)),
    "a seq past 32 bits": ("SecurityEvent", changed(seq=4294967296)),
    "an event name with a capital": ("SecurityEvent", changed(event="Access.login")),
    "an event name past 24 characters": ("SecurityEvent", changed(event="a" * 25)),
    "a result of its own": ("SecurityEvent", changed(result="refused")),
    "a clock of its own": ("SecurityEvent", changed(clock="ntp")),
    "a channel of its own": ("SecurityEvent", changed(channel="usb")),
    "an uptime as a number": ("SecurityEvent", changed(uptime_ms=1000)),
    "an uptime with a leading zero": ("SecurityEvent", changed(uptime_ms="01")),
    "a wall time as a number": ("SecurityEvent", changed(clock="rtc", wall_s=1793750400)),
    "a negative wall time": ("SecurityEvent", changed(clock="rtc", wall_s="-1")),
    "a source of its own form": ("SecurityEvent", changed(source="example.com")),
    "a user with a capital": ("SecurityEvent", changed(user="Alice")),
    "a user past 31 characters": ("SecurityEvent", changed(user="a" * 32)),
    "a subject with a space": ("SecurityEvent", changed(subject="a b")),
    "a subject past 48 characters": ("SecurityEvent", changed(subject="a" * 49)),
    "a truncated flag as text": ("SecurityEvent", changed(subject="a~", subject_truncated="true")),
    "a record with an extra member": ("SecurityEvent", changed(id=256)),
    "an error with a code of its own": ("Error", {"code": "oops"}),
}
POSITIVE_CONTROLS = (
    ("SecurityEventPage", page()),
    ("SecurityEventPage", page(RECORD, next_cursor=4294967295, more=True)),
    ("SecurityEvent", RECORD),
    ("SecurityEvent", changed(uptime_ms=None, channel=None, source=None)),
    ("SecurityEvent", changed(clock="external", wall_s="1793750400", user="a" * 31,
                              subject="a" * 47 + "~", subject_truncated=True,
                              source="2001:db8:0:ab01::/64")),
)


def negative_controls(schemas):
    errors = []
    for name, (schema, document) in NEGATIVE_CONTROLS.items():
        try:
            status_check.validate(document, {"$ref": f"#/components/schemas/{schema}"}, schemas)
        except status_check.Invalid:
            continue
        errors.append(f"negative control accepted: {name}")
    # And a positive one for each form, so that a control refused for another reason shows.
    for schema, document in POSITIVE_CONTROLS:
        try:
            status_check.validate(document, {"$ref": f"#/components/schemas/{schema}"}, schemas)
        except status_check.Invalid as error:
            errors.append(f"positive control refused: {document}: {error}")
    return errors


def check(records, schemas, declared):
    errors = []
    seen = set()
    for number, record in enumerate(records):
        where = f"record {number} {record['method']} {record['template']} {record['status']}"
        operation = (record["method"], record["template"])
        if record["status"] not in declared.get(operation, set()):
            errors.append(f"{where}: the specification does not declare this status")
        seen.add((operation, record["status"]))
        config_check.check_record(record, schemas, errors, where)
        if record["status"] == 200 and len(record["body"].encode()) > 4096:
            errors.append(f"{where}: a page over the 4,096-byte response")
    for status in sorted(declared.get(OPERATION, set()) - SERVER_STATUS):
        if (OPERATION, status) not in seen:
            errors.append(f"never reached: GET /api/v1/events {status}")
    bodies = [record["body"] for record in records]
    for needle in ('"events":[]', '"more":true', '"more":false', '"clock":"none"', '"clock":"rtc"',
                   '"wall_s":"', '"channel":"ssh"', '"channel":"serial"', '"channel":"web"',
                   '::/64"', '"subject_truncated":true', '"user":"', '"code":"unauthorized"',
                   '"code":"permission_denied"', '"code":"bad_request"', '"code":"not_ready"'):
        if not any(needle in body for body in bodies):
            errors.append(f"never seen: {needle}")
    for body in bodies:
        try:
            document = json.loads(body)
        except ValueError:
            continue
        if isinstance(document, dict) and "events" in document:
            if any("uptime_ms" not in event for event in document["events"]):
                break
    else:
        errors.append("never seen: a record with no uptime")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--fixture", required=True)
    parser.add_argument("--root", required=True, type=Path)
    args = parser.parse_args()
    text = args.root.joinpath(*config_check.SPEC_PARTS).read_text(encoding="utf-8")
    schemas = config_check.all_schemas(text)
    declared = config_check.declared_statuses(text)
    errors = negative_controls(schemas)
    result, records = config_check.read_records(args.fixture)
    if result.returncode != 0:
        errors.append(f"the fixture failed:\n{result.stdout}")
    if len(records) < 9:
        errors.append(f"only {len(records)} records")
    errors += check(records, schemas, declared)
    for error in errors:
        print(error, file=sys.stderr)
    if errors:
        return 1
    print(f"{len(records)} answers of GET /api/v1/events conform to the specification; "
          f"{len(NEGATIVE_CONTROLS)} negative controls refused")
    return 0


if __name__ == "__main__":
    sys.exit(main())
