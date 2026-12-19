---
name: jar-to-gba-port
description: >-
  Complete 5-phase workflow, scripts, and Butano starter kit for strictly 1:1 porting J2ME / Java .jar
  games to Game Boy Advance (.gba) ROMs via devkitARM + Butano (C++20-compatible, zero-heap, no
  exceptions/RTTI). Enforces zero-hallucination fidelity (PORT_AUDIT_MANIFEST.json, verify_port_fidelity.py
  --strict, parity QA), bn::fixed math, 240x160 Tiled BG + OAM sprites, offline Vietnamese bitmap fonts,
  Maxmod audio, L/R Quick-Wheel keypad mapping, and arm-none-eabi-size + mGBA checks. Shared GBA Backend
  (Phases 2-5) for mobile-2d-to-gba-demake. Don't use for desktop/SDL2 ports or debugging existing GBA
  builds (use gba-port-qa-debug).
---

# Porting J2ME / Java `.JAR` Games to Game Boy Advance (Butano)

Use this skill when porting a Java/J2ME game (`.jar`) to a playable Game Boy Advance (`.gba`) ROM using **devkitARM + Butano**, targeting real GBA hardware constraints: **240×160** LCD, **16.78 MHz ARM7TDMI** (no FPU, no hardware divide), **32 KB IWRAM**, **256 KB EWRAM**, **96 KB VRAM** (64 KB BG + 32 KB OBJ in tile modes), **1 KB OAM = 128 sprites** (32 affine matrices), **1 KB palette RAM** (256 BG + 256 OBJ colours, RGB555), **32 MB ROM**, **32 KB SRAM** saves.

> **C++ standard:** Butano's `codegen_options.mak` builds with `-std=c++23 -fno-rtti -fno-exceptions` (Butano 21.x). The kit's runtime is written as portable C++20 so the same files also build on the host with `g++ -std=c++20 -DHOST_QA_TEST`. Never use exceptions, RTTI, or the heap.

> **Shared GBA Backend:** The sibling skill [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) acts as the frontend extractor + feasibility gate for 2D `.apk`/`.ipa` games and **delegates directly to this skill's Phase 2–5 pipeline** once sprites, audio, and logic specs are extracted.

---

## MANDATORY IRON LAWS: QUALITY OVER SPEED — STRICT 1:1 FIDELITY (ZERO HALLUCINATION)

**Rebuild quality overrides elapsed time. NEVER rush, guess, simplify, stub, mock, or invent ANY part of a game to finish faster.**

1. **Zero Shortcuts / Zero Stubs (`R0`):** Never leave `TODO`, `FIXME`, `STUB`, `PLACEHOLDER`, fake demo levels, skipped stages/bosses/cutscenes, unparsed raw assets, or silently swallowed `default:` opcodes in `src/`.
2. **Exact Playable Character Roster (`R2`):** Playable character count, IDs, names, starting stats, skills, portraits, sprites, and select UI **MUST match the exact decompiled Java count** (e.g., if the original has `2` playable characters, the GBA port MUST have **exactly `2`** — NEVER `3` or `4`; if the original has `1` fixed hero, NEVER invent a character-select screen).
3. **Byte-for-Byte Binary Map Loading (`R3`):** **NEVER hand-code or approximate map grids in C++** when the original `.jar` loads binary/resource map files. Embed the original binary data in ROM and port the exact parser (endianness, signed/unsigned reads, RLE/LZ, layer order, collision bitmasks, warps, spawns).
4. **Exact Game State Machine (`R4`):** Never invent, skip, merge, or reorder states or transitions. `enum class GameState`, transition rules, and `onExit`/`onEnter` cleanup must mirror the decompiled Java state machine 1:1.
5. **Hardware Adaptation vs Content Alteration (`R9`):** GBA hardware adaptations (`240x160` viewport, 4bpp/8bpp quantization, `StaticPool`, `bn::fixed`, L/R Quick-Wheel, pre-baked Vietnamese font, Maxmod audio, and removing SMS/IAP/DRM paywalls) are required. Altering original gameplay content is **STRICTLY FORBIDDEN** (any unavoidable hardware cut MUST be logged in `hardware_deviations` + `FIDELITY_REPORT.md` and explicitly approved by the user).
6. **MANDATORY READING BEFORE PHASE 3:** You **MUST** read [strict-1to1-fidelity-rules.md](./references/strict-1to1-fidelity-rules.md) (`R0`–`R10`) and [port-audit-manifest-schema.md](./references/port-audit-manifest-schema.md) **before writing a single gameplay C++ file**.

