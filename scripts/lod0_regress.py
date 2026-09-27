"""Least-squares attribution of the LOD0 cast cost.

Model: cast_lod0_ms = b0 + b1*iters + b2*cutouts + b3*skips + b4*resolves,
fitted over the 12 audit scenes (build/lod0-audit2.csv). Usage:
    python scripts/lod0_regress.py [csv]
Prints per-unit costs in ns plus measured-vs-model residuals.
"""
import csv
import sys

PATH = sys.argv[1] if len(sys.argv) > 2 - 1 else "build/lod0-audit2.csv"

rows = list(csv.DictReader(open(PATH)))
names = [r["scene"] for r in rows]
def col(k):
    return [float(r[k]) for r in rows]

# walks-only resolves = world lookups minus the per-hit shade resolve
resolves = [w - h0 - h1 for w, h0, h1 in
            zip(col("world_lookups"), col("lod0_hits"), col("lod1_hits"))]
y = [c - l1 for c, l1 in zip(col("cast_ms"), col("cast_lod1_ms"))]
X = [[1.0, it, cu, sk, re] for it, cu, sk, re in
     zip(col("cells_lod0"), col("cutout_tests"), col("section_skips"),
         resolves)]

p = len(X[0])
XtX = [[0.0] * p for _ in range(p)]
Xty = [0.0] * p
for xi, yi in zip(X, y):
    for a in range(p):
        Xty[a] += xi[a] * yi
        for b in range(p):
            XtX[a][b] += xi[a] * xi[b]

# Gauss-Jordan on the augmented matrix
A = [XtX[a] + [Xty[a]] for a in range(p)]
for c in range(p):
    piv = A[c][c]
    A[c] = [v / piv for v in A[c]]
    for r in range(p):
        if r != c and A[r][c] != 0.0:
            f = A[r][c]
            A[r] = [rv - f * cv for rv, cv in zip(A[r], A[c])]
beta = [A[a][p] for a in range(p)]

labels = ["fixo_ms", "ns_por_iter", "ns_por_cutout", "ns_por_skip",
          "ns_por_resolve"]
print("coefficients (ns; fixo in ms):")
for lab, b in zip(labels, beta):
    print("  %-14s %12.2f" % (lab, b * 1000.0 if lab != "fixo_ms" else b))
print("residuals (medido - modelo), ms:")
tot = 0.0
for n, xi, yi in zip(names, X, y):
    pred = sum(a * b for a, b in zip(xi, beta))
    print("  %-11s med %6.2f mod %6.2f res %+6.2f" % (n, yi, pred, yi - pred))
    tot += (yi - pred) ** 2
print("rmse %.3f ms over %d scenes" % ((tot / len(y)) ** 0.5, len(y)))
print("walk resolves/frame range: %d..%d" %
      (int(min(resolves)), int(max(resolves))))
