# Strict 1:1 Game Porting Fidelity Rulebook (`R0`–`R10`)

> **Zero-Tolerance Doctrine:** Quality of the rebuilt Game Boy Advance (`.gba`) ROM takes absolute priority over speed, token budget, or brevity. Every map, state, playable character, formula, enemy AI, animation, cutscene opcode, dialog string, and save field in the original game MUST be reproduced **1:1** unless an explicit GBA hardware constraint requires an approved adaptation under `R9`.

This rulebook exists to permanently eliminate real-world AI porting failure modes:
1. **Wrong or approximated maps** (hand-coded C++ tile arrays instead of porting the original binary map loader).
2. **Wrong game states or broken screen transitions** (omitted, merged, reordered, or hallucinated screens; leaked input/OAM across transitions).
3. **Invented or altered playable characters** (e.g., offering 3–4 generic RPG classes in Character Select when the original game has **only 2 playable characters**).
4. **Silent shortcuts and stubs** (`TODO`/`FIXME` placeholders, skipped stages/bosses/cutscenes, silently ignored opcodes, drifted combat/physics math).

All rule IDs (`R0`–`R10`) map directly to checks enforced by [port-audit-manifest-schema.md](./port-audit-manifest-schema.md), `../scripts/verify_port_fidelity.py --strict`, `../resources/qa/test_parity_template.cpp`, and `../scripts/build_and_verify_gba.sh --fidelity-gate`.

---

## Quick Rule Index

| Rule ID | Domain | Primary Evidence / Artifact | Automated Enforcement |
| :--- | :--- | :--- | :--- |
| **`R0`** | Quality Over Speed & Anti-Shortcut Blacklist | Clean `src/` (0 stubs, 0 heap, 0 soft-float) | `verify_port_fidelity.py` Check 7 |
| **`R1`** | Complete Decompiled Class & Binary Asset Inventory | `PORT_AUDIT_MANIFEST.json` (`java_class_inventory`, `binary_assets_inventory`) | `verify_port_fidelity.py` Checks 1, 5, 6 |
| **`R2`** | Exact Playable Character Roster & Select Parity | `playable_characters` + `kPlayableCharacterCount` + `testPlayableCharacterParity()` | `verify_port_fidelity.py` Check 2 + Host QA |
| **`R3`** | Exact Map / Tilemap / Collision / Warp / Spawn Parity | `maps` + ROM `.bin` + `ByteReader` parser + `testAllMapsParity()` | `verify_port_fidelity.py` Check 4 + Host QA |
| **`R4`** | Exact Game State Machine & Screen Flow Parity | `game_states` + `enum class GameState` + `testStateMachineParity()` | `verify_port_fidelity.py` Check 3 + Host QA |
| **`R5`** | Exact Combat, Physics, Economy & RNG Formulas | `formulas_and_mechanics` + `testFormulaGoldenVectors()` | `verify_port_fidelity.py` Check 1 + Host QA |
| **`R6`** | Exact Entity AI, Boss Phases, Animation & Cutscene Scripts | Per-entity AI/animation/opcode coverage in `src/` | Code audit + Host QA + `R0.4` |
| **`R7`** | Exact UI Layout, Strings, Inventory/Quests & Save Schema | `save_schema` + `GbaBitmapFont` + `GbaSave` + `testSaveRoundTripParity()` | `verify_port_fidelity.py` Check 1 + Host QA |
| **`R8`** | Audio & Trigger Parity | `GbaAudio` / `GbaAudioBank` + `audio_mapping` | Build audio check + mGBA playthrough |
| **`R9`** | Hardware Adaptation vs. Content Alteration Boundary | `hardware_deviations` in manifest & `FIDELITY_REPORT.md` | Manifest audit + User approval |
| **`R10`** | Mandatory Parity Proof & Visual Playthrough Verification | `FIDELITY_REPORT.md` + `build_and_verify_gba.sh --with-host-tests --fidelity-gate` | `verify_port_fidelity.py` Check 8 + mGBA |

---

## `R0` — Quality Over Speed & Anti-Shortcut Blacklist

### `R0.1` Quality-First Mandate
- Never simplify, compress, or skip gameplay content to "finish in one pass" or "save time".
- Never deliver a "minimal playable demo", "vertical slice", or "first-level prototype" unless the user explicitly asks for one.
- Every single stage, dungeon, NPC, enemy type, boss phase, shop, quest, cutscene, and ending in the original binary MUST be ported.

### `R0.2` Banned Shortcut Markers (`verify_port_fidelity.py` Check 7)
The following markers are **STRICTLY FORBIDDEN** anywhere in `src/**/*.{h,hpp,c,cpp,inc}` (including inside comments and string literals):
- `TODO`, `FIXME`, `XXX`, `HACK`
- `PLACEHOLDER`, `STUB`, `NOT IMPLEMENTED`, `SIMPLIFIED`
- `DUMMY_MAP`, `FAKE_CHAR`, `MOCK_`

Under `--strict`, even a single occurrence fails the fidelity gate with exit code `1`.

### `R0.3` Banned Content Shortcuts
The following practices are strictly prohibited:
- **Fake / demo maps**: Hard-coding a test room or simplified grid instead of loading all real original map assets.
- **Invented screens or menus**: Adding custom splash screens, extra difficulty modes, extra character classes, or debug menus exposed in normal play that did not exist in the original game.
- **Unparsed raw assets**: Leaving `.map`, `.dat`, `.bin`, `.lvl`, `.tmx`, `.pak`, `.ui`, `.str`, or `.tbl` files untouched in `decompiled_java/raw_assets/` while re-inventing their contents by hand in C++.
- **Skipped late-game content**: Porting Map 1 cleanly while leaving Maps 2..N empty, unreachable, or missing enemies/bosses/cutscenes.

