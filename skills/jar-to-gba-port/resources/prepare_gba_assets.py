#!/usr/bin/env python3
"""
Normalize J2ME / 2D mobile assets into GBA Butano `graphics/` and `audio/` directories.

Inherited J2ME recovery logic from j2me-cpp-porter:
- Magic-byte PNG extraction (recovers PNGs embedded in disguised .mid/.bin/.dat/extension-less blobs,
  including resource packs holding several PNGs)
- Stripped-header PNG reconstruction (reconstructs data/tex/*.mid raw IHDR/PLTE/tRNS/IDAT payloads)
- PNG signature, chunk CRC, and zlib IDAT verification

GBA Butano normalization (rules taken from butano/tools/butano_graphics_tool.py + bmp.py):
- Writes uncompressed (BI_RGB) Windows BMP, 40-byte BITMAPINFOHEADER, 4bpp (16-entry palette) or
  8bpp (256-entry palette); palette index 0 = transparent (#FF00FF), opaque colours use 1..15 / 1..255.
- `sprite` items are padded (image at top-left, index 0 fill) to the smallest legal GBA OBJ shape:
  8x8 16x16 32x32 64x64 16x8 32x8 32x16 64x32 8x16 8x32 16x32 32x64. Sprite sheets can be re-laid into
  a vertical frame strip with `--sprite-frame GLOB=WxH` (json `"height"` = frame height).
- `regular_bg` items are padded to multiples of 256 px (256x256, 512x256, 256x512, 512x512; larger
  ones are flagged `"big": true`) and checked against Butano's 1024-unique-tile limit.
- File names are sanitized to Butano rules: [a-z][a-z0-9_]*, unique, not a C++ keyword.
- Resizing is OFF by default (1:1 pixels, matching GbaDisplay Crop/PanCamera). `--resize-mode fit
  --source-res WxH` applies ONE uniform scale (the same factor GbaDisplay Fit uses) to every image.

Audio (Butano + Maxmod, butano/tools/butano_maxmod_tool.py accepts .mod .s3m .xm .it .wav):
- Tracker modules .mod/.xm/.s3m/.it are copied to `audio/` -> `bn::music_items::<name>` (BGM).
- .wav is converted with pure Python (no ffmpeg needed) to 8-bit unsigned mono PCM at --sample-rate
  -> `bn::sound_items::<name>` (SFX). .ogg/.mp3/.amr/.aac/.m4a/.flac need ffmpeg or sox.
- MIDI (.mid/.midi) is J2ME background music. Maxmod cannot play MIDI and a WAV render is a sound
  effect, not music, so MIDI is NOT converted by default: convert it to .xm/.it/.mod/.s3m (e.g. OpenMPT
  "Import MIDI") and drop the module into `audio/`. `--midi-to-wav` renders it anyway (timidity or
  fluidsynth) as a long bn::sound_item, with a ROM-size warning.
"""

from __future__ import annotations

import argparse
import array
import fnmatch
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import zlib
from pathlib import Path
from typing import Optional

try:
    from PIL import Image

    HAS_PIL = True
except ImportError:
    Image = None  # type: ignore[assignment]
    HAS_PIL = False

PNG_SIG = b"\x89PNG\r\n\x1a\n"
TRANS_RGB = (255, 0, 255)  # #FF00FF transparent index 0 convention for grit/Butano

IMAGE_EXTS = {".png", ".bmp", ".jpg", ".jpeg", ".gif", ".tga"}
TRACKER_EXTS = {".mod", ".xm", ".it", ".s3m"}
MIDI_EXTS = {".mid", ".midi"}
WAV_EXTS = {".wav"}
FFMPEG_AUDIO_EXTS = {".ogg", ".mp3", ".amr", ".aac", ".m4a", ".flac", ".3gp"}
UNSUPPORTED_AUDIO_EXTS = {".mmf", ".ott", ".imy", ".rng"}  # SMAF / Nokia ringtone formats
# Never scanned for embedded PNGs (bytecode / metadata / source text).
SKIP_SCAN_EXTS = {".class", ".mf", ".sf", ".rsa", ".dsa", ".java", ".txt", ".properties", ".jad", ".xml"}

# Legal Butano/GBA OBJ shapes (bn::sprite_shape_size), see SpriteItem.shape_and_size().
VALID_SPRITE_SHAPES = [
    (8, 8), (16, 16), (32, 32), (64, 64),
    (16, 8), (32, 8), (32, 16), (64, 32),
    (8, 16), (8, 32), (16, 32), (32, 64),
]
REGULAR_BG_MAX_TILES = 1024  # butano_graphics_tool.py RegularBgItem: "more than 1024 tiles not supported"

CPP_KEYWORDS = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case",
    "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const", "consteval",
    "constexpr", "constinit", "const_cast", "continue", "co_await", "co_return", "co_yield", "decltype",
    "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern",
    "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new",
    "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected", "public",
    "register", "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
    "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "true",
    "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
    "wchar_t", "while", "xor", "xor_eq",
}
# Names produced by other pipeline steps (gen_vn_font_gba.py) that must not be overwritten.
RESERVED_GFX_NAMES = {"vn_font"}


# --------------------------------------------------------------------------------------------------
# PNG recovery
# --------------------------------------------------------------------------------------------------

def make_chunk(chunk_type: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)


