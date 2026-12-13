---
name: mobile-2d-to-gba-demake
description: >-
  Modular Frontend Extractor, Feasibility Gate, and Strict 1:1 Fidelity Demake workflow for porting 2D Android
  (.apk/.aab/.xapk/.apks) and iOS (.ipa) mobile games onto the shared Game Boy Advance (Butano C++20) Backend.
  Rejects infeasible 3D / stripped-native / server-only games early, flags compiled-logic engines for clean-room
  scope confirmation, extracts real scripts/maps/2D assets, enforces PORT_AUDIT_MANIFEST.json (adapt hardware,
  never invent characters/maps/states), redesigns touch controls for D-pad+A/B/L/R, and verifies via --fidelity-gate.
---

# Mobile 2D (`.APK` / `.IPA`) -> GBA Demake Frontend

Use this skill when evaluating or demaking an Android (`.apk`, `.aab`, `.xapk`, `.apks`) or iOS (`.ipa`) 2D mobile game onto the Game Boy Advance (`240x160`, Butano C++20 + `devkitARM`). This skill acts purely as the **Frontend Extractor & Demake Specifier** and delegates all GBA compilation, asset quantization, runtime platform code, and verification to the shared **GBA Backend** in `../jar-to-gba-port/`.

> [!IMPORTANT]
> **Legal & ethical scope.** Only inspect, decompile, or demake games you own the rights to, or have the rights holder's written permission to port (e.g. your own studio's titles, open-source games, or licensed IP). Do not use this workflow to strip DRM (FairPlay-encrypted App Store `.ipa`, licence checks), bypass anti-tamper/encryption keys, or redistribute decompiled code or extracted assets of third-party games. Decrypt encrypted resources (RPG Maker `encryptionKey`, Cocos XXTEA keys) only for your own/licensed projects. If rights are unclear, stop and ask the user before Step 3.

> [!CAUTION]
> **STRICT FIDELITY FOR DEMAKES — ADAPT HARDWARE, NEVER INVENT CONTENT (`R0`–`R10`):**
> Quality over speed — **zero tolerance** for hallucinated content or shortcut stubs.
> - **ALLOWED & REQUIRED hardware adaptations:** Downscaling sprites/tiles to `240x160` (`8x8`–`64x64`), quantizing to `4bpp`/`8bpp` (index `0` transparent), converting audio to 8-bit `16000 Hz` mono WAV / tracker BGM, remapping touch controls to `D-Pad + A/B/Start/Select + L/R Quick-Wheel`, replacing dynamic heap/`float` with `StaticPool`/`bn::fixed`, and removing Ad/IAP/analytics/DRM bloat.
> - **STRICTLY FORBIDDEN content inventions:** Inventing extra playable characters or altering roster count, hand-coding fake/placeholder maps instead of converting real extracted map/stage data, inventing/dropping/reordering game states or screens, fabricating mechanics/formulas/story NOT in the original `.apk`/`.ipa`, or shipping `TODO`/`FIXME`/`STUB`/`PLACEHOLDER` code.
> - Any GBA-forced hardware cut MUST be logged in `PORT_AUDIT_MANIFEST.json` (`hardware_deviations`) and `DEMAKE_SPEC.md`, and **explicitly approved by the user** before coding. Read [strict-1to1-fidelity-rules.md](../jar-to-gba-port/references/strict-1to1-fidelity-rules.md) before Step 3.

## Core References & Shared GBA Backend
- Package architecture matrix, extractors, downscaling, touch redesign & demake fidelity rules: [feasibility-gate-and-extractors.md](./references/feasibility-gate-and-extractors.md)
- Pre-flight package inspector: [inspect_mobile_pkg.sh](./scripts/inspect_mobile_pkg.sh)
- Shared GBA Backend workflow: [jar-to-gba-port/SKILL.md](../jar-to-gba-port/SKILL.md)
- Strict 1:1 fidelity rules (`R0`–`R10`) & audit manifest schema: [strict-1to1-fidelity-rules.md](../jar-to-gba-port/references/strict-1to1-fidelity-rules.md) and [port-audit-manifest-schema.md](../jar-to-gba-port/references/port-audit-manifest-schema.md)
- GBA memory/PPU budgets & architecture mapping: [gba-memory-and-ppu.md](../jar-to-gba-port/references/gba-memory-and-ppu.md) and [gba-architecture-mapping.md](../jar-to-gba-port/references/gba-architecture-mapping.md)
- Shared GBA asset normalizer & Vietnamese bitmap font generator: [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) and [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py)
- Shared GBA build template, fidelity validator & parity QA: [Makefile.butano.tmpl](../jar-to-gba-port/resources/Makefile.butano.tmpl), [verify_port_fidelity.py](../jar-to-gba-port/scripts/verify_port_fidelity.py), [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp), and [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh)
- Post-port GBA fidelity & hardware debugging checklist: [gba-port-qa-debug/SKILL.md](../gba-port-qa-debug/SKILL.md) and [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md)