### `R0.4` Zero Silent Failure / No Silent `default:` Swallowing
- Every `switch` over game state, cutscene opcode, AI state, tile attribute, item effect, or skill ID MUST handle **100%** of original `case` values.
- Never write `default: break;` to silently drop an unimplemented opcode or state. Unknown values must be trapped in `HOST_QA_TEST` (failing the test suite immediately) and handled deterministically on GBA only as defensive bounds safety after 100% of legal cases are implemented.

### `R0.5` Strict GBA Runtime Purity (`verify_port_fidelity.py` Check 7)
Outside `#if defined(HOST_QA_TEST)` test blocks, all code under `src/` MUST strictly forbid:
- **Dynamic heap containers/allocators:** `std::vector`, `std::string`, `std::map`, `std::unordered_map`, `std::list`, `std::deque`, `std::shared_ptr`, `std::unique_ptr`, `malloc(`, `calloc(`, `realloc(`, `free(`, `new` (except placement `new`), `delete`. Replace with `gba_engine::StaticPool<T, Capacity>`, `gba_engine::StaticQueue<T, Capacity>`, `gba_engine::FixedU16String<N>`, `bn::vector<T, N>`, `bn::string<N>`, and `std::array`.
- **Exceptions and RTTI:** `throw`, `try`, `catch`, `dynamic_cast`, `typeid`. Use return codes / `bool` and explicit `enum` type tags.
- **Software floating-point:** `float`, `double` (and `<cmath>` float functions). ARM7TDMI has no FPU; use integer arithmetic, `bn::fixed`, or `gba_engine::FixedQ12` (`GbaTypes.hpp`).

---

## `R1` — Complete Decompiled Class & Binary Asset Inventory (100% Accounting)

### `R1.1` Mandatory Dual-Decompiler Cross-Check
1. Run `./scripts/decompile_jar.sh <game.jar> <project_dir>` to unpack `decompiled_java/raw_assets/` and decompile with **both** Vineflower (`decompiled_java/src_vineflower/`) and CFR (`decompiled_java/src_cfr/`).
2. Read `META-INF/MANIFEST.MF` to record `MIDlet-1`, `MicroEdition-Profile`, and custom properties.
3. Whenever Vineflower emits synthetic labels, broken loops, missing `switch` cases, corrupted `try/catch` blocks, or suspicious obfuscated expressions, **cross-check the exact same class in `src_cfr/`** (and run `javap -c -p` on the `.class` file if the two decompilers disagree). Never guess what mangled bytecode does.

### `R1.2` 100% Java Class Accounting (`java_class_inventory`)
Every single `.java` file discovered in `decompiled_java/src_vineflower/` (and any extra class recovered only in `src_cfr/`) MUST be recorded in `PORT_AUDIT_MANIFEST.json` under `java_class_inventory` with one of four canonical statuses:
- `"ported"` — Translated 1:1 into C++ under `src/` (cite exact `.hpp`/`.cpp` target).
- `"merged_into"` — 100% of fields and methods folded cleanly into a named C++ module (explain merge and cite exact target).
- `"platform_replaced"` — J2ME/MIDP/Nokia/mobile OS platform wrapper replaced by the kit layer (`GbaPlatform`, `GbaDisplay`, `GbaGraphics`, `GbaInput`, `GbaAudio`, `GbaSave`, `GbaBitmapFont`). **NEVER** use `"platform_replaced"` to hide or skip gameplay logic.
- `"stripped_sms_drm"` — Carrier SMS billing, IAP store, trial lock (`Midlet.a`), `"vnđ"` paywall, or online DRM/telemetry class cleanly removed for offline free-grant.

Zero classes may be omitted or silently skipped (`verify_port_fidelity.py` Check 5).

### `R1.3` 100% Binary & Non-Class Resource Accounting (`binary_assets_inventory`)
Every resource inside `decompiled_java/raw_assets/` (or `demake_assets/` for 2D mobile demakes) MUST be cataloged with `raw_path`, `kind` (`map`, `sprite`, `bg`, `audio`, `strings`, `data`, `table`, `manifest`, `other`), `status` (`parsed_at_runtime`, `converted_offline`, `stripped_unused`), and `consumer`.
- Every binary data file (`.map`, `.dat`, `.bin`, `.lvl`, `.tmx`, `.pak`, `.ui`, `.str`, `.tbl`) MUST be accounted for (`verify_port_fidelity.py` Check 6).
- Check magic bytes on misleading extensions (e.g., PNGs disguised as `.mid` or stripped-header PNG blobs handled by `prepare_gba_assets.py`).
- `"stripped_unused"` is permitted ONLY for genuinely dead/unused files proven unreferenced in decompiled source, or carrier/SMS/ad assets (cite proof in `consumer`).

### `R1.4` Obfuscation De-Aliasing Traceability
For ProGuard/obfuscated J2ME JARs (`a.java`, `b.java`, `c.a(int)`), record the mapping from obfuscated Java identifier to readable C++ module/symbol in `notes` and `java_ref` so every C++ subsystem remains 100% auditable against original line numbers.

