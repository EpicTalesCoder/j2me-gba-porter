---
name: jar-to-gba-port
description: >-
  Complete 5-phase workflow, scripts, and Butano starter kit for porting J2ME / Java .jar games
  directly to Game Boy Advance (.gba) ROMs via devkitARM + Butano (C++20-compatible code, no exceptions/RTTI).
  Uses static zero-heap allocation, bn::fixed math, 240x160 Tiled BG + OAM sprites, offline pre-baked
  Vietnamese bitmap fonts, Maxmod audio, L/R Quick-Wheel keypad mapping, and arm-none-eabi-size + timed mGBA
  smoke checks. Also serves as the shared GBA Backend (Phases 2-5) for mobile-2d-to-gba-demake.
  Don't use for desktop/SDL2 C++ ports or for debugging an existing GBA build (use gba-port-qa-debug).
---

# Porting J2ME / Java `.JAR` Games to Game Boy Advance (Butano)

Use this skill when porting a Java/J2ME game (`.jar`) to a playable Game Boy Advance (`.gba`) ROM using **devkitARM + Butano**, targeting real GBA hardware constraints: **240×160** LCD, **16.78 MHz ARM7TDMI** (no FPU, no hardware divide), **32 KB IWRAM**, **256 KB EWRAM**, **96 KB VRAM** (64 KB BG + 32 KB OBJ in tile modes), **1 KB OAM = 128 sprites** (32 affine matrices), **1 KB palette RAM** (256 BG + 256 OBJ colours, RGB555), **32 MB ROM**, **32 KB SRAM** saves.

> **C++ standard:** Butano's `codegen_options.mak` builds with `-std=c++23 -fno-rtti -fno-exceptions` (Butano 21.x). The kit's runtime is written as portable C++20 so the same files also build on the host with `g++ -std=c++20 -DHOST_QA_TEST`. Never use exceptions, RTTI, or the heap.

> **Shared GBA Backend:** The sibling skill [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) acts as the frontend extractor + feasibility gate for 2D `.apk`/`.ipa` games and **delegates directly to this skill's Phase 2–5 pipeline** once sprites, audio, and logic specs are extracted.

## Bundled Kit Contents

Run every script with `--help` first instead of reading its source.

- **Decompilers & Build/Verify Scripts** (`./scripts/`):
  - [decompile_jar.sh](./scripts/decompile_jar.sh) `[--lib <jar>]... [--keep] [--offline] <game.jar> [project_dir]` using `vineflower-1.12.0.jar` + `cfr-0.152.jar` (bundled in the full plugin/repo; in `< 2 MiB` Cloud Personal Skills without bundled JARs, automatically downloaded from official GitHub Releases with pinned SHA-256 verification and cached under `~/.cache/j2me-gba-porter/decompilers/`; needs `java`, `unzip`; exit codes `0`=ok, `1`=input/unpack error, `2`=one decompiler failed, `3`=both failed)
  - [build_and_verify_gba.sh](./scripts/build_and_verify_gba.sh) `[--host-tests | --with-host-tests | --check-only] [--docker[=IMAGE]] [--allow-warnings] [--frames N] [--no-emu] [project_dir] [test_cpp ...]` — builds with `make -j<cores>`, fails on compiler warnings in project sources, enforces IWRAM/EWRAM/ROM budgets from `arm-none-eabi-size -A`, and runs a GDB-verified mGBA smoke test (`N` calls to `bn::core::update()`, default 120)
- **Templates, Asset Converters & GBA Runtime Kit** (`./resources/`):
  - [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl), [prepare_gba_assets.py](./resources/prepare_gba_assets.py), [gen_vn_font_gba.py](./resources/gen_vn_font_gba.py) (both need Python 3 + Pillow), and [ui.ttf](./resources/ui.ttf)
  - GBA Platform layer (`./resources/gba_platform/`): `GbaPlatform.*` (`bn::core::init()`, frame/tick clocks, ROM asset table, UTF-8/UTF-16 helpers), `GbaDisplay.*` (`ViewportMode::Crop`/`PanCamera`/`Fit` + `updateCpuBudget()` over `bn::core::last_cpu_usage()`), `GbaInput.*` (D-pad/A/B/L/R/Start/Select -> J2ME keycodes), `GbaAudio.*` (Maxmod BGM/SFX via `bn::music_item`/`bn::sound_item`), `GbaSave.*` (32 KB SRAM slots + `"JGB1"` magic + version + CRC)
  - GBA Engine wrappers (`./resources/gba_engine/`): `GbaTypes.hpp` (`ByteReader`/`ByteWriterView`, `floorDivPow2`/`floorDiv16`, `FixedQ12` <-> `bn::fixed`, `StaticPool<T, Capacity>`, `StaticQueue`, `FixedU16String<N>`, J2ME anchor/transform/keycode enums), `GbaGraphics.*` (top-left placement + `decomposeTransform` for all 8 J2ME transforms), `GbaBitmapFont.*` (offline Vietnamese 4bpp glyph lookup, `setTileSize`, word wrap), `GbaQuickWheel.*` (L/R radial / keypad overlay selector)
  - Dual-Target Host QA (`./resources/qa/`): `gba_qa_checks.hpp` and `test_gba_smoke_template.cpp` (built by `build_and_verify_gba.sh --host-tests`, no devkitARM needed)

