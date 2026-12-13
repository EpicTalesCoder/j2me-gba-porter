---
name: jar-to-gba-port
description: >-
  Complete 5-phase workflow, scripts, and Butano C++20 starter kit for porting J2ME / Java .jar games
  directly to Game Boy Advance (.gba) ROMs via devkitARM (-fno-exceptions -fno-rtti). Uses static zero-heap
  allocation, bn::fixed math, 240x160 Tiled BG + OAM sprites, offline pre-baked Vietnamese bitmap fonts,
  Maxmod audio, L/R Quick-Wheel keypad mapping, and arm-none-eabi-size + headless mGBA verification.
  Also serves as the shared GBA Backend (Phases 2-5) for mobile-2d-to-gba-demake.
---

# Porting J2ME / Java `.JAR` Games to Game Boy Advance (Butano C++20)

Use this skill when porting a Java/J2ME game (`.jar`) to a playable Game Boy Advance (`.gba`) ROM using **devkitARM + Butano C++20** (`-std=c++20 -fno-exceptions -fno-rtti`), targeting real GBA hardware constraints (**240×160**, 16.78 MHz ARM7TDMI without FPU, **32 KB IWRAM**, **256 KB EWRAM**, **96 KB VRAM**, **128 OAM entries**, **32 MB ROM**, **32 KB SRAM**).

> **Shared GBA Backend:** The sibling skill [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) acts as the frontend extractor + feasibility gate for 2D `.apk`/`.ipa` games and **delegates directly to this skill's Phase 2–5 pipeline** once sprites, audio, and logic specs are extracted.

## Bundled Kit Contents

- **Decompilers & Build/Verify Scripts** (`./scripts/`):
  - [decompile_jar.sh](./scripts/decompile_jar.sh) + [vineflower-1.12.0.jar](./scripts/vineflower-1.12.0.jar) + [cfr-0.152.jar](./scripts/cfr-0.152.jar)
  - [build_and_verify_gba.sh](./scripts/build_and_verify_gba.sh) (supports `--check-only` / `--host-tests`, runs `make -j`, enforces `arm-none-eabi-size` IWRAM/EWRAM/ROM budgets, and executes a timed headless `mgba` smoke check)
- **Templates, Asset Converters & GBA Runtime Kit** (`./resources/`):
  - [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl), [prepare_gba_assets.py](./resources/prepare_gba_assets.py), [gen_vn_font_gba.py](./resources/gen_vn_font_gba.py), and [ui.ttf](./resources/ui.ttf)
  - GBA Platform layer (`./resources/gba_platform/`): `GbaPlatform.*`, `GbaDisplay.*` (`240x160` `Crop`/`PanCamera`/`Fit` + `bn::core::last_cpu_usage()` budget check), `GbaInput.*` (D-pad/A/B/L/R/Start/Select -> J2ME keycodes), `GbaAudio.*` (Maxmod BGM/SFX), `GbaSave.*` (32 KB SRAM + magic/CRC)
  - GBA Engine wrappers (`./resources/gba_engine/`): `GbaTypes.hpp` (`ByteReader`, `floorDivPow2`/`floorDiv16`, `FixedQ12`/`bn::fixed`, `StaticPool<T, Capacity>`), `GbaGraphics.*`, `GbaBitmapFont.*` (offline Vietnamese 4bpp glyph lookup), `GbaQuickWheel.*` (L/R radial overlay selector)
  - Dual-Target Host QA (`./resources/qa/`): `gba_qa_checks.hpp` and `test_gba_smoke_template.cpp` (`g++ -std=c++20 -DHOST_QA_TEST` without needing devkitARM)

## Deep-Dive References (Read Before Porting)