### `R1.5` Hard Stop Before Phase 3 Coding
**Do NOT write a single line of gameplay C++ until `PORT_AUDIT_MANIFEST.json` is authored and complete** per [port-audit-manifest-schema.md](./port-audit-manifest-schema.md).

---

## `R2` — Exact Playable Character Roster & Character-Select Parity

### `R2.1` Zero Invention / Exact Character Count Lock
- Inspect the decompiled character definition tables, class/hero enums, `switch (heroType)` branches, and character-select UI code to determine the **exact number of playable characters**.
- Record `playable_characters.exact_count` and cite exact `source_evidence` (`File.java:Lstart-Lend`) in `PORT_AUDIT_MANIFEST.json`.
- **ZERO INVENTION:** If the original game has **2 playable characters**, the GBA rebuild MUST have **exactly 2 playable characters** — NEVER 3, NEVER 4, NEVER a fabricated generic RPG roster (e.g., Warrior/Mage/Archer/Thief), and NEVER a hidden extra slot.
- **ZERO OMISSION:** Never cut playable characters down to 1 "to finish faster". If the original game has only 1 fixed protagonist with no character-select screen, record `exact_count: 1` and do NOT invent a character-select screen.

### `R2.2` Compile-Time Count Constant Verified Against Manifest
- Define a single compile-time numeric symbol in `src/` (e.g., `inline constexpr int kPlayableCharacterCount = 2;`) and declare `playable_characters.cpp_count_symbol` with that exact symbol name.
- Size all character definition arrays, portrait tables, and UI slot loops strictly by `kPlayableCharacterCount` (`std::array<CharacterDef, kPlayableCharacterCount>`).
- `verify_port_fidelity.py` Check 2 parses the symbol definition in `src/` and **fails the build** if the C++ numeric value differs from `playable_characters.exact_count`.

### `R2.3` Complete Per-Character Attribute Parity
For EVERY character entry `0 .. exact_count - 1`, verify 1:1 parity against decompiled Java:
1. **Index & Order:** Exact 0-based (or mapped) character ID order matching save-file serialization.
2. **Text:** Exact character name, title/class label, and bio string verbatim from original string tables.
3. **Starting Stats & Growth:** Exact initial HP, MP, ATK, DEF, MATK, MDEF, SPD, CRIT, level, gold, and exact per-level stat growth arrays/formulas.
4. **Skills & Loadout:** Exact starting weapon/armor/items and exact skill/spell unlock table.
5. **Visuals:** Exact sprite sheet, animation frames (idle, walk, run, jump, attack, skill, hurt, death), portrait tile/index, and palette mapping.

### `R2.4` Character-Select Cursor & Flow Parity
- Cursor index MUST be strictly clamped or wrapped within `[0, kPlayableCharacterCount - 1]` matching the exact original left/right/up/down wrap rule.
- Initial cursor position, confirm key (`A`/`FIRE`), cancel key (`B`/`RSK` -> return to exact previous state), and optional name-entry step MUST match the original state machine.

### `R2.5` Mandatory Parity Test Coverage
`testPlayableCharacterParity()` in `qa/test_parity.cpp` (from `test_parity_template.cpp`) MUST verify:
- `kPlayableCharacterCount == kExpectedCharacterCount`
- Every character's ID, name, starting stats, and sprite/skill indices match Java constants
- Left/right cursor navigation never produces an out-of-range index or exposes phantom slots.

---

## `R3` — Exact Map / Level / Tilemap / Collision / Warp / Spawn Parity

### `R3.1` Strict Prohibition on Hand-Coded Maps
- If the original game loads maps from binary files, resource packs, or compressed streams, **NEVER hand-code, redraw, shrink, or approximate tile grids in C++**.
- Embed the **exact original map binary files** into GBA ROM via the Makefile `DATA` directory (`data/*.bin` -> `<name>_bin.h`) and register them in `GbaPlatform::registerRomAssetTable()`, so `GbaPlatform::findRomAsset()` serves the exact original bytes at zero RAM cost.
- If original map files require offline format unpacking (e.g., zlib decompression to save GBA CPU/IWRAM), perform the decompression deterministically via a repeatable script from the original binary and verify byte-for-byte identity against Java's inflated stream — never manually author tile data.

### `R3.2` Byte-for-Byte Binary Parser Fidelity (`ByteReader`)
Port the exact original map parser method line-by-line using `gba_engine::ByteReader` (`GbaTypes.hpp`):
- **Endianness:** J2ME `DataInputStream` is **big-endian** (`readShort`, `readUShort`, `readInt`, `readLong`, `readUTF`). If the original Java reads little-endian manually (`(b0 & 0xFF) | ((b1 & 0xFF) << 8)`), reproduce that exact byte order.
- **Signed vs. Unsigned Bytes (Critical Bug Source):**
  - Java `byte` / `readByte()` is **signed** (`-128..127`) -> `ByteReader::readByte()`.
  - Java `readUnsignedByte()` or `b & 0xFF` is **unsigned** (`0..255`) -> `ByteReader::readUByte()`.
  - Confusing signed/unsigned on tile indices `>= 128`, map width/height `>= 128`, or RLE run counts silently corrupts the map layout!
- **Decompression & Encoding:** Match exact RLE, bit-packing, delta encoding, or multi-chunk headers.
- **Exact Stream Accounting:** Every parsed map MUST verify `!reader.eof()` during required reads AND confirm exact expected byte consumption at completion (zero premature EOF returning silent `0`s; zero unexplained unread trailing bytes).

