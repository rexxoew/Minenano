#!/usr/bin/env python3
"""End-to-end A/B analysis for the feature-cache validation.

Reads build/e2e/{A,B}_<seed>/e2e_<scenario>_{frames,calls}.csv and writes
build/e2e/ab_frames.csv plus the printed tables used in the report.

Baseline = A (original worldgen), cache = B (per-call feature cache).
"""

import csv
import os
import statistics
import sys

ROOT = "build/e2e"
SEEDS = ["0x51ed2701", "0x1234abcd", "0xdeadbeef"]
TAGS = ["x_slow", "diag_sprint", "x_veryfast", "z_veryfast", "diag_load"]
STREAMING = ["x_veryfast", "z_veryfast", "diag_load"]


def q(v, p):
    s = sorted(v)
    return s[min(len(s) - 1, int(p * (len(s) - 1) + 0.5))] if s else 0.0


def load(side, seed, tag):
    path = os.path.join(ROOT, "%s_%s" % (side, seed), "e2e_%s_frames.csv" % tag)
    if not os.path.exists(path):
        return None
    rows = list(csv.DictReader(open(path)))
    out = {}
    for k in ("frame_ms", "stream_ms", "render_ms", "sim_ms"):
        out[k] = [float(r[k]) for r in rows]
    out["chunks"] = sum(int(r["chunks"]) for r in rows)
    out["frames"] = len(rows)
    return out


def main():
    out = open(os.path.join(ROOT, "ab_frames.csv"), "w", newline="")
    w = csv.writer(out)
    w.writerow(["seed", "scenario", "metric", "baseline", "cache", "delta_pct"])

    print("=== per scenario x seed ===")
    print("%-12s %-12s %-11s %10s %10s %9s" %
          ("seed", "scenario", "metric", "baseline", "cache", "delta"))
    for sd in SEEDS:
        for tg in TAGS:
            A = load("A", sd, tg)
            B = load("B", sd, tg)
            if not A or not B:
                continue
            metrics = [
                ("frame_mean", "frame_ms", None),
                ("frame_p90", "frame_ms", 0.90),
                ("frame_p95", "frame_ms", 0.95),
                ("frame_p99", "frame_ms", 0.99),
                ("frame_max", "frame_ms", 1.0),
                ("stream_mean", "stream_ms", None),
                ("stream_p95", "stream_ms", 0.95),
                ("stream_p99", "stream_ms", 0.99),
                ("stream_max", "stream_ms", 1.0),
                ("render_mean", "render_ms", None),
            ]
            for label, key, ps in metrics:
                va = statistics.mean(A[key]) if ps is None else q(A[key], ps)
                vb = statistics.mean(B[key]) if ps is None else q(B[key], ps)
                d = 100.0 * (vb / va - 1.0) if va else 0.0
                w.writerow([sd, tg, label, "%.4f" % va, "%.4f" % vb,
                            "%.1f" % d])
                if label in ("frame_p95", "frame_p99", "frame_max",
                             "stream_p99", "stream_max"):
                    print("%-12s %-12s %-11s %10.3f %10.3f %8.1f%%" %
                          (sd, tg, label, va, vb, d))
            print("   %s %s: chunks A %d / B %d, frames A %d / B %d" %
                  (sd, tg, A["chunks"], B["chunks"], A["frames"], B["frames"]))
        print()

    print("=== aggregate over the streaming scenarios ===")
    for label, key, ps in [("frame_p90", "frame_ms", 0.90),
                           ("frame_p95", "frame_ms", 0.95),
                           ("frame_p99", "frame_ms", 0.99),
                           ("frame_max", "frame_ms", 1.0),
                           ("stream_p95", "stream_ms", 0.95),
                           ("stream_p99", "stream_ms", 0.99),
                           ("stream_max", "stream_ms", 1.0)]:
        a, b = [], []
        for sd in SEEDS:
            for tg in STREAMING:
                A = load("A", sd, tg)
                B = load("B", sd, tg)
                if A and B:
                    a.append(q(A[key], ps))
                    b.append(q(B[key], ps))
        ma, mb = statistics.mean(a), statistics.mean(b)
        print("  %-11s baseline %8.2f | cache %8.2f | %+6.1f%%" %
              (label, ma, mb, 100.0 * (mb / ma - 1)))
    out.close()


if __name__ == "__main__":
    main()
