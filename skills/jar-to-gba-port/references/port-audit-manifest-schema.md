# `PORT_AUDIT_MANIFEST.json` Canonical Schema (`v1.0`) & `FIDELITY_REPORT.md` Contract

`<project_dir>/PORT_AUDIT_MANIFEST.json` is the **machine-verified single source of truth** binding the original decompiled/extracted game to the rebuilt Game Boy Advance C++ port.

- **Hard-Stop Gate A (Phase 1.5):** MUST be authored from decompiled source and raw assets **before writing any gameplay C++** (`R1.5`).
- **Hard-Stop Gate B (Phase 5):** Validated automatically by `../scripts/verify_port_fidelity.py --strict --project-dir <project_dir>` and `../scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir>`.
- Every key name, enum value, and constraint in this document matches `../scripts/verify_port_fidelity.py` **1:1**.

---

## 1. Top-Level Object Schema

| Key | JSON Type | Required | Allowed Values / Constraints | Enforced By |
| :--- | :--- | :--- | :--- | :--- |
| `schema_version` | `string` | **Yes** | Must equal `"1.0"` | Check 1 |
| `game_title` | `string` | **Yes** | Non-empty game title | Check 1 |
| `source_type` | `string` | **Yes** | `"j2me_jar"` \| `"apk_2d"` \| `"ipa_2d"` | Check 1 |
| `source_file` | `string` | **Yes** | Non-empty original package filename/path (e.g. `"game.jar"`) | Check 1 |
| `original_resolution` | `object` | **Yes** | `{"width": int > 0, "height": int > 0}` | Check 1 |
| `tick_ms` | `integer` | **Yes** | Positive integer `> 0` (original game loop frame/tick period in ms) | Check 1 |
| `playable_characters` | `object` | **Yes** | See Section 2.1 (`R2`) | Check 2 |
| `game_states` | `object` | **Yes** | See Section 2.2 (`R4`) | Check 3 |
| `maps` | `object` | **Yes** | See Section 2.3 (`R3`) | Check 4 |
| `java_class_inventory` | `array` | **Yes** | See Section 2.4 (`R1`); required non-empty for `"j2me_jar"` | Check 5 |
| `binary_assets_inventory` | `array` | **Yes** | Non-empty array; see Section 2.5 (`R1`, `R3`) | Check 6 |
| `formulas_and_mechanics` | `array` | **Yes** | Array of formula parity entries; see Section 2.6 (`R5`) | Check 1 |
| `save_schema` | `object` | **Yes** | `RecordStore` -> `GbaSave` SRAM schema; see Section 2.7 (`R7`) | Check 1 |
| `hardware_deviations` | `array` | **Yes** | Array (may be `[]` if none); see Section 2.8 (`R9`) | Check 1 |
| `audio_mapping` | `array` | Optional | Optional BGM/SFX trigger & loop table (`R8`) | Informational |
| `audit_notes` | `string` | Optional | Optional free-form audit summary / obfuscation notes | Informational |

Additional descriptive properties on entry objects (such as `tile_size`, `starting_stats`, `on_enter_notes`, `on_exit_notes`, `user_approved`) are permitted without error.

---

## 2. Section-by-Section Specification & Validator Rules

### 2.1 `playable_characters` (Validator Check 2 — Rule `R2`)

Prevents extra/hallucinated or omitted playable characters (e.g., guaranteeing a 2-character original game stays **exactly 2** in C++).

| Key | Type | Required | Constraints |
| :--- | :--- | :--- | :--- |
| `exact_count` | `integer` | **Yes** | `>= 1`; MUST equal `entries.length` |
| `source_evidence` | `string` | **Yes** | Non-empty citation to decompiled Java/script array, enum, or `switch` proving `exact_count` |
| `cpp_count_symbol` | `string` | **Yes** | Non-empty C++ identifier in `src/` (e.g., `"kPlayableCharacterCount"`) |
| `entries` | `array` | **Yes** | Exactly `exact_count` objects; no duplicate `id` or `name` |