### `R3.3` Exact Tile Layers, Draw Priority & Negative Scroll Math
- Preserve exact layer stack and draw priority:
  - Background / parallax layer(s) (`bn::regular_bg_ptr`, priority 3)
  - Ground / terrain tilemap layer (priority 2)
  - Decorative / animated tile layer (water, torches, waterfalls — preserving exact tile swap tick intervals)
  - Entity Y-sorted / OAM sprite layer (priority 1–2)
  - Foreground / overhead canopy / roof layer drawn **above** the player (priority 0–1)
- Preserve exact original tile size (`8x8`, `16x16`, `24x24`, `32x32` mapped accurately to GBA `8x8` hardware tile blocks in `bn::regular_bg_map_ptr`).
- **Negative Scroll / Tile Division:** ALWAYS use `gba_engine::floorDivPow2(v, shift)` / `floorDiv16(v)` instead of C++ `/` whenever reproducing Java's `v >> shift` (because `-4 >> 4 == -1` in Java, whereas `-4 / 16 == 0` in C++ causes broken left/top edge scrolling and collision glitches).

### `R3.4` Collision Bitmasks & Tile Attributes
- Preserve 100% of tile collision types and bitmask flags (solid wall, semi-solid / one-way platform, water, ladder, spikes/damage, ice/slippery, encounter grass, pushable/breakable tile, event trigger tile).
- Preserve exact collision probe offsets relative to the entity's anchor/footbox (e.g., top-left vs bottom-center footbox).

### `R3.5` Warps, Portals, Triggers, Spawns & Camera Clamps
- **Warps / Portals:** Parse and preserve 100% of warp zones, source tile/pixel rect, `targetMapId`, destination `(destX, destY)`, destination facing direction, and unlock/quest conditions.
- **Spawns:** Parse and preserve 100% of player default spawn, NPC spawns (ID, position, dialog/script ID, patrol/facing), enemy spawns (species ID, count, patrol rect, respawn rule), boss spawns, and chest/item/pickup/switch placements.
- **Camera Clamps:** Clamp camera strictly to exact map pixel bounds `[0, max(0, mapPixelW - viewW)]` × `[0, max(0, mapPixelH - viewH)]` cleanly adapted for `GbaDisplay` (`240x160`) without exposing out-of-bounds wraparound garbage tiles.

### `R3.6` 100% Map Inventory & Host QA Enforcement
- `PORT_AUDIT_MANIFEST.json` (`maps.entries`) MUST list EVERY map in the original game with verified `raw_asset` path, `width`, `height`, `spawn_count`, and `warp_count` (`verify_port_fidelity.py` Check 4 confirms every `raw_asset` exists on disk).
- `testAllMapsParity()` MUST iterate `mapId = 0 .. kExpectedMapCount - 1`, parse each real ROM binary blob through the actual C++ map loader, and assert: exact dimensions, all tile IDs in valid tileset range, all warp `targetMapId < kExpectedMapCount` with in-bounds destinations, spawn counts match manifest, and zero stream overflow/truncation.

---

## `R4` — Exact Game State Machine & Screen Flow Parity

### `R4.1` Complete State Enumeration & Transition Table
- Audit the original main `Canvas`/`GameCanvas` update, input, and paint loops (cross-checking Vineflower and CFR) to extract **every single state constant** and **every legal state transition**.
- Record every state in `PORT_AUDIT_MANIFEST.json` (`game_states.entries`) with `id`, `name`, `java_ref`, `cpp_enum`, `transitions` (list of destination state names), and `terminal: true` (ONLY if the state has zero outgoing transitions).

### `R4.2` Zero Omission, Merging, Reordering, or Invention
- Every original state MUST exist in `enum class GameState` and its C++ `switch` dispatchers:
  - Splash / publisher logos, language selection (if original has it), Title / Main Menu, New Game / Load Slot, Character Select, Intro Cutscene, Overworld / Stage Gameplay, Indoor / Sub-Map, Battle / Combat, Pause Menu, Inventory / Equipment / Skills / Quests / Status, Shop / Blacksmith, NPC Dialog, Map Transition / Fade, Cutscene / Boss Intro, Game Over / Continue, Ending / Credits.
- Never collapse multiple distinct screens into one improvised state, never skip Character Select or Title, and never invent states absent from the original game.
- **GBA Platform Exit Mapping:** Since GBA has no OS app exit (`MIDlet.notifyDestroyed()`), an original `EXIT` / "Quit to Phone" confirmation cleanly returns to `TITLE` (documented in `hardware_deviations` if applicable).

### `R4.3` Centralized Transition Hygiene (`transitionTo`)
Route ALL state transitions through a single `transitionTo(GameState next)` function executing this exact teardown/init order:
1. **`onExit(currentState)`**: Stop active state timers/tweens, finalize dirty save flags if original saves on exit, and **`.reset()` all Butano RAII graphics handles (`bn::optional<bn::sprite_ptr>`, `bn::optional<bn::regular_bg_ptr>`, tile/palette handles)** owned by the leaving scene BEFORE allocating the next scene's VRAM/OAM.
2. **Input & Quick-Wheel Flush**: Call `GbaInput::clearEventQueue()` (or `GbaInput::resetAllState()` on full game reset) and `GbaInput::quickWheel().reset()` so held or buffered `A`/`B`/`LSK`/`RSK` presses NEVER bleed into the newly entered screen.
3. **Interpolation Snap**: Invalidate camera and entity interpolation state (`interpValid = false` for `lerpCoordRound`) so sprites and cameras never streak across the screen on room/screen switches.
4. **StaticPool Teardown Order**: Clear HUD/view references pointing into entity pools BEFORE calling `StaticPool::clear()`.
5. **`onEnter(nextState)`**: Load target screen/map assets, reset menu cursor & `scrollTop` to exact Java defaults, and trigger exact `GbaAudio::playBgm()` track changes.

