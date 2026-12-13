---
name: gba-port-qa-debug
description: >-
  Troubleshooting, hardware budget QA, and debugging playbook for Game Boy Advance (GBA) ports built with
  Butano C++20 and devkitARM: IWRAM/EWRAM/ROM section overflow, OAM/VRAM exhaustion, CPU > 100% frame drops,
  grit 4bpp/8bpp palette & 8px tile alignment, Maxmod audio crackle, SRAM CRC corruption, L/R Quick-Wheel
  input, Vietnamese bitmap font clipping (240x160), headless mGBA verification, and HOST_QA_TEST unit tests.
---

# Game Boy Advance (`Butano C++20`) Port QA & Debugging Guide

Use this skill whenever diagnosing memory section overflows, OAM/VRAM exhaustion, frame drops (`CPU > 100%`), `grit` palette/alignment glitches, Maxmod audio crackle, SRAM corruption, L/R Quick-Wheel stuck keys, or Vietnamese `240x160` bitmap text clipping in a GBA port built with `../jar-to-gba-port/`.

## Core References
- Hardware budgets & memory placement: [gba-memory-and-ppu.md](../jar-to-gba-port/references/gba-memory-and-ppu.md)
- J2ME -> Butano C++20 architecture mapping: [gba-architecture-mapping.md](../jar-to-gba-port/references/gba-architecture-mapping.md)
- Keypad & L/R Quick-Wheel input spec: [keypad-to-gba-mapping.md](../jar-to-gba-port/references/keypad-to-gba-mapping.md)
- Vietnamese pre-baked bitmap font guide: [vietnamese-bitmap-font-gba.md](../jar-to-gba-port/references/vietnamese-bitmap-font-gba.md)
- Pre-release GBA QA checklist: [gba-release-checklist.md](./references/gba-release-checklist.md)
- GBA build, budget check & mGBA/host QA runner: [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh)
- Host QA test harness & invariants: [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) and [gba_qa_checks.hpp](../jar-to-gba-port/resources/qa/gba_qa_checks.hpp)

---

## Diagnostic Playbook by Symptom

### 1. IWRAM (32KB) / EWRAM (256KB) / ROM (32MB) Section Overflow
- **Symptom:** Linker fails with `section .iwram/.bss/.ewram will not fit in region IWRAM/EWRAM/ROM`, stack corrupts globals at runtime, or [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh) fails its `arm-none-eabi-size` gate.
- **Inspect Sections & Map:**
  ```bash
  arm-none-eabi-size -A build/<target>.elf
  arm-none-eabi-nm --size-sort -r build/<target>.elf | head -n 30
  grep -A 25 -E "^\.(iwram|ewram|bss|data|rodata)" build/<target>.map
  ```
- **Hard GBA Limits:**
  - **IWRAM (`0x03000000`) — 32,768 bytes:** `.iwram` + `.data` + `.bss` + `.sbss` + IRQ/user stack. Keep total static IWRAM `<= 28 KB` so the stack has at least `4 KB` of headroom.
  - **EWRAM (`0x02000000`) — 262,144 bytes:** `.ewram` + Butano internal state. Keep `<= 240 KB`.
  - **ROM (`0x08000000`) — 33,554,432 bytes:** `.text` + `.rodata` + embedded `grit`/Maxmod assets.
- **Fixes:**
  1. Move large structs, entity pools (`StaticPool<T, Capacity>`), tilemap buffers, and screen state out of IWRAM using `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` (never leave large arrays as plain globals in `.bss`/`.data`).
  2. Mark lookup tables, font glyph tables (`GbaFontGlyphs.inc`), and map metadata `constexpr` or `const` so the linker keeps them in ROM `.rodata` instead of copying them into RAM.
  3. Enforce zero heap allocation: remove `new`, `malloc`, `std::vector`, `std::string`, RTTI, and exceptions (`-fno-exceptions -fno-rtti`).