Each object in `playable_characters.entries`:
- `id` (`integer`, required, unique): 0-based (or original) character ID
- `name` (`string`, required, non-empty, unique): Exact original character name
- `java_ref` (`string`, required, non-empty): Exact source reference (e.g., `"HeroSelect.java:L45-L62"`)
- `cpp_ref` (`string`, required, non-empty): Exact C++ definition reference (e.g., `"src/game/Characters.hpp:kCharacters[0]"`)
- Optional metadata: `starting_stats` (`object`), `sprite_ref` (`string`), `skills_ref` (`string`)

**Exact C++ Symbol Check (`verify_port_fidelity.py` Check 2):**
- Scans `src/**/*.{h,hpp,c,cpp,inc}` for `cpp_count_symbol`.
- Fails if the symbol is not found in `src/`.
- Whenever `cpp_count_symbol` is defined with an integer literal in C++ — e.g.:
  - `inline constexpr int kPlayableCharacterCount = 2;`
  - `static constexpr size_t kPlayableCharacterCount = 2;`
  - `constexpr uint8_t kPlayableCharacterCount = 2u;`
  - `#define kPlayableCharacterCount 2`
  - `kPlayableCharacterCount = 2` (enum enumerator)
  — the validator extracts the numeric value and **FAILS** if it does not equal `playable_characters.exact_count`!

---

### 2.2 `game_states` (Validator Check 3 — Rule `R4`)

Enforces 100% state machine and screen transition parity.

| Key | Type | Required | Constraints |
| :--- | :--- | :--- | :--- |
| `exact_count` | `integer` | **Yes** | `>= 1`; MUST equal `entries.length` |
| `source_evidence` | `string` | **Yes** | Non-empty citation to main Java `switch (state)` dispatcher |
| `entries` | `array` | **Yes** | Exactly `exact_count` objects; no duplicate `id`, `name`, or `cpp_enum` |

Each object in `game_states.entries`:
- `id` (`integer`, required, unique): Original state numeric constant
- `name` (`string`, required, non-empty, unique): Canonical state name (e.g., `"TITLE"`, `"CHAR_SELECT"`, `"PLAYING"`)
- `java_ref` (`string`, required, non-empty): Source file & line/case reference (e.g., `"GameCanvas.java:L140 (case 2:)"`)
- `cpp_enum` (`string`, required, non-empty, unique): Exact C++ enum identifier used in `src/` (recommended qualified form, e.g., `"GameState::CharSelect"`)
- `transitions` (`array<string>`, required): Non-empty list of legal destination state names (may be empty `[]` ONLY when `terminal: true`)
- `terminal` (`boolean`, optional, default `false`): Set `true` ONLY for genuine terminal states with no outgoing edges
- `is_ui` (`boolean`, optional): Explicitly mark a state as UI (`true`) or non-UI (`false`) for Checks 9 and 11; when omitted, all states are treated as UI except `playing`, `gameplay`, `ingame`, `world`, `overworld`, `field`, `stage`, `battle`, `combat`, `init`, `boot`, `dead`, and `endloop`
- `ui_group` (`string`, optional): Shared group key for UI states that intentionally share one renderer function in Check 9
- `screenshot` (`string`, optional): Explicit PNG filename under `qa/screenshots/` for Check 11
- Optional metadata: `on_enter_notes` (`string`), `on_exit_notes` (`string`)

**Exact C++ Enum & Transition Check (`verify_port_fidelity.py` Check 3):**
- Verifies every `cpp_enum` string actually appears in `src/` (proving no declared state was silently skipped).
- Verifies every entry in `transitions` matches a declared state name (warning in default mode, **FAIL** under `--strict`).

---

### 2.3 `maps` (Validator Check 4 — Rule `R3`)

Guarantees every map comes from a real original asset parsed by a real ported binary loader (never hand-coded approximations).

