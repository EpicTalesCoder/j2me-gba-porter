---
name: gba-port-qa-debug
description: >-
  Troubleshooting, hardware budget QA, and debugging playbook for Game Boy Advance (GBA) ports built with
  Butano (C++20/23) and devkitARM: IWRAM/EWRAM/ROM section overflow, OAM/VRAM exhaustion, CPU > 100% frame drops,
  grit 4bpp/8bpp palette & OAM/BG size errors, Maxmod audio crackle, SRAM CRC corruption, L/R Quick-Wheel
  input, Vietnamese bitmap font clipping (240x160), headless mGBA+GDB verification, and HOST_QA_TEST unit tests.
---

# Game Boy Advance (`Butano`) Port QA & Debugging Guide

Use this skill whenever diagnosing memory section overflows, OAM/VRAM exhaustion, frame drops (`CPU > 100%`), `grit` palette/size glitches, Maxmod audio crackle, SRAM corruption, L/R Quick-Wheel stuck keys, or Vietnamese `240x160` bitmap text clipping in a GBA port built with `../jar-to-gba-port/`.

## Core References
- Hardware budgets & memory placement: [gba-memory-and-ppu.md](../jar-to-gba-port/references/gba-memory-and-ppu.md)
- J2ME -> Butano architecture mapping: [gba-architecture-mapping.md](../jar-to-gba-port/references/gba-architecture-mapping.md)
- Keypad & L/R Quick-Wheel input spec: [keypad-to-gba-mapping.md](../jar-to-gba-port/references/keypad-to-gba-mapping.md)
- Vietnamese pre-baked bitmap font guide: [vietnamese-bitmap-font-gba.md](../jar-to-gba-port/references/vietnamese-bitmap-font-gba.md)
- Pre-release GBA QA checklist: [gba-release-checklist.md](./references/gba-release-checklist.md)
- GBA build, budget check & mGBA/host QA runner: [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh)
- Host QA test harness & invariants: [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) and [gba_qa_checks.hpp](../jar-to-gba-port/resources/qa/gba_qa_checks.hpp)

---

## Diagnostic Playbook by Symptom

### 1. IWRAM (32 KB) / EWRAM (256 KB) / ROM (32 MB) Section Overflow
- **Symptom:** Linker fails with `section .iwram/.bss/.ewram/.sbss will not fit in region IWRAM/EWRAM/ROM`, stack corrupts globals at runtime, or [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh) fails its `arm-none-eabi-size` gate.
- **Inspect Sections & Map:** Butano writes `<target>.elf` and `<target>.gba` in the **project root** and `<target>.map` in `build/`:
  ```bash
  arm-none-eabi-size -A <target>.elf | grep -v '^\.debug'
  arm-none-eabi-nm --size-sort -r <target>.elf | head -n 30
  grep -A 25 -E "^\.(iwram|ewram|bss|sbss|data|rodata)" build/<target>.map
  ```
  At runtime, you can also query `bn::memory::used_static_iwram()`, `bn::memory::used_stack_iwram()`, and `bn::memory::used_static_ewram()`.
- **Hard GBA Limits (devkitARM `gba_cart.ld` + Butano):**
  - **IWRAM (`0x03000000`) — 32,768 bytes:** `.iwram` + `.bss` + `.data` + `.init_array` + `.fini_array` + user/IRQ stacks (`__sp_usr` at `0x03007F00`, `__sp_irq` at `0x03007FA0`). Keep total static IWRAM `<= 28 KiB` (`28,672 B`) so the stacks keep at least `4 KiB` of headroom.
  - **EWRAM (`0x02000000`) — 262,144 bytes:** `.ewram` + **`.sbss`** (+ `.pad`). Under devkitARM + Butano, `BN_EWRAM_BSS_SECTION` is `.sbss` — so `.sbss` lives in **EWRAM** (not IWRAM) and holds Butano's internal state plus `GBA_EWRAM_BSS` / `BN_DATA_EWRAM_BSS` globals. Keep static EWRAM `<= 240 KiB` (`245,760 B`).
  - **ROM (`0x08000000`) — 33,554,432 bytes:** `.crt0` + `.init` + `.text` + `.fini` + `.rodata` + LMA copies of initialized RAM data + embedded `grit`/Maxmod assets (verified against the `.gba` file size).