### 2. OAM (>128 Sprites) & OBJ VRAM (>32KB) / BG VRAM (>64KB) Exhaustion
- **Symptom:** Butano aborts with `No more sprites available`, `OBJ tiles manager is full`, `BG tiles manager is full`, or HUD/projectiles disappear during crowded scenes.
- **Inspect Runtime Counters:** Log or display `bn::sprites::used_items_count()` (hard cap **128 OAM entries**; keep `<= 112` during gameplay), `bn::sprites::available_tiles_count()` (**32 KB OBJ VRAM** = 1024 4bpp tiles), `bn::bgs::available_tiles_count()` (**64 KB BG VRAM** = 2048 4bpp tiles), and `bn::sprite_palettes::available_colors_count()` / `bn::bg_palettes::available_colors_count()` (256 OBJ + 256 BG colors).
- **Fixes:**
  1. **Frustum-cull off-screen entities:** Destroy or `reset()` `std::optional<bn::sprite_ptr>` handles whenever an entity moves outside the `240x160` viewport (plus sprite half-size margin).
  2. **Coalesce small HUD/text sprites:** Pack multi-character labels or bars into `16x16` / `32x16` / `32x32` OAM sprites rather than spawning one `8x8` sprite per glyph or border piece; cap active OAM usage at `<= 112` during gameplay so the HUD and `GbaQuickWheel` always fit.
  3. **Use `4bpp` instead of `8bpp`:** `8bpp` doubles OBJ/BG VRAM usage per tile. Keep sprites and repeating tilesets in `4bpp`; reserve `8bpp` only for static title/cutscene screens.
  4. **Deduplicate shared tiles/palettes:** Reuse one `bn::sprite_tiles_item` and `bn::sprite_palette_item` across enemy clones instead of loading distinct copies.

### 3. CPU > 100% / Frame Drops (`bn::core::last_cpu_usage()`), Mode 0 vs Mode 3/4 Bottlenecks
- **Symptom:** Game drops from 60 FPS to 30 FPS (`bn::core::last_missed_frames() > 0`) or `bn::core::last_cpu_usage() >= bn::fixed(1)` (also tracked via `GbaDisplay::updateCpuBudget()`) on the 16.78 MHz ARM7TDMI (no hardware FPU).
- **Inspect Hotspots:**
  ```bash
  arm-none-eabi-nm build/<target>.elf | grep -E "__aeabi_(f|d)(add|sub|mul|div)|__udivsi3"
  ```
- **Fixes:**
  1. **Eliminate accidental soft-float (`float`/`double`):** If `__aeabi_f*` or `__aeabi_d*` appears in `.elf`, replace every `float`, `double`, and `<cmath>` call with `bn::fixed` / `FixedQ12` and `floorDiv16` / `floorDivPow2` from [GbaTypes.hpp](../jar-to-gba-port/resources/gba_engine/GbaTypes.hpp).
  2. **Never use Mode 3/4 software blitting for gameplay:** Drawing `240x160` pixel buffers per frame saturates the ARM7TDMI bus. Use **Mode 0** hardware tiled backgrounds (`bn::regular_bg_ptr`) + OAM sprites (`bn::sprite_ptr`) via [GbaDisplay.hpp](../jar-to-gba-port/resources/gba_platform/GbaDisplay.hpp) and [GbaGraphics.hpp](../jar-to-gba-port/resources/gba_engine/GbaGraphics.hpp).
  3. **Put hot inner loops in `GBA_IWRAM_CODE` / `BN_CODE_IWRAM`:** Annotate per-frame collision, tilemap scroll, and entity update loops with `GBA_IWRAM_CODE` (32-bit ARM bus, zero wait states).
  4. **Cache static UI/text:** Only regenerate `GbaBitmapFont` sprites when the displayed string actually changes — never rebuild dialog tiles every VBlank.

### 4. `grit` 4bpp/8bpp Palette Collisions & 8px Tile Alignment Errors
- **Symptom:** Sprites render with scrambled/neon colors, a solid `#FF00FF` magenta box appears around sprites, or `grit` fails the build with `width/height must be a multiple of 8`.
- **Fixes:**
  1. **Enforce Transparent Index 0:** GBA treats palette index `0` as transparent. Re-run [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) so alpha `0` pixels and `#FF00FF` chroma-key map strictly to palette index `0`.
  2. **Fix 4bpp/8bpp Palette Collisions:** Each `4bpp` sprite/BG uses one 16-color palette bank (15 visible + index 0). Ensure shared sprites reference the same quantized palette `.bmp`, or separate unrelated color sheets cleanly without exceeding 16 OBJ / 16 BG palette banks.
  3. **Fix 8px Alignment & OAM Sizes:** Pad or crop all sprites to valid GBA OAM dimensions (`8x8`, `16x16`, `32x32`, `64x64`, `16x8`, `32x8`, `32x16`, `64x32`, etc.) and all `regular_bg` maps to multiples of 8px (`256x256`, `512x256`, `256x512`, `512x512` for scrolling). Check the paired Butano `.json` (`"type": "sprite"` or `"regular_bg"`, `"bpp_mode": "bpp_4"`).