---

## Bundled Kit Contents

Run every script with `--help` first instead of reading its source.

- **Decompilers, Fidelity Gate & Build/Verify Scripts** (`./scripts/`):
  - [decompile_jar.sh](./scripts/decompile_jar.sh) `[--lib <jar>]... [--keep] [--offline] <game.jar> [project_dir]` — dual-decompiles with `vineflower-1.12.0.jar` + `cfr-0.152.jar` (bundled in full plugin/repo; auto-downloaded with pinned SHA-256 into `~/.cache/j2me-gba-porter/decompilers/` in `< 2 MiB` Cloud Personal Skills; needs `java`, `unzip`; exit `0`=ok, `1`=input/unpack error, `2`=one failed, `3`=both failed).
  - [verify_port_fidelity.py](./scripts/verify_port_fidelity.py) `[--project-dir <dir>] [--manifest <path>] [--strict] [--skip-decompiled-check] [--json]` — pure Python 3 stdlib machine-enforced fidelity gate validating `PORT_AUDIT_MANIFEST.json` (`schema_version: "1.0"`), C++ character-count symbol parity, `GameState` enum usage, real `raw_assets/` map files, 100% `.java` class & binary asset accounting, banned shortcut/heap/float patterns in `src/`, and completed `FIDELITY_REPORT.md` checkboxes (exit `0`=pass, `1`=violations, `2`=CLI error).
  - [build_and_verify_gba.sh](./scripts/build_and_verify_gba.sh) `[--host-tests | --with-host-tests | --check-only] [--fidelity-gate] [--support <cpp>]... [--docker[=IMAGE]] [--allow-warnings] [--frames N] [--no-emu] [project_dir] [test_cpp ...]` — builds with `make -j<cores>`, fails on compiler warnings in project sources, runs `verify_port_fidelity.py --strict` when `--fidelity-gate` is passed, links `--support` files in host QA, enforces IWRAM/EWRAM/ROM budgets from `arm-none-eabi-size -A`, checks zero `__aeabi_f*`/`__aeabi_d*` soft-float symbols (fails) and `SRAM_V*` marker (warns if absent), and runs a GDB-verified mGBA smoke test (`N` calls to `bn::core::update()`, default `120`).
- **Templates, Asset Converters & GBA Runtime Kit** (`./resources/`):
  - [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl), [prepare_gba_assets.py](./resources/prepare_gba_assets.py), [gen_vn_font_gba.py](./resources/gen_vn_font_gba.py) (both need Python 3 + Pillow), and [ui.ttf](./resources/ui.ttf).
  - GBA Platform layer (`./resources/gba_platform/`): `GbaPlatform.*` (`bn::core::init()`, clocks, ROM asset table, UTF-8/UTF-16 helpers), `GbaDisplay.*` (`ViewportMode::Crop`/`PanCamera`/`Fit` + `updateCpuBudget()`), `GbaInput.*` (D-pad/A/B/L/R/Start/Select -> J2ME keycodes), `GbaAudio.*` (Maxmod BGM/SFX), `GbaSave.*` (32 KB SRAM slots + `"JGB1"` magic + version + CRC).
  - GBA Engine wrappers (`./resources/gba_engine/`): `GbaTypes.hpp` (`ByteReader`/`ByteWriterView`, `floorDivPow2`/`floorDiv16`, `FixedQ12` <-> `bn::fixed`, `StaticPool<T, Capacity>`, `StaticQueue`, `FixedU16String<N>`, anchor/transform/keycode enums), `GbaGraphics.*` (top-left placement + all 8 J2ME transforms), `GbaBitmapFont.*` (4bpp Vietnamese glyph lookup, `setTileSize`, word wrap), `GbaQuickWheel.*` (L/R radial / keypad overlay).
  - Dual-Target Host QA (`./resources/qa/`): `gba_qa_checks.hpp`, `test_gba_smoke_template.cpp`, and [test_parity_template.cpp](./resources/qa/test_parity_template.cpp) (1:1 gameplay parity template testing character roster, all binary maps, state transitions, golden formulas, and SRAM round-trip under `g++ -std=c++20 -DHOST_QA_TEST`, no devkitARM needed).

