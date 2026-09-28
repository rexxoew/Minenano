#!/usr/bin/env python3
"""Render simple SVG charts from the LOD2 surface census CSVs.

Dependency-free (no matplotlib): emits hand-written SVG so the charts are
auditable text and travel with the raw data. Dark theme, matching the
workspace.

Usage: python3 scripts/lod2_census_charts.py [census_dir]
"""

import csv
import os
import sys

BG = "#12161c"
FG = "#e8edf4"
DIM = "#93a1b5"
GRID = "#2a3340"
PALETTE = ["#4f9cf9", "#f2a33c", "#e05c5c", "#48c78e", "#b07cf0", "#e879b9",
           "#7fd1e0", "#c9d24b"]

CENSUS = sys.argv[1] if len(sys.argv) > 1 else "build/lod2_census"


def read_csv(name):
    path = os.path.join(CENSUS, name)
    if not os.path.exists(path):
        return []
    with open(path, newline="", encoding="utf-8") as fh:
        return list(csv.DictReader(fh))


def esc(s):
    return (s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;"))


def grouped_bars(rows, labels, series, title, out, ymax=None, pct=True):
    """rows: list of dict; labels: key for x; series: [(name, key, colour)]."""
    w, h = 900, 420
    ml, mr, mt, mb = 70, 20, 56, 84
    pw, ph = w - ml - mr, h - mt - mb
    vals = []
    for r in rows:
        for _, key, _ in series:
            try:
                vals.append(float(r.get(key, 0) or 0))
            except ValueError:
                pass
    vmax = ymax if ymax is not None else (max(vals) * 1.15 if vals else 1.0)
    if vmax <= 0:
        vmax = 1.0
    n = max(1, len(rows))
    ng = max(1, len(series))
    slot = pw / n
    bw = slot * 0.78 / ng
    p = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" '
         f'font-family="Segoe UI,Roboto,Helvetica,Arial,sans-serif">',
         f'<rect width="{w}" height="{h}" fill="{BG}"/>',
         f'<text x="{ml}" y="30" fill="{FG}" font-size="17" '
         f'font-weight="600">{esc(title)}</text>']
    for i in range(6):
        y = mt + ph - ph * i / 5.0
        v = vmax * i / 5.0
        p.append(f'<line x1="{ml}" y1="{y:.1f}" x2="{ml+pw}" y2="{y:.1f}" '
                 f'stroke="{GRID}" stroke-width="1"/>')
        p.append(f'<text x="{ml-8}" y="{y+4:.1f}" fill="{DIM}" font-size="11" '
                 f'text-anchor="end">{v:.0f}{"%" if pct else ""}</text>')
    for xi, r in enumerate(rows):
        x0 = ml + xi * slot + slot * 0.11
        for gi, (_, key, col) in enumerate(series):
            try:
                v = float(r.get(key, 0) or 0)
            except ValueError:
                v = 0.0
            bh = ph * v / vmax
            bx = x0 + gi * bw
            p.append(f'<rect x="{bx:.1f}" y="{mt+ph-bh:.1f}" width="{bw:.1f}" '
                     f'height="{bh:.1f}" fill="{col}" rx="2"/>')
            if v >= vmax * 0.06:
                p.append(f'<text x="{bx+bw/2:.1f}" y="{mt+ph-bh-4:.1f}" '
                         f'fill="{FG}" font-size="10" text-anchor="middle">'
                         f'{v:.0f}</text>')
        p.append(f'<text x="{ml+xi*slot+slot/2:.1f}" y="{mt+ph+18}" '
                 f'fill="{DIM}" font-size="11" text-anchor="middle">'
                 f'{esc(r.get(labels,""))}</text>')
    lx = ml
    for name, _, col in series:
        p.append(f'<rect x="{lx}" y="{h-46}" width="12" height="12" '
                 f'fill="{col}" rx="2"/>')
        p.append(f'<text x="{lx+17}" y="{h-36}" fill="{DIM}" font-size="12">'
                 f'{esc(name)}</text>')
        lx += 26 + 7.2 * len(name)
    p.append("</svg>")
    with open(os.path.join(CENSUS, out), "w", encoding="utf-8") as fh:
        fh.write("\n".join(p))
    print("wrote", os.path.join(CENSUS, out))


def main():
    slope = read_csv("by_slope.csv")
    cat = read_csv("by_category.csv")
    depth = read_csv("depth_hist.csv")
    macro = read_csv("macrocell.csv")

    if slope:
        grouped_bars(
            slope, "label",
            [("heightfield da silhueta (teto da coluna)", "pct_sil_compat",
              PALETTE[5]),
             ("heightfield do terreno: mesma célula", "pct_same_cell_of_hits",
              PALETTE[3]),
             ("heightfield do terreno: célula + altura", "pct_same_of_hits",
              PALETTE[0])],
            "Compatibilidade da heightfield com o hit voxel (percentagem dos hits), por inclinação",
            "chart_slope_compat.svg", ymax=100)

        grouped_bars(
            slope, "label",
            [("vegetação acima do terreno", "pct_above_plant", PALETTE[1]),
             ("árvore acima do terreno", "pct_above_tree", PALETTE[4]),
             ("abaixo da superfície", "pct_below_surface", PALETTE[2]),
             ("água", "pct_water", PALETTE[6]),
             ("boca de caverna (hf hit, voxel miss)", "pct_vox_miss_hf_hit",
              PALETTE[7])],
            "Casos que quebram a representação, por inclinação",
            "chart_slope_breakers.svg", ymax=100)

        grouped_bars(
            slope, "label",
            [("passos LOD1 no eixo Y (%)", "lod1_vertical_share", PALETTE[4])],
            "Parcela do trabalho LOD1 que eliminar o eixo Y removeria, por inclinação",
            "chart_slope_lod1_y.svg", ymax=100)

        grouped_bars(
            slope, "label",
            [("macro-células por raio", "mean_macro_cells", PALETTE[0])],
            "Macro-células 4x4 atravessadas por raio, por inclinação",
            "chart_slope_macro.svg", pct=False)

    if depth:
        grouped_bars(
            depth, "bucket",
            [("raios", "count", PALETTE[1])],
            "Profundidade útil abaixo da superfície (raios não resolvidos pela top surface)",
            "chart_depth_hist.svg", pct=False)

    if cat:
        grouped_bars(
            cat, "category",
            [("raios", "count", PALETTE[2])],
            "Taxonomia de divergência vs heightfield (todos os raios)",
            "chart_categories.svg", pct=False)

    if macro:
        grouped_bars(
            macro, "sample",
            [("single surface OK (terreno)", "pct_single_terrain_ok", PALETTE[3]),
             ("2ª superfície (corpo sólido)", "pct_needs_second_surface", PALETTE[2]),
             ("2ª superficial (teto <=4)", "pct_shallow_second", PALETTE[1]),
             ("ar abaixo do topo", "pct_below_surface_air", PALETTE[0]),
             ("objeto acima do terreno", "pct_above_any", PALETTE[4])],
            "Censo de macro-células por perfil de coluna",
            "chart_macrocell.svg", ymax=100)


if __name__ == "__main__":
    main()