def reconstruct_stripped_png(raw_bytes: bytes) -> bytes:
    if len(raw_bytes) < 14:
        raise ValueError("Payload too short for stripped-header PNG")
    pos = 0
    w, h, bit_depth, color_type = struct.unpack(">IIBB", raw_bytes[pos : pos + 10])
    pos += 10
    if w == 0 or h == 0 or w > 4096 or h > 4096:
        raise ValueError(f"Implausible stripped PNG dimensions: {w}x{h}")

    def need(n: int) -> None:
        if pos + n > len(raw_bytes):
            raise ValueError("Truncated stripped-header PNG payload")

    chunks = [PNG_SIG]
    ihdr = struct.pack(">IIBBBBB", w, h, bit_depth, color_type, 0, 0, 0)
    chunks.append(make_chunk(b"IHDR", ihdr))

    if color_type == 3:
        need(4)
        plte_len = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        pos += 4
        need(plte_len)
        plte = raw_bytes[pos : pos + plte_len]
        pos += plte_len
        chunks.append(make_chunk(b"PLTE", plte))

        need(4)
        next_val = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        pos += 4
        if next_val == 1951551059:  # "tRNS"
            need(2)
            trns_count = raw_bytes[pos]
            pos += 1
            if trns_count == 0:
                trns_count = 256
            transp_idx = raw_bytes[pos]
            pos += 1
            trns = bytes(0 if i == transp_idx else 255 for i in range(trns_count))
            chunks.append(make_chunk(b"tRNS", trns))
            need(4)
            idat_len = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
            pos += 4
        else:
            idat_len = next_val
    elif color_type == 6:
        need(4)
        idat_len = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        pos += 4
    else:
        raise ValueError(f"Unsupported stripped PNG color_type={color_type}")

    idat = raw_bytes[pos : pos + idat_len]
    if len(idat) != idat_len:
        raise ValueError("Truncated IDAT in stripped PNG")
    chunks.append(make_chunk(b"IDAT", idat))
    chunks.append(make_chunk(b"IEND", b""))
    return b"".join(chunks)


def _png_end(raw_bytes: bytes, start: int) -> Optional[int]:
    """Return the end offset (after IEND) of a PNG starting at `start`, or None if malformed."""
    pos = start + 8
    while pos + 12 <= len(raw_bytes):
        length = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        ctype = raw_bytes[pos + 4 : pos + 8]
        if not re.fullmatch(rb"[A-Za-z]{4}", ctype):
            return None
        chunk_end = pos + 12 + length
        if chunk_end > len(raw_bytes):
            return None
        if ctype == b"IEND":
            return chunk_end
        pos = chunk_end
    return None


def extract_all_pngs(raw_bytes: bytes) -> list[bytes]:
    """Return every well-formed PNG embedded in a blob (J2ME resource packs often concatenate many)."""
    found: list[bytes] = []
    search = 0
    while True:
        start = raw_bytes.find(PNG_SIG, search)
        if start == -1:
            break
        end = _png_end(raw_bytes, start)
        if end is None:
            search = start + 1
            continue
        found.append(raw_bytes[start:end])
        search = end
    return found


def verify_png(png_bytes: bytes, path_label: str) -> tuple[int, int]:
    if png_bytes[:8] != PNG_SIG:
        raise ValueError(f"Invalid PNG signature in {path_label}")
    pos = 8
    w = h = 0
    idat_buf = bytearray()
    saw_iend = False
    while pos + 12 <= len(png_bytes):
        length = struct.unpack(">I", png_bytes[pos : pos + 4])[0]
        if pos + 12 + length > len(png_bytes):
            raise ValueError(f"Truncated chunk in {path_label}")
        ctype = png_bytes[pos + 4 : pos + 8]
        cdata = png_bytes[pos + 8 : pos + 8 + length]
        crc_expected = struct.unpack(">I", png_bytes[pos + 8 + length : pos + 12 + length])[0]
        crc_actual = zlib.crc32(ctype + cdata) & 0xFFFFFFFF
        if crc_expected != crc_actual:
            raise ValueError(f"CRC mismatch in {path_label} chunk {ctype!r}")
        if ctype == b"IHDR":
            w, h = struct.unpack(">II", cdata[:8])
        elif ctype == b"IDAT":
            idat_buf.extend(cdata)
        elif ctype == b"IEND":
            saw_iend = True
            break
        pos += 12 + length
    if not saw_iend:
        raise ValueError(f"Missing IEND in {path_label}")
    zlib.decompress(bytes(idat_buf))
    return w, h


def recover_images(src_path: Path, rel: Path) -> list[bytes]:
    """Return image byte blobs recovered from a file (empty list = not an image container)."""
    raw = src_path.read_bytes()
    ext = src_path.suffix.lower()
    if ext in IMAGE_EXTS:
        if raw[:8] == PNG_SIG:
            verify_png(raw, str(rel))
        return [raw]

    if ext in MIDI_EXTS and raw.startswith(b"MThd"):
        return []  # Genuine MIDI file

    if ext in SKIP_SCAN_EXTS or ext in TRACKER_EXTS or ext in WAV_EXTS or ext in FFMPEG_AUDIO_EXTS:
        return []

    embedded = extract_all_pngs(raw)
    if embedded:
        for idx, blob in enumerate(embedded):
            verify_png(blob, f"{rel}#{idx}")
        return embedded

    # J2ME stripped-header PNG (e.g. data/tex/*.mid).
    if ext in MIDI_EXTS:
        in_tex_dir = any(p.lower() in ("tex", "img", "spr", "ui", "logo") for p in rel.parts[:-1])
        try:
            rebuilt = reconstruct_stripped_png(raw)
            verify_png(rebuilt, str(rel))
            return [rebuilt]
        except (ValueError, zlib.error):
            if in_tex_dir:
                raise
    return []


# --------------------------------------------------------------------------------------------------
# Naming / classification
# --------------------------------------------------------------------------------------------------

