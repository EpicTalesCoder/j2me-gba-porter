#!/usr/bin/env python3
"""
Generate a pre-baked Vietnamese 4bpp bitmap font for Butano from resources/ui.ttf:

  graphics/vn_font.bmp + graphics/vn_font.json   -> bn::sprite_items::vn_font (a vertical strip of
                                                    8x16 glyph frames, like Butano's own
                                                    common/graphics/common_variable_8x16_font)
  src/gba_engine/GbaFontGlyphs.inc               -> sorted constexpr gba_engine::FontGlyph table
                                                    (codepoint, tileIndex, advanceWidth, glyphWidth)

Why offline pre-baking?
  GBA has a 16.78 MHz ARM7TDMI with no FPU and 256 KiB EWRAM; runtime FreeType/TTF
  rasterization is infeasible. Pre-baking ASCII + all 134 Vietnamese precomposed letters
  (a ă â e ê i o ô ơ u ư y with 5 tone marks + đ, upper and lower case) into 4bpp sprite frames
  gives O(log N) glyph lookup with zero heap allocation.

Butano rules honoured (butano/tools/butano_graphics_tool.py, bmp.py):
  - json {"type": "sprite", "bpp_mode": "bpp_4", "height": <tile height>}: a sprite_item, which is what
    GbaGraphics::drawSprite / GbaBitmapFont::drawChar take (GbaSpriteRef = const bn::sprite_item*);
    tileIndex = graphics index of that sprite item.
  - tile size must be a legal OBJ shape (8x8, 8x16, 16x16, 8x32, 16x32, ...).
  - uncompressed 4bpp BMP, 40-byte header, 16-colour palette, index 0 = transparent (#FF00FF).

Usage in game code (after `#include "gba_engine/GbaBitmapFont.hpp"`):
  #include "bn_sprite_items_vn_font.h"
  #include "gba_engine/GbaFontGlyphs.inc"
  gba_engine::GbaBitmapFont::registerGlyphTable(kGbaFontGlyphs, kGbaFontGlyphCount, kGbaFontLineHeight);
  gba_engine::GbaBitmapFont::setTileSize(kGbaFontTileWidth, kGbaFontTileHeight);
  gba_engine::GbaBitmapFont::drawUtf8(gfx, &bn::sprite_items::vn_font, "Xin chào", x, y, LEFT | TOP);
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
import unicodedata
from pathlib import Path
from typing import Optional

try:
    from PIL import Image, ImageDraw, ImageFont

    HAS_PIL = True
except ImportError:
    Image = None  # type: ignore[assignment]
    ImageDraw = None  # type: ignore[assignment]
    ImageFont = None  # type: ignore[assignment]
    HAS_PIL = False

TRANS_RGB = (255, 0, 255)  # #FF00FF transparent index 0

# Legal Butano/GBA OBJ shapes (bn::sprite_shape_size).
VALID_SPRITE_SHAPES = {
    (8, 8), (16, 16), (32, 32), (64, 64),
    (16, 8), (32, 8), (32, 16), (64, 32),
    (8, 16), (8, 32), (16, 32), (32, 64),
}

VIETNAMESE_BASES = "aăâeêioôơuưy"
TONE_MARKS = ("\u0301", "\u0300", "\u0309", "\u0303", "\u0323")  # sắc, huyền, hỏi, ngã, nặng


def _build_vietnamese_lower() -> str:
    """Base vowels with diacritics (ă â ê ô ơ ư), every tone-marked form, and đ (67 letters)."""
    out = []
    for base in VIETNAMESE_BASES:
        if base not in "aeiouy":
            out.append(base)  # ă â ê ô ơ ư themselves (plain a e i o u y are ASCII)
        for tone in TONE_MARKS:
            ch = unicodedata.normalize("NFC", base + tone)
            if len(ch) != 1:
                raise RuntimeError(f"No precomposed form for {base!r}+{tone!r}")
            out.append(ch)
    out.append("đ")
    return "".join(out)


VIETNAMESE_LOWER = _build_vietnamese_lower()
VIETNAMESE_UPPER = VIETNAMESE_LOWER.upper()
assert len(VIETNAMESE_LOWER) == 67 and len(VIETNAMESE_UPPER) == 67
assert all(len(c) == 1 for c in VIETNAMESE_UPPER)


def build_uppercase_fallback_map() -> list[tuple[int, int]]:
    """Uppercase Vietnamese -> lowercase precomposed letter (keeps tone marks; same rule as
    GbaBitmapFont::vietnameseFallback, used when --no-uppercase-accents omits the capitals)."""
    pairs = [(ord(up), ord(lo)) for up, lo in zip(VIETNAMESE_UPPER, VIETNAMESE_LOWER)]
    pairs.sort(key=lambda item: item[0])
    return pairs


def build_charset(include_uppercase_accents: bool) -> list[int]:
    cps = list(range(0x0020, 0x007F))  # Printable ASCII
    for ch in VIETNAMESE_LOWER:
        cps.append(ord(ch))
    if include_uppercase_accents:
        for ch in VIETNAMESE_UPPER:
            cps.append(ord(ch))
    return sorted(set(cps))


def write_4bpp_bmp(path: Path, width: int, height: int, indices: list[int], palette: list[tuple[int, int, int]]) -> None:
    pal_padded = list(palette[:16])
    while len(pal_padded) < 16:
        pal_padded.append((0, 0, 0))

    color_table = bytearray()
    for r, g, b in pal_padded:
        color_table.extend((b & 0xFF, g & 0xFF, r & 0xFF, 0))

    row_raw = (width + 1) // 2
    row_stride = (row_raw + 3) & ~3
    pad_len = row_stride - row_raw

    pixel_data = bytearray()
    for y in range(height - 1, -1, -1):
        row_start = y * width
        for x in range(0, width, 2):
            hi = indices[row_start + x] & 0x0F
            lo = (indices[row_start + x + 1] & 0x0F) if (x + 1 < width) else 0
            pixel_data.append((hi << 4) | lo)
        if pad_len:
            pixel_data.extend(b"\x00" * pad_len)

    header_size = 14 + 40 + len(color_table)
    file_size = header_size + len(pixel_data)
    file_hdr = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, header_size)
    info_hdr = struct.pack(
        "<IiiHHIIiiII",
        40,
        width,
        height,
        1,
        4,
        0,
        len(pixel_data),
        2835,
        2835,
        16,
        16,
    )
    path.write_bytes(file_hdr + info_hdr + color_table + pixel_data)


def glyph_vertical_extent(font: "ImageFont.FreeTypeFont", charset: list[int]) -> tuple[int, int]:
    """(min top, max bottom) of all glyph boxes relative to the draw origin (ascender line)."""
    tops = []
    bottoms = []
    for cp in charset:
        ch = chr(cp)
        if ch == " ":
            continue
        box = font.getbbox(ch)
        if box is None:
            continue
        tops.append(box[1])
        bottoms.append(box[3])
    return (min(tops), max(bottoms)) if tops else (0, 0)


def mask_signature(font: "ImageFont.FreeTypeFont", ch: str) -> Optional[tuple[tuple[int, int], bytes]]:
    if not hasattr(font, "getmask"):
        return None
    mask = font.getmask(ch)
    return (mask.size, bytes(mask))


def render_glyph_tile(
    font: "ImageFont.FreeTypeFont",
    ch: str,
    tile_w: int,
    tile_h: int,
    y_off: int,
    shadow: bool,
) -> tuple[list[int], int, int, bool]:
    """Render one character into a tile_w x tile_h 4bpp index buffer.
    Returns (indices, advance, visible width, clipped_vertically)."""
    margin = tile_h  # render below a margin so ink above row 0 is detectable instead of silently lost
    canvas_w = max(tile_w * 3, 32)
    canvas_h = margin + max(tile_h * 3, 48)
    tmp = Image.new("L", (canvas_w, canvas_h), 0)
    draw = ImageDraw.Draw(tmp)

    bbox = draw.textbbox((0, 0), ch, font=font)
    raw_w = max(0, bbox[2] - bbox[0])
    # Shift so the left ink edge starts at x=0 and the tallest stacked diacritic stays inside the tile.
    draw.text((-bbox[0], margin + y_off), ch, fill=255, font=font)

    ink = tmp.getbbox()
    clipped = bool(ink) and (ink[1] < margin or ink[3] > margin + tile_h)

    # Squeeze horizontally if the glyph is wider than the tile (e.g. 'W', 'M' at large sizes).
    crop_w = max(tile_w, raw_w)
    glyph_crop = tmp.crop((0, margin, crop_w, margin + tile_h))
    if crop_w > tile_w:
        glyph_crop = glyph_crop.resize((tile_w, tile_h), Image.Resampling.BILINEAR)
        vis_w = tile_w
    else:
        vis_w = raw_w

    pix = glyph_crop.tobytes()
    tile = [0] * (tile_w * tile_h)
    for y in range(tile_h):
        for x in range(tile_w):
            v = pix[y * tile_w + x]
            if v >= 160:
                tile[y * tile_w + x] = 1
            elif v >= 72:
                tile[y * tile_w + x] = 2

    if shadow:
        for y in range(tile_h - 1, 0, -1):
            for x in range(tile_w - 1, 0, -1):
                idx = y * tile_w + x
                if tile[idx] == 0 and tile[(y - 1) * tile_w + (x - 1)] in (1, 2):
                    tile[idx] = 3

    if ch == " ":
        advance = max(3, tile_w // 2)
        vis_w = 0
    else:
        advance = min(tile_w, max(2, vis_w + 1))

    return tile, advance, vis_w, clipped


def format_glyph_inc(
    entries: list[tuple[int, int, int, int]],
    fallback_map: list[tuple[int, int]],
    tile_w: int,
    tile_h: int,
    line_h: int,
    bmp_rel_name: str,
) -> str:
    sprite_name = Path(bmp_rel_name).stem
    lines: list[str] = [
        "// Auto-generated by resources/gen_vn_font_gba.py - DO NOT EDIT MANUALLY.",
        f"// Atlas: graphics/{bmp_rel_name} -> bn::sprite_items::{sprite_name} "
        f"({tile_w}x{tile_h} 4bpp frames, {len(entries)} glyphs; tileIndex = sprite graphics index)",
        "// Include after \"gba_engine/GbaBitmapFont.hpp\" (one translation unit) and register via:",
        "//   gba_engine::GbaBitmapFont::registerGlyphTable(kGbaFontGlyphs, kGbaFontGlyphCount, kGbaFontLineHeight);",
        "//   gba_engine::GbaBitmapFont::setTileSize(kGbaFontTileWidth, kGbaFontTileHeight);",
        "// Or define GBA_FONT_GLYPHS_STANDALONE before including it without GbaBitmapFont.hpp.",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "#ifdef GBA_FONT_GLYPHS_STANDALONE",
        "namespace gba_engine {",
        "struct FontGlyph {",
        "    char16_t codepoint = 0;",
        "    std::uint16_t tileIndex = 0;",
        "    std::uint8_t advanceWidth = 6;",
        "    std::uint8_t glyphWidth = 6;",
        "};",
        "} // namespace gba_engine",
        "#endif",
        "",
        "struct GbaGlyphFallback {",
        "    char16_t codepoint;",
        "    char16_t fallbackCodepoint;",
        "};",
        "",
        f"static constexpr int kGbaFontTileWidth = {tile_w};",
        f"static constexpr int kGbaFontTileHeight = {tile_h};",
        f"static constexpr int kGbaFontLineHeight = {line_h};",
        f"static constexpr std::size_t kGbaFontGlyphCount = {len(entries)}u;",
        "",
        "// Sorted by codepoint (binary-searched by GbaBitmapFont). Fields: codepoint, tileIndex, advanceWidth, glyphWidth.",
        "static constexpr gba_engine::FontGlyph kGbaFontGlyphs[] = {",
    ]

    for cp, tile_idx, adv, vis_w in entries:
        ch = chr(cp)
        if 0x21 <= cp <= 0x7E and ch != "\\":
            comment = ch
        elif cp == 0x20:
            comment = "space"
        elif cp > 0x7E:
            comment = f"{ch} U+{cp:04X}"
        else:
            comment = f"U+{cp:04X}"
        lines.append(
            f"    {{ static_cast<char16_t>(0x{cp:04X}u), {tile_idx:3d}u, {adv:2d}u, {vis_w:2d}u }}, // {comment}"
        )

    lines.append("};")
    lines.append("static_assert(sizeof(kGbaFontGlyphs) / sizeof(kGbaFontGlyphs[0]) == kGbaFontGlyphCount);")
    lines.append("")
    lines.append("// Uppercase Vietnamese -> lowercase precomposed (tone marks kept), mirrors GbaBitmapFont::vietnameseFallback.")
    lines.append(f"static constexpr std::size_t kGbaFontFallbackCount = {len(fallback_map)}u;")
    lines.append("static constexpr GbaGlyphFallback kGbaFontUppercaseFallback[] = {")
    for cp, fb in fallback_map:
        lines.append(f"    {{ static_cast<char16_t>(0x{cp:04X}u), static_cast<char16_t>(0x{fb:04X}u) }}, // {chr(cp)} -> {chr(fb)}")
    lines.append("};")
    lines.append("")
    lines.extend(
        [
            "static constexpr char16_t foldVietnameseUppercase(char16_t cp) {",
            "    std::size_t lo = 0;",
            "    std::size_t hi = kGbaFontFallbackCount;",
            "    while (lo < hi) {",
            "        const std::size_t mid = lo + ((hi - lo) >> 1);",
            "        const char16_t key = kGbaFontUppercaseFallback[mid].codepoint;",
            "        if (key == cp) {",
            "            return kGbaFontUppercaseFallback[mid].fallbackCodepoint;",
            "        }",
            "        if (key < cp) {",
            "            lo = mid + 1;",
            "        } else {",
            "            hi = mid;",
            "        }",
            "    }",
            "    return cp;",
            "}",
            "",
            "static constexpr const gba_engine::FontGlyph* findGbaFontGlyphExact(char16_t cp) {",
            "    std::size_t lo = 0;",
            "    std::size_t hi = kGbaFontGlyphCount;",
            "    while (lo < hi) {",
            "        const std::size_t mid = lo + ((hi - lo) >> 1);",
            "        const char16_t key = kGbaFontGlyphs[mid].codepoint;",
            "        if (key == cp) {",
            "            return &kGbaFontGlyphs[mid];",
            "        }",
            "        if (key < cp) {",
            "            lo = mid + 1;",
            "        } else {",
            "            hi = mid;",
            "        }",
            "    }",
            "    return nullptr;",
            "}",
            "",
            "static constexpr const gba_engine::FontGlyph* findGbaFontGlyph(char16_t cp) {",
            "    if (const gba_engine::FontGlyph* direct = findGbaFontGlyphExact(cp)) {",
            "        return direct;",
            "    }",
            "    const char16_t folded = foldVietnameseUppercase(cp);",
            "    if (folded != cp) {",
            "        if (const gba_engine::FontGlyph* fb = findGbaFontGlyphExact(folded)) {",
            "            return fb;",
            "        }",
            "    }",
            "    if (const gba_engine::FontGlyph* q = findGbaFontGlyphExact(u'?')) {",
            "        return q;",
            "    }",
            "    return &kGbaFontGlyphs[0];",
            "}",
            "",
        ]
    )
    return "\n".join(lines)


def parse_args(argv: list[str]) -> argparse.Namespace:
    script_dir = Path(__file__).resolve().parent
    p = argparse.ArgumentParser(
        description="Generate pre-baked 4bpp Vietnamese bitmap font (.bmp + Butano sprite .json + GbaFontGlyphs.inc)."
    )
    p.add_argument("--project-dir", default=".", help="Target GBA project root (default: current directory)")
    p.add_argument("--ttf", default=str(script_dir / "ui.ttf"), help="Source TrueType font path (default: resources/ui.ttf)")
    p.add_argument("--font-size", type=int, default=8,
                   help="Pixel size for TTF rasterization (default: 8; its stacked diacritics need a 16 px tile)")
    p.add_argument("--tile-width", type=int, default=8,
                   help="Glyph frame width in pixels (default: 8). Width x height must be a legal GBA sprite shape")
    p.add_argument("--tile-height", type=int, default=16,
                   help="Glyph frame height in pixels (default: 16; 8 only with a smaller --font-size)")
    p.add_argument("--line-height", type=int, default=12,
                   help="Logical line advance height in pixels emitted in GbaFontGlyphs.inc (default: 12)")
    p.add_argument("--baseline-y", type=int, default=None,
                   help="Vertical draw offset of the font origin inside the tile (default: auto, so the tallest "
                        "stacked diacritic starts at row 0)")
    p.add_argument("--shadow", action="store_true",
                   help="Add 1px dark drop-shadow (palette index 3) for readability over bright backgrounds")
    p.add_argument("--no-uppercase-accents", action="store_true",
                   help="Omit the 67 precomposed uppercase Vietnamese glyphs (runtime falls back to the lowercase form)")
    p.add_argument("--out-bmp", default=None, help="Output 4bpp BMP path (default: <project-dir>/graphics/vn_font.bmp)")
    p.add_argument("--out-json", default=None, help="Output Butano JSON path (default: <out-bmp> with .json)")
    p.add_argument("--out-inc", default=None,
                   help="Output C++ constexpr glyph table path (default: <project-dir>/src/gba_engine/GbaFontGlyphs.inc)")
    p.add_argument("--dry-run", action="store_true", help="Report glyph count and VRAM estimate without writing output files")
    return p.parse_args(argv)


def main(argv: Optional[list[str]] = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    if (args.tile_width, args.tile_height) not in VALID_SPRITE_SHAPES:
        legal = ", ".join(f"{w}x{h}" for w, h in sorted(VALID_SPRITE_SHAPES))
        print(f"[ERROR] {args.tile_width}x{args.tile_height} is not a legal GBA sprite shape ({legal}).", file=sys.stderr)
        return 1
    if args.font_size <= 0 or args.line_height <= 0:
        print("[ERROR] --font-size and --line-height must be positive.", file=sys.stderr)
        return 1

    proj_dir = Path(args.project_dir).resolve()
    ttf_path = Path(args.ttf).resolve()
    out_bmp = Path(args.out_bmp).resolve() if args.out_bmp else proj_dir / "graphics" / "vn_font.bmp"
    out_json = Path(args.out_json).resolve() if args.out_json else out_bmp.with_suffix(".json")
    out_inc = Path(args.out_inc).resolve() if args.out_inc else proj_dir / "src" / "gba_engine" / "GbaFontGlyphs.inc"

    stem = out_bmp.stem
    if out_bmp.suffix.lower() != ".bmp" or not stem or not ("a" <= stem[0] <= "z") or \
            any(c not in "abcdefghijklmnopqrstuvwxyz0123456789_" for c in stem):
        print(f"[ERROR] Butano needs graphics names like [a-z][a-z0-9_]*.bmp, got '{out_bmp.name}'.", file=sys.stderr)
        return 1
    if out_json.stem != stem or out_json.parent != out_bmp.parent:
        print("[ERROR] --out-json must sit next to --out-bmp with the same name (Butano pairs <name>.bmp/<name>.json).",
              file=sys.stderr)
        return 1

    include_upper = not args.no_uppercase_accents
    charset = build_charset(include_upper)
    fallback_map = build_uppercase_fallback_map()
    bytes_per_tile = (args.tile_width * args.tile_height) // 2
    total_rom_bytes = len(charset) * bytes_per_tile

    if args.dry_run:
        print(
            f"[DRY-RUN] TTF={ttf_path} | glyphs={len(charset)} | "
            f"tile={args.tile_width}x{args.tile_height} 4bpp | "
            f"atlas={args.tile_width}x{len(charset) * args.tile_height} "
            f"({total_rom_bytes} bytes of tiles in ROM; each visible glyph sprite uses {bytes_per_tile} bytes of OBJ VRAM)"
        )
        return 0

    if not HAS_PIL:
        print(
            "[ERROR] Pillow (PIL) is required to rasterize ui.ttf into vn_font.bmp.\n"
            "  Install it with: python3 -m pip install pillow\n"
            "  (Or run with --dry-run to inspect glyph/VRAM budgets.)",
            file=sys.stderr,
        )
        return 1

    if not ttf_path.is_file():
        print(f"[ERROR] Source TTF font not found: {ttf_path}", file=sys.stderr)
        return 1

    font = ImageFont.truetype(str(ttf_path), args.font_size)

    top, bottom = glyph_vertical_extent(font, charset)
    if args.baseline_y is None:
        y_off = -top
        if bottom - top > args.tile_height:
            print(f"[WARN] Glyph ink spans {bottom - top} px but tiles are {args.tile_height} px tall; "
                  f"lower --font-size or raise --tile-height.", file=sys.stderr)
    else:
        y_off = args.baseline_y

    # Detect glyphs missing from the TTF (rendered as .notdef, identical to a private-use codepoint).
    notdef = mask_signature(font, "\uE000")

    palette: list[tuple[int, int, int]] = [
        TRANS_RGB,        # 0: transparent (#FF00FF)
        (255, 255, 255),  # 1: glyph core
        (200, 200, 200),  # 2: soft edge
        (24, 24, 32),     # 3: shadow/outline
    ]

    atlas_w = args.tile_width
    atlas_h = len(charset) * args.tile_height
    atlas_indices: list[int] = []
    entries: list[tuple[int, int, int, int]] = []
    clipped: list[str] = []
    missing: list[str] = []

    for tile_idx, cp in enumerate(charset):
        ch = chr(cp)
        tile_buf, adv, vis_w, was_clipped = render_glyph_tile(
            font, ch, args.tile_width, args.tile_height, y_off, args.shadow
        )
        if was_clipped:
            clipped.append(ch)
        if notdef is not None and ch != " " and mask_signature(font, ch) == notdef:
            missing.append(ch)
        atlas_indices.extend(tile_buf)
        entries.append((cp, tile_idx, adv, vis_w))

    if missing:
        print(f"[WARN] {len(missing)} glyph(s) missing from {ttf_path.name} (rendered as .notdef): "
              f"{''.join(missing)}", file=sys.stderr)
    if clipped:
        print(f"[WARN] {len(clipped)} glyph(s) clipped vertically: {''.join(clipped)}", file=sys.stderr)

    out_bmp.parent.mkdir(parents=True, exist_ok=True)
    out_inc.parent.mkdir(parents=True, exist_ok=True)

    write_4bpp_bmp(out_bmp, atlas_w, atlas_h, atlas_indices, palette)

    json_meta = {
        "type": "sprite",
        "bpp_mode": "bpp_4",
        "height": args.tile_height,
    }
    out_json.write_text(json.dumps(json_meta, indent=4) + "\n", encoding="utf-8")

    inc_text = format_glyph_inc(
        entries,
        fallback_map,
        args.tile_width,
        args.tile_height,
        args.line_height,
        out_bmp.name,
    )
    out_inc.write_text(inc_text, encoding="utf-8")

    print(
        f"Generated Vietnamese GBA font:\n"
        f"  BMP  : {out_bmp} ({atlas_w}x{atlas_h}, 4bpp, {len(entries)} frames, y_off={y_off})\n"
        f"  JSON : {out_json} (type=sprite -> bn::sprite_items::{stem}, height={args.tile_height})\n"
        f"  INC  : {out_inc} (lineHeight={args.line_height}, tileBytes={total_rom_bytes})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