---

## 4-Step Demake Workflow

All paths below are relative to this skill directory (`mobile-2d-to-gba-demake/`); `<work>` is a scratch extraction directory and `<project_dir>` is the GBA project being created.

### Step 1: Inspect the Mobile Package
Run the pre-flight inspector on the package before extracting or writing any code:
```bash
bash ./scripts/inspect_mobile_pkg.sh [--strict] <path/to/game.apk|game.aab|game.xapk|game.apks|game.ipa>
```
- Lists the archive with `unzip -qql` (no full extraction; needs only `bash`, `awk`, `unzip` — no Python; works with GNU and BSD/macOS tools). Split-APK bundles (`.xapk`/`.apks`/`.apkm`) and ZIPs wrapping an `.apk`/`.ipa`/`.love` are inspected one level deep via a temp dir that is removed on exit.
- Detects the runtime/engine (Android DEX, LibGDX, NDK `.so`, Unity Mono, Unity IL2CPP, LÖVE2D, RPG Maker MV/MZ, Cocos2d-x C++/Lua/JS, Godot, GameMaker, Defold, Solar2D, Flutter, React Native, HTML5/Cordova, Unreal, iOS Mach-O), counts textures/audio/3D meshes/shaders/scripts, flags ad/IAP SDKs, and prints `FEASIBILITY_VERDICT: <verdict>`, `REASON:` and `NEXT:` lines.
- Exit codes: `0` report printed; `1` usage error, missing file/`unzip`, or corrupt/empty archive; `2` only with `--strict` when the verdict is `REJECT_INFEASIBLE_NATIVE_3D`.

### Step 2: Enforce the Feasibility Gate
Act immediately on the inspector verdict — **never** attempt to brute-force decompile an infeasible 3D or stripped native game into a GBA port:

- **`REJECT_INFEASIBLE_NATIVE_3D` -> STOP IMMEDIATELY:**
  - Unreal Engine (`libUE4.so`/`libUnreal.so`, `Content/Paks/*.pak`) or 3+ 3D mesh/scene files (`.obj`, `.fbx`, `.glb`, `.gltf`, `.dae`, `.g3db`, `.usdz`, `.scn`).
  - Stripped native binaries with no readable logic: pure NDK `.so` (no DEX/scripts), iOS Mach-O apps with no script/engine layer, or Unity IL2CPP whose `global-metadata.dat` is missing/encrypted.
  - Also reject manually (not visible to the inspector): gameplay fundamentally tied to multi-touch pinch/draw gestures, gyroscope/AR, or mandatory online-only servers/gacha backends.
  - Report the exact blocker to the user and stop.
- **`WARN_HARD_DEMAKE` -> WARN & CONFIRM SCOPE CUTS FIRST:**
  - Engines whose game logic is compiled/packed, so the demake is a **clean-room reimplementation** from extracted assets/data: Unity IL2CPP (with `global-metadata.dat`), Cocos2d-x C++ or encrypted `.luac`/`.jsc`, Godot `.pck`, GameMaker `game.droid`, Defold/Solar2D, Flutter (`libapp.so`), React Native.
  - Java/Kotlin DEX **plus** native `.so` libs (verify with `jadx` that gameplay is in DEX, not the `.so`).
  - Otherwise readable 2D games whose raw HD images+audio exceed `24 MB` or `500` images.
  - Obtain explicit scope-cut agreement before proceeding; clean-room logic still MUST match the real extracted character roster, maps, and state flow — never invent extra content.
- **`PASS_2D_READABLE` -> PROCEED TO STEP 3:**
  - Java/Kotlin 2D APK (`classes*.dex` with no native libs, using `Canvas`/`SurfaceView`) and LibGDX (`libgdx.so` + DEX).
  - Unity Mono (`assets/bin/Data/Managed/Assembly-CSharp.dll`) — still confirm the project is 2D after decompiling (3D Unity scenes are not visible in the file list).
  - LÖVE2D (`game.love`), RPG Maker MV/MZ (`www/js/rpg_*.js` / `rmmz_*.js`, `www/data/*.json`), Cocos2d-x with plain `.lua`/`.js` scripts, HTML5/Cordova (`www/index.html` + JS).

