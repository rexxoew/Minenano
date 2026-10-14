#!/usr/bin/env python3
"""Generate Minenano's original Beta-era visual catalog.

All new pixels are drawn by deterministic, local recipes in this file. This
does not read external art or alter the fixed-size runtime block atlas. The
new sheets remain catalog-only until RG Nano memory/performance is measured.
"""
from __future__ import annotations

import hashlib
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "visual_catalog"
TILE = 16

ITEMS = [
    "wood_pickaxe", "stone_pickaxe", "iron_pickaxe", "diamond_pickaxe", "gold_pickaxe",
    "wood_axe", "stone_axe", "iron_axe", "diamond_axe", "gold_axe",
    "wood_shovel", "stone_shovel", "iron_shovel", "diamond_shovel", "gold_shovel",
    "wood_sword", "stone_sword", "iron_sword", "diamond_sword", "gold_sword",
    "wood_hoe", "stone_hoe", "iron_hoe", "diamond_hoe", "gold_hoe", "shears",
    "stick", "coal", "charcoal", "iron_ingot", "gold_ingot", "diamond",
    "redstone_dust", "lapis_lazuli", "flint", "flint_and_steel", "apple",
    "golden_apple", "bread", "raw_porkchop", "cooked_porkchop", "raw_fish",
    "cooked_fish", "mushroom_stew", "bowl", "wheat", "seeds", "sugar",
    "feather", "string", "gunpowder", "leather", "paper", "book", "painting",
    "bucket", "water_bucket", "lava_bucket", "milk_bucket", "minecart",
    "storage_minecart", "powered_minecart", "boat", "saddle", "snowball",
    "egg", "bow", "arrow", "fishing_rod", "compass", "clock", "door_item",
    "sign_item", "rail_item", "cookie", "cake_item", "glowstone_dust",
    "redstone_repeater", "record_13", "record_cat", "dye_black", "dye_red",
    "dye_green", "dye_brown", "dye_blue", "dye_purple", "dye_cyan",
    "dye_light_gray", "dye_gray", "dye_pink", "dye_lime", "dye_yellow",
    "dye_light_blue", "dye_magenta", "dye_orange", "dye_white",
]

UI = [
    "panel_dark", "panel_wood", "slot", "slot_selected", "button", "button_pressed",
    "tab", "tab_selected", "hotbar_frame", "hotbar_slot", "selection_corner",
    "health_full", "health_half", "health_empty", "armor_full", "armor_half",
    "armor_empty", "air_full", "air_empty", "loading_bar", "loading_fill",
    "craft_grid", "craft_arrow", "craft_output", "inventory_header", "menu_logo",
    "pause_mark", "cursor", "scroll_up", "scroll_down", "status_good", "status_bad",
]
PARTICLES = [
    "stone_chip", "dirt_chip", "wood_chip", "leaf_chip", "sand_grain", "gravel_chip",
    "water_drop", "water_splash", "bubble", "lava_spark", "smoke_small", "smoke_large",
    "flame_low", "flame_high", "redstone_spark", "snowflake", "heart", "star",
    "dust", "sparkle", "portal_shard", "note", "ash", "glass_shard",
]
ENVIRONMENT = [
    "sky_day", "sky_dawn", "sky_dusk", "sky_night", "sun", "moon_full",
    "moon_waning_gibbous", "moon_last_quarter", "moon_waning_crescent", "moon_new",
    "moon_waxing_crescent", "moon_first_quarter", "moon_waxing_gibbous", "cloud_white",
    "cloud_shadow", "star_field", "rain_streak", "snow_flake", "horizon_haze",
    "water_horizon", "sun_glint", "wind_leaf", "distant_mountain", "fog_band",
]
ENTITIES = [
    "pig", "cow", "sheep", "chicken", "wolf", "mooshroom", "squid", "creeper",
    "zombie", "skeleton", "spider", "cave_spider", "slime", "ghast", "zombie_pigman",
    "enderman", "silverfish", "cave_bat", "player_default", "player_hood",
]
ARMOR_MATERIALS = ["leather", "chain", "iron", "gold", "diamond"]
ARMOR_PARTS = ["helmet", "chestplate", "leggings", "boots"]
PAINTINGS = [
    "wanderer", "grazing", "sunset_road", "blue_hour", "still_water", "red_roof",
    "orchard", "distant_peak", "amber_field", "winter_window", "night_forest",
    "stone_bridge", "quiet_harbor", "wildflowers", "copper_sky", "old_tower",
    "moonlit_lake", "green_hills", "desert_gate", "rainy_lane", "white_sail",
    "deep_cavern", "autumn_maple", "cloud_island", "last_light",
]