| Key | Type | Required | Constraints |
| :--- | :--- | :--- | :--- |
| `exact_count` | `integer` | **Yes** | `>= 1`; MUST equal `entries.length` |
| `source_evidence` | `string` | **Yes** | Non-empty citation to Java map table / loader |
| `parser_java_ref` | `string` | **Yes** | Non-empty Java map parser method reference |
| `parser_cpp_ref` | `string` | **Yes** | Non-empty C++ `ByteReader` parser reference in `src/` |
| `entries` | `array` | **Yes** | Exactly `exact_count` objects; no duplicate `id` |

Each object in `maps.entries`:
- `id` (`integer`, required, unique): Map ID (`0 .. exact_count - 1` or original map ID)
- `name` (`string`, required, non-empty): Map / level name
- `raw_asset` (`string`, required, non-empty): Relative path inside `decompiled_java/raw_assets/` (for `j2me_jar`) or `demake_assets/` (for `apk_2d`/`ipa_2d`) — **no leading `/`** (e.g., `"maps/map0.dat"`)
- `width` (`integer`, required): Map width in tiles (`> 0`)
- `height` (`integer`, required): Map height in tiles (`> 0`)
- `spawn_count` (`integer`, required): Total entity/NPC/enemy/player spawn records in this map (`>= 0`)
- `warp_count` (`integer`, required): Total portal/warp exits in this map (`>= 0`)
- Optional metadata: `tile_size` (`integer`), `layer_count` (`integer`), `bgm_track_id` (`integer`)

**Exact Disk Existence & Provenance Checks (`verify_port_fidelity.py` Check 4):**
- Rejects placeholder/fake `raw_asset` values (`"none"`, `"null"`, `"n/a"`, `"hardcoded"`, `"inline"`, `"manual"`, `"todo"`, `"tbd"`, `"stub"`, `"placeholder"`, `"dummy"`, `"fake"`).
- When `parser_cpp_ref` references a file path (e.g., `src/game/MapLoader.cpp:loadMap`), verifies that the referenced C++ source file actually exists inside `<project_dir>/`.
- When `<project_dir>/decompiled_java/raw_assets/` exists (or `<project_dir>/demake_assets/` for mobile demakes), verifies that **every `raw_asset` path exists on disk** as a real file (blocking fabricated map paths and hand-coded fake grids).

---

### 2.4 `java_class_inventory` (Validator Check 5 — Rule `R1`)

Enforces 100% accounting of every decompiled `.java` class.

Each object in `java_class_inventory`:
- `class_name` (`string`, required, non-empty, unique): Canonical dot-separated FQCN relative to `src_vineflower/` or `src_cfr/` without `.java` (e.g., `"com.studio.MapLoader"`, or `"a"` for default-package obfuscated classes)
- `status` (`string`, required): MUST be one of:
  - `"ported"` — Ported 1:1 to C++
  - `"merged_into"` — Folded intact into a target C++ module
  - `"platform_replaced"` — Replaced by GBA platform/engine kit (`GbaPlatform`, `GbaDisplay`, `GbaGraphics`, `GbaInput`, `GbaAudio`, `GbaSave`, `GbaBitmapFont`)
  - `"stripped_sms_drm"` — SMS billing / IAP / trial lock / DRM class stripped for offline free-grant
- `target` (`string`, required, non-empty): Target C++ file(s)/symbol(s), or `"N/A (offline free-grant)"` for `stripped_sms_drm`
- `notes` (`string`, required, non-empty): Concise audit explanation (include obfuscated role mapping when applicable)

**Exact Decompiled Scan Check (`verify_port_fidelity.py` Check 5):**
- Unless `--skip-decompiled-check` is passed, whenever `decompiled_java/src_vineflower/` or `decompiled_java/src_cfr/` exists, scans every `.java` file and **FAILS** if ANY class is missing from `java_class_inventory`.

