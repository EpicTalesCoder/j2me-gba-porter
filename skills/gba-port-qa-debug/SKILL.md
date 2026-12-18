---
name: gba-port-qa-debug
description: >-
  Troubleshooting, strict 1:1 content fidelity QA, hardware budget verification, and debugging playbook for
  Game Boy Advance (GBA) ports built with Butano (C++20/23) and devkitARM: map/collision/warp/spawn drift,
  game state/transition bugs, character roster mismatches, formula/physics/AI parity, verify_port_fidelity.py
  --strict, IWRAM/EWRAM/ROM overflow, OAM/VRAM exhaustion, CPU > 100%, grit 4bpp/8bpp errors, Maxmod audio,
  SRAM CRC, L/R Quick-Wheel, Vietnamese bitmap fonts (240x160), headless mGBA+GDB, and HOST_QA_TEST parity tests.
---

# Game Boy Advance (`Butano`) Port QA & Debugging Guide

Use this skill to diagnose **1:1 content/gameplay fidelity bugs** (wrong maps, broken states/transitions, invented or missing characters, formula/AI/animation drift, fidelity-gate failures) and **GBA hardware/runtime issues** (memory overflows, OAM/VRAM exhaustion, `CPU > 100%`, `grit` glitches, Maxmod crackle, SRAM corruption, Quick-Wheel stuck keys, Vietnamese `240x160` font clipping) in ports built with `../jar-to-gba-port/` or `../mobile-2d-to-gba-demake/`.

## Core References
- Strict 1:1 fidelity rulebook (`R0`–`R10`) & manifest schema: [strict-1to1-fidelity-rules.md](../jar-to-gba-port/references/strict-1to1-fidelity-rules.md) and [port-audit-manifest-schema.md](../jar-to-gba-port/references/port-audit-manifest-schema.md)
- Automated fidelity validator & parity QA template: [verify_port_fidelity.py](../jar-to-gba-port/scripts/verify_port_fidelity.py) and [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp)
- Pre-release GBA + 1:1 fidelity checklist: [gba-release-checklist.md](./references/gba-release-checklist.md)
- GBA build, fidelity gate, budget & mGBA/host QA runner: [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh)
- Hardware budgets, architecture, keypad & Vietnamese font specs: [gba-memory-and-ppu.md](../jar-to-gba-port/references/gba-memory-and-ppu.md), [gba-architecture-mapping.md](../jar-to-gba-port/references/gba-architecture-mapping.md), [keypad-to-gba-mapping.md](../jar-to-gba-port/references/keypad-to-gba-mapping.md), [vietnamese-bitmap-font-gba.md](../jar-to-gba-port/references/vietnamese-bitmap-font-gba.md)
- Host smoke QA harness & invariants: [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) and [gba_qa_checks.hpp](../jar-to-gba-port/resources/qa/gba_qa_checks.hpp)

---

## Part A: Content & Gameplay Fidelity Diagnostic Playbook (1:1 Parity)

Zero tolerance for hallucinated maps, wrong states, invented characters, or stub shortcuts (`R0`–`R10`). Fix every fidelity mismatch at the source parser/table level — never patch symptoms with fake fallback arrays.