### `R4.4` Modal Overlays vs. Full State Transitions
When the original game overlays a modal (e.g., Pause, Dialog Box, Quick Inventory, Shop) on top of live gameplay without tearing down the map, preserve that exact overlay behavior (freezing/continuing world ticks exactly as Java does, and restoring gameplay seamlessly on close).

### `R4.5` Automated State Verification
- `verify_port_fidelity.py` Check 3 verifies `len(entries) == exact_count`, no duplicate IDs/names/enums, non-empty transitions for non-terminal states, and that **every `cpp_enum` symbol appears in `src/`**.
- `testStateMachineParity()` MUST exercise every legal transition edge, assert input-queue/Quick-Wheel/camera-snap cleanup, and confirm illegal transitions are rejected.

---

## `R5` — Exact Combat, Physics, Economy & RNG Formulas

### `R5.1` Exact Integer Arithmetic & Java Overflow/Truncation Semantics
- Java `int` is 32-bit two's complement with:
  - `/` truncating toward zero (same as C++ `/` for non-overflowing signed ints),
  - `>>` performing arithmetic right shift (floor toward `-∞`),
  - `>>>` performing logical unsigned right shift (`static_cast<uint32_t>(v) >> k`),
  - Wrapping arithmetic on overflow (whereas signed integer overflow is **Undefined Behavior** in C++!).
- Preserve exact parenthesization and truncation order from decompiled bytecode — NEVER algebraically "simplify" `(atk * 3) / 2` into `atk * 1.5` or `atk * (3 / 2)`.
- Use `int64_t` intermediates for multiplications that could overflow 32-bit signed int, or explicit unsigned wrap helpers (like `FixedQ12::wrapAdd`/`wrapSub` in `GbaTypes.hpp`) where Java relies on 32-bit wrap-around.

### `R5.2` Exact Bitwise Shifts & Fixed-Point Conversion
- Negative right-shifts (`v >> k`): ALWAYS use `gba_engine::floorDivPow2(v, k)` or `floorDiv16(v)`.
- Negative left-shifts (`dir << k`): ALWAYS rewrite as `dir * (1 << k)` (or unsigned shift cast) so UBSan never triggers undefined behavior.
- Replace any original `float`/`double` math with `bn::fixed` / `gba_engine::FixedQ12` (Q20.12), matching Java's exact rounding semantics (`toInt()` truncates toward zero like `(int)f`, `floorInt()` matches `Math.floor`, `roundInt()` matches half-away-from-zero).

### `R5.3` Combat, Progression & Economy Parity
Verify every constant, lookup table, and clamp verbatim:
- Physical/magical damage formulas, defense mitigation, minimum damage floor (`max(1, dmg)` vs `max(0, dmg)`), critical hit rate & multiplier, hit/miss & dodge chances, elemental weakness/resistance multipliers, status effect tick damage & durations.
- EXP curves, level caps, stat growth formulas, MP/SP skill costs, cooldown frames, drop probability tables, gold rewards, and shop buy/sell price multipliers.

### `R5.4` Physics, Movement & Hitbox Parity
- Preserve exact movement speeds, acceleration, friction, gravity, terminal velocity, jump height, coyote/invulnerability frames (`i-frames`), and knockback vectors scaled faithfully to the GBA fixed-step tick accumulator (`tick_ms` -> 59.73 Hz VBlank).
- Preserve exact hitbox/hurtbox definitions (`gba_engine::Rect`), byte order from binary data tables (`(x, y, w, h)` vs `(left, top, right, bottom)`), anchor offsets, and horizontal mirror reflection when facing left vs right.

### `R5.5` RNG Parity
- Match exact range semantics: Java `Random.nextInt(n)` returns `[0, n - 1]`; beware legacy J2ME idioms like `Math.abs(rand.nextInt()) % n` (note `Math.abs(Integer.MIN_VALUE)` edge case!).
- Where deterministic procedural generation or replayability depends on exact LCG output, implement Java's exact 48-bit `java.util.Random` formula: `seed = (seed * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48) - 1);` returning `(int32_t)(seed >> (48 - bits))`.

### `R5.6` Golden Vector Proof
List every core formula in `PORT_AUDIT_MANIFEST.json` (`formulas_and_mechanics`) and validate edge cases (0, negative, min, max, typical combat/level values) in `testFormulaGoldenVectors()`. Only set `"verified_vectors": true` AFTER the host QA test passes.

---

## `R6` — Exact Entity AI, Boss Phases, Animation & Event/Cutscene Scripts

### `R6.1` Enemy & Boss AI Parity
- Port **every** distinct enemy archetype and boss class from decompiled Java with exact:
  - AI states (idle, patrol, alert, chase, windup/telegraph, melee/ranged attack, dodge/block, hurt/stun, phase transition, death)
  - Aggro detection radius, leash/de-aggro distance, attack range, and line-of-sight checks
  - Attack cooldown timers, projectile speed/spread/lifespan, and boss HP phase thresholds & invulnerability periods.