- [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) — Mapping J2ME `MIDlet`, `Canvas`, `Graphics`, `RecordStore`, `Thread`, and `DataInputStream` to Butano C++20 & GBA hardware.
- [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md) — Hard IWRAM/EWRAM/VRAM/OAM/ROM budgets, Mode 0/1 vs Mode 3/4 trade-offs, `bn::fixed`, static pools, and `EWRAM_DATA` / `IWRAM_CODE` placement.
- [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md) — Compressing 16+ J2ME keys (`0-9`, `*`, `#`, `LSK`, `RSK`, Arrows, `FIRE`) onto GBA buttons using the **L/R Quick-Wheel**.
- [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md) — Pre-baked 4bpp `6x8`/`8x12` sprite-tile Vietnamese bitmap font generation via `gen_vn_font_gba.py`, UTF-8/UTF-16 lookup, and `240x160` HUD/dialog wrapping.
- Troubleshooting & pre-release checks: [gba-port-qa-debug](../gba-port-qa-debug/SKILL.md)

---

## 5-Phase J2ME `.JAR` → GBA `.GBA` Porting Workflow

### Phase 1: Decompile & Audit the Original `.JAR`
*(Skip to Phase 2 when invoked by [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) after its Feasibility Gate & Demake Spec.)*
1. Run `./scripts/decompile_jar.sh <game.jar> <project_dir>` to extract `raw_assets/` and decompile with **both** Vineflower (`vineflower-1.12.0.jar`) and CFR (`cfr-0.152.jar`).
2. Inspect `META-INF/MANIFEST.MF` and the main `MIDlet`/`Canvas` classes:
   - Record original resolution (`origW x origH`, e.g., `128x160`, `176x208`, `240x320`), tick delay (`frameDelayMs` -> adapt cleanly to 60 Hz GBA VBlank via fixed-step accumulator), binary data formats, `RecordStore` schema, and total sprite/audio counts.
   - Audit dynamic allocations (`new` in game loops, large `byte[][]`/`short[][]` map arrays, runtime `.ttf` usage) and plan static `StaticPool` capacities and `BN_DATA_EWRAM` placement against [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md).
3. Read [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) before authoring any C++ files.

### Phase 2: Normalize GBA Assets & Pre-Bake Vietnamese Bitmap Font
*(Shared GBA Backend entry point for both J2ME ports and `mobile-2d-to-gba-demake`.)*
1. Run [prepare_gba_assets.py](./resources/prepare_gba_assets.py) on `raw_assets/` (or normalized `demake_assets/`):
   - Recover disguised `.mid` PNGs and stripped-header PNG blobs via magic bytes & `IHDR`/`IDAT`/CRC repair.
   - Quantize sprites & tiled backgrounds to **4bpp (16 colors)** or **8bpp (256 colors)** with **palette index 0 reserved for transparency** (`#FF00FF` or alpha), align dimensions to **8 px tile multiples**, clamp/downscale backgrounds to fit `240x160` PPU rules, and emit `.bmp` + Butano `.json` metadata (`{"type": "sprite"}` or `{"type": "regular_bg"}`) into `graphics/`.
   - Convert BGM/SFX to Maxmod-compatible formats in `audio/`: **8-bit mono 16000 Hz `.wav`** (via `ffmpeg`/`sox`) or tracker modules (`.mod`, `.xm`, `.it`, `.s3m`). Never ship raw `.mp3`/`.ogg`/`.aac` to GBA.
2. Pre-bake the Vietnamese bitmap font offline (**runtime `.ttf` rasterization is strictly forbidden on GBA**):
   - Run `./resources/gen_vn_font_gba.py` against `./resources/ui.ttf` (see [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md)) to generate 4bpp `6x8` or `8x12` sprite-tile `.bmp` + Butano `.json` (`{"type": "sprite_tiles"}`) in `graphics/` and emit `src/gba_engine/GbaFontGlyphs.inc` (`constexpr` Unicode -> tile index table stored in ROM, `0` bytes RAM).

### Phase 3: Bootstrap the Butano C++20 GBA Project
1. Copy [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl) -> `<project_dir>/Makefile`, setting `TARGET := <app_slug>` and ensuring `DEVKITARM` and `LIBBUTANO` point to your devkitARM / Butano SDK paths. Enforce `-std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror`.
2. Copy `./resources/gba_platform/*` -> `src/gba_platform/`, `./resources/gba_engine/*` -> `src/gba_engine/`, and `./resources/qa/*` -> `qa/`.
3. Configure **240×160 PPU Display & Camera** via `GbaDisplay`:
   - Prefer **Mode 0** (`bn::regular_bg_ptr` + `bn::sprite_ptr` OAM) over CPU-heavy Mode 3/4 bitmaps.
   - Select the `GbaDisplay` viewport mode matching `origW x origH`: `Crop` (centered 240×160), `PanCamera` (scrolling `240x320` J2ME canvas inside `240x160`), or `Fit` (pre-scaled HUD/map layout).
   - Monitor `bn::core::last_cpu_usage()` per frame so VBlank never drops below 60 Hz (`< 1.0`).