## Deep-Dive References (Read Before Porting)

- [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) — Mapping J2ME `MIDlet`, `Canvas`/`GameCanvas`, `Graphics`, `RecordStore`, `Thread`, and `DataInputStream` to Butano & GBA hardware.
- [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md) — Hard IWRAM/EWRAM/VRAM/OAM/ROM budgets, Mode 0/1 vs Mode 3/4 trade-offs, Butano BG/sprite size rules, `bn::fixed`, static pools, and `BN_DATA_EWRAM` / `BN_CODE_IWRAM` placement.
- [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md) — Compressing 19 J2ME keys (`0-9`, `*`, `#`, `LSK`, `RSK`, arrows, `FIRE`) and `GameCanvas.getKeyStates()` onto 10 GBA buttons using the **L/R Quick-Wheel**.
- [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md) — Pre-baked 4bpp `8x16` (default) / `8x8` sprite Vietnamese bitmap font (`bn::sprite_items::vn_font`) via `gen_vn_font_gba.py`, UTF-8/UTF-16 lookup, and `240x160` HUD/dialog wrapping.
- Troubleshooting & pre-release checks: [gba-port-qa-debug](../gba-port-qa-debug/SKILL.md)

---

## 5-Phase J2ME `.JAR` → GBA `.GBA` Porting Workflow

### Phase 1: Decompile & Audit the Original `.JAR`
*(Skip to Phase 2 when invoked by [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) after its Feasibility Gate & Demake Spec.)*
1. Run `./scripts/decompile_jar.sh <game.jar> <project_dir>` (`project_dir` defaults to the current directory; pass `--lib <midp_stub.jar>` if you have MIDP/Nokia stub JARs, `--keep` to preserve prior output). It creates `<project_dir>/decompiled_java/raw_assets/` (unzipped `.jar`), `decompiled_java/src_vineflower/` and `decompiled_java/src_cfr/`, then prints `META-INF/MANIFEST.MF`.
2. Inspect `META-INF/MANIFEST.MF` (`MIDlet-1`, `MicroEdition-Profile`) and the main `MIDlet`/`Canvas` classes, cross-checking Vineflower against CFR where one fails on obfuscated bytecode:
   - Record original resolution (`origW x origH`, e.g., `128x160`, `176x208`, `240x320`), tick delay (`frameDelayMs` -> adapt to the ~59.73 Hz GBA VBlank via a fixed-step accumulator), binary data formats, `RecordStore` schema, and total sprite/audio counts.
   - Audit dynamic allocations (`new` in game loops, large `byte[][]`/`short[][]` map arrays, runtime `.ttf` usage) and plan `StaticPool` capacities and `BN_DATA_EWRAM` / `BN_DATA_EWRAM_BSS` placement against [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md).
3. Read [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) before authoring any C++ files.