FONT = {
    "A":("01110","10001","10001","11111","10001","10001","10001"),
    "B":("11110","10001","10001","11110","10001","10001","11110"),
    "C":("01111","10000","10000","10000","10000","10000","01111"),
    "D":("11110","10001","10001","10001","10001","10001","11110"),
    "E":("11111","10000","10000","11110","10000","10000","11111"),
    "F":("11111","10000","10000","11110","10000","10000","10000"),
    "G":("01111","10000","10000","10111","10001","10001","01111"),
    "H":("10001","10001","10001","11111","10001","10001","10001"),
    "I":("11111","00100","00100","00100","00100","00100","11111"),
    "J":("00111","00010","00010","00010","10010","10010","01100"),
    "K":("10001","10010","10100","11000","10100","10010","10001"),
    "L":("10000","10000","10000","10000","10000","10000","11111"),
    "M":("10001","11011","10101","10101","10001","10001","10001"),
    "N":("10001","11001","10101","10011","10001","10001","10001"),
    "O":("01110","10001","10001","10001","10001","10001","01110"),
    "P":("11110","10001","10001","11110","10000","10000","10000"),
    "Q":("01110","10001","10001","10001","10101","10010","01101"),
    "R":("11110","10001","10001","11110","10100","10010","10001"),
    "S":("01111","10000","10000","01110","00001","00001","11110"),
    "T":("11111","00100","00100","00100","00100","00100","00100"),
    "U":("10001","10001","10001","10001","10001","10001","01110"),
    "V":("10001","10001","10001","10001","10001","01010","00100"),
    "W":("10001","10001","10001","10101","10101","10101","01010"),
    "X":("10001","10001","01010","00100","01010","10001","10001"),
    "Y":("10001","10001","01010","00100","00100","00100","00100"),
    "Z":("11111","00001","00010","00100","01000","10000","11111"),
    "0":("01110","10001","10011","10101","11001","10001","01110"),
    "1":("00100","01100","00100","00100","00100","00100","01110"),
    "2":("01110","10001","00001","00010","00100","01000","11111"),
    "3":("11110","00001","00001","01110","00001","00001","11110"),
    "4":("00010","00110","01010","10010","11111","00010","00010"),
    "5":("11111","10000","10000","11110","00001","00001","11110"),
    "6":("01110","10000","10000","11110","10001","10001","01110"),
    "7":("11111","00001","00010","00100","01000","01000","01000"),
    "8":("01110","10001","10001","01110","10001","10001","01110"),
    "9":("01110","10001","10001","01111","00001","00001","01110"),
}
for glyph, rows in {"-":("00000","00000","00000","11111","00000","00000","00000"),
                    "+":("00000","00100","00100","11111","00100","00100","00000"),
                    ":":("00000","00100","00100","00000","00100","00100","00000"),
                    ".":("00000","00000","00000","00000","00000","00100","00100"),
                    ",":("00000","00000","00000","00000","00100","00100","01000"),
                    "!":("00100","00100","00100","00100","00100","00000","00100"),
                    "?":("01110","10001","00001","00010","00100","00000","00100"),
                    "/":("00001","00010","00010","00100","01000","01000","10000"),
                    "(":("00010","00100","01000","01000","01000","00100","00010"),
                    ")":("01000","00100","00010","00010","00010","00100","01000"),
                    "=":("00000","11111","00000","11111","00000","00000","00000"),
                    "_":("00000","00000","00000","00000","00000","00000","11111")}.items():
    FONT[glyph] = rows
FONT[" "] = ("00000",) * 7