## Deep-Dive References (Read Before Porting)

- **[strict-1to1-fidelity-rules.md](./references/strict-1to1-fidelity-rules.md)** (**MANDATORY BEFORE PHASE 3**) — Exhaustive `R0`–`R10` strict 1:1 fidelity rulebook (anti-shortcut blacklist, class/asset accounting, character roster, binary map parser, state machine, formulas, AI/cutscenes, UI/save, audio, hardware boundary, parity proof).
- **[port-audit-manifest-schema.md](./references/port-audit-manifest-schema.md)** (**MANDATORY BEFORE PHASE 3**) — Canonical JSON schema (`schema_version: "1.0"`) for `PORT_AUDIT_MANIFEST.json` validated by `verify_port_fidelity.py --strict`.
- [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) — Mapping J2ME APIs to Butano & GBA hardware, plus concrete 1:1 C++ blueprints for Binary Map Loading, Game State Machine, and Playable Character Roster.
- [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md) — Hard IWRAM/EWRAM/VRAM/OAM/ROM budgets, Mode 0/1 vs Mode 3/4, Butano BG/sprite size rules, `bn::fixed`, static pools, and `BN_DATA_EWRAM` / `BN_CODE_IWRAM`.
- [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md) — Compressing 19 J2ME keys (`0-9`, `*`, `#`, `LSK`, `RSK`, arrows, `FIRE`) onto 10 GBA buttons via the **L/R Quick-Wheel**.
- [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md) — Pre-baked 4bpp `8x16`/`8x8` sprite Vietnamese bitmap font (`bn::sprite_items::vn_font`) via `gen_vn_font_gba.py`, UTF-8/UTF-16 lookup, and `240x160` wrapping.
- Troubleshooting, fidelity diagnostics & pre-release checklist: [gba-port-qa-debug](../gba-port-qa-debug/SKILL.md)

---

## 5-Phase J2ME `.JAR` → GBA `.GBA` Porting Workflow

### Phase 1: Decompile & Audit the Original `.JAR`
*(Skip to Phase 2 only when invoked by [mobile-2d-to-gba-demake](../mobile-2d-to-gba-demake/SKILL.md) after its Feasibility Gate, `DEMAKE_SPEC.md`, and `PORT_AUDIT_MANIFEST.json` are complete.)*

1. Run `./scripts/decompile_jar.sh <game.jar> <project_dir>` (`project_dir` defaults to `.`; pass `--lib <midp_stub.jar>` for MIDP/Nokia stubs, `--keep` to preserve prior output). Outputs `<project_dir>/decompiled_java/raw_assets/`, `src_vineflower/`, and `src_cfr/`, and prints `META-INF/MANIFEST.MF`.
2. Inspect `META-INF/MANIFEST.MF` (`MIDlet-1`, `MicroEdition-Profile`) and **every** decompiled class, cross-checking Vineflower against CFR whenever obfuscated control flow, switches, or bytecode look suspicious:
   - Record original resolution (`origW x origH`, e.g., `128x160`, `176x208`, `240x320`), tick delay (`frameDelayMs` -> fixed-step accumulator at ~59.73 Hz VBlank), binary formats, `RecordStore` schema, and sprite/audio counts.
   - Audit dynamic allocations (`new` in game loops, large `byte[][]`/`short[][]` map arrays, runtime `.ttf`) and plan `StaticPool` capacities + `BN_DATA_EWRAM`/`BN_DATA_EWRAM_BSS` placement against [gba-memory-and-ppu.md](./references/gba-memory-and-ppu.md).