### Phase 2: Normalize GBA Assets & Pre-Bake Vietnamese Bitmap Font
*(Shared GBA Backend entry point for both J2ME ports and `mobile-2d-to-gba-demake`.)*
1. Run `python3 ./resources/prepare_gba_assets.py --project-dir <project_dir>` (reads `<project_dir>/decompiled_java/raw_assets/`; pass `--raw-dir <project_dir>/demake_assets` for demakes; `--dry-run` classifies without writing and works without Pillow):
   - Recovers disguised `.mid` PNGs and stripped-header PNG blobs via magic bytes & `IHDR`/`IDAT`/CRC repair.
   - Quantizes images to **4bpp (15 colours + transparent, default)** or **8bpp (255 + transparent)** via `--bpp 4|8` with **palette index 0 = transparent** (alpha or `#FF00FF`), pads single sprites to the smallest containing `bn::sprite_shape_size` (`8x8`…`64x64`), pads `regular_bg` canvases to multiples of `256x256`, and writes indexed `.bmp` + Butano `.json` into `<project_dir>/graphics/`.
   - Resize & sheet flags: `--resize-mode none` (default, 1:1 pixels for `Crop`/`PanCamera`), `fit` (requires `--source-res WxH`, scales every image uniformly for `GbaDisplay::Fit`), or `crop` (crops `regular_bg` to `--max-width`/`--max-height`, default `240x160`). Use `--type-override GLOB=TYPE` and `--sprite-frame GLOB=WxH` (repeatable) to override auto classification or re-lay sprite sheets into vertical strips of legal sprite frames.
   - Audio into `<project_dir>/audio/`: tracker modules (`.mod`, `.xm`, `.s3m`, `.it`) are copied as Butano music; `.wav`/`.ogg`/`.mp3` are converted with `ffmpeg` or `sox` to **8-bit mono `.wav`** at `--sample-rate` (default `16000` Hz = Butano's default mix rate; `22050` Hz for higher quality; warns if longer than `--max-sfx-seconds`, default 10 s). `.mid` requires manual tracker conversion unless `--midi-to-wav` is passed (uses `timidity`/`fluidsynth`). Never ship raw `.mp3`/`.ogg`/`.aac`/`.amr`.
2. Pre-bake the Vietnamese bitmap font offline (**runtime `.ttf` rasterization is strictly forbidden on GBA**):
   - Run `python3 ./resources/gen_vn_font_gba.py --project-dir <project_dir>` (default `--ttf resources/ui.ttf`, `--font-size 8`, `--tile-width 8 --tile-height 16`, `--line-height 12`, `--baseline-y auto`; add `--shadow` for a 1 px drop shadow, `--no-uppercase-accents` to drop 67 uppercase accented glyphs and rely on runtime lowercase fallback, `--dry-run` for a size estimate). It writes `graphics/vn_font.bmp` + `graphics/vn_font.json` (`{"type": "sprite", "bpp_mode": "bpp_4", "height": 16}` → `bn::sprite_items::vn_font`, 229 glyphs ≈ 14.6 KB in ROM) and `src/gba_engine/GbaFontGlyphs.inc` (`constexpr` codepoint -> tile table in ROM, 0 bytes RAM). Register both `registerGlyphTable(...)` and `setTileSize(kGbaFontTileWidth, kGbaFontTileHeight)`. See [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md).

### Phase 3: Bootstrap the Butano GBA Project
1. Copy [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl) -> `<project_dir>/Makefile` and set `TARGET` (output `<TARGET>.gba`), `ROMTITLE` (≤ 12 uppercase ASCII chars) and `ROMCODE` (4 uppercase ASCII chars). It mirrors Butano's `template/Makefile`: `LIBBUTANO := $(BUTANO)/butano` (export `BUTANO` = **root of the Butano repo**), `SOURCES := src src/gba_platform src/gba_engine` (Butano does not recurse — list every source dir), `GRAPHICS := graphics`, `AUDIO := audio`, `PYTHON := python3`, and `include $(LIBBUTANOABS)/butano.mak` (auto-detects `DEVKITARM` or `WONDERFUL_TOOLCHAIN`). Butano already adds `-std=c++23 -fno-rtti -fno-exceptions` plus strict warnings; `-Werror` is intentionally omitted from `USERCXXFLAGS` because it would also apply to Butano's own sources (`build_and_verify_gba.sh` enforces zero warnings on project sources instead).
2. Copy `./resources/gba_platform/*` -> `<project_dir>/src/gba_platform/`, `./resources/gba_engine/*` -> `<project_dir>/src/gba_engine/`, and `./resources/qa/*` -> `<project_dir>/qa/` (keep `qa/` out of `SOURCES`). Write `src/main.cpp` that calls `gba_platform::GbaPlatform::init()` (which calls `bn::core::init()`) and loops `beginFrame()` → game tick → `endFrame()` (which calls `bn::core::update()`).
3. Configure **240×160 PPU Display & Camera** via `GbaDisplay`:
   - Prefer **Mode 0** (`bn::regular_bg_ptr` + `bn::sprite_ptr` OAM) over CPU-heavy Mode 3/4 bitmaps.
   - Select the `GbaDisplay::initPreset(J2meResolutionPreset::Res128x160 | Res176x208 | Res240x320, mode)` viewport mode: `Crop` (1:1, centered/letterboxed in 240×160), `PanCamera` (1:1 scrolling window inside a taller/wider canvas such as `240x320`), or `Fit` (aspect-preserving fixed-point down-scale; pair with `prepare_gba_assets.py --resize-mode fit --source-res WxH`).
   - Call `GbaDisplay::updateCpuBudget()` once per frame; it reads `bn::core::last_cpu_usage()` and flags `warn` at ≥ 85 % and `critical` at ≥ 100 % of a frame.
4. Wire **L/R Quick-Wheel Keypad Mapping** via `GbaInput` + `GbaQuickWheel`:
   - Default `GbaKeyConfig`: D-pad -> `-1..-4`, `A` -> `FIRE (-5)`, `B` -> `RSK (-7)`, `Select` -> `LSK (-6)`, `Start` -> `RSK (-7)` (override `startKey`, e.g. `'0'`); hold `L` for **Radial8** (`'1'..'8'`) and `R` for **Keypad3x4** (`'1'..'9'`, `'*'`, `'0'`, `'#'`) — see [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md).

### Phase 4: Port Logic 1:1 with Zero-Heap Discipline & Fixed-Point Math
1. **Zero Heap Allocation**: Never use `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, `throw`, or `dynamic_cast`. Replace Java collections and object pools with `StaticPool<T, Capacity>`, `bn::vector<T, N>`, `bn::string<N>`, and `std::array`.
2. **ROM vs RAM Placement**:
   - Mark read-only level tables, lookup tables, and `GbaFontGlyphs.inc` `constexpr` / `const` so they stay in **ROM** (0 RAM cost).
   - Tag large mutable map/entity arrays with `BN_DATA_EWRAM` (initialized) / `BN_DATA_EWRAM_BSS` (zero-init) — `GBA_EWRAM_DATA` / `GBA_EWRAM_BSS` are host-safe aliases — so they land in **256 KB EWRAM**. Hot inner loops go in **32 KB IWRAM** with `BN_CODE_IWRAM` (alias `GBA_IWRAM_CODE`) on the declaration **and** the definition placed in a `*.bn_iwram.cpp` file so Butano compiles it as ARM (`-marm -mlong-calls`).
3. **Fixed-Point & Bitwise Math (No FPU, No Hardware Divide)**:
   - Use `bn::fixed` (20.12) / `gba_engine::FixedQ12` instead of `float`/`double`.
   - Use `ByteReader` (big-endian + Java Modified UTF-8 `readUTF`), `floorDivPow2`/`floorDiv16` to reproduce Java's arithmetic `>>` on negative scroll values, and `x * (1 << k)` instead of left-shifting negative values.
4. **Vietnamese UI & Cleanups**:
   - Strip all SMS activation gates, trial locks (`Midlet.a`), and `"vnđ"` prompts.
   - Update in-game help strings from phone keypad instructions (`phím 0-9, *, #`) to GBA instructions (`D-pad, A/B, giữ L/R mở Vòng Chọn Nhanh`).
   - Normalize Vietnamese strings to precomposed NFC offline; use `GbaBitmapFont::wrapLines()` (word-boundary wrapping on spaces, `-`, `/`, `\n`; no `maxW - spaceRefWidth` bug) and budget **32–48 OAM** for text sprites (or render dense menus into a BG tilemap) so entity OAM never starves.
   - Persist `RecordStore` data through `GbaSave::saveRecord()/loadRecord()` (1-based `recordId` `1..4`, ≤ 8176 B each) or `saveSlot()/loadSlot()` into **32 KB SRAM**; every slot carries magic `"JGB1"` + version + CRC16/CRC32 and unformatted/corrupt SRAM is rejected.

### Phase 5: Budget Verification, Host QA & mGBA Smoke Test
1. **Host C++20 Unit QA (No devkitARM needed)**:
   - Customize `<project_dir>/qa/test_gba_smoke_template.cpp` (any `qa/test_*.cpp` is auto-discovered, or pass test files explicitly) and run `./scripts/build_and_verify_gba.sh --host-tests <project_dir>`. It compiles each test with `g++ -std=c++20 -O1 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -DHOST_QA_TEST` (+ `-fsanitize=address,undefined` when supported) together with `src/gba_platform/*.cpp` and `src/gba_engine/*.cpp`, covering `ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput`+`GbaQuickWheel`, `GbaSave` CRC, and `GbaBitmapFont` Vietnamese codepoint lookup.
2. **GBA ROM Build, Section Budgets & mGBA Smoke Verification**:
   - Run `./scripts/build_and_verify_gba.sh <project_dir>` (with `DEVKITARM`/`WONDERFUL_TOOLCHAIN` & `BUTANO` set, or pass `--docker` to run inside `devkitpro/devkitarm`; `--with-host-tests` runs step 1 first; `--check-only` validates toolchain + existing `.elf`):
     - Builds `<TARGET>.elf` and `<TARGET>.gba` with `make -j<cores>` and fails on any compiler warning in project sources (pass `--allow-warnings` to downgrade to a warning).
     - Sums `arm-none-eabi-size -A` sections by address and **fails** if **IWRAM > 32,768 B**, **EWRAM > 262,144 B**, or **ROM > 33,554,432 B** (warns when IWRAM > 28 KiB or EWRAM > 240 KiB).
     - Runs an mGBA smoke test (unless `--no-emu`): attaches `gdb-multiarch`/`arm-none-eabi-gdb` to `mgba -g` to verify the ROM boots and executes `--frames N` (default `120` = 2 s @ 60 Hz) calls to `bn::core::update()` without hanging, crashing, or hitting a `BN_ASSERT` screen (falls back to a timed launch if GDB or symbols are absent). Still play-test visuals, input, audio, and saves manually.
   - Complete the pre-release audit in [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md).