### 5. Maxmod Audio Crackle / DMA Buffer / `.wav` 16kHz 8-Bit Conversion Issues
- **Symptom:** Popping/static in SFX, wrong playback pitch/tempo, `mmutil` build error, or audio mixer spiking `last_cpu_usage()`.
- **Fixes:**
  1. **Normalize SFX `.wav` format:** All SFX under `audio/` must be **mono, 8-bit PCM, 16000 Hz** with metadata stripped (`ffmpeg -i in.wav -ac 1 -ar 16000 -c:a pcm_u8 -fflags +bitexact -map_metadata -1 out.wav`), or regenerated via [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py).
  2. **Avoid multi-MB `.wav` BGM:** Convert BGM `.mid`/`.ogg` tracks to tracker modules (`.mod`, `.xm`, `.it`) for Maxmod instead of streaming long PCM `.wav` files from ROM.
  3. **Cap concurrent SFX voices:** Limit simultaneous SFX channels and debounce rapid-fire sound triggers (e.g., per-tick hits) in [GbaAudio.hpp](../jar-to-gba-port/resources/gba_platform/GbaAudio.hpp) so Maxmod's DMA mixer stays predictable.

### 6. SRAM Corruption (Magic + CRC Mismatch)
- **Symptom:** Save slots revert to default after reset, load garbage player stats/inventory, or fail persistence in `mGBA`.
- **Fixes:**
  1. **Validate Magic + Version + CRC:** Inspect [GbaSave.hpp](../jar-to-gba-port/resources/gba_platform/GbaSave.hpp). Always check `magic` (`"JGB1"`), `version`, `payloadSize`, `crc16`, and `crc32` (`verifySlot` / `loadSlot`) before trusting SRAM bytes; if uninitialized (`0xFF`/`0x00`) or corrupted, return `false` and initialize clean defaults.
  2. **Never use raw 16/32-bit pointers on SRAM (`0x0E000000`):** GBA SRAM is on an 8-bit bus; always go through `bn::sram::read` / `bn::sram::write` (and keep total save data `<= 32 KB` across the `4 x 8 KB` slots).
  3. **Ensure `Makefile` / ROM header declares SRAM:** Verify Butano's SRAM save configuration in [Makefile.butano.tmpl](../jar-to-gba-port/resources/Makefile.butano.tmpl) so `mGBA` selects `SRAM 32KB` rather than EEPROM/Flash.

### 7. L/R Quick-Wheel Input Stuck States & Vietnamese Bitmap Font Glyph Clipping (`240x160`)
- **L/R Quick-Wheel Stuck Keys (`GbaInput` + `GbaQuickWheel`):**
  - While `L` or `R` is held, [GbaQuickWheel.hpp](../jar-to-gba-port/resources/gba_engine/GbaQuickWheel.hpp) must intercept D-pad/`A` so the player character does not walk or attack simultaneously.
  - When `L`/`R` is released — or when a Pause/Dialog screen calls `GbaInput::clearEventQueue()` / `GbaInput::resetAllState()` — emit the synthetic key-release for any active J2ME key (`'0'..'9'`, `*`, `#`) so combat/hotkeys never stay stuck held.
  - Keep help text accurate for GBA controls (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`) and strip SMS/`vnđ`/Desktop key prompts.
- **Vietnamese Bitmap Font Clipping (`240x160`):**
  - Runtime `.ttf` rasterization is forbidden on GBA. Verify [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py) produced both the 4bpp `sprite_tiles` `.bmp`/`.json` and `GbaFontGlyphs.inc` with full Vietnamese precomposed codepoints (`ăâêôơưđ` + 5 tones) and uppercase accent fallbacks (`À->A`, `Đ->D`).
  - In [GbaBitmapFont.hpp](../jar-to-gba-port/resources/gba_engine/GbaBitmapFont.hpp), enforce `wrapLines(..., maxWidth)` with `maxWidth <= 224` (8px horizontal padding inside `240x160`), decode UTF-8 safely via `nextUtf8Codepoint`, and paginate dialog boxes before exceeding the dialog OAM sprite budget.

### 8. Headless `mgba` Verification & Host `HOST_QA_TEST` Unit Verification
1. **Run Host Unit QA Tests (no `devkitARM` required):**
   ```bash
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>
   ```
   Or compile directly with `g++ -std=c++20 -Wall -Wextra -Werror -DHOST_QA_TEST` against [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) to validate `ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput` + `GbaQuickWheel`, `GbaSave` CRC, and `GbaBitmapFont` UTF-8 Vietnamese lookup.
2. **Run Full GBA Build + Section Budget Gate + Headless `mgba` Smoke Test:**
   ```bash
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests <project_dir>
   ```
   Confirm:
   - `0` compiler warnings (`-Wall -Wextra -Werror`)
   - `IWRAM <= 32768`, `EWRAM <= 262144`, `ROM <= 33554432`
   - Timed headless `mgba` execution completes cleanly past initial frames with zero hang or crash.