- **Fixes:**
  1. Move large zero-initialized pools/buffers (`StaticPool<T, Capacity>`, tilemap buffers, screen state) out of IWRAM using `GBA_EWRAM_BSS` / `BN_DATA_EWRAM_BSS` (places them in EWRAM `.sbss` with 0 ROM cost); use `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` only when non-zero initializers are required.
  2. Mark lookup tables, font glyph tables (`GbaFontGlyphs.inc`), and map metadata `constexpr` or `const` so the linker keeps them in ROM `.rodata` instead of copying them into RAM.
  3. Enforce zero heap allocation: remove `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, RTTI, and exceptions (Butano compiles with `-std=c++23 -fno-exceptions -fno-rtti -nodefaultlibs`; host QA compiles project C++20 code with `-std=c++20 -fno-exceptions -fno-rtti`).

### 2. OAM (>128 Sprites) & OBJ VRAM (>32 KB) / BG VRAM (>64 KB) Exhaustion
- **Symptom:** Butano aborts with `No more sprite items available`, `No more sprite tiles items available`, BG tile/map allocation asserts, or HUD/projectiles disappear during crowded scenes.
- **Inspect Runtime Counters:** Log or display:
  - `bn::sprites::used_items_count()` / `bn::sprites::available_items_count()` (hard cap **128 OAM entries**; keep `<= 112` during gameplay)
  - `bn::sprite_tiles::used_tiles_count()` / `bn::sprite_tiles::available_tiles_count()` (**32 KB OBJ VRAM** = **1024** 4bpp tiles)
  - `bn::bg_tiles::used_tiles_count()` / `bn::bg_tiles::available_tiles_count()` and `bn::bg_maps::used_cells_count()` / `bn::bg_maps::available_cells_count()` (**64 KB BG VRAM** = 32 × 2 KB blocks **shared** between BG tiles and BG tilemaps; each 256×256 map consumes 2 KB = 64 tiles of that pool, and a single regular BG can address at most **1024** tiles per charblock base)
  - `bn::sprite_palettes::available_colors_count()` / `bn::bg_palettes::available_colors_count()` (**256** OBJ + **256** BG colors = 16 × 16-color 4bpp banks each)
- **Fixes:**
  1. **Frustum-cull off-screen entities:** Destroy or `reset()` `bn::optional<bn::sprite_ptr>` handles whenever an entity moves outside the `240x160` viewport (plus sprite half-size margin).
  2. **Coalesce small HUD/text sprites:** Pack multi-character labels or bars into `16x16` / `32x16` / `32x32` OAM sprites rather than spawning one `8x8` sprite per glyph or border piece; cap active OAM usage at `<= 112` during gameplay so the HUD and `GbaQuickWheel` always fit.
  3. **Use `4bpp` instead of `8bpp`:** `8bpp` doubles OBJ/BG VRAM usage per tile. Keep sprites and repeating tilesets in `4bpp`; reserve `8bpp` only for static title/cutscene screens.
  4. **Deduplicate shared tiles/palettes:** Reuse one `bn::sprite_tiles_item` and `bn::sprite_palette_item` across enemy clones instead of loading distinct copies.

### 3. CPU > 100% / Frame Drops (`bn::core::last_cpu_usage()`), Mode 0 vs Mode 3/4 Bottlenecks
- **Symptom:** Game drops from 60 FPS to 30 FPS (`bn::core::last_missed_frames() > 0`) or `bn::core::last_cpu_usage() >= bn::fixed(1)` (also tracked via `GbaDisplay::updateCpuBudget()`) on the 16.78 MHz ARM7TDMI (no hardware FPU).
- **Inspect Hotspots:**
  ```bash
  arm-none-eabi-nm <target>.elf | grep -E "__aeabi_(f|d)(add|sub|mul|div)|__aeabi_u?idiv|__udivsi3"
  ```
- **Fixes:**
  1. **Eliminate accidental soft-float (`float`/`double`):** If `__aeabi_f*` or `__aeabi_d*` appears in `<target>.elf`, replace every `float`, `double`, and `<cmath>` call with `bn::fixed` / `FixedQ12` and `floorDiv16` / `floorDivPow2` from [GbaTypes.hpp](../jar-to-gba-port/resources/gba_engine/GbaTypes.hpp).
  2. **Never use Mode 3/4 software blitting for gameplay:** Drawing `240x160` pixel buffers per frame saturates the ARM7TDMI bus. Use **Mode 0** hardware tiled backgrounds (`bn::regular_bg_ptr`) + OAM sprites (`bn::sprite_ptr`) via [GbaDisplay.hpp](../jar-to-gba-port/resources/gba_platform/GbaDisplay.hpp) and [GbaGraphics.hpp](../jar-to-gba-port/resources/gba_engine/GbaGraphics.hpp).
  3. **Put hot inner loops in IWRAM properly:** Annotating a function with `GBA_IWRAM_CODE` / `BN_CODE_IWRAM` inside a normal `.cpp` places it in IWRAM but still compiles it as 16-bit Thumb (`-mthumb`). To compile hot per-frame collision/physics loops as **32-bit ARM (`-marm -mlong-calls -fno-lto`)** in IWRAM (zero wait states), define them in a **`*.bn_iwram.cpp`** translation unit (per Butano's `custom_base_rules.mak`).
  4. **Cache static UI/text:** Only regenerate `GbaBitmapFont` sprites when the displayed string actually changes — never rebuild dialog tiles every VBlank.

### 4. `grit` 4bpp/8bpp Palette Collisions & OAM / `regular_bg` Size Errors
- **Symptom:** Sprites render with scrambled/neon colors, a solid `#FF00FF` magenta box appears around sprites, or Butano's `butano_graphics_tool.py` / `grit` fails the build with `Regular BGs width must be divisible by 256` or `Invalid sprite size`.
- **Fixes:**
  1. **Enforce Transparent Index 0:** GBA treats palette index `0` as transparent. Re-run [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) so alpha `0` pixels and `#FF00FF` chroma-key map strictly to palette index `0` in an uncompressed indexed 4bpp/8bpp BMP.
  2. **Fix 4bpp/8bpp Palette Collisions:** Each `4bpp` sprite/BG uses one 16-color palette bank (15 visible + index 0). Ensure shared sprites reference the same quantized palette `.bmp`, or separate unrelated color sheets cleanly without exceeding 16 OBJ / 16 BG palette banks.
  3. **Enforce Legal Butano/GBA Dimensions:**
     - **Sprites (`"type": "sprite"`):** Each frame MUST be one of the 12 legal GBA OAM shapes: `8x8`, `16x16`, `32x32`, `64x64`, `16x8`, `32x8`, `32x16`, `64x32`, `8x16`, `8x32`, `16x32`, `32x64` (multi-frame vertical strips specify `"height": <frame_h>`).
     - **Regular BGs (`"type": "regular_bg"`):** Both width AND height **must be divisible by 256** (`256x256`, `512x256`, `256x512`, `512x512` for normal regular BGs; `> 512` requires a big BG; max `1024` unique tiles). A raw `240x160` BMP is rejected by Butano — pad it at top-left to `256x256` with transparent index `0` via `prepare_gba_assets.py`. Check the paired Butano `.json` (`"type": "sprite"` or `"regular_bg"`, `"bpp_mode": "bpp_4"`).