#### Phase 1.5 — HARD STOP Audit Gate: Author `PORT_AUDIT_MANIFEST.json` Before ANY C++ Code
**YOU MUST NOT create or edit a single gameplay C++ file until `<project_dir>/PORT_AUDIT_MANIFEST.json` is written directly from the decompiled Java source** following [port-audit-manifest-schema.md](./references/port-audit-manifest-schema.md) (`schema_version: "1.0"`):
- **`java_class_inventory`**: 100% of `.java` classes in `src_vineflower/`/`src_cfr/` accounted for (`ported` | `merged_into` | `platform_replaced` | `stripped_sms_drm`) with target & notes — **zero skipped classes**.
- **`playable_characters`**: `exact_count`, `source_evidence` (exact Java class/field/array/switch), `cpp_count_symbol` (e.g. `kPlayableCharacterCount`), and every entry's `id`, `name`, `java_ref`, `cpp_ref`.
- **`game_states`**: `exact_count`, `source_evidence`, and every state's `id`, `name`, `java_ref`, `cpp_enum`, complete `transitions` list (and `terminal` if terminal).
- **`maps`**: `exact_count`, `source_evidence`, `parser_java_ref`, `parser_cpp_ref`, and every map's `id`, `name`, `raw_asset` path in `raw_assets/`, `width`, `height`, `spawn_count`, `warp_count`.
- **`binary_assets_inventory`**, **`formulas_and_mechanics`**, **`save_schema`**, and **`hardware_deviations`** (`[]` if none).
- Read [strict-1to1-fidelity-rules.md](./references/strict-1to1-fidelity-rules.md) (`R0`–`R10`) and [gba-architecture-mapping.md](./references/gba-architecture-mapping.md) completely before proceeding.

### Phase 2: Normalize GBA Assets & Pre-Bake Vietnamese Bitmap Font
*(Shared GBA Backend entry point for both J2ME ports and `mobile-2d-to-gba-demake`.)*

1. Run `python3 ./resources/prepare_gba_assets.py --project-dir <project_dir>` (reads `<project_dir>/decompiled_java/raw_assets/`; pass `--raw-dir <project_dir>/demake_assets` for demakes; `--dry-run` classifies without writing or Pillow):
   - Recovers disguised `.mid` PNGs and stripped-header PNG blobs via magic bytes & `IHDR`/`IDAT`/CRC repair.
   - Quantizes images to **4bpp (15 colours + transparent, default)** or **8bpp (255 + transparent)** via `--bpp 4|8` with **palette index 0 = transparent**, pads single sprites to the smallest containing `bn::sprite_shape_size` (`8x8`…`64x64`), pads `regular_bg` canvases to multiples of `256x256`, and writes indexed `.bmp` + Butano `.json` into `<project_dir>/graphics/`.
   - Resize & sheet flags: `--resize-mode none` (default, 1:1 pixels for `Crop`/`PanCamera`), `fit` (requires `--source-res WxH` for `GbaDisplay::Fit`), or `crop` (`--max-width`/`--max-height`, default `240x160`). Use `--type-override GLOB=TYPE` and `--sprite-frame GLOB=WxH` (repeatable) for overrides or vertical sprite strips.
   - Audio into `<project_dir>/audio/`: `.mod`/`.xm`/`.s3m`/`.it` copied as Maxmod music; `.wav`/`.ogg`/`.mp3` converted (`ffmpeg`/`sox`) to **8-bit mono `.wav`** at `--sample-rate` (default `16000` Hz; `22050` Hz optional; warns above `--max-sfx-seconds`, default `10` s). `.mid` needs tracker conversion unless `--midi-to-wav` (`timidity`/`fluidsynth`). Never ship raw `.mp3`/`.ogg`/`.aac`/`.amr`.
2. Pre-bake the Vietnamese bitmap font offline (**runtime `.ttf` rasterization is strictly forbidden on GBA**):
   - Run `python3 ./resources/gen_vn_font_gba.py --project-dir <project_dir>` (defaults: `--ttf resources/ui.ttf`, `--font-size 8`, `--tile-width 8 --tile-height 16`, `--line-height 12`, `--baseline-y auto`; optional `--shadow`, `--no-uppercase-accents`, `--extra-chars "<chars>"`, `--dry-run`). Outputs `graphics/vn_font.bmp` + `graphics/vn_font.json` (`"type": "sprite"`, 4bpp, 229 glyphs ≈ 14.6 KB ROM) and `src/gba_engine/GbaFontGlyphs.inc` (`constexpr` table in ROM, 0 B RAM). Register both `registerGlyphTable(...)` and `setTileSize(kGbaFontTileWidth, kGbaFontTileHeight)`. See [vietnamese-bitmap-font-gba.md](./references/vietnamese-bitmap-font-gba.md).

