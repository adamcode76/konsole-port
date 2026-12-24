#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Summarize sets of comparable konsole-bench JSON reports as Markdown."""

from __future__ import annotations

import argparse
import glob
import json
import statistics
from pathlib import Path
from typing import Any

# Each measurement is reduced to one value for each run. For distributions,
# report the median of the individual runs' p50 or p95. Do not pool raw values.
METRICS = (
    ("Direct terminal update, p50 (ms)", "directLatency.p50"),
    ("Direct terminal update, p95 (ms)", "directLatency.p95"),
    ("Qt key through console child to display model, p50 (ms)", "echoLatency.keyToModelMs.p50"),
    ("Qt key through console child to display model, p95 (ms)", "echoLatency.keyToModelMs.p95"),
    ("New console child to ready display, p50 (ms)", "lifecycle.childReadyMs.p50"),
    ("Foreground model notifications/s", "streaming.notificationsPerSecond"),
    ("Foreground notification gap, p95 (ms)", "streaming.notificationGapMs.p95"),
    ("Background model notifications/s", "backgroundStreaming.notificationsPerSecond"),
    ("Foreground 1 ms source dispatch gap, p95 (ms)", "streaming.sourceDispatchGapMs.p95"),
    ("Terminal parser with scrollback (MiB/s)", "throughput.MiBPerSecond"),
    ("Terminal parser with scrollback (lines/s)", "throughput.linesPerSecond"),
    ("Three-row scroll model step, p95 (ms)", "scrollPaint.modelStepMs.p95"),
    ("Three-row scroll with full viewport redraw, p50 (ms)", "scrollPaint.combinedMs.p50"),
    ("Three-row scroll with full viewport redraw, p95 (ms)", "scrollPaint.combinedMs.p95"),
    ("Synchronized refresh after release, p95 across runs (ms)", "synchronizedUpdates.releaseMs"),
    ("Synchronized update watchdog (ms)", "synchronizedUpdates.watchdogMs"),
    ("Explicit child close, p95 (ms)", "lifecycle.explicitCloseMs.p95"),
    ("Natural child exit, p95 (ms)", "lifecycle.naturalExitMs.p95"),
    ("Extra completion signals per run", "lifecycle.duplicateCompletionSignals"),
    ("Native handle change after lifecycle run", "lifecycle.delta.handles"),
    ("GDI object change after lifecycle run", "lifecycle.delta.gdi"),
    ("USER object change after lifecycle run", "lifecycle.delta.userObjects"),
    ("Thread change after lifecycle run", "lifecycle.delta.threads"),
    ("Private commit change after lifecycle run (bytes)", "lifecycle.delta.privateBytes"),
)

Run = dict[str, Any]


def reports(patterns: list[str]) -> list[Run]:
    paths: set[Path] = set()
    for pattern in patterns:
        matches = list(glob.glob(pattern))
        if not matches:
            raise ValueError(f"Did not find {pattern}")
        paths.update(Path(p).resolve() for p in matches)
    items = []
    for path in sorted(paths):
        run = json.loads(path.read_text(encoding="utf-8-sig"))
        if run.get("tool") != "konsole-bench" or run.get("schema") != 1:
            raise ValueError(f"Unexpected report format in {path}")
        if not run.get("completed") or run.get("exitCode", 0):
            raise ValueError(f"Benchmark failed or did not complete in {path}")
        if not run.get("privateDllSha256"):
            raise ValueError(f"Missing DLL fingerprint in {path}")
        items.append(run)
    first = items[0]
    for other in items[1:]:
        for field in ("label", "privateDllSha256", "conptySha256", "openConsoleSha256"):
            if first.get(field) != other.get(field):
                raise ValueError(f"Cannot mix {field} values within one group")
    return items


def validate(items: list[Run]) -> None:
    first = items[0]
    for other in items[1:]:
        for field in ("quick", "qt", "platform", "kernel", "style", "geometry", "primaryHz"):
            if first.get(field) != other.get(field):
                raise ValueError(f"Cannot compare different {field} values")
        if first["tests"].keys() != other["tests"].keys():
            raise ValueError("Cannot compare different test scenarios")