### A1. Symptom: Wrong Maps / Missing Tiles / Broken Collision, Warps, or Spawns (`R3`)
- **Audit Manifest vs Raw Assets First:** Compare `PORT_AUDIT_MANIFEST.json` (`maps.entries[].raw_asset`, `parser_java_ref`, `parser_cpp_ref`) against `decompiled_java/raw_assets/` (or `demake_assets/`). **Fail QA immediately** if C++ builds maps from hand-coded tile grids/approximations instead of parsing the real original binary/resource bytes via `ByteReader`.
- **Debug Binary Parser Drift:**
  1. **Signed vs unsigned reads:** Verify every Java `DataInputStream.readByte()` (`-128..127`) maps to `ByteReader::readByte()` and `readUnsignedByte()` (`0..255`) maps to `ByteReader::readUByte()`. A signed byte read into a tile/collision ID turns tiles `>= 128` negative and blanks chunks of the map.
  2. **Endianness & compression:** J2ME `DataInputStream` is **big-endian** (`readShort`/`readInt`); mobile binary formats may be little-endian — match byte order verbatim. Verify RLE/LZ/zlib decode loops and assert `reader.eof()` after parsing every map (unread trailing bytes signal a misaligned header or missing record field).
  3. **Tile layer order & negative scroll:** Match original layer draw order (BG -> mid -> entities -> overhead/FG) and tile ID indexing (`0` empty vs 1-based). Use `floorDiv16` / `floorDivPow2` from [GbaTypes.hpp](../jar-to-gba-port/resources/gba_engine/GbaTypes.hpp) for negative scroll/camera tile indices (C++ `/` truncates toward zero instead of matching Java `>>`).
  4. **Collision, warps & spawns:** Diff collision bitmasks/tile-attribute flags, portal/warp source rectangles, destination `(mapId, x, y)` coordinates (`targetMapId < kExpectedMapCount`), trigger zones, NPC/enemy/item/boss spawn tables, and camera clamp bounds against Java. Verify every map `0..kExpectedMapCount-1` in `testAllMapsParity()` of [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp).

### A2. Symptom: Wrong Game States / Broken Screen Flow / Stuck Transitions (`R4`)
- **Diff Enum & Transition Graph 1:1:** Extract every state constant and `switch (state)` transition from `decompiled_java/src_vineflower/` (cross-checking `src_cfr/` on obfuscated switches). Diff against C++ `enum class GameState` and `PORT_AUDIT_MANIFEST.json` (`game_states.entries[]`). Fail QA if any state was merged, dropped, reordered, or invented.
- **Audit `onExit` / `onEnter` Cleanup:** Route every state change through a single `transitionTo(next)` helper that executes: old state `onExit()` -> `GbaInput::clearEventQueue()` + `GbaInput::resetAllState()` (closes `GbaQuickWheel` and releases held synthetic keys so buttons never leak into the next screen) -> OAM/BG teardown -> camera snap (`interp.valid = false`) -> new state `onEnter()` (reset state timers, swap BGM).
- **Check Cutscene/Event Return Values:** Inspect event/script `switch(opcode)` handlers for silently swallowed opcodes (`default: break;`) or dropped return codes (e.g., a cutscene opcode returning a map-warp or battle-trigger flag that the C++ caller ignores, leaving the screen stuck). Exercise every legal/illegal edge in `testStateMachineParity()`.

### A3. Symptom: Wrong Playable Character Count / Extra Invented Characters or Missing Stats/Skills (`R2`)
- **Verify Exact Roster Count Against Java Source:** Inspect the exact roster array/switch cited in `PORT_AUDIT_MANIFEST.json` (`playable_characters.source_evidence`). Verify the C++ compile-time constant (`playable_characters.cpp_count_symbol`, e.g. `kPlayableCharacterCount`) and character-select UI bounds (`0 .. exact_count - 1`) match **1:1**. **Example:** if the original game has **2** playable characters, FAIL QA immediately if C++ defines or renders 3+ characters or invents generic RPG classes.
- **Verify Per-Character Data:** Diff starting HP/MP/ATK/DEF/speed stats, portrait & sprite-sheet indices, animation tables, starting gear, and skill lists for every character ID `0 .. exact_count - 1`.
- **Enforce Mechanically:** Run `python3 ../jar-to-gba-port/scripts/verify_port_fidelity.py --strict --project-dir <project_dir>` (verifies `cpp_count_symbol` numeric value in `src/` == `exact_count`) and assert cursor wrap + out-of-range ID rejection in `testPlayableCharacterParity()`.