### 5. Maxmod Audio Crackle / DMA Buffer / `.wav` 8-Bit PCM Conversion Issues
- **Symptom:** Popping/static in SFX, wrong playback pitch/tempo, `mmutil` build error, or audio mixer spiking `last_cpu_usage()`.
- **Fixes:**
  1. **Normalize SFX `.wav` format:** Maxmod treats `.wav` files in `audio/` strictly as SFX (`bn::sound_items::*`). Every `.wav` must be **mono, 8-bit unsigned PCM** (`pcm_u8`), ideally at `16000 Hz` (matching Butano's default `BN_CFG_AUDIO_MIXING_RATE = BN_AUDIO_MIXING_RATE_16_KHZ`) or `22050 Hz`, with metadata stripped (`ffmpeg -i in.wav -ac 1 -ar 16000 -c:a pcm_u8 -fflags +bitexact -map_metadata -1 out.wav`), or converted via [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) (which also handles WAVs in pure Python without `ffmpeg`).
  2. **Use tracker modules for BGM (never `.wav`):** Maxmod only registers `.mod`, `.xm`, `.s3m`, and `.it` as BGM (`bn::music_items::*`). Convert J2ME `.mid`/`.ogg` tracks to tracker modules (e.g., via OpenMPT) instead of baking multi-MB PCM `.wav` files.
  3. **Cap concurrent SFX voices:** Butano defaults to `BN_CFG_AUDIO_MAX_SOUND_CHANNELS = 4` (and `16` music channels). Debounce rapid-fire sound triggers (e.g., per-tick hits) in [GbaAudio.hpp](../jar-to-gba-port/resources/gba_platform/GbaAudio.hpp) so Maxmod's DMA mixer stays predictable.

### 6. SRAM Corruption (Magic + CRC Mismatch)
- **Symptom:** Save slots revert to default after reset, load garbage player stats/inventory, or fail persistence in `mGBA`.
- **Fixes:**
  1. **Validate Magic + Version + CRC:** Inspect [GbaSave.hpp](../jar-to-gba-port/resources/gba_platform/GbaSave.hpp). Always check `magic` (`"JGB1"`), `version`, `payloadSize`, `crc16`, and `crc32` (`verifySlot` / `loadSlot`) before trusting SRAM bytes; if uninitialized (`0xFF`/`0x00`) or corrupted, return `false` and initialize clean defaults.
  2. **Never use raw 16/32-bit pointers on SRAM (`0x0E000000`):** GBA SRAM sits on an 8-bit bus; always go through `bn::sram::read` / `write` or `bn::sram::read_span_offset` / `write_span_offset` (note `bn::sram::read_span_offset` takes a **non-const** `bn::span<uint8_t>&` lvalue, not a temporary) and keep total save data `<= 32 KB` across the `4 x 8 KB` slots.
  3. **Verify the SRAM save marker in the `.gba` ROM:** Butano does not use a Makefile flag for SRAM — linking any `bn::sram` call automatically embeds `"SRAM_V113"` (from `butano/hw/src/bn_hw_sram.bn_noflto.cpp`) so `mGBA` selects `SRAM 32KB` automatically. Confirm with `grep -ao 'SRAM_V[0-9]*' <target>.gba`.

### 7. L/R Quick-Wheel Input Stuck States & Vietnamese Bitmap Font Glyph Clipping (`240x160`)
- **L/R Quick-Wheel Stuck Keys (`GbaInput` + `GbaQuickWheel`):**
  - While `L` or `R` is held, [GbaQuickWheel.hpp](../jar-to-gba-port/resources/gba_engine/GbaQuickWheel.hpp) must intercept D-pad/`A` so the player character does not walk or attack simultaneously.
  - When `L`/`R` is released — or when a Pause/Dialog screen calls `GbaInput::clearEventQueue()` / `GbaInput::resetAllState()` — emit the synthetic key-release for any active J2ME key (`'0'..'9'`, `*`, `#`) so combat/hotkeys never stay stuck held.
  - Keep help text accurate for GBA controls (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`) and strip SMS/`vnđ`/Desktop key prompts.
- **Vietnamese Bitmap Font Clipping (`240x160`):**
  - Runtime `.ttf` rasterization is forbidden on GBA. Verify [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py) produced the 4bpp sprite `.bmp`/`.json` (`{"type": "sprite", "bpp_mode": "bpp_4", "height": 16}` -> `bn::sprite_items::vn_font`, compatible with `GbaSpriteRef`) and `GbaFontGlyphs.inc` with full Vietnamese precomposed codepoints (`ăâêôơưđ` + 5 tones) and uppercase -> lowercase-accented fallback (`À->à`, `Đ->đ`, `Ự->ự`, then `'?'`) when `--no-uppercase-accents` is used.
  - In [GbaBitmapFont.hpp](../jar-to-gba-port/resources/gba_engine/GbaBitmapFont.hpp), enforce `wrapLines(..., maxWidth)` with `maxWidth <= 224` (8px horizontal padding inside `240x160`), decode UTF-8 safely via `nextUtf8Codepoint`, and paginate dialog boxes before exceeding the dialog OAM sprite budget.

### 8. Headless `mgba` Verification & Host `HOST_QA_TEST` Unit Verification
1. **Run Host Unit QA Tests (no `devkitARM` required):**
   ```bash
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>
   ```
   Compiles [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) with `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror` (plus Butano's extra warning flags and ASan/UBSan when available) and `-DHOST_QA_TEST` to validate `ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput` + `GbaQuickWheel`, `GbaSave` CRC, and `GbaBitmapFont` UTF-8 Vietnamese lookup.
2. **Run Full GBA Build + Section Budget Gate + Headless `mgba` Smoke Test:**
   ```bash
   # With native devkitARM + BUTANO set:
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests <project_dir>

   # Or inside Docker (devkitpro/devkitarm) without installing devkitARM on the host:
   BUTANO=/path/to/butano ../jar-to-gba-port/scripts/build_and_verify_gba.sh --docker --with-host-tests <project_dir>
   ```
   *(On Ubuntu/Debian, install headless smoke test dependencies via `sudo apt-get install mgba-sdl gdb-multiarch`; the script auto-discovers `/usr/games/mgba` and uses `--frames N` — default `120` — to verify `bn::core::update()` executes cleanly without hanging or hitting `BN_ASSERT`/`BN_ERROR`.)*
   Confirm:
   - `0` compiler warnings in project sources (`build_and_verify_gba.sh` fails on any warning outside `$BUTANO`, pass `--allow-warnings` only while debugging)
   - `IWRAM <= 32768`, `EWRAM <= 262144`, `ROM <= 33554432`
   - Headless `mgba` + GDB smoke test confirms `120` VBlank frames of `bn::core::update()` (2.0 s @ 60 Hz) with zero hang, crash, or `BN_ASSERT` screen.