class Sheet:
    def __init__(self, width: int, height: int):
        self.width, self.height = width, height
        self.data = bytearray(width * height * 4)

    def px(self, x: int, y: int, color: tuple[int, int, int, int]):
        if 0 <= x < self.width and 0 <= y < self.height:
            i = (y * self.width + x) * 4
            self.data[i:i+4] = bytes(color)

    def rect(self, x: int, y: int, w: int, h: int, color):
        for yy in range(max(0, y), min(self.height, y + h)):
            for xx in range(max(0, x), min(self.width, x + w)):
                self.px(xx, yy, color)

    def line(self, x0, y0, x1, y1, color):
        dx, dy = abs(x1-x0), abs(y1-y0)
        sx = 1 if x0 < x1 else -1; sy = 1 if y0 < y1 else -1
        err = dx - dy
        while True:
            self.px(x0, y0, color)
            if x0 == x1 and y0 == y1: break
            e2 = 2 * err
            if e2 > -dy: err -= dy; x0 += sx
            if e2 < dx: err += dx; y0 += sy

    def pam(self, path: Path):
        header = (f"P7\nWIDTH {self.width}\nHEIGHT {self.height}\nDEPTH 4\n"
                  "MAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n").encode("ascii")
        path.write_bytes(header + self.data)


def seed(name: str) -> int:
    return int.from_bytes(hashlib.sha256(name.encode()).digest()[:4], "little")