### Phase 3: Bootstrap the Butano GBA Project
1. Copy [Makefile.butano.tmpl](./resources/Makefile.butano.tmpl) -> `<project_dir>/Makefile`, setting `TARGET`, `ROMTITLE` (≤ 12 uppercase ASCII), `ROMCODE` (4 uppercase ASCII), `LIBBUTANO := $(BUTANO)/butano` (export `BUTANO` = Butano repo root), `SOURCES := src src/gba_platform src/gba_engine` (list every source dir; Butano does not recurse), `DATA := data` (when embedding raw binary maps/tables as `*.bin` -> `<name>_bin.h`), `GRAPHICS := graphics`, `AUDIO := audio`, `PYTHON := python3`. `-Werror` stays out of `USERCXXFLAGS` so Butano headers are unaffected; `build_and_verify_gba.sh` enforces zero warnings on project sources.
2. Copy `./resources/gba_platform/*` -> `<project_dir>/src/gba_platform/`, `./resources/gba_engine/*` -> `<project_dir>/src/gba_engine/`, and `./resources/qa/*` -> `<project_dir>/qa/` (keep `qa/` out of `SOURCES`; copy `qa/test_parity_template.cpp` -> `qa/test_parity.cpp`). Write `src/main.cpp` calling `GbaPlatform::init()` and looping `beginFrame()` → tick → `endFrame()`.
3. Configure **240×160 PPU Display & Camera** via `GbaDisplay`: prefer **Mode 0** (`bn::regular_bg_ptr` + `bn::sprite_ptr`) over Mode 3/4; choose `GbaDisplay::initPreset(Res128x160 | Res176x208 | Res240x320, Crop | PanCamera | Fit)`; call `GbaDisplay::updateCpuBudget()` each frame (warn ≥ 85 %, critical ≥ 100 %).
4. Wire **L/R Quick-Wheel Keypad Mapping** via `GbaInput` + `GbaQuickWheel` (`D-pad` -> `-1..-4`, `A` -> `FIRE -5`, `B` -> `RSK -7`, `Select` -> `LSK -6`, `Start` -> `RSK -7`, hold `L` -> **Radial8**, hold `R` -> **Keypad3x4**; see [keypad-to-gba-mapping.md](./references/keypad-to-gba-mapping.md)).