### A4. Symptom: Formula, Physics, AI, or Animation Drift (`R5` / `R6`)
- **Side-by-Side Golden-Vector Parity Tests:** Add boundary inputs (0, negative, max level/stat, crit/miss, underflow) to `testFormulaGoldenVectors()` in `<project_dir>/qa/test_parity.cpp` (from [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp)). Compare C++ outputs against hand-traced or JVM-computed Java integer math, preserving exact truncation order (`/` vs `>>`, signed vs unsigned), hitbox/hurtbox byte order, `FixedQ12` gravity/velocity scaling, and RNG range semantics.
- **Audit AI & Animation Tables:** Diff enemy/boss AI state transitions, aggro radii, cooldown ticks, and phase thresholds against Java. Verify animation frame arrays, per-frame tick durations, J2ME anchor flags (`HCENTER|VCENTER|BOTTOM`), and transforms (`TRANS_MIRROR`, `TRANS_ROT90` via `GbaGraphics::decomposeTransform`).

### A5. Symptom: Automated Fidelity Gate Failures (`R0` / `R1` / `R10`)
- **Run Standalone Strict Validator:**
  ```bash
  python3 ../jar-to-gba-port/scripts/verify_port_fidelity.py --strict --project-dir <project_dir>
  ```
  Resolves every failure before retrying: missing/malformed `PORT_AUDIT_MANIFEST.json`, `cpp_count_symbol` != `playable_characters.exact_count`, missing `game_states[].cpp_enum` in `src/`, missing `maps[].raw_asset` on disk, unaccounted `.java` classes or raw asset files (all files except `META-INF/` and `*.class`), banned shortcut markers (`TODO`, `FIXME`, `STUB`, `PLACEHOLDER`, `DUMMY_MAP`, `FAKE_CHAR`, etc.), forbidden GBA heap/float/RTTI/exception patterns, unchecked `- [ ]` boxes in `FIDELITY_REPORT.md`, merged/missing UI state renderers, dead ROM binaries, or missing UI screenshots.
- **Run Unified Build + Host Parity + Fidelity Gate:**
  ```bash
  ../jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate [--docker] <project_dir>
  ```
- **Visual mGBA Playthrough Check:** Never rely on headless 120-frame boot smoke alone. Visually step through **boot -> title -> character select (confirm exact character count) -> real parsed maps (tiles, collision, warps, spawns) -> pause/shop/menus -> SRAM save -> reset -> reload** and record evidence in `FIDELITY_REPORT.md`.

---

## Part B: GBA Hardware & Runtime Diagnostic Playbook

### B1. IWRAM (32 KB) / EWRAM (256 KB) / ROM (32 MB) Section Overflow
- **Symptom:** Linker fails with `section .iwram/.bss/.ewram/.sbss will not fit in region IWRAM/EWRAM/ROM`, stack corrupts globals, or [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh) fails its `arm-none-eabi-size` gate.
- **Inspect Sections & Map:** Butano writes `<target>.elf` and `<target>.gba` in the **project root** and `<target>.map` in `build/`:
  ```bash
  arm-none-eabi-size -A <target>.elf | grep -v '^\.debug'
  arm-none-eabi-nm --size-sort -r <target>.elf | head -n 30
  grep -A 25 -E "^\.(iwram|ewram|bss|sbss|data|rodata)" build/<target>.map
  ```
  At runtime: `bn::memory::used_static_iwram()`, `used_stack_iwram()`, `used_static_ewram()`.
- **Hard GBA Limits (`gba_cart.ld` + Butano):**
  - **IWRAM (`0x03000000`) — 32,768 B:** `.iwram` + `.bss` + `.data` + `.init_array` + `.fini_array` + stacks (`__sp_usr` `0x03007F00`, `__sp_irq` `0x03007FA0`). Keep static IWRAM `<= 28 KiB` (`28,672 B`) for `>= 4 KiB` stack headroom.
  - **EWRAM (`0x02000000`) — 262,144 B:** `.ewram` + **`.sbss`** (+ `.pad`). Under Butano, `BN_EWRAM_BSS_SECTION` is `.sbss` in **EWRAM** (not IWRAM). Keep static EWRAM `<= 240 KiB` (`245,760 B`).
  - **ROM (`0x08000000`) — 33,554,432 B:** `.crt0`..`.rodata` + LMA copies + `grit`/Maxmod assets (checked against `.gba` file size).