---

### 2.5 `binary_assets_inventory` (Validator Checks 6 & 10 — Rules `R1`, `R3`)

Enforces complete accounting of original maps, sprites, BGs, audio, string tables, and packed binary data.

Each object in `binary_assets_inventory`:
- `raw_path` (`string`, required, non-empty, unique): Relative path inside `decompiled_java/raw_assets/` or `demake_assets/` (no leading `/`)
- `kind` (`string`, required): MUST be one of:
  `"map"` | `"sprite"` | `"bg"` | `"audio"` | `"strings"` | `"data"` | `"table"` | `"manifest"` | `"other"`
- `status` (`string`, required): MUST be one of:
  - `"parsed_at_runtime"` — Embedded in ROM (`data/*.bin`) and parsed via `ByteReader`
  - `"converted_offline"` — Converted via `prepare_gba_assets.py` / `gen_vn_font_gba.py` into `graphics/` or `audio/`
  - `"stripped_unused"` — Proven dead/unreferenced or SMS/ad-only asset (explain in `consumer`)
- `consumer` (`string`, required, non-empty): Exact C++ loader symbol, generated `graphics/`/`audio/` output, or removal proof
- `runtime_symbol` (`string`, optional): For `"parsed_at_runtime"` entries, C++ accessor function name (checked by Check 10 for at least one non-declaration call site in `src/`)

**Unaccounted Raw Asset Check (`verify_port_fidelity.py` Check 6):**
- Whenever `decompiled_java/raw_assets/` or `demake_assets/` exists, scans **all resource files** except `META-INF/` and `*.class`.
- Warns in default mode and **FAILS** under `--strict` if any resource file is missing from `binary_assets_inventory`.

**Runtime Asset Consumption Check (`verify_port_fidelity.py` Check 10):**
- Flags `"converted_offline"` entries that still exist as `data/<stem>_<ext>.bin` (or `data/<stem>.bin` when extension is empty/`.bin`) or `#include "<name>_bin.h"` in `src/`.
- Flags `"parsed_at_runtime"` entries whose `runtime_symbol` has zero call sites in non-`HOST_QA_TEST` `src/`.

---

### 2.6 `formulas_and_mechanics` (Rule `R5`)

Records core gameplay formulas verified against decompiled Java integer arithmetic. Must be non-empty under `--strict` (warns in default mode if `[]`).

Each object in `formulas_and_mechanics`:
- `name` (`string`, required, non-empty): Unique formula identifier (e.g., `"physical_damage"`, `"exp_next_level"`, `"gravity_step"`)
- `java_ref` (`string`, required, non-empty): Exact Java class and line range
- `cpp_ref` (`string`, required, non-empty): Exact C++ file and function name
- `verified_vectors` (`boolean`, required): Set `false` during Phase 1.5 audit; MUST be `true` in Phase 5 after `testFormulaGoldenVectors()` passes (required `true` under `--strict`)
- `notes` (`string`, optional): Truncation/shift/fixed-point notes

---

### 2.7 `save_schema` (Rule `R7`)

Documents the exact mapping from original `RecordStore` / mobile save data into `GbaSave` 32 KB SRAM.

| Key | Type | Required | Constraints |
| :--- | :--- | :--- | :--- |
| `record_stores` | `array<string>` | **Yes** | Original J2ME `RecordStore` names (may be `[]` only if original game had zero persistent save) |
| `sram_slots` | `integer` | **Yes** | `1..4` (matching `GbaSave::kSlotCount = 4`, 8 KB/slot, ≤ 8176 B payload); `0` only if `record_stores` is `[]` |
| `magic` | `string` | **Yes** | `"JGB1"` (matching `GbaSaveHeader::magic`) |
| `fields` | `array` | **Yes** | Ordered list of serialized fields (canonical object: `{"name": str, "type": str, "default": any, "java_ref": str}`; plain non-empty strings also accepted) |

---

