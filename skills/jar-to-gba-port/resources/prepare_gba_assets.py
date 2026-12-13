#!/usr/bin/env python3
"""
Normalize J2ME / 2D mobile assets into GBA Butano `graphics/` and `audio/` directories.

Inherited J2ME recovery logic from j2me-cpp-porter:
- Magic-byte PNG extraction (recovers PNGs embedded in disguised .mid/.bin blobs)
- Stripped-header PNG reconstruction (reconstructs data/tex/*.mid raw IHDR/PLTE/tRNS/IDAT payloads)
- PNG signature, chunk CRC, and zlib IDAT verification

GBA Butano normalization:
- Optionally downscales/crops images to <= 240x160 (GBA native screen)
- Pads dimensions to 8px multiples (GBA tile alignment)
- Quantizes to 16 colors (4bpp) or 256 colors (8bpp) with transparent index 0 (#FF00FF)
- Writes uncompressed 4bpp/8bpp BMP + Butano JSON metadata into `graphics/`
- Converts .wav/.ogg/.mp3/.mid to 8-bit unsigned mono 16000Hz .wav via ffmpeg/sox,
  and copies .mod/.xm/.it/.s3m tracker modules directly into `audio/` for Maxmod.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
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
AUDIO_CONV_EXTS = {".wav", ".ogg", ".mp3", ".mid", ".midi"}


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

    chunks = [PNG_SIG]
    ihdr = struct.pack(">IIBBBBB", w, h, bit_depth, color_type, 0, 0, 0)
    chunks.append(make_chunk(b"IHDR", ihdr))

    if color_type == 3:
        plte_len = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        pos += 4
        plte = raw_bytes[pos : pos + plte_len]
        pos += plte_len
        chunks.append(make_chunk(b"PLTE", plte))

        next_val = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        pos += 4
        if next_val == 1951551059:  # "tRNS"
            trns_count = raw_bytes[pos]
            pos += 1
            if trns_count == 0:
                trns_count = 256
            transp_idx = raw_bytes[pos]
            pos += 1
            trns = bytes(0 if i == transp_idx else 255 for i in range(trns_count))
            chunks.append(make_chunk(b"tRNS", trns))
            idat_len = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
            pos += 4
        else:
            idat_len = next_val
    elif color_type == 6:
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


def extract_png_by_magic(raw_bytes: bytes) -> Optional[bytes]:
    """Scan raw bytes for an embedded PNG signature through IEND chunk."""
    start = raw_bytes.find(PNG_SIG)
    if start == -1:
        return None
    pos = start + 8
    while pos + 12 <= len(raw_bytes):
        length = struct.unpack(">I", raw_bytes[pos : pos + 4])[0]
        ctype = raw_bytes[pos + 4 : pos + 8]
        chunk_end = pos + 12 + length
        if chunk_end > len(raw_bytes):
            return None
        if ctype == b"IEND":
            return raw_bytes[start:chunk_end]
        pos = chunk_end
    return None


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


def sanitize_c_ident(name: str, used: set[str]) -> str:
    stem = re.sub(r"[^a-z0-9_]", "_", name.lower())
    stem = re.sub(r"_+", "_", stem).strip("_")
    if not stem or stem[0].isdigit():
        stem = f"asset_{stem}" if stem else "asset"
    candidate = stem
    idx = 2
    while candidate in used:
        candidate = f"{stem}_{idx}"
        idx += 1
    used.add(candidate)
    return candidate


def classify_asset_type(rel_path: Path, width: int, height: int, forced: str) -> str:
    if forced != "auto":
        return forced
    parts_low = "/".join(p.lower() for p in rel_path.parts)
    if any(k in parts_low for k in ("/bg", "bg/", "background", "backdrop", "logo", "title", "splash", "map_bg")):
        return "regular_bg"
    if width > 64 or height > 64:
        return "regular_bg"
    return "sprite"


def write_indexed_bmp(path: Path, width: int, height: int, indices: list[int], palette: list[tuple[int, int, int]], bpp: int) -> None:
    """Write uncompressed Windows BMP (4bpp or 8bpp) with deterministic palette index 0."""
    if bpp not in (4, 8):
        raise ValueError(f"Unsupported BMP bpp: {bpp}")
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
            for x in range(width):
                pixel_data.append(indices[row_start + x] & 0xFF)
        if pad_len:
            pixel_data.extend(b"\x00" * pad_len)

    header_size = 14 + 40 + len(color_table)
    file_size = header_size + len(pixel_data)
    file_hdr = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, header_size)
    info_hdr = struct.pack(
        "<IiiHHIIiiII",
        40,              # biSize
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


def convert_image_to_gba(
    img: "Image.Image",
    out_bmp: Path,
    out_json: Path,
    asset_type: str,
    bpp: int,
    max_w: int,
    max_h: int,
    resize_mode: str,
    dither: bool,
) -> tuple[int, int]:
    rgba = img.convert("RGBA")
    w, h = rgba.size

    if resize_mode == "fit" and (w > max_w or h > max_h):
        scale = min(max_w / w, max_h / h)
        nw = max(1, int(round(w * scale)))
        nh = max(1, int(round(h * scale)))
        rgba = rgba.resize((nw, nh), Image.Resampling.NEAREST)
        w, h = rgba.size
    elif resize_mode == "crop" and (w > max_w or h > max_h):
        rgba = rgba.crop((0, 0, min(w, max_w), min(h, max_h)))
        w, h = rgba.size

    # Align canvas to 8px multiples (GBA tile size = 8x8)
    aligned_w = max(8, ((w + 7) // 8) * 8)
    aligned_h = max(8, ((h + 7) // 8) * 8)
    if aligned_w != w or aligned_h != h:
        canvas = Image.new("RGBA", (aligned_w, aligned_h), (0, 0, 0, 0))
        canvas.paste(rgba, (0, 0))
        rgba = canvas
        w, h = aligned_w, aligned_h

    get_data = rgba.get_flattened_data if hasattr(rgba, "get_flattened_data") else rgba.getdata
    raw_pixels = list(get_data())
    transparent_mask = []
    opaque_rgb = []
    for r, g, b, a in raw_pixels:
        if a < 128 or (r, g, b) == TRANS_RGB:
            transparent_mask.append(True)
            opaque_rgb.append((0, 0, 0))
        else:
            transparent_mask.append(False)
            # Prevent opaque pixels from matching magenta transparency key
            if r == 255 and g == 0 and b == 255:
                opaque_rgb.append((254, 0, 254))
            else:
                opaque_rgb.append((r, g, b))

    max_opaque = (16 if bpp == 4 else 256) - 1
    rgb_img = Image.new("RGB", (w, h))
    rgb_img.putdata(opaque_rgb)
    dither_mode = Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE
    quant = rgb_img.quantize(colors=max_opaque, method=Image.Quantize.MEDIANCUT, dither=dither_mode)

    q_pal = quant.getpalette() or []
    palette: list[tuple[int, int, int]] = [TRANS_RGB]
    for i in range(max_opaque):
        base = i * 3
        if base + 2 < len(q_pal):
            palette.append((q_pal[base], q_pal[base + 1], q_pal[base + 2]))
        else:
            palette.append((0, 0, 0))

    get_q = quant.get_flattened_data if hasattr(quant, "get_flattened_data") else quant.getdata
    q_data = list(get_q())
    final_indices = [
        0 if is_trans else min(max_opaque, int(q_idx) + 1)
        for is_trans, q_idx in zip(transparent_mask, q_data)
    ]

    write_indexed_bmp(out_bmp, w, h, final_indices, palette, bpp)
    meta = {
        "type": asset_type,
        "bpp_mode": "bpp_4" if bpp == 4 else "bpp_8",
    }
    out_json.write_text(json.dumps(meta, indent=4) + "\n", encoding="utf-8")
    return w, h


def recover_image_bytes(src_path: Path) -> Optional[bytes]:
    """Return valid PNG/image bytes for regular images, disguised .mid PNGs, or stripped PNGs."""
    raw = src_path.read_bytes()
    if src_path.suffix.lower() in IMAGE_EXTS:
        if raw[:8] == PNG_SIG:
            verify_png(raw, str(src_path))
        return raw

    if src_path.suffix.lower() == ".mid":
        # J2ME disguised or embedded PNG inside .mid
        if raw.startswith(b"MThd"):
            return None  # Genuine MIDI file
        embedded = extract_png_by_magic(raw)
        if embedded is not None:
            verify_png(embedded, str(src_path))
            return embedded
        # Try J2ME stripped-header PNG (e.g. data/tex/*.mid)
        if any(p.lower() in ("tex", "img", "spr", "ui", "logo") for p in src_path.parts):
            rebuilt = reconstruct_stripped_png(raw)
            verify_png(rebuilt, str(src_path))
            return rebuilt
    return None


def convert_audio_file(src_path: Path, dst_wav: Path, sample_rate: int, dry_run: bool) -> str:
    ext = src_path.suffix.lower()
    ffmpeg = shutil.which("ffmpeg")
    sox = shutil.which("sox")

    if ext in (".mid", ".midi"):
        timidity = shutil.which("timidity")
        fluidsynth = shutil.which("fluidsynth")
        if dry_run:
            return "dry-run-midi"
        tmp_wav = dst_wav.with_suffix(".tmp.wav")
        rendered = False
        if timidity:
            res = subprocess.run([timidity, str(src_path), "-Ow", "-o", str(tmp_wav)], capture_output=True)
            rendered = res.returncode == 0 and tmp_wav.is_file()
        elif fluidsynth:
            # Attempt default soundfont if configured via environment
            sf2 = os.environ.get("GBA_SOUNDFONT", "/usr/share/sounds/sf2/FluidR3_GM.sf2")
            if os.path.isfile(sf2):
                res = subprocess.run([fluidsynth, "-ni", sf2, str(src_path), "-F", str(tmp_wav), "-r", str(sample_rate)], capture_output=True)
                rendered = res.returncode == 0 and tmp_wav.is_file()
        if not rendered:
            print(
                f"[WARN] Skipping MIDI '{src_path.name}': no timidity/fluidsynth+soundfont available. "
                f"Convert to .mod/.xm for Maxmod or render to WAV first.",
                file=sys.stderr,
            )
            return "skipped"
        src_for_pcm = tmp_wav
    else:
        if dry_run:
            return "dry-run-audio"
        src_for_pcm = src_path

    try:
        if ffmpeg:
            cmd = [
                ffmpeg, "-y", "-loglevel", "error",
                "-i", str(src_for_pcm),
                "-ac", "1", "-ar", str(sample_rate),
                "-acodec", "pcm_u8",
                str(dst_wav),
            ]
            subprocess.run(cmd, check=True)
            return "converted-ffmpeg"
        if sox:
            cmd = [
                sox, str(src_for_pcm),
                "-c", "1", "-r", str(sample_rate),
                "-b", "8", "-e", "unsigned-integer",
                str(dst_wav),
            ]
            subprocess.run(cmd, check=True)
            return "converted-sox"
        print(
            f"[WARN] Neither 'ffmpeg' nor 'sox' found on PATH; cannot convert '{src_path.name}' "
            f"to 8-bit mono {sample_rate}Hz WAV for Maxmod.",
            file=sys.stderr,
        )
        return "skipped"
    finally:
        if ext in (".mid", ".midi"):
            tmp_wav = dst_wav.with_suffix(".tmp.wav")
            if tmp_wav.exists():
                tmp_wav.unlink()


def parse_args(argv: list[str]) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Recover J2ME/mobile assets and normalize them for GBA Butano (graphics/ & audio/)."
    )
    p.add_argument(
        "--project-dir",
        default=".",
        help="Target GBA project directory containing decompiled_java/raw_assets (default: current directory)",
    )
    p.add_argument(
        "--raw-dir",
        default=None,
        help="Override input raw assets directory (default: <project-dir>/decompiled_java/raw_assets)",
    )
    p.add_argument(
        "--graphics-dir",
        default=None,
        help="Override output graphics directory (default: <project-dir>/graphics)",
    )
    p.add_argument(
        "--audio-dir",
        default=None,
        help="Override output audio directory (default: <project-dir>/audio)",
    )
    p.add_argument(
        "--bpp",
        type=int,
        choices=(4, 8),
        default=4,
        help="Palette depth for BMP output: 4 (16 colors, default) or 8 (256 colors)",
    )
    p.add_argument(
        "--max-width",
        type=int,
        default=240,
        help="Maximum image width before downscale/crop (default: 240)",
    )
    p.add_argument(
        "--max-height",
        type=int,
        default=160,
        help="Maximum image height before downscale/crop (default: 160)",
    )
    p.add_argument(
        "--resize-mode",
        choices=("fit", "crop", "none"),
        default="fit",
        help="How oversized images (> max-width x max-height) are normalized (default: fit)",
    )
    p.add_argument(
        "--asset-type",
        choices=("auto", "sprite", "regular_bg"),
        default="auto",
        help="Butano JSON metadata type (default: auto)",
    )
    p.add_argument(
        "--dither",
        action="store_true",
        help="Enable Floyd-Steinberg dithering during palette quantization (off by default)",
    )
    p.add_argument(
        "--sample-rate",
        type=int,
        default=16000,
        help="Target Maxmod WAV sample rate in Hz (default: 16000)",
    )
    p.add_argument(
        "--dry-run",
        action="store_true",
        help="Inspect and classify assets without writing files (works even without Pillow)",
    )
    return p.parse_args(argv)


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

    if not args.dry_run:
        gfx_dir.mkdir(parents=True, exist_ok=True)
        aud_dir.mkdir(parents=True, exist_ok=True)

    used_gfx_names: set[str] = set()
    used_aud_names: set[str] = set()

    img_ok = 0
    img_err = 0
    tracker_ok = 0
    wav_ok = 0
    aud_skip = 0

    for src_path in sorted(raw_dir.rglob("*")):
        if not src_path.is_file():
            continue
        rel = src_path.relative_to(raw_dir)
        ext = src_path.suffix.lower()

        # 1. Check image / disguised PNG / stripped PNG
        if ext in IMAGE_EXTS or ext == ".mid":
            try:
                img_bytes = recover_image_bytes(src_path)
            except Exception as exc:
                print(f"[WARN] Image recovery failed for {rel}: {exc}", file=sys.stderr)
                img_err += 1
                continue

            if img_bytes is not None:
                stem = sanitize_c_ident(rel.with_suffix("").as_posix(), used_gfx_names)
                if args.dry_run:
                    w = h = 0
                    if img_bytes[:8] == PNG_SIG and len(img_bytes) >= 24:
                        w, h = struct.unpack(">II", img_bytes[16:24])
                    atype = classify_asset_type(rel, w, h, args.asset_type)
                    print(f"[DRY-RUN][GFX] {rel} -> graphics/{stem}.bmp ({atype}, {args.bpp}bpp, src={w}x{h})")
                    img_ok += 1
                else:
                    import io

                    with Image.open(io.BytesIO(img_bytes)) as pil_img:
                        atype = classify_asset_type(rel, pil_img.width, pil_img.height, args.asset_type)
                        nw, nh = convert_image_to_gba(
                            pil_img,
                            gfx_dir / f"{stem}.bmp",
                            gfx_dir / f"{stem}.json",
                            atype,
                            args.bpp,
                            args.max_width,
                            args.max_height,
                            args.resize_mode,
                            args.dither,
                        )
                    print(f"[GFX] {rel} -> graphics/{stem}.bmp ({atype}, {args.bpp}bpp, {nw}x{nh})")
                    img_ok += 1
                continue

        # 2. Tracker modules (Maxmod native)
        if ext in TRACKER_EXTS:
            stem = sanitize_c_ident(rel.with_suffix("").as_posix(), used_aud_names)
            dst = aud_dir / f"{stem}{ext}"
            if args.dry_run:
                print(f"[DRY-RUN][AUDIO-TRACKER] {rel} -> audio/{dst.name}")
            else:
                shutil.copy2(src_path, dst)
                print(f"[AUDIO-TRACKER] {rel} -> audio/{dst.name}")
            tracker_ok += 1
            continue

        # 3. Audio conversion to 8-bit mono 16kHz WAV
        if ext in AUDIO_CONV_EXTS:
            stem = sanitize_c_ident(rel.with_suffix("").as_posix(), used_aud_names)
            dst_wav = aud_dir / f"{stem}.wav"
            status = convert_audio_file(src_path, dst_wav, args.sample_rate, args.dry_run)
            if status.startswith("dry-run"):
                print(f"[DRY-RUN][AUDIO-WAV] {rel} -> audio/{dst_wav.name} (u8 mono {args.sample_rate}Hz)")
                wav_ok += 1
            elif status.startswith("converted"):
                print(f"[AUDIO-WAV] {rel} -> audio/{dst_wav.name} ({status})")
                wav_ok += 1
            else:
                aud_skip += 1

    print(
        f"Summary: graphics={img_ok} (errors={img_err}), "
        f"tracker_audio={tracker_ok}, wav_audio={wav_ok} (skipped={aud_skip})"
    )
    return 0 if img_err == 0 else 2


if __name__ == "__main__":
    raise SystemExit(main())
