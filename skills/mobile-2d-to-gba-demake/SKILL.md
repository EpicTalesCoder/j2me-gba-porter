---
name: mobile-2d-to-gba-demake
description: >-
  Modular Frontend Extractor, Feasibility Gate, and Demake workflow for porting 2D Android (.apk) and iOS (.ipa)
  mobile games onto the shared Game Boy Advance (Butano C++20) Backend. Inspects packages, rejects infeasible
  3D/IL2CPP/stripped-native/server-only games early, extracts readable scripts and 2D assets, redesigns touch
  controls for GBA D-pad + A/B/L/R, and hands off 240x160 assets to jar-to-gba-port.
---

# Mobile 2D (`.APK` / `.IPA`) -> GBA Demake Frontend

Use this skill when evaluating or demaking an Android (`.apk`) or iOS (`.ipa`) 2D mobile game onto the Game Boy Advance (`240x160`, Butano C++20 + `devkitARM`). This skill acts purely as the **Frontend Extractor & Demake Specifier** and delegates all GBA compilation, asset quantization, runtime platform code, and verification to the shared **GBA Backend** in `../jar-to-gba-port/`.

## Core References & Shared GBA Backend
- Package architecture matrix, extractors, asset downscaling & touch redesign: [feasibility-gate-and-extractors.md](./references/feasibility-gate-and-extractors.md)
- Pre-flight package inspector: [inspect_mobile_pkg.sh](./scripts/inspect_mobile_pkg.sh)
- Shared GBA Backend workflow: [jar-to-gba-port/SKILL.md](../jar-to-gba-port/SKILL.md)
- GBA memory/PPU budgets & architecture mapping: [gba-memory-and-ppu.md](../jar-to-gba-port/references/gba-memory-and-ppu.md) and [gba-architecture-mapping.md](../jar-to-gba-port/references/gba-architecture-mapping.md)
- Shared GBA asset normalizer & Vietnamese bitmap font generator: [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py) and [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py)
- Shared GBA build template & verifier: [Makefile.butano.tmpl](../jar-to-gba-port/resources/Makefile.butano.tmpl) and [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh)
- Post-port GBA debugging & checklist: [gba-port-qa-debug/SKILL.md](../gba-port-qa-debug/SKILL.md)

---

## 4-Step Demake Workflow

### Step 1: Inspect the Mobile Package
Run the pre-flight inspector on the `.apk` or `.ipa` before extracting or writing any code:
```bash
./scripts/inspect_mobile_pkg.sh <path/to/game.apk|game.ipa>
```
The script inspects the archive with `unzip -l` (without bloating disk), identifies the runtime/engine signature (Android DEX, NDK `.so`, Unity Mono, Unity IL2CPP, LÖVE2D/Lua, RPG Maker, Godot 2D, iOS Mach-O/Swift), counts textures/audio/3D assets, and prints a **Feasibility Gate Verdict**.

### Step 2: Enforce the Feasibility Gate
Act immediately on the inspector verdict — **never** attempt to brute-force decompile an infeasible 3D or stripped native game into a GBA port:

- **`REJECT_INFEASIBLE_NATIVE_3D` -> STOP IMMEDIATELY:**
  - 3D engines, 3D meshes/shaders (`.obj`, `.fbx`, `.glb`, `.gltf`, `.metallib`, `.spv`, Unreal `.pak`, Unity3D/OpenGL ES/Metal 3D scenes).
  - Stripped native ARM64/ARMv7 binaries with no readable scripts or IL (`libil2cpp.so` + `global-metadata.dat` with 3D/no scripts, pure NDK `.so`, or stripped iOS Swift/Obj-C `Mach-O` binaries).
  - Gameplay fundamentally tied to multi-touch pinch/draw gestures, gyroscope/AR, or mandatory online-only servers/gacha backends.
  - Report the exact blocker to the user and stop.
- **`WARN_HARD_DEMAKE` -> WARN & CONFIRM SCOPE CUTS FIRST:**
  - 2D Godot `.pck`, 2D Unity IL2CPP, or NDK 2D engines (e.g., Cocos2d-x/LibGDX native) where game logic must be clean-room reimplemented from extracted data tables/scenes, OR 2D games whose raw HD assets exceed `24 MB` / `500+` sprites.
  - Obtain explicit scope-cut agreement before proceeding.