- **Fixes:**
  1. Move large zero-init pools/buffers (`StaticPool`, tilemaps, screens) to EWRAM `.sbss` via `GBA_EWRAM_BSS` / `BN_DATA_EWRAM_BSS` (0 ROM cost); use `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` only for non-zero initializers.
  2. Mark lookup tables, `GbaFontGlyphs.inc`, and raw ROM map blobs `constexpr` or `const` so they stay in ROM `.rodata`.
  3. Zero heap: remove `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, RTTI, and exceptions (Butano compiles `-std=c++23 -fno-exceptions -fno-rtti -nodefaultlibs`; host QA uses `-std=c++20 -fno-exceptions -fno-rtti`).

### B2. OAM (>128 Sprites) & OBJ VRAM (>32 KB) / BG VRAM (>64 KB) Exhaustion
- **Symptom:** Butano aborts with `No more sprite items available`, `No more sprite tiles items available`, BG allocation asserts, or HUD/projectiles vanish.
- **Inspect Runtime Counters:**
  - `bn::sprites::used_items_count()` / `available_items_count()` (hard cap **128 OAM**; keep `<= 112` in gameplay)
  - `bn::sprite_tiles::used_tiles_count()` / `available_tiles_count()` (**32 KB OBJ VRAM** = **1024** 4bpp tiles)
  - `bn::bg_tiles::used_tiles_count()` and `bn::bg_maps::used_cells_count()` (**64 KB BG VRAM** = 32 × 2 KB blocks **shared** by BG tiles & maps; each 256×256 map uses 2 KB = 64 tiles; max **1024** unique tiles per regular BG charblock)
  - `bn::sprite_palettes::available_colors_count()` / `bn::bg_palettes::available_colors_count()` (**256** OBJ + **256** BG colors = 16 × 16-color 4bpp banks each)
- **Fixes:** Frustum-cull off-screen `bn::optional<bn::sprite_ptr>` outside `240x160`; coalesce small HUD/text glyphs into `16x16`/`32x16`/`32x32` sprites (keeping gameplay OAM `<= 112` so `GbaQuickWheel` always fits); use `4bpp` over `8bpp` (reserve `8bpp` for static title/cutscene screens); share `bn::sprite_tiles_item` and `bn::sprite_palette_item` across enemy clones.

### B3. CPU > 100% / Frame Drops (`bn::core::last_cpu_usage()`), Mode 0 vs Mode 3/4
- **Symptom:** Drops from 60 FPS to 30 FPS (`bn::core::last_missed_frames() > 0`) or `bn::core::last_cpu_usage() >= bn::fixed(1)` (`GbaDisplay::updateCpuBudget()`) on the 16.78 MHz ARM7TDMI (no FPU).
- **Inspect Hotspots:** `arm-none-eabi-nm <target>.elf | grep -E "__aeabi_(f|d)(add|sub|mul|div)|__aeabi_u?idiv|__udivsi3"`
- **Fixes:**
  1. **Eliminate soft-float:** Replace every `float`, `double`, and `<cmath>` call with `bn::fixed` / `FixedQ12` and `floorDiv16` / `floorDivPow2` from [GbaTypes.hpp](../jar-to-gba-port/resources/gba_engine/GbaTypes.hpp).
  2. **Use Mode 0 tiled BGs + OAM sprites** via [GbaDisplay.hpp](../jar-to-gba-port/resources/gba_platform/GbaDisplay.hpp) and [GbaGraphics.hpp](../jar-to-gba-port/resources/gba_engine/GbaGraphics.hpp) — never Mode 3/4 per-frame software blitting.
  3. **Put hot loops in 32-bit ARM IWRAM:** `GBA_IWRAM_CODE` / `BN_CODE_IWRAM` inside a normal `.cpp` stays 16-bit Thumb (`-mthumb`); define hot loops in a **`*.bn_iwram.cpp`** file so Butano compiles them as **32-bit ARM (`-marm -mlong-calls -fno-lto`)** in IWRAM.
  4. **Cache static UI/text:** Rebuild `GbaBitmapFont` sprites only when displayed strings change.

### B4. `grit` 4bpp/8bpp Palette Collisions & OAM / `regular_bg` Size Errors
- **Symptom:** Scrambled colors, solid `#FF00FF` magenta boxes, or `butano_graphics_tool.py` / `grit` errors (`Regular BGs width must be divisible by 256`, `Invalid sprite size`).
- **Fixes:**
  1. **Transparent Index 0:** Re-run [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) so alpha `0` and `#FF00FF` map strictly to palette index `0` in uncompressed indexed 4bpp/8bpp BMPs.
  2. **Palette Banks:** Keep 4bpp sheets within 15 visible colors + index `0` (<= 16 OBJ / 16 BG banks) and share palettes across related sprites.
  3. **Legal GBA Dimensions:**
     - **Sprites (`"type": "sprite"`):** One of the 12 legal OAM shapes: `8x8`, `16x16`, `32x32`, `64x64`, `16x8`, `32x8`, `32x16`, `64x32`, `8x16`, `8x32`, `16x32`, `32x64` (vertical strips set `"height": <frame_h>`).
     - **Regular BGs (`"type": "regular_bg"`):** Both width and height **divisible by 256** (`256x256`, `512x256`, `256x512`, `512x512`; `> 512` needs `"big": true`; max `1024` unique tiles). Pad raw `240x160` BMPs top-left to `256x256` with index `0`.

