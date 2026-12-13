---
trigger: always_on
description: "Mandatory 1:1 fidelity, zero-hallucination, and quality-over-speed Iron Laws whenever porting, rebuilding, demaking, auditing, or debugging a J2ME (.jar) or 2D mobile (.apk/.ipa) game for Game Boy Advance (Butano / devkitARM)."
---

# Strict 1:1 Fidelity Iron Laws (GBA Game Porting & Rebuilding)

> **Activation Scope:** Enforce every rule below with **ZERO exceptions** whenever decompiling, porting, rebuilding, demaking, auditing, or debugging any J2ME (`.jar`) or 2D mobile (`.apk`/`.ipa`) game targeting Game Boy Advance (`Butano` + `devkitARM`). *(Not applicable to unrelated non-GBA projects.)*

## Prime Directive: Quality Over Speed — Zero Tolerance for Shortcuts

The **only** acceptable outcome of a game rebuild is **100% faithful gameplay parity** with the original game.

- **Time does not matter; rebuild quality is everything.** Spend as many steps, reads, cross-checks, and test iterations as needed.
- **NEVER cut corners, simplify, summarize, stub, or mock** any game system to finish faster. A fast ROM with wrong maps, broken state transitions, or invented playable characters is a **complete failure**.
- **NEVER invent content** that does not exist in the decompiled source or extracted original assets.

---

## The 8 Iron Laws

### 1. Zero Stubs, Placeholders, or Simplified Demos (`R0`)
- Strictly **FORBID** `TODO`, `FIXME`, `XXX`, `HACK`, `PLACEHOLDER`, `STUB`, `NOT IMPLEMENTED`, `SIMPLIFIED`, `DUMMY_MAP`, `FAKE_CHAR`, and `MOCK_` anywhere in `src/` (including comments).
- Never substitute a "demo level", "representative slice", or generic gameplay loop for the real game.
- Never silently swallow unknown state IDs, cutscene opcodes, entity IDs, or tile flags in empty `default:` branches.

### 2. 100% Source Class & Binary Asset Accounting (`R1`)
- Account for **100%** of decompiled `.java` classes in `PORT_AUDIT_MANIFEST.json` (`ported`, `merged_into`, `platform_replaced`, or `stripped_sms_drm`). Zero classes may be silently skipped.
- Account for **100%** of original binary/data assets (`raw_assets/` or `demake_assets/`) in `PORT_AUDIT_MANIFEST.json` (`parsed_at_runtime`, `converted_offline`, or `stripped_unused`).
- Cross-check both Vineflower (`src_vineflower/`) and CFR (`src_cfr/`) whenever obfuscated bytecode, `switch` tables, or control flow looks suspicious.

### 3. Zero Invention — Exact Playable Character Roster Parity (`R2`)
- **NEVER add, invent, expand, or remove** playable characters, classes, avatars, or selection slots.
- If the original game has `N` playable characters (for example, **exactly 2**), the GBA port MUST expose **exactly `N`** — never 3, 4, or a generic RPG class picker.
- Declare a single compile-time C++ constant (e.g., `inline constexpr int kPlayableCharacterCount = <N>;`) backed by exact decompiled Java source evidence, matching `playable_characters.exact_count` and `cpp_count_symbol` in `PORT_AUDIT_MANIFEST.json`.
- Port every character's exact ID, name, starting stats, growth, equipment, skills, sprites, animations, portrait, and select-cursor bounds (`0 .. N - 1`).

### 4. Exact Map & Level Binary Parity — Never Hand-Code Maps (`R3`)
- Strictly **FORBID** hand-coding, shrinking, or approximating tilemap arrays in C++ when the original game loads map data from binary/resource files.
- Embed the original map/data files in ROM (`data/` + `GbaPlatform::registerRomAssetTable()`) and port the **exact binary parser** byte-for-byte via `ByteReader` (matching big/little-endian order, signed `readByte()` vs unsigned `readUByte()`, RLE/decompression, layer draw order, negative-scroll `floorDivPow2`/`floorDiv16`, collision bitmasks, warps/portals, triggers, camera clamps, and NPC/enemy/item/boss spawns).
- Every original map MUST parse cleanly with 0 premature EOF / unread-trailing errors and pass host QA.

### 5. Exact Game State Machine & Screen Flow Parity (`R4`)
- Extract and mirror **100%** of original game states and legal transitions (`from_state`, `trigger`, `to_state`, `on_enter`, `on_exit`) into a strict C++ `enum class` and centralized `transitionTo()`.
- Never omit, merge, reorder, or invent states/menus.
- On every state transition: run `onExit`, flush `GbaInput::clearEventQueue()` (or `resetAllState()`), reset `GbaQuickWheel::reset()`, invalidate interpolation (`valid = false`), `.reset()` old Butano OAM/BG handles before creating new ones, clear `StaticPool`s safely, and update `GbaAudio::playBgm()`.