### 2.8 `hardware_deviations` (Rule `R9`)

Logs every GBA hardware adaptation or unavoidable constraint transparently (empty array `[]` allowed when no extra deviations exist).

Each object in `hardware_deviations`:
- `area` (`string`, required, non-empty): Subsystem (e.g., `"display_viewport"`, `"input_mapping"`, `"audio_format"`, `"os_exit"`)
- `original` (`string`, required, non-empty): Original J2ME/mobile behavior
- `gba_adaptation` (`string`, required, non-empty): Exact GBA implementation
- `justification` (`string`, required, non-empty): Hardware constraint and proof that gameplay content is preserved (or user approval note if any cut was unavoidable)
- `user_approved` (`boolean`, optional): Required `true` if the entry involves any content-visible compromise
- `merged_ui_states` (`array<string>`, optional): State names approved to share a renderer function in Check 9 (only honored when `user_approved: true`)

### 2.9 UI Renderer Separation & Screenshot Coverage (Checks 9 & 11)
- **Check 9 (`check_9_ui_screen_separation`):** Ensures every UI state has a `case <cpp_enum>:` dispatch calling a `draw*()` / `render*()` function and distinct UI states do not share the same renderer unless they share `ui_group` or appear in a `user_approved` `merged_ui_states` entry.
- **Check 11 (`check_11_screenshot_coverage`):** Requires a non-empty PNG (`> 100 B`) in `qa/screenshots/` matching each UI state (`screenshot` override filename, normalized state name, or stripped `Menu`/`Overlay` prefix when `>= 4` chars).

---

## 3. Complete Valid Example (`PORT_AUDIT_MANIFEST.json`)

The example below illustrates a 2-character Vietnamese J2ME action-RPG port adhering strictly to `schema_version: "1.0"`:

```json
{
  "schema_version": "1.0",
  "game_title": "Dai Hiep Truyen",
  "source_type": "j2me_jar",
  "source_file": "daihiep.jar",
  "original_resolution": {
    "width": 240,
    "height": 320
  },
  "tick_ms": 50,
  "playable_characters": {
    "exact_count": 2,
    "source_evidence": "d.java:L38-L84 (static final int MAX_HERO = 2; HERO_BASE_STATS[2][6])",
    "cpp_count_symbol": "kPlayableCharacterCount",
    "entries": [
      {
        "id": 0,
        "name": "Kiếm Khách",
        "java_ref": "d.java:L44-L60",
        "cpp_ref": "src/game/Characters.hpp:kCharacters[0]",
        "starting_stats": { "hp": 120, "mp": 40, "atk": 18, "def": 10, "spd": 6 }
      },
      {
        "id": 1,
        "name": "Nữ Hiệp",
        "java_ref": "d.java:L61-L78",
        "cpp_ref": "src/game/Characters.hpp:kCharacters[1]",
        "starting_stats": { "hp": 95, "mp": 70, "atk": 15, "def": 8, "spd": 8 }
      }
    ]
  },
  "game_states": {
    "exact_count": 7,
    "source_evidence": "GameCanvasMain.java:L110-L410 (switch (this.curState))",
    "entries": [
      {
        "id": 0,
        "name": "SPLASH",
        "java_ref": "GameCanvasMain.java:L115 (case 0:)",
        "cpp_enum": "GameState::Splash",
        "transitions": ["TITLE"]
      },
      {
        "id": 1,
        "name": "TITLE",
        "java_ref": "GameCanvasMain.java:L132 (case 1:)",
        "cpp_enum": "GameState::Title",
        "transitions": ["CHAR_SELECT", "PLAYING"]
      },
      {
        "id": 2,
        "name": "CHAR_SELECT",
        "java_ref": "GameCanvasMain.java:L175 (case 2:)",
        "cpp_enum": "GameState::CharSelect",
        "transitions": ["TITLE", "PLAYING"]
      },
      {
        "id": 3,
        "name": "PLAYING",
        "java_ref": "GameCanvasMain.java:L218 (case 3:)",
        "cpp_enum": "GameState::Playing",
        "transitions": ["PAUSE", "GAME_OVER", "VICTORY"]
      },
      {
        "id": 4,
        "name": "PAUSE",
        "java_ref": "GameCanvasMain.java:L320 (case 4:)",
        "cpp_enum": "GameState::Pause",
        "transitions": ["PLAYING", "TITLE"]
      },
      {
        "id": 5,
        "name": "GAME_OVER",
        "java_ref": "GameCanvasMain.java:L355 (case 5:)",
        "cpp_enum": "GameState::GameOver",
        "transitions": ["TITLE", "PLAYING"]
      },
      {
        "id": 6,
        "name": "VICTORY",
        "java_ref": "GameCanvasMain.java:L382 (case 6:)",
        "cpp_enum": "GameState::Victory",
        "transitions": ["TITLE"]
      }
    ]
  },
  "maps": {
    "exact_count": 2,
    "source_evidence": "MapLoader.java:L20-L148 (loads /maps/m0.dat and /maps/m1.dat)",
    "parser_java_ref": "MapLoader.java:loadMap(int)",
    "parser_cpp_ref": "src/game/MapLoader.cpp:loadMap",
    "entries": [
      {
        "id": 0,
        "name": "Làng Khởi Đầu",
        "raw_asset": "maps/m0.dat",
        "width": 32,
        "height": 24,
        "tile_size": 16,
        "spawn_count": 6,
        "warp_count": 1
      },
      {
        "id": 1,
        "name": "Rừng Trúc",
        "raw_asset": "maps/m1.dat",
        "width": 48,
        "height": 32,
        "tile_size": 16,
        "spawn_count": 14,
        "warp_count": 2
      }
    ]
  },
  "java_class_inventory": [
    {
      "class_name": "MainMidlet",
      "status": "platform_replaced",
      "target": "src/main.cpp + src/gba_platform/GbaPlatform.cpp",
      "notes": "J2ME MIDlet lifecycle replaced by GBA VBlank loop"
    },
    {
      "class_name": "GameCanvasMain",
      "status": "ported",
      "target": "src/game/GameApp.hpp + src/game/GameApp.cpp",
      "notes": "Main 7-state machine, input dispatch, fixed-step accumulator"
    },
    {
      "class_name": "d",
      "status": "ported",
      "target": "src/game/Characters.hpp + src/game/Characters.cpp",
      "notes": "Obfuscated hero definitions (2 playable characters) and combat stats"
    },
    {
      "class_name": "MapLoader",
      "status": "ported",
      "target": "src/game/MapLoader.hpp + src/game/MapLoader.cpp",
      "notes": "Big-endian binary map parser using ByteReader"
    },
    {
      "class_name": "SaveMgr",
      "status": "ported",
      "target": "src/game/SaveSchema.hpp + src/gba_platform/GbaSave.cpp",
      "notes": "RecordStore binary serialization mirrored 1:1 into GbaSave SRAM slots"
    },
    {
      "class_name": "SmsGate",
      "status": "stripped_sms_drm",
      "target": "N/A (offline free-grant)",
      "notes": "Removed SMS activation and vnd paywall per R7/R9"
    }
  ],
  "binary_assets_inventory": [
    {
      "raw_path": "maps/m0.dat",
      "kind": "map",
      "status": "parsed_at_runtime",
      "consumer": "data/m0_dat.bin -> src/game/MapLoader.cpp:loadMap"
    },
    {
      "raw_path": "maps/m1.dat",
      "kind": "map",
      "status": "parsed_at_runtime",
      "consumer": "data/m1_dat.bin -> src/game/MapLoader.cpp:loadMap"
    },
    {
      "raw_path": "data/strings_vi.str",
      "kind": "strings",
      "status": "parsed_at_runtime",
      "consumer": "data/strings_vi_str.bin -> src/game/StringTable.cpp"
    },
    {
      "raw_path": "img/heroes.png",
      "kind": "sprite",
      "status": "converted_offline",
      "consumer": "graphics/heroes.bmp + bn::sprite_items::heroes"
    },
    {
      "raw_path": "snd/title.mid",
      "kind": "audio",
      "status": "converted_offline",
      "consumer": "audio/title.mod -> bn::music_items::title"
    },
    {
      "raw_path": "META-INF/MANIFEST.MF",
      "kind": "manifest",
      "status": "stripped_unused",
      "consumer": "Metadata audited in Phase 1 (MIDlet-1, resolution)"
    }
  ],
  "formulas_and_mechanics": [
    {
      "name": "physical_damage",
      "java_ref": "d.java:L142-L155",
      "cpp_ref": "src/game/Combat.cpp:calcPhysicalDamage",
      "verified_vectors": true,
      "notes": "Exact Java integer truncation: max(1, (atk * 3) / 2 - def)"
    },
    {
      "name": "exp_to_next_level",
      "java_ref": "d.java:L180-L186",
      "cpp_ref": "src/game/Combat.cpp:expForLevel",
      "verified_vectors": true,
      "notes": "level * level * 25 + 50"
    }
  ],
  "save_schema": {
    "record_stores": ["dh_save"],
    "sram_slots": 4,
    "magic": "JGB1",
    "fields": [
      { "name": "heroId", "type": "uint8", "default": 0, "java_ref": "SaveMgr.java:L22" },
      { "name": "mapId", "type": "uint16", "default": 0, "java_ref": "SaveMgr.java:L23" },
      { "name": "playerX", "type": "int16", "default": 64, "java_ref": "SaveMgr.java:L24" },
      { "name": "playerY", "type": "int16", "default": 96, "java_ref": "SaveMgr.java:L25" },
      { "name": "hp", "type": "int16", "default": 120, "java_ref": "SaveMgr.java:L26" },
      { "name": "gold", "type": "int32", "default": 0, "java_ref": "SaveMgr.java:L27" },
      { "name": "questFlags", "type": "uint32", "default": 0, "java_ref": "SaveMgr.java:L28" }
    ]
  },
  "hardware_deviations": [
    {
      "area": "display_viewport",
      "original": "240x320 J2ME portrait canvas",
      "gba_adaptation": "240x160 GBA Mode 0 PanCamera viewport via GbaDisplay::initPreset(Res240x320, ViewportMode::PanCamera)",
      "justification": "GBA LCD is fixed 240x160; full map and HUD preserved with camera panning"
    },
    {
      "area": "input_mapping",
      "original": "19-key J2ME phone keypad (0-9, *, #, LSK, RSK, arrows, FIRE)",
      "gba_adaptation": "10 GBA buttons + L/R GbaQuickWheel (Radial8 + Keypad3x4)",
      "justification": "All original numeric hotkeys and softkeys remain 100% accessible on GBA"
    }
  ]
}
```