- **`PASS_2D_READABLE` -> PROCEED TO STEP 3:**
  - Java/Kotlin 2D Android APK (`classes*.dex` using `Canvas`, `SurfaceView`, or 2D LibGDX).
  - Unity Mono 2D (`assets/bin/Data/Managed/Assembly-CSharp.dll`).
  - LÖVE2D / Lua (`main.lua` / `*.lua` / `.love`).
  - RPG Maker MV/MZ (`www/data/*.json`, `img/`, `audio/`).

### Step 3: Decompile / Extract Logic & Produce `DEMAKE_SPEC.md`
1. **Extract code & raw assets** using the engine-appropriate extractor (see [feasibility-gate-and-extractors.md](./references/feasibility-gate-and-extractors.md)):
   - **Java/Kotlin `.apk`:** `jadx -d <work>/src <app.apk>` and `apktool d <app.apk> -o <work>/apktool`
   - **Unity Mono `.apk`/`.ipa`:** extract `Managed/Assembly-CSharp.dll` via `unzip`, decompile C# with `ilspycmd -p -o <work>/cs Assembly-CSharp.dll`, and unpack 2D `Sprite`/`Texture2D`/`AudioClip` assets.
   - **LÖVE2D / RPG Maker / Godot 2D:** `unzip <app.apk|app.ipa> -d <work>/raw` to access `.lua`, `www/data/*.json`, `.gd`/`.tscn`, images, and audio.
2. **Author `<project_dir>/DEMAKE_SPEC.md`** before writing C++:
   - **Cut Mobile Bloat:** Remove Ad SDKs (`AdMob`, `UnityAds`), IAP/billing stores, analytics, social login, push notifications, and HD multi-pass shaders.
   - **Target `240x160` PPU Budget:** Define virtual resolution mapping (`Crop`, `PanCamera`, or `Fit`), downscale sprites to `8x8`–`64x64` (`4bpp` 15 colors + transparent index `0`), and budget active OAM sprites `<= 112/128`.
   - **Touch -> D-Pad + A/B/L/R Redesign:** Replace virtual joysticks, tap-to-move, swipe gestures, and multi-button skill bars with GBA `D-Pad`, `A` (`FIRE`), `B` (`Cancel/Back`), `Start`/`Select`, and the `L`/`R` Quick-Wheel (`GbaQuickWheel`) for skills/items/hotkeys.
   - **RAM/ROM/SRAM Budget:** Replace dynamic allocations (`List`, `Dictionary`, `String`) with `StaticPool<T, Capacity>` in `BN_DATA_EWRAM`, replace `float` with `bn::fixed`, and compress save data into a `<= 32 KB` `GbaSave` struct with magic + CRC.

### Step 4: Hand Off to the Shared `../jar-to-gba-port/` GBA Backend
Once `DEMAKE_SPEC.md` and normalized 2D assets are ready, execute the GBA Backend pipeline:
1. Downscale/pad sprites (`8px` aligned, `4bpp`/`8bpp`, transparent index `0`) and convert SFX audio (`16000 Hz`, 8-bit mono `.wav`) using [prepare_gba_assets.py](../jar-to-gba-port/resources/prepare_gba_assets.py).
2. If the game uses Vietnamese text, pre-bake the 4bpp sprite-tile font via [gen_vn_font_gba.py](../jar-to-gba-port/resources/gen_vn_font_gba.py).
3. Bootstrap the GBA project from [Makefile.butano.tmpl](../jar-to-gba-port/resources/Makefile.butano.tmpl) and the shared runtime kits:
   - `../jar-to-gba-port/resources/gba_platform/` (`GbaPlatform`, `GbaDisplay`, `GbaInput`, `GbaAudio`, `GbaSave`)
   - `../jar-to-gba-port/resources/gba_engine/` (`GbaTypes`, `GbaGraphics`, `GbaBitmapFont`, `GbaQuickWheel`)
4. Build, verify `arm-none-eabi-size` hardware budgets, run `HOST_QA_TEST` unit checks, and smoke-test in `mgba` with [build_and_verify_gba.sh](../jar-to-gba-port/scripts/build_and_verify_gba.sh).
5. Troubleshoot any hardware/UI/audio issues using [gba-port-qa-debug](../gba-port-qa-debug/SKILL.md) and [gba-release-checklist.md](../gba-port-qa-debug/references/gba-release-checklist.md).
