#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare a measurement with the committed size baseline and warn on growth. Advisory only.

``baseline.json`` holds ``{"warn_increase_percent": number, "used": {"<configuration>": {"<metric>": bytes}}}``.
The metrics are the used bytes of each memory region and the ``rom_report`` and ``ram_report``
totals of the measurement that ``collect.py`` writes.

The rule is the one of Twister's ``--footprint-threshold`` (Zephyr at the Crux pin 41d10b59,
``scripts/pylib/twister/twisterlib/reports.py``, ``compare_metrics`` and ``footprint_reports``): a
metric is reported when it grew by at least the threshold percentage of its baseline value, and a
threshold of zero reports any growth. One difference: growth from a baseline of zero is always
reported, because Twister computes 0 % there and would hide a region that starts to be used. A
metric or configuration with no baseline, and a baseline metric that was not measured, are reported
too.

Nothing here fails the job: the exit code is 0 whatever the comparison finds, and 2 only when a
file cannot be read or is malformed. ``check.py`` keeps the blocking limit check.
"""

import argparse
import json
import pathlib
import sys

REPORTS = ("rom_report", "ram_report")


def metrics(measurement):
    """Return {metric: bytes}: the used bytes of each region, then the two report totals."""
    values = {name: measurement["regions"][name]["used"] for name in sorted(measurement["regions"])}
    for name in REPORTS:
        values[name] = measurement[name]
    return values


def baseline_entry(measurement):
    """The baseline entry that matches this measurement, for an author who updates the baseline."""
    return metrics(measurement)


def _percent(before, after):
    if before == 0:
        return None if after else 0.0
    return 100.0 * (after - before) / before


def compare(measurement, baseline):
    """Return one message per reported metric. An empty list means no metric grew by the threshold."""
    config = measurement["config"]
    known = baseline.get("used", {})
    if config not in known:
        return [f"{config}: no baseline for this build configuration, nothing compared"]
    threshold = baseline["warn_increase_percent"]
    before = known[config]
    after = metrics(measurement)
    messages = []
    for name, value in after.items():
        if name not in before:
            messages.append(f"{config} {name}: measured {value} bytes, but there is no baseline value")
            continue
        old = before[name]
        if value <= old:
            continue
        percent = _percent(old, value)
        if percent is None:
            messages.append(f"{config} {name}: grew from 0 to {value} bytes (+{value}), a region that was unused")
        elif percent >= threshold:
            messages.append(
                f"{config} {name}: grew from {old} to {value} bytes (+{value - old}, +{percent:.2f}%), "
                f"at or above the {threshold:g}% threshold"
            )
    for name in before:
        if name not in after:
            messages.append(f"{config} {name}: has a baseline value but was not measured")
    return messages


def table(measurement, baseline):
    """A markdown table of every metric against its baseline value, for the log and job summary."""
    config = measurement["config"]
    before = baseline.get("used", {}).get(config, {})
    after = metrics(measurement)
    rows = [
        f"| {config} metric | Baseline (B) | Now (B) | Change (B) | Change (%) |",
        "| --- | ---: | ---: | ---: | ---: |",
    ]
    for name in list(after) + [name for name in before if name not in after]:
        old, new = before.get(name), after.get(name)
        if old is None or new is None:
            rows.append(f"| {name} | {'none' if old is None else old} | {'none' if new is None else new} | | |")
            continue
        percent = _percent(old, new)
        shown = "new" if percent is None else f"{percent:+.2f}%"
        rows.append(f"| {name} | {old} | {new} | {new - old:+d} | {shown} |")
    return "\n".join(rows) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--measurement", required=True)
    parser.add_argument("--baseline", required=True)
    args = parser.parse_args(argv)
    try:
        measurement = json.loads(pathlib.Path(args.measurement).read_text())
        baseline = json.loads(pathlib.Path(args.baseline).read_text())
        config = measurement["config"]
        threshold = baseline["warn_increase_percent"]
        messages = compare(measurement, baseline)
        text = table(measurement, baseline)
        entry = json.dumps(baseline_entry(measurement))
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"error: {error!r}", file=sys.stderr)
        return 2
    print(f"#### {config}: size delta against {args.baseline} (advisory)")
    print(text)
    for message in messages:
        print(f"warning: {message}")
    if messages:
        print(
            f"{len(messages)} size delta warning(s). This is advisory and does not fail the job. "
            "If the growth is intended, put the entry below into the baseline in the same pull request."
        )
    else:
        print(f"{config}: no metric grew by {threshold:g}% or more against the baseline.")
    print(f"Baseline entry for {config}:")
    print("```json")
    print(entry)
    print("```")
    return 0


if __name__ == "__main__":
    sys.exit(main())