- Never collapse distinct enemy behaviors into a single generic "walk toward player" AI.

### `R6.2` Sprite Animation, Anchors & Transforms Parity
- Port exact frame index tables, per-frame durations, looping vs one-shot flags, and active-hitbox/spawn-projectile frame hooks.
- Convert frame timers accurately using the fixed-step accumulator matching `PORT_AUDIT_MANIFEST.json`'s `tick_ms`.
- Preserve exact J2ME anchor flags (`gba_engine::Anchor`: `HCENTER=1`, `VCENTER=2`, `LEFT=4`, `RIGHT=8`, `TOP=16`, `BOTTOM=32`, `BASELINE=64`) and all 8 `gba_engine::Transform` constants (`TRANS_NONE=0 .. TRANS_MIRROR_ROT90=7`) via `GbaGraphics::decomposeTransform()`.
- Respect GBA's 32-affine-matrix hardware ceiling (`GbaGraphics::spritesDroppedAffine() == 0`): pre-bake 90°/270° rotated frames offline whenever rotated sprites could saturate the affine pool.

### `R6.3` Event & Cutscene Script VM Parity
- Many J2ME RPGs/action games drive story scenes, triggers, and map changes via a bytecode/opcode interpreter (e.g., an event loop `switch (opcode)` returning a boolean map-change flag).
- Port **100% of original opcodes** with exact argument types/widths (`ByteReader`), wait/blocking semantics, actor movement, dialog invocation, fade/shake/BGM commands, item/flag rewards, conditional branches, and exact return values.
- Zero omitted opcodes, zero silent `default:` fallthroughs.

---

## `R7` — Exact UI Layout, Dialog Strings, Inventory/Quest Flags & Save Schema

### `R7.1` Verbatim Strings & Clean Paywall Removal
- Extract 100% of menu labels, item/skill/enemy names, quest logs, and NPC dialogs verbatim from original binary string tables / class constants (`ByteReader::readUTF()` Modified UTF-8 -> `FixedU16String<N>` or NFC UTF-8 ROM tables).
- **Vietnamese Font Fidelity:** Normalize Vietnamese strings to precomposed NFC offline and bake glyphs with `gen_vn_font_gba.py` (`graphics/vn_font.bmp` + `graphics/vn_font.json` + `src/gba_engine/GbaFontGlyphs.inc`); register both `GbaBitmapFont::registerGlyphTable(...)` and `GbaBitmapFont::setTileSize(kGbaFontTileWidth, kGbaFontTileHeight)`. Verify zero missing glyphs (`'?'` / tofu boxes) across all Vietnamese diacritics (`ăâêôơưđ` + 5 tone marks).
- **Authorized String Edits ONLY:**
  1. Remove SMS activation prompts, trial/demo locks (`Midlet.a`), `"vnđ"` billing text, and dead HTTP/WAP URLs (replacing gated items/chapters with offline free-grant).
  2. Update phone keypad tutorials (`phím 0-9, *, #`, softkeys) to accurate GBA controls (`D-Pad, A/B, giữ L/R mở Vòng Chọn Nhanh, Start/Select`).

### `R7.2` Menu Structure, Cursor Wrap & `240x160` Layout
- Preserve exact menu item count, order, dynamic visibility/enabled predicates, cursor wrap vs clamp rules, `scrollTop` windowing, and softkey mappings (`Select` = `LSK -6`, `B` = `RSK -7`, `A` = `FIRE -5`, `Start` = Pause/`RSK`).
- Wrap dialog and descriptions cleanly inside `240x160` (≤ `224 px` line width) using `GbaBitmapFont::wrapLines()`, keeping text OAM within budget (≤ 32–48 OAM, or rendering dense text menus into BG tilemaps so gameplay OAM never starves).

### `R7.3` Inventory, Equipment & Quest Flags
- Preserve exact bag capacity, stack caps, item IDs, equipment slots, stat modifier logic, quest state enums, and persistent world bitflags (opened chests, defeated bosses, unlocked switches/doors, completed NPC triggers).

### `R7.4` `RecordStore` -> `GbaSave` SRAM Binary Schema Parity
- Audit every `javax.microedition.rms.RecordStore` read/write site (or mobile `SharedPreferences`/JSON/SQLite save file) and mirror **every persisted field** (exact order, width, signedness, and default value) via `ByteWriterView` / `ByteReader` into `GbaSave` 32 KB SRAM:
  - 4 slots × 8 KB (`GbaSave::kSlotCount = 4`, `kMaxPayloadSize = 8176` bytes per slot, 1-based `recordId` `1..4` via `saveRecord()`/`loadRecord()`).
  - Mandatory 16-byte `GbaSaveHeader`: magic `"JGB1"`, format version, CRC16-CCITT, payload size, CRC32-IEEE.
  - Unformatted (`0xFF`) or corrupted SRAM (tested via `GbaSave::debugInjectCorruptByte()` in `testSaveRoundTripParity()`) MUST be cleanly rejected and fall back to exact new-game defaults without crashing.
- Preserve exact save timing (manual save slots, autosave checkpoints, dirty flags) and document the full layout in `PORT_AUDIT_MANIFEST.json` (`save_schema`).

---

## `R8` — Audio & Trigger Parity (`GbaAudio` / Maxmod)