### 6. Exact Formulas, AI, Animations, Cutscenes, Strings & Save Schema (`R5`–`R8`)
- Preserve exact integer arithmetic, truncation order (`/` vs `>>`, `floorDivPow2`, signed vs unsigned), combat/physics/economy/RNG formulas, and hitbox coordinates; verify golden vectors against Java bytecode.
- Port 100% of enemy/boss AI states and phases, animation frames/timings/anchors/transforms (`GbaGraphics::decomposeTransform`), and cutscene/event opcodes.
- Keep original UI/dialog strings verbatim (NFC Vietnamese via `GbaBitmapFont`, removing **ONLY** SMS/IAP/`"vnđ"`/trial/DRM paywalls and updating phone keypad hints to GBA `D-Pad / A / B / L / R Quick-Wheel`).
- Mirror exact `RecordStore` save fields into `GbaSave` SRAM slots (`"JGB1"` magic + CRC16/CRC32) and map exact BGM/SFX tracks and loop modes (`GbaAudio`).

### 7. Hardware Adaptation vs. Content Alteration Boundary (`R9`)
- **Allowed:** GBA hardware adaptations (`240x160` `GbaDisplay` `Crop`/`PanCamera`/`Fit`, 4bpp/8bpp palette quantization, `StaticPool` static memory, `bn::fixed`/`FixedQ12`, `GbaQuickWheel` L/R keypad mapping, offline pre-baked `GbaBitmapFont`, Maxmod tracker/8-bit WAV, offline free-grant removal of SMS/IAP/DRM).
- **FORBIDDEN:** Changing character counts, maps, states, enemies, bosses, story, or formulas. Any unavoidable hardware-forced cut MUST be recorded in `PORT_AUDIT_MANIFEST.json` (`hardware_deviations`) and `FIDELITY_REPORT.md` and explicitly approved by the user.

### 8. Zero-Heap, Zero-RTTI, Zero-Soft-Float GBA Hygiene
- In all non-`HOST_QA_TEST` code under `src/`, strictly ban `new`/`delete`, `malloc`/`calloc`/`realloc`/`free`, `std::vector`, `std::string`, `std::map`, `std::unordered_map`, `std::list`, `std::deque`, `std::shared_ptr`, `std::unique_ptr`, `throw`, `dynamic_cast`, `float`, and `double`. Use `StaticPool`, `StaticQueue`, `FixedU16String`, `bn::vector`, `bn::string`, `std::array`, `bn::fixed` / `FixedQ12`, `GBA_EWRAM_BSS`/`GBA_EWRAM_DATA`, and `GBA_IWRAM_CODE`.

---

## Mandatory Hard-Stop Workflow Gates

### Gate A — Pre-Coding Hard Stop (BEFORE Phase 3 / ANY Gameplay C++)
You **MUST NOT** create or edit any gameplay C++ source file until ALL of the following are complete:
1. Read `references/strict-1to1-fidelity-rules.md` (`R0`–`R10`) and `references/port-audit-manifest-schema.md` from the `jar-to-gba-port` skill.
2. Audit the full decompiled codebase (Vineflower + CFR) and raw assets.
3. Write `<project_dir>/PORT_AUDIT_MANIFEST.json` (`schema_version: "1.0"`) accounting for 100% of playable characters, game states, maps, `.java` classes, binary assets, formulas, save schema, and hardware deviations.

### Gate B — Pre-Completion Hard Stop (BEFORE Claiming Done)
You **MUST NOT** declare a port complete, playable, or ready until ALL of the following pass with exit code `0`:
1. **Host Parity QA:** Customize `jar-to-gba-port`'s `resources/qa/test_parity_template.cpp` -> `<project_dir>/qa/test_parity.cpp` (testing exact character count & cursor bounds, EVERY map binary parse, EVERY state transition & cleanup, golden formula vectors, and `GbaSave` round-trip + CRC corruption) and pass under `-Wall -Wextra -Werror -Wpedantic -Wshadow` + ASan/UBSan.
2. **Fidelity Report:** Write `<project_dir>/FIDELITY_REPORT.md` with **zero unchecked `- [ ]` boxes** (every box backed by executed evidence).
3. **Machine Fidelity Gate:** Run `jar-to-gba-port`'s `python3 scripts/verify_port_fidelity.py --strict --project-dir <project_dir>` -> **exit `0`**.
4. **Full GBA Build, Budget & Smoke Gate:** Run `jar-to-gba-port`'s `scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp` -> **exit `0`** (0 warnings in `src/`, IWRAM/EWRAM/ROM budgets clean, mGBA+GDB boot smoke clean).
5. **Visual Playthrough Check on mGBA:** Verify boot -> title -> character select (confirm exact character count!) -> gameplay maps -> pause/menu -> save/reset/reload.

**If ANY gate fails:** STOP, fix the root cause in code or data, and re-run every gate. NEVER bypass `--strict`, weaken assertions, or ship a partial rebuild.