def alpha_tile(sheet: Sheet, index: int, cols: int, size: int = 16):
    return ((index % cols) * size, (index // cols) * size)


def paint_sprite(sheet: Sheet, x: int, y: int, name: str, size: int = 16):
    n = seed(name); colors = [(145,94,51,255),(91,121,139,255),(194,153,82,255),
        (181,55,44,255),(80,156,69,255),(220,205,158,255),(74,94,133,255)]
    c = colors[n % len(colors)]; dark = tuple(max(0,v-45) for v in c[:3]) + (255,)
    light = tuple(min(255,v+38) for v in c[:3]) + (255,)
    if name == "stick":
        # An original diagonal Beta-style twig: dark outline, brown shaft and
        # a one-pixel top highlight. This replaces the generic 8x8 material
        # square that made sticks read as plain wood chips.
        shaft = (139, 90, 43, 255)
        outline = (74, 49, 25, 255)
        highlight = (196, 143, 82, 255)
        sheet.line(x + 3, y + 12, x + 10, y + 5, outline)
        sheet.line(x + 4, y + 12, x + 11, y + 5, outline)
        sheet.line(x + 4, y + 11, x + 10, y + 5, shaft)
        sheet.line(x + 5, y + 10, x + 10, y + 5, highlight)
        sheet.px(x + 4, y + 12, outline)
        sheet.px(x + 11, y + 5, outline)
        return
    if name == "apple":
        # An original round Beta-style apple: red body, darker lower shading,
        # a pale upper-left highlight, brown stem and one green leaf.
        body = (200, 45, 45, 255)
        dark = (128, 24, 24, 255)
        light = (245, 178, 164, 255)
        stem = (101, 67, 33, 255)
        leaf = (72, 143, 52, 255)
        sheet.rect(x + 5, y + 6, 6, 6, body)
        sheet.rect(x + 5, y + 10, 6, 2, dark)
        sheet.rect(x + 4, y + 7, 1, 4, dark)
        sheet.rect(x + 11, y + 7, 1, 4, dark)
        sheet.rect(x + 5, y + 6, 3, 2, light)
        sheet.line(x + 8, y + 6, x + 8, y + 4, stem)
        sheet.px(x + 9, y + 4, leaf)
        sheet.px(x + 10, y + 5, leaf)
        return
    if "pick" in name or "axe" in name or "hoe" in name or "shovel" in name or "sword" in name or "rod" in name or name == "bow":
        for i in range(3,13): sheet.px(x+8+(i//5), y+i, dark if i%4==0 else c)
        if "pick" in name or "axe" in name or "hoe" in name:
            for xx in range(3,13): sheet.px(x+xx,y+4+(xx%3==0), light if xx%3 else c)
        elif "shovel" in name:
            sheet.rect(x+6,y+2,5,4,light); sheet.px(x+8,y+1,dark)
        elif "sword" in name:
            for i in range(7): sheet.line(x+6+i,y+2+i,x+8+i,y+2+i,light if i<2 else c)
            sheet.line(x+7,y+10,x+10,y+10,dark)
        elif name == "bow":
            sheet.line(x+5,y+2,x+3,y+7,dark); sheet.line(x+3,y+7,x+5,y+13,dark)
            sheet.line(x+5,y+2,x+5,y+13,light)
    elif any(k in name for k in ("ingot","diamond","coal","lapis","flint","dust","dye","feather","string","paper","book","seed","wheat","sugar","leather")):
        for yy in range(5,12):
            for xx in range(4,12):
                if ((xx+yy+n)%5) != 0: sheet.px(x+xx,y+yy,light if (xx+yy)%4==0 else c)
    elif any(k in name for k in ("apple","bread","pork","fish","stew","cake","cookie","egg","bucket","bowl")):
        sheet.rect(x+4,y+5,8,7,c); sheet.rect(x+5,y+4,6,8,light)
        sheet.px(x+6,y+6,dark); sheet.px(x+9,y+9,dark)
    elif any(k in name for k in ("minecart","boat","door","sign","rail","painting","compass","clock")):
        sheet.rect(x+3,y+5,10,6,dark); sheet.rect(x+4,y+6,8,4,c)
        sheet.px(x+5,y+12,dark); sheet.px(x+11,y+12,dark)
    else:
        sheet.rect(x+4,y+4,8,8,c); sheet.rect(x+5,y+5,6,2,light); sheet.px(x+10,y+10,dark)
    sheet.px(x+8,y+8,(255,255,255,255)) if n % 11 == 0 else None


def make_grid_sheet(names, cols, cell, painter):
    rows = (len(names) + cols - 1) // cols
    sheet = Sheet(cols * cell, rows * cell)
    records = []
    for i, name in enumerate(names):
        x, y = alpha_tile(sheet, i, cols, cell)
        painter(sheet, x, y, name, i)
        records.append({"name": name, "index": i, "x": x, "y": y,
                        "width": cell, "height": cell})
    return sheet, records


def ui_painter(s, x, y, name, i):
    edge=(42,38,32,255); mid=(103,83,59,255); hi=(181,149,97,255); gold=(245,203,72,255)
    s.rect(x,y,16,16,(30,28,25,0))
    if name == "panel_dark":
        s.rect(x,y,16,16,(16,26,36,255))
        s.rect(x+2,y+2,12,1,(18,29,40,255))
    elif name == "panel_wood":
        s.rect(x,y,16,16,(74,54,38,255)); s.rect(x,y+2,16,1,(90,66,44,255))
        s.rect(x,y+8,16,1,(58,44,32,255)); s.rect(x+3,y+4,1,3,(104,78,50,255))
    elif "health" in name or "armor" in name or "air" in name:
        col = (198,47,48,255) if "health" in name else (120,153,177,255)
        if "empty" in name: col=(67,62,57,255)
        s.line(x+3,y+4,x+5,y+2,col); s.line(x+5,y+2,x+8,y+5,col); s.line(x+8,y+5,x+12,y+2,col); s.line(x+12,y+2,x+14,y+4,col); s.line(x+14,y+4,x+8,y+13,col); s.line(x+8,y+13,x+3,y+4,col)
        if "half" in name: s.rect(x+8,y+5,5,6,(24,24,24,0))
    elif "slot" in name or "frame" in name or "corner" in name:
        s.rect(x,y,16,16,edge); s.rect(x+1,y+1,14,14,hi if "selected" in name else mid); s.rect(x+2,y+2,12,12,(37,34,30,255))
        if "selected" in name: s.rect(x,y,16,1,gold); s.rect(x,y+15,16,1,gold)
    elif "bar" in name:
        s.rect(x,y+4,16,8,edge); s.rect(x+1,y+5,14,6,(55,49,43,255)); s.rect(x+2,y+6,10 if "fill" in name else 2,4,(91,170,83,255))
    elif "button" in name or "tab" in name:
        s.rect(x,y+2,16,12,edge); s.rect(x+1,y+3,14,10,gold if "selected" in name else mid); s.rect(x+2,y+4,12,7,hi if "pressed" not in name else mid)
    elif name == "menu_logo":
        s.rect(x+1,y+3,14,10,(118,81,48,255)); s.rect(x+2,y+2,12,2,gold); s.rect(x+4,y+5,8,5,(65,126,65,255)); s.rect(x+4,y+10,8,3,(95,65,43,255))
    elif "status_good" == name: s.rect(x+3,y+3,10,10,(64,154,83,255)); s.line(x+5,y+8,x+7,y+10,(232,238,214,255)); s.line(x+7,y+10,x+12,y+5,(232,238,214,255))
    elif "status_bad" == name: s.rect(x+3,y+3,10,10,(169,62,52,255)); s.line(x+5,y+5,x+11,y+11,(245,220,181,255)); s.line(x+11,y+5,x+5,y+11,(245,220,181,255))
    else:
        s.rect(x,y,16,16,edge); s.rect(x+2,y+2,12,12,mid); s.line(x+3,y+4,x+12,y+4,hi)


def particle_painter(s,x,y,name,i):
    base=[(130,126,116,255),(130,85,48,255),(130,85,48,255),(106,143,75,255),(228,211,162,255),(132,126,115,255),(75,135,221,255),(96,160,232,255),(117,192,222,255),(247,117,38,255),(100,99,98,255),(142,141,138,255),(245,118,31,255),(255,189,58,255),(240,40,28,255),(222,240,251,255),(226,61,68,255),(251,218,108,255),(153,125,86,255),(244,239,190,255),(141,85,168,255),(250,227,107,255),(118,114,110,255),(201,222,231,255)][i]
    n=seed(name); cx=7+(n%3)-1; cy=7+((n>>4)%3)-1
    for yy in range(3,13):
        for xx in range(3,13):
            d=(xx-cx)**2+(yy-cy)**2
            if d < 14+(i%4)*3 and ((xx*7+yy*11+n)%5): s.px(x+xx,y+yy,base)
    if i % 4 == 0: s.line(x+2,y+8,x+13,y+8,base)


def environment_painter(s,x,y,name,i):
    skies=[(95,160,212,255),(225,137,92,255),(177,94,83,255),(18,28,63,255)]
    if name.startswith("sky_"):
        col=skies[i%4]; s.rect(x,y,16,16,col)
        for yy in range(16): s.rect(x,y+yy,16,1,tuple(min(255,c+yy//3) for c in col[:3])+(255,))
    elif "moon" in name:
        s.rect(x+4,y+3,8,10,(230,225,193,255)); s.rect(x+7,y+2,6,11,(18,28,63,255)); s.px(x+5,y+5,(188,185,166,255))
    elif name=="sun":
        s.rect(x+5,y+5,6,6,(255,226,122,255)); s.rect(x+7,y+2,2,2,(255,226,122,255)); s.rect(x+7,y+12,2,2,(255,226,122,255)); s.rect(x+2,y+7,2,2,(255,226,122,255)); s.rect(x+12,y+7,2,2,(255,226,122,255))
    elif "cloud" in name:
        c=(237,240,232,255) if "white" in name else (146,158,171,255)
        s.rect(x+3,y+7,11,5,c); s.rect(x+5,y+4,5,5,c); s.rect(x+9,y+5,4,4,c)
    elif "star" in name:
        for j in range(12): s.px(x+(j*7+i*3)%16,y+(j*11+i)%16,(205,213,221,255) if j%3 else (255,228,147,255))
    elif "rain" in name:
        for j in range(5): s.line(x+j*3,y+2,x+j*3-2,y+9,(125,179,220,255))
    elif "snow" in name:
        for j in range(4): s.line(x+4+j*2,y+4,x+4+j*2,y+12,(244,248,255,255)); s.line(x+3+j*2,y+7,x+5+j*2,y+7,(244,248,255,255))
    elif "mountain" in name:
        s.rect(x,y,16,16,(132,169,193,255)); s.line(x+1,y+13,x+7,y+4,(92,121,133,255)); s.line(x+7,y+4,x+15,y+13,(92,121,133,255)); s.rect(x+6,y+7,3,2,(231,230,214,255))
    else:
        s.rect(x,y,16,16,(101,149,181,255)); s.rect(x,y+11,16,5,(72,112,154,255)); s.line(x+1,y+10,x+14,y+10,(188,205,209,255))


def font_sheet():
    glyphs=[chr(i) for i in range(32,127)]
    sheet=Sheet(16*8,6*8)
    records=[]
    renderer=(ROOT/"src/renderer/voxel_renderer.c").read_text(encoding="utf-8")
    match=re.search(r"glyphs\[44\]\[5\]\s*=\s*\{(.*?)\n\s*\};",renderer,re.S)
    if not match: raise RuntimeError("could not find the embedded renderer font")
    rows=[list(map(int,re.findall(r"\d+",row)))
          for row in re.findall(r"\{([^{}]*)\}",match.group(1))]
    if len(rows)!=44 or any(len(row)!=5 for row in rows):
        raise RuntimeError("embedded renderer font table has unexpected shape")
    supported="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ[]><-./+"
    glyph_map={ch:rows[i] for i,ch in enumerate(supported)}
    glyph_map[":"]=[0,2,0,2,0]
    glyph_map["*"]=[0,3,3,0,0]
    glyph_map["?"]=[7,1,2,0,2]
    glyph_map["!"]=[2,2,2,0,2]
    glyph_map["("]=[1,2,2,2,1]
    glyph_map[")"]=[4,2,2,2,4]
    glyph_map[","]=[0,0,0,2,4]
    glyph_map["="]=[0,7,0,7,0]
    glyph_map["_"]=[0,0,0,0,7]
    for i,ch in enumerate(glyphs):
        x,y=alpha_tile(sheet,i,16,8)
        pattern=glyph_map.get(ch.upper(),glyph_map["?"])
        if ch==" ": pattern=[0]*5
        for gy,row in enumerate(pattern):
            for gx in range(3):
                if row & (1 << (2-gx)):
                    sheet.px(x+2+gx,y+1+gy,(229,224,204,255))
        records.append({"name":f"U+{ord(ch):04X}","character":ch,"index":i,"x":x,"y":y,"width":8,"height":8,"glyph_source":ch.upper() if ch.upper() in glyph_map else "?","fallback":ch!=" " and ch.upper() not in glyph_map})
    return sheet,records


def painting_painter(s,x,y,name,i):
    palettes=[(47,73,87,255),(69,111,103,255),(161,93,66,255),(212,171,104,255),(203,194,156,255)]
    a=palettes[i%5]; b=palettes[(i+2)%5]; c=palettes[(i+3)%5]
    s.rect(x,y,32,32,(30,31,34,255)); s.rect(x+2,y+2,28,28,(24,28,32,255))
    horizon=13+(i%7)-3
    for yy in range(4,30):
        col=a if yy<horizon else b
        s.rect(x+3,y+yy,26,1,tuple(min(255,k+yy//5) for k in col[:3])+(255,))
    # Landscape motif with a unique, stable silhouette per painting.
    n=seed(name); peak=7+(n%15)
    for xx in range(4,29):
        top=peak+((xx*7+n)>>2)%6
        s.rect(x+xx,y+top,1,30-top,c if xx%3 else a)
    if i%3==0:
        s.rect(x+8,y+8,15,13,(130,58,49,255)); s.rect(x+10,y+10,11,11,(218,186,124,255)); s.rect(x+14,y+12,3,9,(77,61,48,255))
    else:
        for j in range(5): s.rect(x+5+j*5,y+22+(j%2),3,4,(40,68,48,255))
    s.rect(x+1,y+1,30,1,(180,142,84,255)); s.rect(x+1,y+30,30,1,(180,142,84,255))


def skin_sheet(names, cols=4, cell_w=64, cell_h=32, armor=False):
    rows=(len(names)+cols-1)//cols; sheet=Sheet(cols*cell_w,rows*cell_h); records=[]
    for i,name in enumerate(names):
        x,y=alpha_tile(sheet,i,cols,cell_w) if cell_h==cell_w else ((i%cols)*cell_w,(i//cols)*cell_h)
        n=seed(name); palette=[(126,76,48,255),(109,151,74,255),(151,107,82,255),(211,186,137,255),(76,95,132,255),(166,173,171,255),(115,73,144,255)]
        base=palette[n%len(palette)]; dark=tuple(max(0,v-35) for v in base[:3])+(255,); hi=tuple(min(255,v+30) for v in base[:3])+(255,)
        # Legacy 64x32 UV islands: head, torso, arms and legs are distinct patches.
        if armor:
            sheet.rect(x+1,y+1,14,8,base); sheet.rect(x+17,y+1,14,12,base)
            sheet.rect(x+33,y+1,14,12,dark); sheet.rect(x+49,y+1,14,8,base)
            sheet.rect(x+17,y+15,14,8,hi); sheet.rect(x+33,y+15,14,8,hi)
        else:
            sheet.rect(x+1,y+1,14,8,base); sheet.rect(x+17,y+1,14,12,base)
            sheet.rect(x+33,y+1,14,12,dark); sheet.rect(x+49,y+1,14,8,base)
            sheet.rect(x+17,y+15,14,8,hi); sheet.rect(x+33,y+15,14,8,dark)
            # Eyes/muzzle or creature marking on head face island.
            sheet.px(x+5,y+5,(238,232,211,255)); sheet.px(x+11,y+5,(238,232,211,255))
            sheet.px(x+6,y+5,(32,39,41,255)); sheet.px(x+12,y+5,(32,39,41,255))
            if "sheep" in name: sheet.rect(x+3,y+8,10,1,(218,212,190,255))
            if "creeper" in name: sheet.rect(x+5,y+7,8,3,(43,71,39,255))
        records.append({"name":name,"index":i,"x":x,"y":y,"width":cell_w,"height":cell_h})
    return sheet,records


def write_catalog(out_dir: Path = OUT):
    out_dir.mkdir(parents=True,exist_ok=True)
    sheets={}; family_records={}
    for family,names,cols,painter in [
        ("items",ITEMS,16,paint_sprite),("ui",UI,8,ui_painter),
        ("particles",PARTICLES,8,particle_painter),
        ("environment",ENVIRONMENT,8,environment_painter),
        ("paintings",PAINTINGS,5,painting_painter)]:
        cell=32 if family=="paintings" else 16
        sheet,records=make_grid_sheet(names,cols,cell,painter)
        sheets[family]=sheet; family_records[family]=records
    sheets["font"],family_records["font"]=font_sheet()
    sheets["entities"],family_records["entities"]=skin_sheet(ENTITIES)
    armor_names=[f"{material}_{part}" for material in ARMOR_MATERIALS for part in ARMOR_PARTS]
    sheets["armor"],family_records["armor"]=skin_sheet(armor_names)

    block_text=(ROOT/"src/game/game.h").read_text(encoding="utf-8")
    block_pairs=re.findall(r"^\s*(BLOCK_[A-Z0-9_]+)\s*=\s*(\d+)",block_text,re.M)
    block_map={int(value):name.removeprefix("BLOCK_").lower()
               for name,value in block_pairs if name != "BLOCK_COUNT"}
    block_map.pop(0, None)  # AIR is the transparent background, not a texture.
    block_tiles={i:i for i in block_map if i>=12}
    block_tiles.update({1:0,2:2,3:3,4:4,5:6,6:7,7:8,8:9,9:10,10:10,11:11,97:110,98:124,99:122,100:125,
                        101:45})  # nether brick wears the bricks tile, see tile_for_block
    block_records=[]
    for block_id,name in sorted(block_map.items()):
        block_records.append({"name":name,"beta_internal_id":block_id,"sheet":"../minenano-atlas.ppm",
            "tile":block_tiles.get(block_id,block_id),"status":"connected_existing_renderer",
            "renderer":"tile_for_block / shade_hit"})
    face_resources={
        97:"sandstone_top",98:"sandstone_bottom",99:"crafting_table_top",
        100:"crafting_table_side",101:"furnace_top",102:"furnace_side",
        103:"furnace_front",104:"lit_furnace_side",105:"lit_furnace_front",
        106:"pumpkin_top",107:"pumpkin_side",108:"jack_o_lantern_front",
        109:"dispenser_front",110:"birch_bark",111:"birch_log_top",
        122:"spruce_bark",123:"spruce_log_top",124:"birch_leaves",
        125:"spruce_leaves",126:"grass_fringe_mask",127:"cactus_top"}
    block_records.extend({"name":name,"tile":tile,"sheet":"../minenano-atlas.ppm",
        "x":(tile%8)*16,"y":(tile//8)*16,"width":16,"height":16,
        "status":"connected_existing_renderer_face_or_mask",
        "renderer":"tile_for_block / atlas_alpha"}
        for tile,name in face_resources.items())
    block_records.extend({"name":f"mining_crack_{stage}","tile":112+stage,
        "sheet":"../minenano-atlas.ppm","x":((112+stage)%8)*16,
        "y":((112+stage)//8)*16,"width":16,"height":16,
        "status":"connected_existing_renderer","renderer":"shade_hit"}
        for stage in range(10))
    block_records.extend({"name":name,"tile":tile,"sheet":"../minenano-atlas.ppm",
        "x":(tile%8)*16,"y":(tile//8)*16,"width":16,"height":16,
        "status":"connected_existing_renderer","renderer":"draw_item_icon / draw_break_particles"}
        for tile,name in ((58,"pickaxe_sprite"),(61,"axe_sprite"),(62,"shovel_sprite"),
                          (86,"sword_sprite"),(91,"smoke_sprite")))

    families=[{"name":"blocks","sheet":"../minenano-atlas.ppm","format":"PAM-RGBA","width":128,"height":256,"tile_size":16,"bytes_rgba":131072,"status":"connected_existing_renderer","load_policy":"always_existing_world_atlas","records":block_records}]
    connected = {
        "items": {"coal", "diamond", "redstone_dust", "lapis_lazuli",
                  "iron_ingot", "gold_ingot", "stick", "flint", "apple"},
        "ui": {"panel_dark", "slot", "slot_selected", "button_pressed"},
        "particles": {"stone_chip", "dirt_chip", "wood_chip", "leaf_chip",
                       "sand_grain", "gravel_chip"},
        "environment": {"sun"},
    }
    runtime_families = {"items", "ui", "font", "particles", "environment"}
    for family,sheet in sheets.items():
        filename=f"minenano-{family}.pam"; sheet.pam(out_dir/filename)
        status=("partially_connected_optional_renderer_pending_rg_nano_measurement"
                if family in runtime_families else
                "catalog_only_no_current_renderer_feature")
        load_policy=("opt_in_lazy_load_pending_rg_nano_device_gate"
                     if family in runtime_families else
                     "catalog_only_not_loaded_by_runtime")
        records=[]
        for rec in family_records[family]:
            connected_record=rec["name"] in connected.get(family,set())
            if family=="font":
                ch=rec["character"]
                connected_record=ch not in {" ",":","*"} and ch.upper()==ch
            record_status=("connected_optional_renderer_pending_rg_nano_measurement"
                           if connected_record else
                           "catalog_only_no_current_renderer_hook")
            records.append({**rec,"sheet":filename,"status":record_status})
        families.append({"name":family,"sheet":filename,"format":"PAM-RGBA",
            "width":sheet.width,"height":sheet.height,"bytes_rgba":len(sheet.data),
            "status":status,"load_policy":load_policy,
            "records":records})
    catalog={"schema_version":1,"art_direction":"original 16-bit-era pixel-art grammar; no extracted or copied game assets",
        "source":"scripts/generate_visual_catalog.py","runtime_gate":"New sheets are catalog assets only until RG Nano memory and frame cost are measured.","families":families}
    raw=(json.dumps(catalog,indent=2,ensure_ascii=False,sort_keys=True)+"\n").encode("utf-8")
    (out_dir/"catalog.json").write_bytes(raw)
    print(f"Generated {len(families)} families and {sum(len(f['records']) for f in families)} catalog records in {out_dir}")


if __name__=="__main__":
    write_catalog()