### Step 3: Decompile / Extract Logic & Produce `DEMAKE_SPEC.md` + `PORT_AUDIT_MANIFEST.json` (HARD STOP)
**HARD STOP:** Do NOT enter Step 4 (Backend Phases 2–5) or write any gameplay C++ until **BOTH** `<project_dir>/DEMAKE_SPEC.md` **AND** `<project_dir>/PORT_AUDIT_MANIFEST.json` are complete and user-approved for any `hardware_deviations`:
1. **Extract code & raw assets** using the engine-appropriate extractor (full command list in [feasibility-gate-and-extractors.md](./references/feasibility-gate-and-extractors.md#2-extractor-commands)):
   - **Java/Kotlin / LibGDX `.apk`:** `jadx -d <work>/src <game.apk>` and `apktool d -f <game.apk> -o <work>/apktool` (for `.aab`/`.xapk`/`.apks`, first `unzip` the base APK out of the bundle).
   - **Unity Mono `.apk`/`.ipa`:** `unzip -q <game.apk> 'assets/bin/Data/Managed/*' -d <work>/managed`, then `ilspycmd -p -o <work>/cs -r <work>/managed/assets/bin/Data/Managed <work>/managed/assets/bin/Data/Managed/Assembly-CSharp.dll`; export 2D `Sprite`/`Texture2D`/`AudioClip` assets with AssetRipper (GUI).
   - **Unity IL2CPP (WARN, clean-room):** `Il2CppDumper <libil2cpp.so|UnityFramework> <global-metadata.dat> <work>/il2cpp_dump` for class/method names only; assets via AssetRipper.
   - **LÖVE2D / RPG Maker / HTML5 / Cocos Lua-JS:** `unzip -q <game.apk> 'assets/*' -d <work>/raw` (iOS: `'Payload/*.app/*'`); for LÖVE also `unzip -q <work>/raw/assets/game.love -d <work>/love`.
   - **Godot (WARN):** `gdre_tools --headless --recover=<work>/raw/assets/game.pck --output=<work>/godot` (GDRE Tools / gdsdecomp).
2. **Author `<project_dir>/DEMAKE_SPEC.md`** before writing C++:
   - **Cut Mobile Bloat Only:** Remove Ad SDKs (`AdMob`, `UnityAds`), IAP/billing stores, analytics, social login, push notifications, and HD multi-pass shaders — never cut core gameplay content without user sign-off.
   - **Target `240x160` PPU Budget:** Define virtual resolution mapping (`Crop`, `PanCamera`, or `Fit`), downscale sprites to `8x8`–`64x64` (`4bpp` 15 colors + transparent index `0`), and budget active OAM sprites `<= 112/128`.
   - **Touch -> D-Pad + A/B/L/R Redesign:** Replace virtual joysticks, tap-to-move, swipe gestures, and multi-button skill bars with GBA `D-Pad`, `A` (`FIRE`), `B` (`Cancel/Back`), `Start`/`Select`, and the `L`/`R` Quick-Wheel (`GbaQuickWheel`) for skills/items/hotkeys.
   - **RAM/ROM/SRAM Budget:** Replace dynamic allocations (`List`, `Dictionary`, `String`) with `StaticPool<T, Capacity>` in `BN_DATA_EWRAM` / `BN_DATA_EWRAM_BSS`, replace `float` with `bn::fixed`, and map original save data into a `<= 32 KB` `GbaSave` struct with magic + CRC.
3. **Author `<project_dir>/PORT_AUDIT_MANIFEST.json`** following [port-audit-manifest-schema.md](../jar-to-gba-port/references/port-audit-manifest-schema.md):
   - Set `"schema_version": "1.0"` and `"source_type": "apk_2d"` or `"ipa_2d"`, with exact `original_resolution` and `tick_ms`.
   - Lock exact `playable_characters` (`exact_count`, `source_evidence`, `cpp_count_symbol`, `entries[]` — **ZERO extra/invented characters**), exact `game_states` (`exact_count`, `entries[]` + `transitions`), exact `maps` (`exact_count`, real extracted `raw_asset` paths, dimensions, spawns/warps — **ZERO fake hand-coded maps**), `java_class_inventory` (for DEX/LibGDX APKs), `binary_assets_inventory`, `formulas_and_mechanics`, and `save_schema`.
   - Populate `hardware_deviations` explicitly listing **every** GBA-forced cut (with `area`, `original`, `gba_adaptation`, `justification`) and obtain explicit user approval before entering Step 4.
4. Copy the curated, downscaled 2D sprites/backgrounds/audio AND real extracted map/data files into `<project_dir>/demake_assets/` (this becomes the backend's `--raw-dir` and `maps[].raw_asset` lookup root).

### Step 4: Hand Off to the Shared `../jar-to-gba-port/` GBA Backend (Phases 2–5)
Once `DEMAKE_SPEC.md`, `PORT_AUDIT_MANIFEST.json`, and `<project_dir>/demake_assets/` are ready, run Phases 2–5 of [jar-to-gba-port/SKILL.md](../jar-to-gba-port/SKILL.md):
1. Normalize sprites/backgrounds (sprites padded to legal `bn::sprite_shape_size` `8x8`–`64x64`, `regular_bg` canvases padded to multiples of `256x256`, `4bpp`/`8bpp`, transparent index `0`, Butano `.json`) into `<project_dir>/graphics/` and SFX into `<project_dir>/audio/` (`16000 Hz` 8-bit mono `.wav`, or tracker modules `.mod`/`.xm`/`.s3m`/`.it` for BGM). The script defaults to `<project_dir>/decompiled_java/raw_assets`, so **always pass `--raw-dir`** for mobile demakes:
   ```bash
   python3 ../jar-to-gba-port/resources/prepare_gba_assets.py --project-dir <project_dir> --raw-dir <project_dir>/demake_assets --dry-run
   # Default --resize-mode none (1:1 pixels for pre-downscaled assets):
   python3 ../jar-to-gba-port/resources/prepare_gba_assets.py --project-dir <project_dir> --raw-dir <project_dir>/demake_assets --bpp 4
   # Or, to uniformly scale unresized assets from a mobile canvas (GbaDisplay Fit):
   # python3 ../jar-to-gba-port/resources/prepare_gba_assets.py --project-dir <project_dir> --raw-dir <project_dir>/demake_assets --resize-mode fit --source-res <WxH> --bpp 4
   ```
   (Use `--resize-mode none|fit|crop`, `--source-res WxH` [required with `fit`], `--max-width`/`--max-height`, `--asset-type auto|sprite|regular_bg`, `--type-override GLOB=TYPE`, `--sprite-frame GLOB=WxH`, `--dither`, `--sample-rate`, `--max-sfx-seconds`, `--midi-to-wav` as needed; see `--help`.)
2. If the game uses Vietnamese text, pre-bake the 4bpp sprite font (writes `graphics/vn_font.bmp`, `graphics/vn_font.json` with `"type": "sprite"` -> `bn::sprite_items::vn_font`, and `src/gba_engine/GbaFontGlyphs.inc`; register with `registerGlyphTable(...)` + `setTileSize(kGbaFontTileWidth, kGbaFontTileHeight)`; `--no-uppercase-accents` falls back to lowercase accented glyphs at runtime):
   ```bash
   python3 ../jar-to-gba-port/resources/gen_vn_font_gba.py --project-dir <project_dir>
   ```
3. Bootstrap the GBA project: copy [Makefile.butano.tmpl](../jar-to-gba-port/resources/Makefile.butano.tmpl) to `<project_dir>/Makefile` (set `TARGET`, `ROMTITLE` <= 12 chars, `ROMCODE`; `export BUTANO=<butano repo>` — `Makefile` exports `LIBBUTANOABS` and auto-detects `DEVKITARM` or `WONDERFUL_TOOLCHAIN`; `-Werror` is omitted from `USERCXXFLAGS` by default because `build_and_verify_gba.sh` enforces project-only zero warnings), plus the shared runtime kits:
   - `../jar-to-gba-port/resources/gba_platform/*` -> `<project_dir>/src/gba_platform/` (`GbaPlatform`, `GbaDisplay`, `GbaInput`, `GbaAudio`, `GbaSave`)
   - `../jar-to-gba-port/resources/gba_engine/*` -> `<project_dir>/src/gba_engine/` (`GbaTypes`, `GbaGraphics`, `GbaBitmapFont`, `GbaQuickWheel`)
   - `../jar-to-gba-port/resources/qa/*` -> `<project_dir>/qa/` (customize `qa/test_parity.cpp` from [test_parity_template.cpp](../jar-to-gba-port/resources/qa/test_parity_template.cpp) with real character counts, map parsers, state transitions, formulas, and save schema!)
4. **Mandatory Phase 5 Fidelity Gate, Host Parity QA, ROM Build & mGBA Playthrough:**
   Complete `<project_dir>/FIDELITY_REPORT.md` (0 unchecked `- [ ]` boxes) and run BOTH the strict fidelity validator AND the unified GBA build/budget/host-test/mGBA pipeline (pass `--docker` to build in `devkitpro/devkitarm`; optional `--frames N`, `--no-emu`, `--allow-warnings`, `--check-only`):
   ```bash
   python3 ../jar-to-gba-port/scripts/verify_port_fidelity.py --strict --project-dir <project_dir>
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>
   ../jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate [--docker] <project_dir>
   ```
5. Visually verify boot -> title -> character select (exact roster count) -> real parsed maps -> pause/menus -> SRAM save/reload on mGBA, and resolve any fidelity or hardware issue via [gba-port-qa-debug](../gba-port-qa-debug/SKILL.md) and [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md).
