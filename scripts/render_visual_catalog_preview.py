#!/usr/bin/env python3
"""Render 240x240 contact sheets for visual QA of the procedural catalog."""
from __future__ import annotations

import json
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
CATALOG_DIR = ROOT / "assets" / "visual_catalog"
OUT = ROOT / "build" / "visual-catalog-preview"


def read_pam(path: Path):
    raw = path.read_bytes()
    header, pixels = raw.split(b"ENDHDR\n", 1)
    fields = dict(line.split(b" ", 1) for line in header.splitlines()[1:])
    size = (int(fields[b"WIDTH"]), int(fields[b"HEIGHT"]))
    return Image.frombytes("RGBA", size, pixels)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    catalog = json.loads((CATALOG_DIR / "catalog.json").read_text(encoding="utf-8"))
    manifest=[]
    for family in catalog["families"]:
        if family["name"] == "blocks":
            continue
        source = read_pam(CATALOG_DIR / family["sheet"])
        records = family["records"]
        per_page = 48 if family["name"] == "items" else 36
        for page_start in range(0, len(records), per_page):
            page_records=records[page_start:page_start+per_page]
            canvas=Image.new("RGB",(240,240),(35,36,39)); draw=ImageDraw.Draw(canvas)
            draw.text((5,4),f"{family['name'].upper()}  {page_start+1}-{page_start+len(page_records)}",fill=(231,215,174))
            cols=8; cell=29; top=21
            if family["name"]=="paintings": cols=5; cell=44; top=21
            if family["name"] in ("entities","armor"): cols=4; cell=42; top=21
            if family["name"]=="font": cols=16; cell=14; top=22
            for local,rec in enumerate(page_records):
                col,row=local%cols,local//cols
                cx=col*cell+2; cy=top+row*cell
                x,y,w,h=(rec[k] for k in ("x","y","width","height"))
                crop=source.crop((x,y,x+w,y+h))
                max_w=cell-4; max_h=cell-4
                crop.thumbnail((max_w,max_h),Image.Resampling.NEAREST)
                # Checker pattern keeps alpha/cutouts visible on the same
                # dark/light background used by the renderer's menus.
                checker=Image.new("RGBA",(crop.width,crop.height),(48,49,52,255))
                pixels=checker.load()
                for yy in range(crop.height):
                    for xx in range(crop.width):
                        if (xx//4+yy//4)%2: pixels[xx,yy]=(72,73,76,255)
                checker.alpha_composite(crop)
                canvas.paste(checker.convert("RGB"),(cx+(max_w-crop.width)//2,cy+(max_h-crop.height)//2))
            path=OUT/f"{family['name']}-{page_start//per_page+1:02d}.png"
            canvas.save(path)
            manifest.append(str(path))
    print("\n".join(manifest))


if __name__=="__main__":
    main()
