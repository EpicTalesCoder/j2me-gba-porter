#!/usr/bin/env python3
"""
Generate a pre-baked Vietnamese 4bpp bitmap font (.bmp + Butano sprite_tiles .json)
from resources/ui.ttf AND emit src/gba_engine/GbaFontGlyphs.inc (static constexpr lookup table).

Why offline pre-baking?
  GBA has a 16.78 MHz ARM7TDMI with no FPU and 256 KiB EWRAM; runtime FreeType/TTF
  rasterization is infeasible. Pre-baking ASCII + full 134 Vietnamese precomposed glyphs
  into 4bpp sprite tiles (8x16 by default, or 8x8 compact) gives O(log N) glyph lookup
  with zero heap allocation and plugs directly into GbaBitmapFont::registerGlyphTable().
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

VIETNAMESE_LOWER = (
    "áàảãạ"
    "ăắằẳẵặ"
    "âấầẩẫậ"
    "đ"
    "éèẻẽẹ"
    "êếềểễệ"
    "íìỉĩị"
    "óòỏõọ"
    "ôốồổỗộ"
    "ơớờởỡợ"
    "úùủũụ"
    "ưứừửữự"
    "ýỳỷỹỵ"
)
VIETNAMESE_UPPER = VIETNAMESE_LOWER.upper()


def build_uppercase_fallback_map() -> list[tuple[int, int]]:
    """Map uppercase Vietnamese accented codepoints to unaccented ASCII uppercase fallback."""
    pairs: list[tuple[int, int]] = []
    for ch in VIETNAMESE_UPPER:
        cp = ord(ch)
        if ch == "Đ":
            fb = ord("D")
        else:
            decomp = unicodedata.normalize("NFD", ch)
            base = next((c for c in decomp if not unicodedata.combining(c)), ch)
            fb = ord(base) if ord(base) < 128 else ord("?")
        pairs.append((cp, fb))
    pairs.sort(key=lambda item: item[0])
    return pairs


def build_charset(include_uppercase_accents: bool) -> list[int]:
    cps = list(range(0x0020, 0x007F))  # Printable ASCII
    for ch in VIETNAMESE_LOWER:
        cps.append(ord(ch))
    if include_uppercase_accents:
        for ch in VIETNAMESE_UPPER:
            cps.append(ord(ch))
    else:
        cps.append(ord("Đ"))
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


def render_glyph_tile(
    font: "ImageFont.FreeTypeFont",
    ch: str,
    tile_w: int,
    tile_h: int,
    baseline_y: int,
    shadow: bool,
) -> tuple[list[int], int, int]:
    """Render one character into a tile_w x tile_h 4bpp index buffer."""
    canvas_w = max(tile_w * 2, 16)
    canvas_h = max(tile_h * 2, 24)
    tmp = Image.new("L", (canvas_w, canvas_h), 0)
    draw = ImageDraw.Draw(tmp)

    bbox = draw.textbbox((0, 0), ch, font=font)
    raw_w = max(0, bbox[2] - bbox[0])
    # Draw shifted so left edge starts at x=0 and font ascent aligns cleanly inside tile_h
    x_off = -bbox[0]
    y_off = baseline_y
    draw.text((x_off, y_off), ch, fill=255, font=font)

    # Crop around expected tile region; shrink horizontally if glyph slightly exceeds tile_w (e.g. 'W')
    crop_w = max(tile_w, raw_w)
    glyph_crop = tmp.crop((0, 0, crop_w, tile_h))
    if crop_w > tile_w:
        glyph_crop = glyph_crop.resize((tile_w, tile_h), Image.Resampling.BILINEAR)
        vis_w = tile_w
    else:
        vis_w = raw_w

    get_pix = glyph_crop.get_flattened_data if hasattr(glyph_crop, "get_flattened_data") else glyph_crop.getdata
    pix = list(get_pix())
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
        vis_w = advance
    else:
        advance = min(tile_w, max(2, vis_w + 1))

    return tile, advance, vis_w


def format_glyph_inc(
    entries: list[tuple[int, int, int, int]],
    fallback_map: list[tuple[int, int]],
    tile_w: int,
    tile_h: int,
    line_h: int,
    bmp_rel_name: str,
) -> str:
    lines: list[str] = [
        "// Auto-generated by resources/gen_vn_font_gba.py — DO NOT EDIT MANUALLY.",
        f"// Atlas: {bmp_rel_name} ({tile_w}x{tile_h} 4bpp sprite_tiles, {len(entries)} glyphs)",
        "// Include after \"gba_engine/GbaBitmapFont.hpp\" to register via:",
        "//   gba_engine::GbaBitmapFont::registerGlyphTable(kGbaFontGlyphs, kGbaFontGlyphCount, kGbaFontLineHeight);",
        "// Or define GBA_FONT_GLYPHS_STANDALONE before including without GbaBitmapFont.hpp.",
        "",
        "#ifdef GBA_FONT_GLYPHS_STANDALONE",
        "namespace gba_engine {",
        "struct FontGlyph {",
        "    char16_t codepoint = 0;",
        "    std::uint16_t tileIndex = 0;",
        "    std::uint8_t advanceWidth = 6;",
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
        "static constexpr gba_engine::FontGlyph kGbaFontGlyphs[] = {",
    ]

    for cp, tile_idx, adv, _vis_w in entries:
        ch = chr(cp)
        safe_comment = ch if (0x20 <= cp <= 0x7E and ch != "\\") else f"U+{cp:04X}"
        lines.append(f"    {{ static_cast<char16_t>(0x{cp:04X}u), {tile_idx:3d}u, {adv:2d}u }}, // {safe_comment}")

    lines.append("};")
    lines.append("")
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
        description="Generate pre-baked 4bpp Vietnamese bitmap font (.bmp + Butano .json + GbaFontGlyphs.inc)."
    )
    p.add_argument(
        "--project-dir",
        default=".",
        help="Target GBA project root (default: current directory)",
    )
    p.add_argument(
        "--ttf",
        default=str(script_dir / "ui.ttf"),
        help="Source TrueType font path (default: resources/ui.ttf)",
    )
    p.add_argument(
        "--font-size",
        type=int,
        default=8,
        help="Pixel size for TTF rasterization (default: 8, fits 8x16 GBA tiles cleanly)",
    )
    p.add_argument(
        "--tile-width",
        type=int,
        default=8,
        help="GBA sprite tile width in pixels, multiple of 8 (default: 8)",
    )
    p.add_argument(
        "--tile-height",
        type=int,
        default=16,
        help="GBA sprite tile height in pixels, 8 or 16 recommended (default: 16)",
    )
    p.add_argument(
        "--line-height",
        type=int,
        default=12,
        help="Logical line advance height in pixels emitted in GbaFontGlyphs.inc (default: 12)",
    )
    p.add_argument(
        "--baseline-y",
        type=int,
        default=3,
        help="Vertical Y offset inside tile cell for font origin (default: 3)",
    )
    p.add_argument(
        "--shadow",
        action="store_true",
        help="Add 1px dark drop-shadow (palette index 3) for readability over bright backgrounds",
    )
    p.add_argument(
        "--no-uppercase-accents",
        action="store_true",
        help="Omit precomposed uppercase Vietnamese accented glyphs (rely on constexpr uppercase fallback)",
    )
    p.add_argument(
        "--out-bmp",
        default=None,
        help="Output 4bpp BMP path (default: <project-dir>/graphics/vn_font.bmp)",
    )
    p.add_argument(
        "--out-json",
        default=None,
        help="Output Butano sprite_tiles JSON path (default: <project-dir>/graphics/vn_font.json)",
    )
    p.add_argument(
        "--out-inc",
        default=None,
        help="Output C++ constexpr glyph table path (default: <project-dir>/src/gba_engine/GbaFontGlyphs.inc)",
    )
    p.add_argument(
        "--dry-run",
        action="store_true",
        help="Report glyph count and VRAM estimate without writing output files",
    )
    return p.parse_args(argv)


def main(argv: Optional[list[str]] = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    if args.tile_width <= 0 or args.tile_width % 8 != 0:
        print("[ERROR] --tile-width must be a positive multiple of 8.", file=sys.stderr)
        return 1
    if args.tile_height <= 0 or args.tile_height % 8 != 0:
        print("[ERROR] --tile-height must be a positive multiple of 8 (8 or 16 for GBA sprites).", file=sys.stderr)
        return 1

    proj_dir = Path(args.project_dir).resolve()
    ttf_path = Path(args.ttf).resolve()
    out_bmp = Path(args.out_bmp).resolve() if args.out_bmp else proj_dir / "graphics" / "vn_font.bmp"
    out_json = Path(args.out_json).resolve() if args.out_json else proj_dir / "graphics" / "vn_font.json"
    out_inc = Path(args.out_inc).resolve() if args.out_inc else proj_dir / "src" / "gba_engine" / "GbaFontGlyphs.inc"

    include_upper = not args.no_uppercase_accents
    charset = build_charset(include_upper)
    fallback_map = build_uppercase_fallback_map()
    bytes_per_tile = (args.tile_width * args.tile_height) // 2
    total_vram_bytes = len(charset) * bytes_per_tile

    if args.dry_run:
        print(
            f"[DRY-RUN] TTF={ttf_path} | glyphs={len(charset)} | "
            f"tile={args.tile_width}x{args.tile_height} 4bpp | "
            f"atlas={args.tile_width}x{len(charset) * args.tile_height} "
            f"({total_vram_bytes} bytes if all loaded in OBJ VRAM)"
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

    for tile_idx, cp in enumerate(charset):
        tile_buf, adv, vis_w = render_glyph_tile(
            font,
            chr(cp),
            args.tile_width,
            args.tile_height,
            args.baseline_y,
            args.shadow,
        )
        atlas_indices.extend(tile_buf)
        entries.append((cp, tile_idx, adv, vis_w))

    out_bmp.parent.mkdir(parents=True, exist_ok=True)
    out_json.parent.mkdir(parents=True, exist_ok=True)
    out_inc.parent.mkdir(parents=True, exist_ok=True)

    write_4bpp_bmp(out_bmp, atlas_w, atlas_h, atlas_indices, palette)

    json_meta = {
        "type": "sprite_tiles",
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
        f"  BMP  : {out_bmp} ({atlas_w}x{atlas_h}, 4bpp, {len(entries)} tiles)\n"
        f"  JSON : {out_json} (type=sprite_tiles, height={args.tile_height})\n"
        f"  INC  : {out_inc} (lineHeight={args.line_height}, rawTilesBytes={total_vram_bytes})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
