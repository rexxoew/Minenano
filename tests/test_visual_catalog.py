"""Determinism, layout and resource coverage checks for the original art catalog."""
from __future__ import annotations

import json
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import generate_visual_catalog as gen  # noqa: E402


def read_pam(path: Path):
    data = path.read_bytes()
    header, pixels = data.split(b"ENDHDR\n", 1)
    fields = dict(line.split(b" ", 1) for line in header.splitlines()[1:])
    width, height, depth = (int(fields[key]) for key in (b"WIDTH", b"HEIGHT", b"DEPTH"))
    assert depth == 4, f"{path.name}: expected RGBA, got DEPTH={depth}"
    assert len(pixels) == width * height * depth, f"{path.name}: invalid byte count"
    return width, height, pixels


def check() -> None:
    with tempfile.TemporaryDirectory(prefix="minenano-catalog-") as temp:
        root = Path(temp)
        first, second = root / "first", root / "second"
        gen.write_catalog(first)
        gen.write_catalog(second)
        files1 = {p.name: p.read_bytes() for p in first.iterdir()}
        files2 = {p.name: p.read_bytes() for p in second.iterdir()}
        assert files1 == files2, "catalog generation is not byte-deterministic"

        catalog = json.loads(files1["catalog.json"])
        families = {family["name"]: family for family in catalog["families"]}
        expected = {"blocks", "items", "ui", "particles", "environment",
                    "font", "paintings", "entities", "armor"}
        assert set(families) == expected, f"family coverage mismatch: {families.keys()}"
        runtime_families = {"items", "ui", "particles", "environment", "font"}
        for name, family in families.items():
            if name == "blocks":
                assert family["status"] == "connected_existing_renderer"
                assert family["load_policy"] == "always_existing_world_atlas"
            elif name in runtime_families:
                assert family["status"] == \
                    "partially_connected_optional_renderer_pending_rg_nano_measurement"
                assert family["load_policy"] == \
                    "opt_in_lazy_load_pending_rg_nano_device_gate"
            else:
                assert family["status"] == \
                    "catalog_only_no_current_renderer_feature"
                assert family["load_policy"] == \
                    "catalog_only_not_loaded_by_runtime"

        block_header = (ROOT / "src/game/game.h").read_text(encoding="utf-8")
        expected_ids = {int(value) for name, value in re.findall(
            r"^\s*(BLOCK_[A-Z0-9_]+)\s*=\s*(\d+)", block_header, re.M)
            if name not in {"BLOCK_AIR", "BLOCK_COUNT"}}
        block_records = families["blocks"]["records"]
        found_ids = {record["beta_internal_id"] for record in block_records
                     if "beta_internal_id" in record}
        assert found_ids == expected_ids, "block registry does not cover game.h"

        record_count = 0
        for family in families.values():
            sheet_path = (ROOT / "assets" / "visual_catalog" / family["sheet"]
                          if family["name"] != "blocks" else ROOT / "assets" / "minenano-atlas.ppm")
            if family["name"] != "blocks":
                sheet_path = first / family["sheet"]
            width, height, pixels = read_pam(sheet_path)
            assert (width, height) == (family["width"], family["height"]), family["name"]
            assert family["bytes_rgba"] == width * height * 4
            for record in family["records"]:
                record_count += 1
                assert record["status"] in {
                    "connected_existing_renderer",
                    "connected_existing_renderer_face_or_mask",
                    "catalog_only_no_current_renderer_hook",
                    "connected_optional_renderer_pending_rg_nano_measurement",
                }, (family["name"], record["name"], record["status"])
                x = record["x"] if "x" in record else (record["tile"] % 8) * 16
                y = record["y"] if "y" in record else (record["tile"] // 8) * 16
                w = record.get("width", 16)
                h = record.get("height", 16)
                assert 0 <= x < width and 0 <= y < height
                assert x + w <= width and y + h <= height, (family["name"], record["name"])
                if family["name"] != "blocks":
                    assert record["sheet"] == family["sheet"]
                    alpha = [pixels[((yy * width + xx) * 4) + 3]
                             for yy in range(y, y + h) for xx in range(x, x + w)]
                    if not (family["name"] == "font" and record.get("character") == " "):
                        assert max(alpha) > 0, (family["name"], record["name"], "empty texture")
                    assert set(alpha) <= {0, 255}, (family["name"], record["name"], "non-binary alpha")

        assert len(families["items"]["records"]) >= 80
        assert len(families["paintings"]["records"]) == 25
        assert len(families["entities"]["records"]) >= 18
        assert len(families["armor"]["records"]) == 20
        assert len(families["font"]["records"]) == 95
        expected_connected = {
            "items": {"coal", "diamond", "redstone_dust", "lapis_lazuli",
                       "iron_ingot", "gold_ingot", "stick", "flint", "apple"},
            "ui": {"panel_dark", "slot", "slot_selected", "button_pressed"},
            "particles": {"stone_chip", "dirt_chip", "wood_chip", "leaf_chip",
                           "sand_grain", "gravel_chip"},
            "environment": {"sun"},
        }
        for name, expected_names in expected_connected.items():
            connected = {record["name"] for record in families[name]["records"]
                         if record["status"] ==
                         "connected_optional_renderer_pending_rg_nano_measurement"}
            assert connected == expected_names, (name, connected)
        font_connected = [record for record in families["font"]["records"]
                          if record["status"] ==
                          "connected_optional_renderer_pending_rg_nano_measurement"]
        assert len(font_connected) == 66
        assert "until RG Nano memory and frame cost are measured" in catalog["runtime_gate"]
        total_bytes = sum(family["bytes_rgba"] for family in families.values())
        print(f"visual catalog passed: {record_count} records, "
              f"{len(families)} families, {total_bytes:,} RGBA bytes; deterministic")


if __name__ == "__main__":
    check()