4. Wire **L/R Quick-Wheel Keypad Mapping** via `GbaInput` + `GbaQuickWheel`:
   - Map D-pad (`-1..-4`), `A` (`FIRE = -5`), `B` (`RSK = -7`), `Select` (`LSK = -6`), `Start` (configurable via `GbaKeyConfig`), holding `L` for **Radial8** (`'1'..'8'`) and `R` for **Keypad3x4** (`'1'..'9'`, `'*'`, `'0'`, `'#'`) — see [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md).

### Phase 4: Port Logic 1:1 with Zero-Heap Discipline & Fixed-Point Math
1. **Zero Heap Allocation**: Never use `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, `throw`, or `dynamic_cast`. Replace Java collections and object pools with `StaticPool<T, Capacity>`, `bn::vector<T, N>`, `bn::string<N>`, and `std::array`.
2. **ROM vs RAM Placement**:
   - Mark read-only level tables, lookup tables, and `GbaFontGlyphs.inc` `constexpr` / `const` so they stay in **32 MB ROM** (`0` RAM cost).
   - Tag large mutable map/entity arrays with `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` (`256 KB EWRAM`) and hot inner-loop physics/collision helpers with `GBA_IWRAM_CODE` / `BN_CODE_IWRAM` (`32 KB IWRAM`).
3. **Fixed-Point & Bitwise Math (No FPU, No Hardware `idiv`)**:
   - Use `bn::fixed` / `FixedQ12` instead of `float`/`double`.
   - Use `ByteReader` (Big-Endian + Modified UTF-8), `floorDivPow2`/`floorDiv16` for negative-scroll `>> shift` + bitmask accumulators, and explicit `* (1 << k)` instead of negative left-shifts.
4. **Vietnamese UI & Cleanups**:
   - Strip all SMS activation gates, trial locks (`Midlet.a`), and `"vnđ"` prompts.
   - Update in-game help strings from phone keypad instructions (`phím 0-9, *, #`) to GBA instructions (`D-pad, A/B, giữ L/R mở Vòng Chọn Nhanh`).
   - Use `GbaBitmapFont` lookahead word-boundary wrapping (no `maxW - spaceRefWidth` bug), palette-index color tags (`#0..#7`), and `32-48` OAM text slot budgeting (or batched tile strips) so entity OAM never starves.
   - Persist `RecordStore` data through `GbaSave` into **32 KB SRAM** with magic header + version + CRC check.

### Phase 5: Budget Verification, Host QA & Headless mGBA Verification
1. **Host C++20 Unit QA (No devkitARM needed)**:
   - Customize `./resources/qa/test_gba_smoke_template.cpp` and run `./scripts/build_and_verify_gba.sh <project_dir> --host-tests` (compiles with `g++ -std=c++20 -Wall -Wextra -Werror -DHOST_QA_TEST` covering `ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput`+`GbaQuickWheel`, `GbaSave` CRC, and `GbaBitmapFont` Vietnamese codepoint lookup).
2. **GBA ROM Build, Section Budgets & Headless mGBA**:
   - Run `./scripts/build_and_verify_gba.sh <project_dir>` (with `DEVKITARM` & `BUTANO` set):
     - Builds `<target>.elf` and `<target>.gba` with zero warnings (`-Werror`).
     - Runs `arm-none-eabi-size` and **strictly fails** if **IWRAM > 32,768 B**, **EWRAM > 262,144 B**, or **ROM > 33,554,432 B**.
     - Runs a timed headless `mgba` / `mgba-qt` smoke launch (~2–3 s) verifying boot, VBlank tick progression, and zero crash/hang.
   - Complete the pre-release audit in [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md).