def sanitize_c_ident(name: str, used: set[str]) -> str:
    """Butano file name rules (file_info.py): first char a-z, then [a-z0-9_], not a C++ keyword."""
    stem = re.sub(r"[^a-z0-9_]", "_", name.lower())
    stem = re.sub(r"_+", "_", stem).strip("_")
    if not stem or not ("a" <= stem[0] <= "z"):
        stem = f"asset_{stem}" if stem else "asset"
    if stem in CPP_KEYWORDS:
        stem = f"{stem}_asset"
    candidate = stem
    idx = 2
    while candidate in used:
        candidate = f"{stem}_{idx}"
        idx += 1
    used.add(candidate)
    return candidate


def parse_wxh(text: str) -> tuple[int, int]:
    m = re.fullmatch(r"\s*(\d+)\s*[xX]\s*(\d+)\s*", text)
    if not m:
        raise argparse.ArgumentTypeError(f"expected WxH, got '{text}'")
    w, h = int(m.group(1)), int(m.group(2))
    if w <= 0 or h <= 0:
        raise argparse.ArgumentTypeError(f"dimensions must be positive: '{text}'")
    return w, h


def parse_glob_value(text: str) -> tuple[str, str]:
    if "=" not in text:
        raise argparse.ArgumentTypeError(f"expected GLOB=VALUE, got '{text}'")
    pattern, value = text.rsplit("=", 1)
    if not pattern:
        raise argparse.ArgumentTypeError(f"empty glob in '{text}'")
    return pattern, value


def match_glob(rel_posix: str, rules: list[tuple[str, str]]) -> Optional[str]:
    """Last matching rule wins; globs match against the path relative to the raw dir (posix)."""
    hit = None
    for pattern, value in rules:
        if fnmatch.fnmatch(rel_posix, pattern) or fnmatch.fnmatch(Path(rel_posix).name, pattern):
            hit = value
    return hit


def smallest_sprite_shape(w: int, h: int) -> Optional[tuple[int, int]]:
    fits = [(sw, sh) for sw, sh in VALID_SPRITE_SHAPES if sw >= w and sh >= h]
    if not fits:
        return None
    return min(fits, key=lambda s: (s[0] * s[1], abs(s[0] - s[1])))


def classify_asset_type(width: int, height: int, forced: str) -> str:
    if forced != "auto":
        return forced
    if smallest_sprite_shape(width, height) is None:
        return "regular_bg"
    return "sprite"