### B5. Maxmod Audio Crackle / DMA Buffer / `.wav` 8-Bit PCM Issues
- **Symptom:** SFX static/popping, wrong pitch/tempo, `mmutil` errors, or audio CPU spikes.
- **Fixes:**
  1. **SFX `.wav` (`bn::sound_items::*`):** Must be **mono, 8-bit unsigned PCM (`pcm_u8`)** at `16000 Hz` (matching `BN_CFG_AUDIO_MIXING_RATE = BN_AUDIO_MIXING_RATE_16_KHZ`) or `22050 Hz` with metadata stripped (`ffmpeg -i in.wav -ac 1 -ar 16000 -c:a pcm_u8 -fflags +bitexact -map_metadata -1 out.wav`, or via [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py)).
  2. **BGM (`bn::music_items::*`):** Use tracker modules (`.mod`, `.xm`, `.s3m`, `.it`), never multi-MB `.wav`.
  3. **Voice cap:** Respect `BN_CFG_AUDIO_MAX_SOUND_CHANNELS = 4` (16 music channels); debounce rapid SFX triggers in [GbaAudio.hpp](../jar-to-gba-port/resources/gba_platform/GbaAudio.hpp).

### B6. SRAM Corruption (Magic + CRC Mismatch)
- **Symptom:** Saves reset to defaults, load garbage, or fail persistence in `mGBA`.
- **Fixes:**
  1. Always validate `magic` (`"JGB1"`), `version`, `payloadSize`, `crc16`, and `crc32` via [GbaSave.hpp](../jar-to-gba-port/resources/gba_platform/GbaSave.hpp) (`verifySlot`/`loadSlot`); reset cleanly on `0xFF`/`0x00` or CRC mismatch.
  2. **Never use 16/32-bit raw pointers on 8-bit SRAM (`0x0E000000`):** Always use `bn::sram::read`/`write` or `read_span_offset`/`write_span_offset` (takes a **non-const** `bn::span<uint8_t>&` lvalue) within `4 x 8 KB` (`<= 32 KB`).
  3. Confirm the auto-embedded SRAM save marker (`SRAM_V113` from `bn_hw_sram.bn_noflto.cpp`): `grep -ao 'SRAM_V[0-9]*' <target>.gba`.