def measure(items: list[Run], key: str) -> float | None:
    values = []
    for item in items:
        value = item["tests"]
        for part in key.split("."):
            if part not in value:
                return None
            value = value[part]
        values.append(float(value))
    return statistics.median(values)


def number(value: float) -> str:
    return f"{value:,.0f}" if abs(value) >= 10000 or value.is_integer() else f"{value:,.3f}"


def describe(group: list[Run], label: str) -> list[str]:
    lines = [f"### {label}", "", f"Konsole private DLL SHA-256 is `{group[0]['privateDllSha256']}`."]
    if "conptySha256" in group[0]:
        lines += [
            "",
            f"ConPTY DLL SHA-256 is `{group[0]['conptySha256']}`.",
            "",
            f"OpenConsole SHA-256 is `{group[0]['openConsoleSha256']}`.",
        ]
    for idx, run in enumerate(group, start=1):
        tests = run["tests"]
        info: list[str] = []
        if "synchronizedUpdates" in tests:
            sync = tests["synchronizedUpdates"]
            info.append(f"{sync['intermediateUpdates']} partial synchronized updates, {sync['releaseUpdates']} on release")
        if "scrollPaint" in tests:
            paint = tests["scrollPaint"]
            info.append(f"{paint['frames']} full scroll paints, viewport restored = {paint['restored']}")
        if "echoLatency" in tests:
            echo = tests["echoLatency"]
            info.append(f"{echo['keyToModelMs']['count']} numbered key echoes, final line delivered = {echo['lastLineDelivered']}, conpty.dll loaded = {echo['conptyDllLoaded']}")
        if "lifecycle" in tests:
            life = tests["lifecycle"]
            info.append(f"{life['cycles']} PTY cycles, {life['receivedFinalLines']}/{life['expectedFinalLines']} final lines, {life['duplicateCompletionSignals']} duplicate completions")
        if info:
            lines.extend(["", f"Run {idx} recorded " + ". ".join(info) + "."])
    return lines


def render(before: list[Run], after: list[Run]) -> str:
    validate(before + after)
    first = before[0]
    label1, label2 = before[0]["label"], after[0]["label"]
    lines = ["# Konsole Windows benchmark", "",
             f"{first['os']} ({first['kernel']}), Qt {first['qt']} with {first['style']}.",
             "", f"The table gives the median of {len(before)} {label1} runs and {len(after)} {label2} runs. Each percentile is computed within a run before taking the median."]
    if "geometry" in first:
        g = first["geometry"]
        lines.extend(["", f"The logical viewport used {g['columns']} × {g['rows']} cells, {g['pixelsX']} × {g['pixelsY']} pixels, {g['terminalFont']} and {g['screenHz']:.2f} Hz reported by Qt."])
    if first.get("quick"):
        lines.extend(["", "**Quick diagnostic sample.** Use full runs for performance conclusions."])
    lines += ["", f"| Measurement | {label1} | {label2} |", "|---|---:|---:|"]
    for title, path in METRICS:
        left, right = measure(before, path), measure(after, path)
        if left is not None and right is not None:
            lines.append(f"| {title} | {number(left)} | {number(right)} |")
    lines += ["", *describe(before, label1), "", *describe(after, label2),
              "", "## Interpretation", "",
              "Key latency starts at synthetic Qt key dispatch and ends at the display model update containing the matching reply. It excludes hardware input, compositor latency and monitor scanout. The model notification rate does not measure physical frames per second.",
              "", "Scroll timing includes a synchronous full render to an image. Normal on-screen partial redraws and Windows composition have different costs. The parser test feeds already prepared text directly to Konsole with no console transport.",
              "", "Resource snapshots include the benchmark process and its Qt runtime. A short run can detect growth and missed child exits. It cannot prove the absence of leaks. The Windows scheduler and other programs can affect tail latency.", ""]
    return "\n".join(lines)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--before", nargs="+", required=True)
    ap.add_argument("--after", nargs="+", required=True)
    ap.add_argument("--out", type=Path)
    args = ap.parse_args()
    try:
        body = render(reports(args.before), reports(args.after))
    except (ValueError, OSError, KeyError) as e:
        ap.error(str(e))
    if args.out:
        args.out.write_text(body, encoding="utf-8")
    else:
        print(body)


if __name__ == "__main__":
    main()