def regular_bg_canvas(width: int, height: int) -> tuple[int, int, bool]:
    cw = max(256, ((width + 255) // 256) * 256)
    ch = max(256, ((height + 255) // 256) * 256)
    if cw > 16384 or ch > 16384:
        raise ValueError(f"Image too large for a Butano regular BG: {width}x{height}")
    return cw, ch, (cw > 512 or ch > 512)


# --------------------------------------------------------------------------------------------------
# BMP writing / quantization
# --------------------------------------------------------------------------------------------------

def write_indexed_bmp(path: Path, width: int, height: int, indices: bytes | list[int],
                      palette: list[tuple[int, int, int]], bpp: int) -> None:
    """Write uncompressed Windows BMP (4bpp or 8bpp) with deterministic palette index 0."""
    if bpp not in (4, 8):
        raise ValueError(f"Unsupported BMP bpp: {bpp}")
    if len(indices) != width * height:
        raise ValueError(f"Index buffer size {len(indices)} != {width}x{height}")
    num_colors = 16 if bpp == 4 else 256
    pal_padded = list(palette[:num_colors])
    while len(pal_padded) < num_colors:
        pal_padded.append((0, 0, 0))

    # Color table entries are BGRA (4 bytes each)
    color_table = bytearray()
    for r, g, b in pal_padded:
        color_table.extend((b & 0xFF, g & 0xFF, r & 0xFF, 0))

    row_raw_bytes = (width + 1) // 2 if bpp == 4 else width
    row_stride = (row_raw_bytes + 3) & ~3
    pad_len = row_stride - row_raw_bytes

    pixel_data = bytearray()
    # Windows BMP stores scanlines bottom-to-top
    for y in range(height - 1, -1, -1):
        row_start = y * width
        if bpp == 4:
            for x in range(0, width, 2):
                hi = indices[row_start + x] & 0x0F
                lo = (indices[row_start + x + 1] & 0x0F) if (x + 1 < width) else 0
                pixel_data.append((hi << 4) | lo)
        else:
            pixel_data.extend(bytes(indices[row_start : row_start + width]))
        if pad_len:
            pixel_data.extend(b"\x00" * pad_len)

    header_size = 14 + 40 + len(color_table)
    file_size = header_size + len(pixel_data)
    file_hdr = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, header_size)
    info_hdr = struct.pack(
        "<IiiHHIIiiII",
        40,              # biSize (Butano bmp.py only accepts BITMAPINFOHEADER = 40)
        width,           # biWidth
        height,          # biHeight (positive = bottom-up)
        1,               # biPlanes
        bpp,             # biBitCount
        0,               # biCompression (BI_RGB)
        len(pixel_data), # biSizeImage
        2835,            # biXPelsPerMeter
        2835,            # biYPelsPerMeter
        num_colors,      # biClrUsed
        num_colors,      # biClrImportant
    )
    path.write_bytes(file_hdr + info_hdr + color_table + pixel_data)


def quantize_to_indexed(rgba: "Image.Image", bpp: int, dither: bool) -> tuple["Image.Image", list[tuple[int, int, int]]]:
    """Return a 'P' image (index 0 = transparent, opaque pixels 1..15 / 1..255) and its palette."""
    w, h = rgba.size
    raw = rgba.tobytes()
    max_opaque = (16 if bpp == 4 else 256) - 1
    n = w * h
    trans = bytearray(n)
    counts: dict[tuple[int, int, int], int] = {}
    for i in range(n):
        r, g, b, a = raw[4 * i], raw[4 * i + 1], raw[4 * i + 2], raw[4 * i + 3]
        if a < 128 or (r, g, b) == TRANS_RGB:
            trans[i] = 1
        else:
            key = (r, g, b)
            counts[key] = counts.get(key, 0) + 1

    palette: list[tuple[int, int, int]] = [TRANS_RGB]
    out = bytearray(n)
    if not counts:
        idx_img = Image.frombytes("P", (w, h), bytes(out))
        return idx_img, palette

    if len(counts) <= max_opaque:
        # Exact palette: no quantization error, deterministic ordering (most used first).
        ordered = sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))
        lut = {rgb: i + 1 for i, (rgb, _cnt) in enumerate(ordered)}
        palette.extend(rgb for rgb, _cnt in ordered)
        for i in range(n):
            if not trans[i]:
                out[i] = lut[(raw[4 * i], raw[4 * i + 1], raw[4 * i + 2])]
    else:
        # Fill transparent pixels with the dominant opaque colour so they don't steal a palette slot.
        fill = max(counts.items(), key=lambda kv: kv[1])[0]
        rgb_bytes = bytearray(3 * n)
        for i in range(n):
            if trans[i]:
                rgb_bytes[3 * i : 3 * i + 3] = bytes(fill)
            else:
                rgb_bytes[3 * i : 3 * i + 3] = raw[4 * i : 4 * i + 3]
        rgb_img = Image.frombytes("RGB", (w, h), bytes(rgb_bytes))
        dither_mode = Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE
        quant = rgb_img.quantize(colors=max_opaque, method=Image.Quantize.MEDIANCUT, dither=dither_mode)
        q_pal = quant.getpalette() or []
        for i in range(max_opaque):
            base = i * 3
            if base + 2 < len(q_pal):
                rgb = (q_pal[base], q_pal[base + 1], q_pal[base + 2])
                palette.append((254, 0, 254) if rgb == TRANS_RGB else rgb)
            else:
                palette.append((0, 0, 0))
        q_data = quant.tobytes()
        for i in range(n):
            if not trans[i]:
                out[i] = min(max_opaque, q_data[i] + 1)

    idx_img = Image.frombytes("P", (w, h), bytes(out))
    return idx_img, palette


def count_unique_tiles(indices: bytes, width: int, height: int) -> int:
    """Unique 8x8 tiles after Butano/grit repeated + flipped tile reduction."""
    seen: set[bytes] = set()
    for ty in range(0, height, 8):
        for tx in range(0, width, 8):
            rows = [indices[(ty + y) * width + tx : (ty + y) * width + tx + 8] for y in range(8)]
            t = b"".join(rows)
            hf = b"".join(r[::-1] for r in rows)
            vf = b"".join(rows[::-1])
            hvf = b"".join(r[::-1] for r in rows[::-1])
            seen.add(min(t, hf, vf, hvf))
    return len(seen)


def convert_image_to_gba(
    img: "Image.Image",
    out_bmp: Path,
    out_json: Path,
    asset_type: str,
    bpp: int,
    scale: Optional[float],
    crop_max: Optional[tuple[int, int]],
    frame: Optional[tuple[int, int]],
    dither: bool,
) -> tuple[int, int, str, list[str]]:
    """Convert one image. Returns (bmp_w, bmp_h, final_type, warnings)."""
    warnings: list[str] = []
    rgba = img.convert("RGBA")
    w, h = rgba.size

    orig_frames: Optional[list["Image.Image"]] = None
    if scale is not None and abs(scale - 1.0) > 1e-9:
        if frame is not None:
            fw, fh = frame
            cols = max(1, w // fw)
            rows = max(1, h // fh)
            if w % fw or h % fh:
                warnings.append(f"image {w}x{h} is not a multiple of frame {fw}x{fh}; partial frames dropped")
            nfw = max(1, int(round(fw * scale)))
            nfh = max(1, int(round(fh * scale)))
            orig_frames = [
                rgba.crop(((fi % cols) * fw, (fi // cols) * fh, (fi % cols + 1) * fw, (fi // cols + 1) * fh))
                .resize((nfw, nfh), Image.Resampling.NEAREST)
                for fi in range(cols * rows)
            ]
            # Stack scaled frames vertically before quantizing so every frame shares one palette.
            strip = Image.new("RGBA", (nfw, nfh * len(orig_frames)), (0, 0, 0, 0))
            for fi, fr in enumerate(orig_frames):
                strip.paste(fr, (0, fi * nfh))
            rgba = strip
            frame = (nfw, nfh)
            w, h = rgba.size
        else:
            nw = max(1, int(round(w * scale)))
            nh = max(1, int(round(h * scale)))
            rgba = rgba.resize((nw, nh), Image.Resampling.NEAREST)
            w, h = rgba.size

    auto_classified = asset_type == "auto" and frame is None
    if frame is not None:
        asset_type = "sprite"
    elif asset_type == "auto":
        asset_type = classify_asset_type(w, h, "auto")

    if asset_type == "regular_bg" and crop_max is not None and (w > crop_max[0] or h > crop_max[1]):
        rgba = rgba.crop((0, 0, min(w, crop_max[0]), min(h, crop_max[1])))
        w, h = rgba.size

    idx_img, palette = quantize_to_indexed(rgba, bpp, dither)
    meta: dict[str, object] = {"type": asset_type, "bpp_mode": "bpp_4" if bpp == 4 else "bpp_8"}

    if asset_type == "sprite":
        if frame is None:
            shape = smallest_sprite_shape(w, h)
            if shape is None:
                raise ValueError(
                    f"{w}x{h} exceeds the largest GBA sprite (64x64); use --sprite-frame GLOB=WxH for "
                    f"sprite sheets or --type-override GLOB=regular_bg"
                )
            canvas = Image.new("P", shape, 0)
            canvas.paste(idx_img, (0, 0))
            frames = 1
        else:
            fw, fh = frame
            shape = smallest_sprite_shape(fw, fh)
            if shape is None:
                raise ValueError(f"Sprite frame {fw}x{fh} exceeds the largest GBA sprite (64x64)")
            cols = max(1, w // fw)
            rows = max(1, h // fh)
            if orig_frames is None and (w % fw or h % fh):
                warnings.append(f"image {w}x{h} is not a multiple of frame {fw}x{fh}; partial frames dropped")
            frames = cols * rows
            canvas = Image.new("P", (shape[0], shape[1] * frames), 0)
            for fi in range(frames):
                fx, fy = (fi % cols) * fw, (fi // cols) * fh
                canvas.paste(idx_img.crop((fx, fy, fx + fw, fy + fh)), (0, fi * shape[1]))
        meta["height"] = shape[1]
        if frames > 1:
            warnings.append(f"{frames} frames of {shape[0]}x{shape[1]} (graphics index = row-major frame index)")
        if (shape[0], shape[1]) != (frame or (w, h)):
            warnings.append(f"padded to legal sprite shape {shape[0]}x{shape[1]} (image at top-left)")
    elif asset_type == "regular_bg":
        if auto_classified and w <= 128 and h <= 128:
            warnings.append(
                f"small {w}x{h} image auto-classified as regular_bg (no single sprite shape fits); if it is a "
                f"sprite sheet pass --sprite-frame GLOB=WxH"
            )
        cw, ch, big = regular_bg_canvas(w, h)
        canvas = Image.new("P", (cw, ch), 0)
        canvas.paste(idx_img, (0, 0))
        if big:
            meta["big"] = True
        if (cw, ch) != (w, h):
            warnings.append(f"padded to Butano regular_bg canvas {cw}x{ch} (image at top-left)")
        tiles = count_unique_tiles(canvas.tobytes(), cw, ch)
        if tiles > REGULAR_BG_MAX_TILES:
            warnings.append(
                f"{tiles} unique 8x8 tiles > Butano limit {REGULAR_BG_MAX_TILES}: the build WILL fail. "
                f"Split the image, use --resize-mode fit/crop, or lower detail"
            )
    else:
        raise ValueError(f"Unsupported asset type: {asset_type}")

    cw, ch = canvas.size
    write_indexed_bmp(out_bmp, cw, ch, canvas.tobytes(), palette, bpp)
    out_json.write_text(json.dumps(meta, indent=4) + "\n", encoding="utf-8")
    return cw, ch, asset_type, warnings


# --------------------------------------------------------------------------------------------------
# Audio
# --------------------------------------------------------------------------------------------------

def tracker_magic_ok(path: Path) -> bool:
    data = path.read_bytes()[:1100]
    ext = path.suffix.lower()
    if ext == ".xm":
        return data.startswith(b"Extended Module:")
    if ext == ".it":
        return data.startswith(b"IMPM")
    if ext == ".s3m":
        return data[44:48] == b"SCRM"
    if ext == ".mod":
        return len(data) >= 1084 and re.fullmatch(rb"[ -~]{4}", data[1080:1084]) is not None
    return False


def _decode_pcm_to_mono_float(frames: bytes, sampwidth: int, channels: int) -> list[float]:
    if sampwidth == 1:
        samples = [(b - 128) / 128.0 for b in frames]
    elif sampwidth == 2:
        arr = array.array("h")
        arr.frombytes(frames[: len(frames) - (len(frames) % 2)])
        if sys.byteorder == "big":
            arr.byteswap()
        samples = [s / 32768.0 for s in arr]
    elif sampwidth == 3:
        samples = []
        for i in range(0, len(frames) - 2, 3):
            v = frames[i] | (frames[i + 1] << 8) | (frames[i + 2] << 16)
            if v & 0x800000:
                v -= 1 << 24
            samples.append(v / 8388608.0)
    elif sampwidth == 4:
        arr = array.array("i")
        arr.frombytes(frames[: len(frames) - (len(frames) % 4)])
        if sys.byteorder == "big":
            arr.byteswap()
        samples = [s / 2147483648.0 for s in arr]
    else:
        raise ValueError(f"Unsupported WAV sample width: {sampwidth * 8} bits")
    if channels == 1:
        return samples
    count = len(samples) // channels
    return [sum(samples[i * channels : (i + 1) * channels]) / channels for i in range(count)]


def _resample_linear(samples: list[float], src_rate: int, dst_rate: int) -> list[float]:
    if src_rate == dst_rate or not samples:
        return samples
    out_len = max(1, int(len(samples) * dst_rate / src_rate))
    step = src_rate / dst_rate
    last = len(samples) - 1
    out = []
    for i in range(out_len):
        pos = i * step
        i0 = int(pos)
        if i0 >= last:
            out.append(samples[last])
            continue
        frac = pos - i0
        out.append(samples[i0] * (1.0 - frac) + samples[i0 + 1] * frac)
    return out


def wav_info(path: Path) -> Optional[tuple[int, int, int, int]]:
    """(rate, channels, sampwidth, nframes) for a PCM WAV readable by Python's wave module."""
    try:
        with wave.open(str(path), "rb") as wf:
            return wf.getframerate(), wf.getnchannels(), wf.getsampwidth(), wf.getnframes()
    except (wave.Error, EOFError, OSError):
        return None


def convert_wav_python(src: Path, dst: Path, sample_rate: int) -> str:
    """Convert a PCM WAV to 8-bit unsigned mono `sample_rate` Hz without external tools."""
    with wave.open(str(src), "rb") as wf:
        rate, channels, sampwidth, nframes = wf.getframerate(), wf.getnchannels(), wf.getsampwidth(), wf.getnframes()
        frames = wf.readframes(nframes)
    if nframes == 0:
        raise ValueError("WAV file contains 0 audio frames")
    if rate == sample_rate and channels == 1 and sampwidth == 1:
        # Rewrite through `wave` instead of raw copy so trailing INFO/LIST metadata chunks are stripped.
        with wave.open(str(dst), "wb") as out:
            out.setnchannels(1)
            out.setsampwidth(1)
            out.setframerate(sample_rate)
            out.writeframes(frames)
        return "copied-clean"
    mono = _decode_pcm_to_mono_float(frames, sampwidth, channels)
    if rate != sample_rate:
        print(f"      note: resampling '{src.name}' ({rate}->{sample_rate} Hz) with linear fallback; "
              f"install ffmpeg/sox for filtered resampling.", file=sys.stderr)
    mono = _resample_linear(mono, rate, sample_rate)
    pcm = bytes(max(0, min(255, int(round(s * 127.0)) + 128)) for s in mono)
    with wave.open(str(dst), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(1)
        out.setframerate(sample_rate)
        out.writeframes(pcm)
    return "converted-python"


def convert_with_external(src: Path, dst: Path, sample_rate: int) -> Optional[str]:
    ffmpeg = shutil.which("ffmpeg")
    sox = shutil.which("sox")
    if not ffmpeg and not sox:
        return None
    fd, tmp_name = tempfile.mkstemp(prefix=f".{dst.stem}.", suffix=".wav", dir=str(dst.parent))
    os.close(fd)
    tmp_path = Path(tmp_name)
    try:
        mode = (dst.stat().st_mode & 0o777) if dst.exists() else 0o644
        if ffmpeg:
            cmd = [ffmpeg, "-y", "-loglevel", "error", "-i", str(src), "-ac", "1", "-ar", str(sample_rate),
                   "-acodec", "pcm_u8", "-fflags", "+bitexact", "-map_metadata", "-1", str(tmp_path)]
            label = "converted-ffmpeg"
        else:
            cmd = [sox, str(src), "-c", "1", "-r", str(sample_rate), "-b", "8", "-e", "unsigned-integer", str(tmp_path)]
            label = "converted-sox"
        subprocess.run(cmd, check=True)
        out_info = wav_info(tmp_path)
        if out_info is None or out_info[3] == 0:
            raise ValueError("WAV file contains 0 audio frames")
        os.chmod(tmp_path, mode)
        os.replace(tmp_path, dst)
        return label
    except Exception:
        tmp_path.unlink(missing_ok=True)
        raise


def render_midi(src: Path, dst_wav: Path, sample_rate: int) -> bool:
    timidity = shutil.which("timidity")
    fluidsynth = shutil.which("fluidsynth")
    if timidity:
        res = subprocess.run([timidity, "-Ow", "-s", str(sample_rate), "-o", str(dst_wav), str(src)],
                             capture_output=True)
        if res.returncode == 0 and dst_wav.is_file():
            return True
    if fluidsynth:
        sf2 = os.environ.get("GBA_SOUNDFONT", "/usr/share/sounds/sf2/FluidR3_GM.sf2")
        if os.path.isfile(sf2):
            res = subprocess.run([fluidsynth, "-ni", "-F", str(dst_wav), "-r", str(sample_rate), sf2, str(src)],
                                 capture_output=True)
            if res.returncode == 0 and dst_wav.is_file():
                return True
    return False


def convert_audio_file(src_path: Path, dst_wav: Path, sample_rate: int, midi_to_wav: bool) -> str:
    """Returns: copied-* | converted-* | needs-tracker | skipped."""
    ext = src_path.suffix.lower()
    if ext in MIDI_EXTS:
        if not midi_to_wav:
            return "needs-tracker"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_wav = Path(tmp) / "midi.wav"
            if not render_midi(src_path, tmp_wav, sample_rate):
                print(f"[WARN] --midi-to-wav: cannot render '{src_path.name}' (needs timidity, or fluidsynth + "
                      f"GBA_SOUNDFONT=<file.sf2>).", file=sys.stderr)
                return "skipped"
            status = convert_with_external(tmp_wav, dst_wav, sample_rate)
            if status is not None:
                return status
            if wav_info(tmp_wav) is not None:
                return convert_wav_python(tmp_wav, dst_wav, sample_rate)
            return "skipped"

    # Prefer ffmpeg/sox (anti-aliased resampling + metadata stripping) whenever installed.
    status = convert_with_external(src_path, dst_wav, sample_rate)
    if status is not None:
        return status

    if ext in WAV_EXTS and wav_info(src_path) is not None:
        return convert_wav_python(src_path, dst_wav, sample_rate)

    print(f"[WARN] '{src_path.name}': not PCM WAV and neither 'ffmpeg' nor 'sox' is on PATH; cannot convert "
          f"to 8-bit mono {sample_rate} Hz WAV.", file=sys.stderr)
    return "skipped"


# --------------------------------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------------------------------

def parse_args(argv: list[str]) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Recover J2ME/mobile assets and normalize them for GBA Butano (graphics/ & audio/).",
        epilog="Exit codes: 0 = ok, 1 = bad input/missing Pillow, 2 = some images failed to convert.",
    )
    p.add_argument("--project-dir", default=".",
                   help="Target GBA project directory containing decompiled_java/raw_assets (default: current directory)")
    p.add_argument("--raw-dir", default=None,
                   help="Override input raw assets directory (default: <project-dir>/decompiled_java/raw_assets)")
    p.add_argument("--graphics-dir", default=None,
                   help="Override output graphics directory (default: <project-dir>/graphics)")
    p.add_argument("--audio-dir", default=None,
                   help="Override output audio directory (default: <project-dir>/audio)")
    p.add_argument("--bpp", type=int, choices=(4, 8), default=4,
                   help="Palette depth for BMP output: 4 (15 colours + transparent, default) or 8 (255 + transparent)")
    p.add_argument("--resize-mode", choices=("none", "fit", "crop"), default="none",
                   help="none (default): keep 1:1 pixels (GbaDisplay Crop/PanCamera). "
                        "fit: scale EVERY image by min(max-width/srcW, max-height/srcH) from --source-res "
                        "(GbaDisplay Fit). crop: crop regular_bg images to max-width x max-height (top-left)")
    p.add_argument("--source-res", type=parse_wxh, default=None, metavar="WxH",
                   help="Original J2ME screen resolution (e.g. 176x208); required by --resize-mode fit")
    p.add_argument("--max-width", type=int, default=240,
                   help="Target width for fit/crop (default: 240 = GBA screen)")
    p.add_argument("--max-height", type=int, default=160,
                   help="Target height for fit/crop (default: 160 = GBA screen)")
    p.add_argument("--asset-type", choices=("auto", "sprite", "regular_bg"), default="auto",
                   help="Butano JSON type for all images (default: auto = sprite if it fits in 64x64, else regular_bg)")
    p.add_argument("--type-override", action="append", default=[], type=parse_glob_value, metavar="GLOB=TYPE",
                   help="Per-file type, e.g. 'img/title*.png=regular_bg' (repeatable, last match wins)")
    p.add_argument("--sprite-frame", action="append", default=[], type=parse_glob_value, metavar="GLOB=WxH",
                   help="Treat matching images as sprite sheets of WxH frames (row-major) and re-lay them as a "
                        "vertical strip of legal sprite shapes, e.g. 'img/hero*.png=24x32' (repeatable)")
    p.add_argument("--dither", action="store_true",
                   help="Enable Floyd-Steinberg dithering during palette quantization (off by default)")
    p.add_argument("--sample-rate", type=int, default=16000,
                   help="Target SFX WAV sample rate in Hz (default: 16000 = Butano's default mixing rate; "
                        "Butano recommends 22050 for higher quality)")
    p.add_argument("--max-sfx-seconds", type=float, default=10.0,
                   help="Warn when a converted sound effect is longer than this (likely BGM; default: 10)")
    p.add_argument("--midi-to-wav", action="store_true",
                   help="Render MIDI to a (large) 8-bit WAV sound effect via timidity/fluidsynth instead of "
                        "requiring a tracker-module conversion")
    p.add_argument("--dry-run", action="store_true",
                   help="Inspect and classify assets without writing files (works even without Pillow)")
    args = p.parse_args(argv)
    for _pat, val in args.sprite_frame:
        try:
            parse_wxh(val)
        except argparse.ArgumentTypeError as exc:
            p.error(f"--sprite-frame: {exc}")
    for _pat, val in args.type_override:
        if val not in ("sprite", "regular_bg"):
            p.error(f"--type-override: type must be sprite or regular_bg, got '{val}'")
    if args.resize_mode == "fit" and args.source_res is None:
        p.error("--resize-mode fit needs --source-res WxH (the J2ME screen size) so every image gets the same scale")
    if args.max_width <= 0 or args.max_height <= 0:
        p.error("--max-width and --max-height must be positive")
    if args.sample_rate < 1000 or args.sample_rate > 48000:
        p.error("--sample-rate must be within 1000..48000")
    if args.max_sfx_seconds < 0:
        p.error("--max-sfx-seconds must be >= 0")
    return args


def main(argv: Optional[list[str]] = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)

    proj_dir = Path(args.project_dir).resolve()
    raw_dir = Path(args.raw_dir).resolve() if args.raw_dir else proj_dir / "decompiled_java" / "raw_assets"
    gfx_dir = Path(args.graphics_dir).resolve() if args.graphics_dir else proj_dir / "graphics"
    aud_dir = Path(args.audio_dir).resolve() if args.audio_dir else proj_dir / "audio"

    if not raw_dir.is_dir():
        print(f"[ERROR] Input raw assets directory not found: {raw_dir}", file=sys.stderr)
        return 1

    if not args.dry_run and not HAS_PIL:
        print(
            "[ERROR] Pillow (PIL) is required to quantize and write GBA BMP graphics.\n"
            "  Install it with: python3 -m pip install pillow\n"
            "  (Or run with --dry-run to inspect asset discovery without Pillow.)",
            file=sys.stderr,
        )
        return 1

    scale: Optional[float] = None
    if args.resize_mode == "fit":
        sw, sh = args.source_res
        scale = min(args.max_width / sw, args.max_height / sh)
        print(f"[INFO] Uniform fit scale {scale:.4f} ({sw}x{sh} -> <= {args.max_width}x{args.max_height})")
    crop_max = (args.max_width, args.max_height) if args.resize_mode == "crop" else None

    if not args.dry_run:
        gfx_dir.mkdir(parents=True, exist_ok=True)
        aud_dir.mkdir(parents=True, exist_ok=True)

    used_gfx_names: set[str] = set(RESERVED_GFX_NAMES)
    used_aud_names: set[str] = set()

    img_ok = img_err = 0
    tracker_ok = wav_ok = 0
    midi_manual: list[str] = []
    aud_skip = 0

    for src_path in sorted(raw_dir.rglob("*")):
        if not src_path.is_file():
            continue
        rel = src_path.relative_to(raw_dir)
        rel_posix = rel.as_posix()
        ext = src_path.suffix.lower()
        if rel.parts and rel.parts[0].upper() == "META-INF":
            continue

        # 1. Images: real images, disguised .mid PNGs, PNGs embedded in .bin/.dat/extension-less blobs.
        try:
            blobs = recover_images(src_path, rel)
        except Exception as exc:
            print(f"[WARN] Image recovery failed for {rel}: {exc}", file=sys.stderr)
            img_err += 1
            continue

        if blobs:
            forced = match_glob(rel_posix, args.type_override) or args.asset_type
            frame_txt = match_glob(rel_posix, args.sprite_frame)
            frame = parse_wxh(frame_txt) if frame_txt else None
            for bi, blob in enumerate(blobs):
                base = rel.with_suffix("").as_posix() + (f"_{bi}" if len(blobs) > 1 else "")
                stem = sanitize_c_ident(base, used_gfx_names)
                label = f"{rel}" + (f"#{bi}" if len(blobs) > 1 else "")
                if args.dry_run:
                    w = h = 0
                    if blob[:8] == PNG_SIG and len(blob) >= 24:
                        w, h = struct.unpack(">II", blob[16:24])
                    elif HAS_PIL:
                        try:
                            with Image.open(io.BytesIO(blob)) as probe_img:
                                w, h = probe_img.size
                        except Exception:
                            w = h = 0
                    if frame:
                        atype = "sprite"
                    elif w > 0 and h > 0 or forced != "auto":
                        atype = classify_asset_type(w, h, forced)
                    else:
                        atype = "unknown"
                    print(f"[DRY-RUN][GFX] {label} -> graphics/{stem}.bmp ({atype}, {args.bpp}bpp, src={w}x{h})")
                    img_ok += 1
                    continue
                try:
                    with Image.open(io.BytesIO(blob)) as pil_img:
                        pil_img.load()
                        nw, nh, atype, warns = convert_image_to_gba(
                            pil_img,
                            gfx_dir / f"{stem}.bmp",
                            gfx_dir / f"{stem}.json",
                            forced,
                            args.bpp,
                            scale,
                            crop_max,
                            frame,
                            args.dither,
                        )
                except Exception as exc:
                    print(f"[WARN] Image conversion failed for {label}: {exc}", file=sys.stderr)
                    img_err += 1
                    continue
                print(f"[GFX] {label} -> graphics/{stem}.bmp ({atype}, {args.bpp}bpp, {nw}x{nh})")
                for warn in warns:
                    print(f"      note: {warn}")
                img_ok += 1
            continue

        # 2. Tracker modules -> bn::music_items (Maxmod native BGM)
        if ext in TRACKER_EXTS:
            stem = sanitize_c_ident(rel.with_suffix("").as_posix(), used_aud_names)
            dst = aud_dir / f"{stem}{ext}"
            if not tracker_magic_ok(src_path):
                print(f"[WARN] {rel}: header does not look like a valid {ext} module; mmutil may reject it.",
                      file=sys.stderr)
            if args.dry_run:
                print(f"[DRY-RUN][MUSIC] {rel} -> audio/{dst.name} (bn::music_items::{stem})")
            else:
                if src_path.resolve() != dst.resolve():
                    shutil.copy2(src_path, dst)
                print(f"[MUSIC] {rel} -> audio/{dst.name} (bn::music_items::{stem})")
            tracker_ok += 1
            continue

        # 3. MIDI = J2ME background music: needs a tracker conversion (or --midi-to-wav)
        if ext in MIDI_EXTS:
            with src_path.open("rb") as mf:
                is_midi = mf.read(4) == b"MThd"
            if not is_midi:
                print(f"[WARN] {rel}: .mid file is neither MIDI (no MThd) nor a recoverable PNG; skipped.",
                      file=sys.stderr)
                aud_skip += 1
                continue
            if not args.midi_to_wav:
                midi_manual.append(rel_posix)
                print(f"[MIDI] {rel}: Maxmod cannot play MIDI. Convert it to .xm/.it/.mod/.s3m (e.g. OpenMPT "
                      f"File > Import MIDI) and put the module in audio/ for bn::music.")
                continue

        # 4. SFX conversion to 8-bit unsigned mono WAV -> bn::sound_items
        if ext in WAV_EXTS or ext in FFMPEG_AUDIO_EXTS or ext in MIDI_EXTS:
            stem = sanitize_c_ident(rel.with_suffix("").as_posix(), used_aud_names)
            dst_wav = aud_dir / f"{stem}.wav"
            if args.dry_run:
                print(f"[DRY-RUN][SFX] {rel} -> audio/{dst_wav.name} (u8 mono {args.sample_rate} Hz, "
                      f"bn::sound_items::{stem})")
                wav_ok += 1
                continue
            try:
                status = convert_audio_file(src_path, dst_wav, args.sample_rate, args.midi_to_wav)
            except (subprocess.CalledProcessError, wave.Error, ValueError, OSError) as exc:
                print(f"[WARN] Audio conversion failed for {rel}: {exc}", file=sys.stderr)
                status = "skipped"
            if status.startswith("copied") or status.startswith("converted"):
                info = wav_info(dst_wav)
                secs = (info[3] / info[0]) if info else 0.0
                print(f"[SFX] {rel} -> audio/{dst_wav.name} ({status}, {secs:.2f}s, bn::sound_items::{stem})")
                if secs > args.max_sfx_seconds:
                    print(f"      note: {secs:.1f}s / {dst_wav.stat().st_size // 1024} KB of ROM. bn::sound_item is "
                          f"for SFX; if this is background music convert it to a tracker module for bn::music.")
                wav_ok += 1
            else:
                aud_skip += 1
            continue

        if ext in UNSUPPORTED_AUDIO_EXTS:
            print(f"[WARN] {rel}: {ext} (SMAF/ringtone) audio is not supported; recreate it as .xm/.mod or .wav.",
                  file=sys.stderr)
            aud_skip += 1

    print(
        f"Summary: graphics={img_ok} (errors={img_err}), music_modules={tracker_ok}, sfx_wav={wav_ok}, "
        f"midi_needing_tracker_conversion={len(midi_manual)}, audio_skipped={aud_skip}"
    )
    return 0 if img_err == 0 else 2


if __name__ == "__main__":
    raise SystemExit(main())
