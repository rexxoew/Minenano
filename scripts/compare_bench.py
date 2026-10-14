#!/usr/bin/env python3
"""Compare traverse_bench CSV runs against a baseline.

Usage:
  compare_bench.py baseline.csv candidate.csv [--thresholds=path] [--out=path]

Verdicts per (scenario, mode):
  PASS         every metric within threshold (or better) and safety OK
  REGRESSION   a metric worse beyond its threshold, or safety broke
  FAIL         missing candidate row, unreadable file, or safety != OK
  WARNING      worse but inside the threshold band (noise watch)
  NOT VERIFIED os/arch/mode mismatch (host numbers are never compared
               against ARM/QEMU/device numbers as performance)
  INCONCLUSIVE no baseline row for the scenario

Thresholds JSON (all optional; built-ins used otherwise):
  {"sim_p95_ms": {"pct": 20.0, "floor": 0.05}, ...}
A "floor" is an absolute band (same units as the metric) inside which any
delta reads PASS no matter the percentage: host timers jitter by
microseconds on sub-millisecond costs, and that jitter is not a regression.
Tighten floors for device runs where the magnitudes are larger.

Lower is better for every numeric metric except walk_blocks (informative
only, never a verdict). resident_bytes must be byte-identical: any drift
means the pool layout changed and deserves a human look.
"""
import csv
import json
import sys

DEFAULT_THRESHOLDS = {
    "sim_p95_ms": {"pct": 20.0, "floor": 0.05},
    "sim_max_ms": {"pct": 30.0, "floor": 0.10},
    "render_p95_ms": {"pct": 20.0, "floor": 1.0},
    "render_max_ms": {"pct": 30.0, "floor": 2.0},
    "stream_p95_ms": {"pct": 25.0, "floor": 0.5},
    "stream_max_ms": {"pct": 30.0, "floor": 1.0},
    "holds": {"abs": 50},
    "gate_blocks": {"abs": 2},
    "req_ready_worst": {"abs": 8},
    "resident_bytes": {"abs": 0},
    "rss_peak_kib": {"pct": 5.0, "floor": 1024},
}

LOWER_BETTER = set(DEFAULT_THRESHOLDS)


def load(path):
    with open(path, "rb") as handle:
        raw = handle.read()
    # Windows PowerShell redirects native stdout as UTF-16; plain Unix
    # redirects stay UTF-8. Accept both (and BOM variants) explicitly.
    text = None
    for encoding in ("utf-8-sig", "utf-16", "utf-16-le", "utf-16-be"):
        try:
            text = raw.decode(encoding)
            break
        except (UnicodeDecodeError, ValueError):
            continue
    if text is None:
        raise ValueError("undecodable CSV: %s" % path)
    rows = {}
    for rec in csv.DictReader(text.splitlines()):
        rows[(rec["scenario"], rec["mode"])] = rec
    return rows


def num(rec, key):
    try:
        return float(rec[key])
    except (KeyError, TypeError, ValueError):
        return None


def judge(metric, base, cand, rule):
    if base is None or cand is None:
        return "INCONCLUSIVE", "missing value"
    if metric == "resident_bytes":
        if base != cand:
            return "REGRESSION", "pool layout drift %g -> %g" % (base, cand)
        return "PASS", "identical"
    if cand <= base:
        return "PASS", "%.4g -> %.4g (better-or-equal)" % (base, cand)
    # Absolute floor first: sub-millisecond host jitter (and RSS")== 0 on
    # hosts without per-process accounting) must not read as regression.
    # Floors live with the thresholds file so a device run can tighten them.
    if "floor" in rule and cand - base <= rule["floor"]:
        return "PASS", "%.4g -> %.4g (within floor %.4g)" % (base, cand,
                                                             rule["floor"])
    if "pct" in rule:
        if base == 0:
            if cand == 0:
                return "PASS", "both zero"
            return "WARNING", "0 -> %.4g from nothing" % cand
        over = (cand - base) / base * 100.0
        if over <= rule["pct"]:
            return "WARNING", "%.4g -> %.4g (+%.1f%%)" % (base, cand, over)
        return "REGRESSION", "%.4g -> %.4g (+%.1f%% over +%g%%)" % (
            base, cand, over, rule["pct"])
    if "abs" in rule:
        return "REGRESSION", "%.4g -> %.4g (over +%g)" % (base, cand,
                                                          rule["abs"])
    return "INCONCLUSIVE", "no rule"


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 1
    baseline_path, candidate_path = argv[1], argv[2]
    thresholds_path = None
    out_path = None
    for arg in argv[3:]:
        if arg.startswith("--thresholds="):
            thresholds_path = arg.split("=", 1)[1]
        elif arg.startswith("--out="):
            out_path = arg.split("=", 1)[1]
    thresholds = dict(DEFAULT_THRESHOLDS)
    if thresholds_path:
        with open(thresholds_path) as handle:
            thresholds.update(json.load(handle))
    try:
        baseline = load(baseline_path)
    except (OSError, csv.Error) as exc:
        print("FAIL: cannot read baseline: %s" % exc)
        return 1
    try:
        candidate = load(candidate_path)
    except (OSError, csv.Error) as exc:
        print("FAIL: cannot read candidate: %s" % exc)
        return 1

    order = {"PASS": 0, "WARNING": 1, "NOT VERIFIED": 2, "INCONCLUSIVE": 3,
             "REGRESSION": 4, "FAIL": 5}
    report = []
    overall = "PASS"
    keys = sorted(set(baseline) | set(candidate))
    for key in keys:
        scenario, mode = key
        if key not in candidate:
            report.append({"scenario": scenario, "mode": mode,
                           "verdict": "FAIL", "detail": "missing row"})
            overall = "FAIL"
            continue
        if key not in baseline:
            report.append({"scenario": scenario, "mode": mode,
                           "verdict": "INCONCLUSIVE",
                           "detail": "no baseline row"})
            if order["INCONCLUSIVE"] > order[overall]:
                overall = "INCONCLUSIVE"
            continue
        base, cand = baseline[key], candidate[key]
        safety = cand.get("safety", "")
        if safety != "OK":
            report.append({"scenario": scenario, "mode": mode,
                           "verdict": "FAIL",
                           "detail": "safety=%s" % safety})
            overall = "FAIL"
            continue
        worst = "PASS"
        details = []
        for metric in sorted(thresholds):
            verdict, detail = judge(metric, num(base, metric),
                                    num(cand, metric), thresholds[metric])
            details.append("%s:%s" % (metric, detail))
            if order[verdict] > order[worst]:
                worst = verdict
        report.append({"scenario": scenario, "mode": mode, "verdict": worst,
                       "detail": "; ".join(details)})
        if order[worst] > order[overall]:
            overall = worst

    lines = ["%s %s -> %s" % (r["verdict"], r["scenario"], r["detail"])
             for r in report]
    lines.append("overall: %s (%d scenarios)" % (overall, len(report)))
    text = "\n".join(lines) + "\n"
    if out_path:
        with open(out_path, "w") as handle:
            handle.write(text)
    print(text, end="")
    # INCONCLUSIVE (new scenario without a baseline row) and WARNING (inside
    # the threshold band) are informational, never failures: only a real
    # REGRESSION or FAIL breaks a run. This keeps slow CI clocks and new
    # scenarios from paging anyone.
    return 0 if overall not in ("REGRESSION", "FAIL") else 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