### `R8.1` Complete BGM & SFX Mapping
- Map every original BGM track to a Maxmod tracker module (`.mod`, `.xm`, `.s3m`, `.it` -> `bn::music_items::*`) and every SFX clip to an uncompressed **8-bit unsigned mono PCM `.wav`** (`16000 Hz` default matching `BN_CFG_AUDIO_MIXING_RATE_16_KHZ`, or `22050 Hz` -> `bn::sound_items::*`) via `prepare_gba_assets.py`.
- Register all tracks in `GbaAudioBank` using exact stable IDs matching original track indices.

### `R8.2` Exact Trigger, Loop & Volume Semantics
- Preserve exact BGM transitions for title, character select, each map/region, battle, boss, victory, and game-over states.
- Preserve J2ME `Player.setLoopCount()` semantics in `GbaAudio::playBgm(trackId, loopCount)`: `-1` = loop forever, `1` = play once (jingles/fanfares).
- Preserve SFX triggers (menu cursor move, confirm, cancel, attack swing, hit, crit, skill cast, pickup, level-up, door/warp) and persist volume level (`0..5` via `GbaAudio::setVolumeLevel()`) in `GbaSave` if the original game saved audio settings.

### `R8.3` Zero Unlogged Silent Substitutions
- Never randomly swap track IDs or silently drop audio. If an original `.mid` or `.amr` asset cannot be cleanly converted automatically and requires manual tracker authoring, log it explicitly in `hardware_deviations` and `FIDELITY_REPORT.md`.

---

## `R9` — Hardware Adaptation vs. Content Alteration Boundary

### `R9.1` Clear Legal Boundary

| Category | **ALLOWED Hardware Adaptation** (Preserves 100% Gameplay) | **FORBIDDEN Content Alteration** (Never Allowed Without Approval) |
| :--- | :--- | :--- |
| **Display & Graphics** | `240x160` PPU Mode 0 via `GbaDisplay` (`Crop` / `PanCamera` / `Fit`); 4bpp/8bpp BGR555 palette quantization; sprite padding (`8x8..64x64`); BG padding (`256x256` multiples); HUD reflow for `240x160`; pre-baked rotated frames to stay ≤ 32 affine matrices. | Dropping animation frames/sprites, replacing pixel art with solid colored rectangles, omitting foreground/parallax layers that hide gameplay cues, or inventing fake assets. |
| **Maps & Levels** | Packing original map binaries into ROM (`data/`), streaming into `bn::regular_bg_map_ptr`, lossless offline decompression of zlib streams. | Hand-coding simplified tilemaps, shrinking map dimensions, removing maps/rooms/warps/spawns/chests/enemies. |
| **Characters & Roster** | Packing character sprite strips & stats into ROM `constexpr` tables and `GBA_EWRAM_BSS` state structs. | Adding extra playable characters (e.g., 3–4 when original has 2), removing playable characters, altering base stats/skills/growth. |
| **States & Flow** | Mapping OS `notifyDestroyed()` / Quit to Title Screen on GBA; single-threaded VBlank state machine replacing Java `Thread` loaders. | Merging, dropping, reordering, or inventing states/screens/menus; skipping character select or cutscenes. |
| **Input** | Mapping 19 J2ME keys (or mobile touch HUD) onto 10 GBA buttons + `GbaQuickWheel` (`L` Radial8, `R` Keypad3x4); updating keypad help text. | Removing actions/skills/hotkeys that were reachable on original hardware. |
| **Memory & Math** | `StaticPool`, `StaticQueue`, `FixedU16String`, `bn::vector`, `GBA_EWRAM_BSS`, `GBA_IWRAM_CODE` (`*.bn_iwram.cpp`), `bn::fixed` / `FixedQ12`, `floorDivPow2`, fixed-step tick accumulator. | Changing combat/physics/EXP/drop formulas, altering RNG bounds, truncating inventory/quest capacity below original maximums. |
| **Fonts & Audio** | Pre-baked 4bpp Vietnamese bitmap font (`gen_vn_font_gba.py` + `GbaFontGlyphs.inc`); MIDI -> `.mod`/`.xm` & SFX -> 8-bit mono WAV (`Maxmod`). | Dropping Vietnamese accents, truncating/summarizing dialogs, silently muting screens or swapping BGM IDs. |
| **Monetization / Network** | Stripping SMS billing, IAP, trial locks (`Midlet.a`), `"vnđ"` prompts, and online DRM -> offline free-grant. | Removing actual offline single-player quests, items, or chapters. |

### `R9.2` Mandatory Escalation for Unavoidable Hardware Cuts
If real GBA hardware ceilings (**32 KB IWRAM**, **256 KB EWRAM**, **96 KB VRAM**, **128 OAM**, **1210 OBJ cycles/scanline**, **32 MB ROM**, **32 KB SRAM**, **16.78 MHz ARM7TDMI**) force ANY user-visible compromise after exhausting standard optimizations (`4bpp`, `GBA_EWRAM_BSS`, `GBA_IWRAM_CODE`, OAM culling, BG tilemap reuse):
1. Record the exact item in `PORT_AUDIT_MANIFEST.json` under `hardware_deviations` (`area`, `original`, `gba_adaptation`, `justification`, `user_approved`).
2. Highlight it clearly under `## Hardware Deviations` in `FIDELITY_REPORT.md`.
3. Obtain explicit user approval before treating the compromise as final.

---

## `R10` — Mandatory Parity Proof & Visual Playthrough Verification

A GBA port is **NOT COMPLETE** until ALL five proof stages below pass cleanly:

### `R10.1` Stage 1 — Complete `PORT_AUDIT_MANIFEST.json`
- Valid JSON conforming 100% to [port-audit-manifest-schema.md](./port-audit-manifest-schema.md) (`schema_version: "1.0"`).
- Every `java_ref`, `cpp_ref`, `cpp_count_symbol`, `cpp_enum`, and `raw_asset` reflects the actual finished codebase.

### `R10.2` Stage 2 — Automated Strict Fidelity Gate
```bash
python3 ./scripts/verify_port_fidelity.py --strict --project-dir <project_dir>
```
Must exit **`0`** across all 11 automated checks:
1. Manifest schema & metadata integrity (including non-empty `formulas_and_mechanics` with `verified_vectors: true` under `--strict`)
2. Playable character roster count & C++ `cpp_count_symbol` numeric equality (literal definition required under `--strict`)
3. Game state count, valid transition targets (strict error on unknown targets), and `cpp_enum` symbol presence in `src/`
4. Map count, parser references, dimensions, and `raw_asset` file existence on disk
5. 100% decompiled `.java` class accounting (0 silently skipped classes)
6. 100% raw asset accounting across all files in `raw_assets/` / `demake_assets/` except `META-INF/` and `*.class`
7. Zero banned shortcut markers (`TODO`/`FIXME`/`STUB`/etc.) and zero forbidden GBA heap/RTTI/exception/soft-float patterns (`new`/`delete`, `malloc`/`free`, `try`/`catch`/`throw`, `typeid`, `dynamic_cast`, `float`/`double`, STL containers) in `src/`
8. `FIDELITY_REPORT.md` present with **0 unchecked `- [ ]` boxes**
9. UI screen & overlay renderer separation (`case` -> `draw*()` / `render*()` dispatch; distinct UI states unless grouped via `ui_group` or `user_approved` `merged_ui_states`)
10. Runtime asset consumption (flags `converted_offline` files still embedded in `data/` and `parsed_at_runtime` `runtime_symbol` accessors with 0 call sites)
11. Per-state mGBA screenshot coverage in `qa/screenshots/` for every UI state (`is_ui` or non-gameplay/non-init state)

### `R10.3` Stage 3 — Dual-Target Host C++20 Parity QA (`HOST_QA_TEST`)
Customize `../resources/qa/test_parity_template.cpp` -> `<project_dir>/qa/test_parity.cpp` and `../resources/qa/test_gba_smoke_template.cpp` -> `<project_dir>/qa/test_gba_smoke.cpp`:
- `testPlayableCharacterParity()` — exact count, stats, names, cursor wrap/clamp bounds
- `testAllMapsParity()` — parses EVERY real original map binary (`0 .. kExpectedMapCount - 1`), verifies dimensions, tile bounds, warp targets, spawns, and exact byte consumption
- `testStateMachineParity()` — verifies every legal transition, input/Quick-Wheel/camera teardown, and rejection of illegal transitions
- `testFormulaGoldenVectors()` — golden vectors matching Java integer truncation & shift semantics
- `testSaveRoundTripParity()` — full `GbaSave` round-trip of all fields + 1-bit CRC corruption detection + blank `0xFF` SRAM recovery

Must compile and pass with **0 warnings, 0 errors, 0 ASan/UBSan findings** under:
```bash
./scripts/build_and_verify_gba.sh --host-tests <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp
```

### `R10.4` Stage 4 — Full GBA ROM Build, Section Budgets & GDB-Verified mGBA Smoke
```bash
./scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp
```
Must exit **`0`** with:
- **0 compiler warnings** in `src/` (never pass `--allow-warnings` for a release build)
- **IWRAM** ≤ `32,768 B` (release target ≤ `28 KiB` / `28,672 B`)
- **EWRAM** ≤ `262,144 B` (release target ≤ `240 KiB` / `245,760 B`)
- **ROM** ≤ `33,554,432 B` (32 MiB)
- Zero `__aeabi_f*` / `__aeabi_d*` soft-float symbols in `arm-none-eabi-nm <target>.elf`
- `SRAM_V*` save signature present in `<target>.gba`
- mGBA + GDB smoke test executes ≥ 120 frames of `bn::core::update()` with 0 hangs, crashes, or `BN_ASSERT` failures.

### `R10.5` Stage 5 — Visual Playthrough Verification & `FIDELITY_REPORT.md` Sign-Off
Run an interactive visual playthrough on `mGBA` and record concrete observations in `<project_dir>/FIDELITY_REPORT.md` covering EVERY mandatory checkpoint:
1. **Boot & Splash:** Clean startup, no palette garbage or frame drop.
2. **Title Screen:** Exact title layout, menu options, Vietnamese glyphs, and title BGM.
3. **Character Select:** Visibly confirm the **exact original character count** (e.g., 2 characters if original has 2 — zero phantom slots!), exact names/stats/portraits, and exact cursor bounds.
4. **Gameplay Maps & Warps:** Verify starting map AND warped maps match original tile layout, layers, collision walls, spawns, camera clamps, and `240x160` HUD readability.
5. **Combat, AI, Dialog, Quick-Wheel & Pause:** Verify enemy AI, damage numbers, Vietnamese dialog wrapping, `L`/`R` Quick-Wheel without stuck keys, and Pause/Resume state restoration.
6. **Save -> Hard Reset -> Reload:** Save to SRAM (`GbaSave`), hard reset the ROM in mGBA, reload, and confirm exact character, map, position, stats, inventory, and quest flags persist identically.