---

## 4. Companion `FIDELITY_REPORT.md` Template (Validator Check 8 — Rule `R10`)

Every ported project MUST include `<project_dir>/FIDELITY_REPORT.md`. Under `--strict`, `verify_port_fidelity.py` Check 8 verifies the file exists and contains **ZERO unchecked `- [ ]` checkboxes**.

Check off a box (`- [x]`) **ONLY AFTER** running and observing the real verification result:

```markdown
# 1:1 Port Fidelity Report — <Game Title>

- **Manifest:** `PORT_AUDIT_MANIFEST.json` (`schema_version: 1.0`)
- **Source:** `<game.jar / game.apk / game.ipa>` (`<origW>x<origH>`, `<tick_ms>` ms tick)
- **Target ROM:** `<TARGET>.gba` (Butano + devkitARM)

## Mandatory Rule Compliance (`R0`–`R10`)
- [x] `R0`: Zero `TODO`/`FIXME`/`STUB`/`PLACEHOLDER`, zero heap, zero RTTI/exceptions, zero soft-float in `src/`.
- [x] `R1`: 100% decompiled `.java` classes (`<N>/<N>`) and binary assets (`<M>/<M>`) accounted for in `PORT_AUDIT_MANIFEST.json`.
- [x] `R2`: Exact playable character count (`<C>/<C>`, `kPlayableCharacterCount == <C>`), stats, sprites, skills, and select cursor bounds verified.
- [x] `R3`: All `<K>/<K>` maps parsed byte-for-byte from original binary assets via `ByteReader` (zero hand-coded maps); collision, warps, and spawns verified.
- [x] `R4`: All `<S>/<S>` game states and transitions verified; input/Quick-Wheel/OAM/BG teardown clean.
- [x] `R5`: Combat, physics, economy, and RNG formulas verified with golden vectors against Java logic.
- [x] `R6`: Enemy/boss AI, animation frames/anchors/transforms, and cutscene opcodes ported 100%.
- [x] `R7`: Verbatim strings (Vietnamese NFC `GbaBitmapFont`), SMS/IAP/DRM stripped cleanly, `RecordStore` -> `GbaSave` (`JGB1`) SRAM verified.
- [x] `R8`: BGM/SFX tracks and loop modes mapped via `GbaAudio`.
- [x] `R9`: All GBA hardware adaptations logged under `Hardware Deviations` (zero unauthorized content alterations).
- [x] `R10`: `verify_port_fidelity.py --strict`, `qa/test_parity.cpp`, `build_and_verify_gba.sh --with-host-tests --fidelity-gate`, and visual mGBA playthrough all passed.

## Automated Gate Evidence
- `verify_port_fidelity.py --strict`: PASS (exit 0)
- Host QA (`qa/test_gba_smoke.cpp`, `qa/test_parity.cpp` + ASan/UBSan): PASS (0 warnings, all assertions passed)
- GBA ROM Build & Budgets: IWRAM `<X>` / 32768 B, EWRAM `<Y>` / 262144 B, ROM `<Z>` / 33554432 B, 0 soft-float symbols, `SRAM_V*` verified
- mGBA + GDB Smoke: PASS (`120` frames `bn::core::update()`, 0 crashes/asserts)

## Visual mGBA Playthrough Sign-Off
- [x] Boot & Splash screen clean
- [x] Title screen & menu navigation clean
- [x] Character Select displays exact original character count (`<C>`) with correct names/stats/portraits
- [x] Starting map & warped maps match original tiles, layers, collision, spawns, and HUD
- [x] Combat, AI, Vietnamese dialog wrapping, L/R Quick-Wheel, and Pause/Resume clean
- [x] Save -> Hard Reset -> Reload from SRAM preserves exact game state

## Hardware Deviations
- List every entry from `PORT_AUDIT_MANIFEST.json` (`hardware_deviations`), or state "None beyond standard GBA kit adaptations (display viewport, L/R Quick-Wheel, bitmap font, Maxmod audio, offline free-grant)."
```

---

## 5. Validator CLI & Build Pipeline Integration

```bash
# 1. Run standalone strict fidelity gate (exit 0 = pass, 1 = violation, 2 = CLI error)
python3 ./scripts/verify_port_fidelity.py --strict --project-dir <project_dir>

# Optional flags:
#   --manifest <path>          Explicit manifest path (default: <project_dir>/PORT_AUDIT_MANIFEST.json)
#   --skip-decompiled-check    Skip scanning decompiled_java/src_* (e.g., for non-Java 2D mobile demakes)
#   --json                     Emit machine-readable JSON report

# 2. Run integrated host QA + strict fidelity gate + GBA ROM build + budgets + mGBA smoke
./scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir> \
    qa/test_gba_smoke.cpp qa/test_parity.cpp
```