### Phase 4: Port Logic 1:1 (Zero Hallucination, Zero-Heap, Fixed-Point)
1. **Class-by-Class 1:1 Translation (`R1`)**: Translate every `ported` Java class from `PORT_AUDIT_MANIFEST.json` faithfully, cross-checking Vineflower and CFR on obfuscated bytecode. **ZERO `TODO`, `FIXME`, `STUB`, `PLACEHOLDER`, or unimplemented branches in `src/`.**
2. **Byte-for-Byte Binary Map Loader (`R3`)**: Embed every original binary map/data file in ROM (`DATA := data` or `GbaPlatform::registerRomAssetTable()`) and parse via `ByteReader` preserving signed vs unsigned reads (`readByte` vs `readUByte`), big-endian order, RLE/LZ, layer draw order, collision bitmasks, warps, spawns, and negative-scroll `floorDiv16`/`floorDivPow2`. **NEVER hard-code demo/approximated map grids.** See Blueprint §4 in [gba-architecture-mapping.md](./references/gba-architecture-mapping.md).
3. **Exact Playable Character Roster & Select UI (`R2`)**: Lock the roster with `constexpr int kPlayableCharacterCount = <exact Java count>` (matching `playable_characters.cpp_count_symbol` in `PORT_AUDIT_MANIFEST.json`), ROM `std::array<CharacterDef, kPlayableCharacterCount>`, and strict cursor wrap `0 .. kPlayableCharacterCount - 1`. **ZERO extra or invented characters.** See Blueprint §6 in [gba-architecture-mapping.md](./references/gba-architecture-mapping.md).
4. **Exact State Machine & Transition Cleanup (`R4`)**: Port every Java state constant into `enum class GameState` and every transition through centralized `transitionTo(next)` (`onExit` → `GbaInput::clearEventQueue()` → `GbaInput::quickWheel().reset()` → RAII OAM/BG teardown → camera snap → `onEnter`). See Blueprint §5 in [gba-architecture-mapping.md](./references/gba-architecture-mapping.md).
5. **Exact Formulas, Hitboxes, AI, Animations & Cutscene Opcodes (`R5`, `R6`, `R8`)**: Preserve exact Java integer math/truncation order (`/` vs `>>`, `x * (1 << k)` instead of negative left-shift), hitboxes/hurtboxes, AI/boss phases, animation frame arrays/anchors/transforms, 100% of event/cutscene bytecode opcodes (`O()` map-change return value), and BGM/SFX track IDs & loop modes.
6. **Zero-Heap, ROM/RAM Placement & Fixed-Point**: Never use `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, `std::map`, `throw`, `dynamic_cast`, `float`, or `double`. Use `StaticPool<T, Capacity>`, `bn::vector<T, N>`, `bn::string<N>`, `std::array`, and `bn::fixed`/`FixedQ12`. Keep tables `constexpr`/`const` in **ROM**, large mutable arrays in **EWRAM** (`BN_DATA_EWRAM`/`BN_DATA_EWRAM_BSS` / host-safe `GBA_EWRAM_*`), and hot loops in **IWRAM** (`BN_CODE_IWRAM` + `*.bn_iwram.cpp`).
7. **Vietnamese UI, Free-Grant & SRAM Save (`R7`)**: Strip SMS activation gates, trial locks (`Midlet.a`), and `"vnđ"` prompts; keep all other original strings verbatim (precomposed NFC) with GBA control hints (`D-pad, A/B, giữ L/R mở Vòng Chọn Nhanh`), `GbaBitmapFont::wrapLines()`, and a 32–48 OAM text budget. Persist exact `RecordStore` binary fields via `GbaSave::saveRecord()/loadRecord()` (`recordId` `1..4`, ≤ 8176 B/slot, `"JGB1"` + version + CRC16/CRC32).

### Phase 5: Parity QA, Fidelity Gate, ROM Budgets & Visual Verification
1. **Customize Host Parity & Smoke QA (`R10`)**: Customize `<project_dir>/qa/test_parity_template.cpp` -> `<project_dir>/qa/test_parity.cpp` to assert: (a) exact playable character count, stats & cursor wrap `0..N-1`; (b) every original map binary parses with valid dimensions/warps/spawns and `0` trailing bytes; (c) every legal/illegal state transition & exit/enter cleanup; (d) golden Java-vs-C++ integer formula vectors; and (e) full `GbaSave` round-trip + 1-bit CRC corruption rejection. Keep `qa/test_gba_smoke.cpp` customized too.
2. **Write `FIDELITY_REPORT.md`**: Create `<project_dir>/FIDELITY_REPORT.md` verifying every `R0`–`R10` checkbox against real build/test/mGBA runs and listing any user-approved `Hardware Deviations`. **Zero unchecked `- [ ]` boxes allowed.**
3. **Run Strict Fidelity Gate + GBA Build, Budgets & Smoke Verification**:
   - Run `python3 ./scripts/verify_port_fidelity.py --strict --project-dir <project_dir>` (must exit `0`).
   - Run `./scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp` (pass `--docker` for `devkitpro/devkitarm`; `--host-tests` alone runs ASan/UBSan host QA without devkitARM; `--check-only` validates an existing `.elf`):
     - Enforces **0 warnings** in project sources (`--allow-warnings` downgrades), strict fidelity gate pass, and 100% passing ASan/UBSan host QA tests.
     - Enforces hardware budgets from `arm-none-eabi-size -A`: **IWRAM ≤ 32,768 B** (warn > 28 KiB), **EWRAM ≤ 262,144 B** (warn > 240 KiB), **ROM ≤ 33,554,432 B**.
     - Runs GDB-verified mGBA boot check (`--frames 120` = 2 s of `bn::core::update()` without hang/crash/`BN_ASSERT`).
4. **Mandatory Visual Playthrough on mGBA**: Before declaring the port complete, launch the `.gba` ROM in mGBA and visually verify: **boot → title → character select (confirming EXACT original character count & UI) → gameplay map (tiles, collision, warps, spawns) → pause/menu & L/R Quick-Wheel → save & reload**, and sign off every gate in [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md).