### B7. L/R Quick-Wheel Stuck Keys & Vietnamese Bitmap Font Clipping (`240x160`)
- **Quick-Wheel ([GbaQuickWheel.hpp](../jar-to-gba-port/resources/gba_engine/GbaQuickWheel.hpp)):** Intercept D-pad/`A` while `L`/`R` is held; on release or `GbaInput::clearEventQueue()` / `resetAllState()`, emit synthetic key-releases for active J2ME keys (`'0'..'9'`, `*`, `#`). Update keypad help strings to GBA controls (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`) and strip SMS/`vnđ`/Desktop prompts.
- **Vietnamese Bitmap Font ([GbaBitmapFont.hpp](../jar-to-gba-port/resources/gba_engine/GbaBitmapFont.hpp)):** Runtime `.ttf` rasterization is forbidden. Verify [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py) outputs 4bpp `vn_font.bmp`/`.json` (`{"type": "sprite", "bpp_mode": "bpp_4", "height": 16}` -> `bn::sprite_items::vn_font`) + `GbaFontGlyphs.inc` (`ăâêôơưđ` + 5 tones; uppercase -> lowercase-accented fallback `À->à`, `Đ->đ`, `Ự->ự`, then `'?'` under `--no-uppercase-accents`). Enforce `wrapLines(..., maxWidth)` with `maxWidth <= 224` and paginate dialogs within OAM limits.

### B8. Headless `mgba` Verification, Host `HOST_QA_TEST` & Fidelity Gate Runner
1. **Host Unit + Parity QA (no `devkitARM` required):**
   ```bash
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>
   ```
   Compiles all `qa/test_*.cpp` (both [test_gba_smoke_template.cpp](../jar-to-gba-port/resources/qa/test_gba_smoke_template.cpp) and customized `qa/test_parity.cpp` from [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp)) with `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror` + ASan/UBSan + `-DHOST_QA_TEST`.
2. **Full GBA Build + Fidelity Gate + Budget Gate + Headless `mgba` Smoke Test:**
   ```bash
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir>
   # Or inside Docker (devkitpro/devkitarm):
   BUTANO=/path/to/butano ../jar-to-gba-port/scripts/build_and_verify_gba.sh --docker --with-host-tests --fidelity-gate <project_dir>
   ```
   *(Ubuntu/Debian: `sudo apt-get install mgba-sdl gdb-multiarch`; script auto-discovers `/usr/games/mgba`, runs `verify_port_fidelity.py --strict`, enforces 0 warnings in project sources and `IWRAM <= 32768`, `EWRAM <= 262144`, `ROM <= 33554432`, checks 0 `__aeabi_f*`/`__aeabi_d*` soft-float symbols and `SRAM_V*`, and verifies `120` VBlank frames of `bn::core::update()` with zero hang/assert. Pass `--support <cpp>` when host parity tests link extra project `.cpp` files.)*

### B9. Verified Butano 21.x Gotchas
1. **`DATA := data` only embeds `*.bin`:** `butano_dka.mak` only defines a build rule for `*.bin` → `*_bin.h`; rename raw `.blm`/`.map`/`.dat` assets to `*.bin` before putting them in `data/`.
2. **`bn::window::outside()` vs `external()`:** `WINOUT` is `bn::window::outside()` (`bn::window::external()` maps to `WIN1`). Guard `set_show_all()` / `set_show_bg(..., false)` so they run once on entry instead of every frame (Butano caches `visible_in_windows`).
3. **`-nodefaultlibs` omits libc `strlen`/`strcmp`:** Use `gba_engine::cstrLen` / `cstrEquals` from [GbaTypes.hpp](../jar-to-gba-port/resources/gba_engine/GbaTypes.hpp) instead of `std::strlen` / `std::strcmp`.
