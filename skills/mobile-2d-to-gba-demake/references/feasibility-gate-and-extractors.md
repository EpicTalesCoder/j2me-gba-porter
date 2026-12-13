# Mobile 2D Package Matrix, Extractors, Downscaling & Touch Redesign

Reference for evaluating `.apk` (Android) and `.ipa` (iOS) packages before demaking them onto the shared `../jar-to-gba-port/` GBA Backend.

---

## 1. APK / IPA Architecture & Feasibility Matrix

| Engine / Runtime | Archive Signatures (`unzip -l`) | Code Readability | Gate Verdict | Extraction / Action |
| :--- | :--- | :--- | :--- | :--- |
| **Android Java/Kotlin 2D** (`Canvas`, `SurfaceView`, 2D `LibGDX`) | `classes*.dex`, no 3D models, optional `libgdx.so` | High (`jadx` / `apktool`) | **`PASS_2D_READABLE`** | Decompile `.dex` -> Java; extract `res/` & `assets/`. |
| **Unity Mono 2D** | `Managed/Assembly-CSharp.dll`, `Data/*.assets`, no `.obj`/`.fbx` | High (`ilspycmd`) | **`PASS_2D_READABLE`** | Decompile `Assembly-CSharp.dll`; extract 2D sprites & audio. |
| **LÖVE2D / Lua** | `main.lua`, `conf.lua`, `*.lua` or `game.love` | Direct source | **`PASS_2D_READABLE`** | `unzip` `.lua` scripts + PNG/OGG directly. |
| **RPG Maker MV / MZ** | `www/data/System.json`, `www/js/rpg_*.js` | Direct JS + JSON | **`PASS_2D_READABLE`** | `unzip` `www/data/*.json`, `www/img/`, `www/audio/`. |
| **Godot 2D** | `libgodot_android.so` or `*.pck` / `*.gd` / `*.tscn` (no 3D) | Medium (`.pck` unpack) | **`WARN_HARD_DEMAKE`** | Unpack `.pck` (`gdsdecomp`) if scripts intact; strip HD effects. |
| **Unity IL2CPP 2D** | `libil2cpp.so` + `global-metadata.dat` (no `Managed/*.dll`, no 3D) | Low (stripped ARM64) | **`WARN_HARD_DEMAKE`** | Only proceed as clean-room demake if JSON/data tables + 2D assets are readable. |
| **Native NDK / iOS Swift 2D** | `lib/*.so` only or `Payload/*.app/<MachO>` + `libswiftCore.dylib` | None (stripped native) | **`REJECT_INFEASIBLE_NATIVE_3D`** (unless clear data-driven demake) | Stop early; do not disassemble multi-MB ARM64 binaries. |
| **3D Engines** (Unity3D, Unreal, Metal, SceneKit, GLES 3D) | `.obj`, `.fbx`, `.glb`, `.gltf`, `.metallib`, `.pak`, `.spv`, `.shader` | N/A | **`REJECT_INFEASIBLE_NATIVE_3D`** | **Hard stop.** GBA ARM7TDMI has no 3D GPU/FPU. |

---

## 2. Extractor Commands

Both `.apk` and `.ipa` are standard ZIP archives (`ipa` stores app payload under `Payload/<AppName>.app/`).

### Android Java / Kotlin (`.apk`)
```bash
# Decompile Dalvik bytecode into readable Java
jadx --deobf -d work/decompiled_java game.apk

# Decode AndroidManifest.xml, layouts, strings.xml, and smali
apktool d -f game.apk -o work/apktool_out
```
- **What to inspect first:** `AndroidManifest.xml` (launch `Activity`, orientation lock), `res/values/strings.xml`, main `GameView`/`Screen` classes, and asset loaders under `assets/`.

### Unity Mono (`.apk` / `.ipa`)
```bash
# Extract Managed DLLs (Android: assets/bin/Data/Managed/, iOS: Payload/*.app/Data/Managed/)
unzip -q game.apk "assets/bin/Data/Managed/*.dll" -d work/managed

# Decompile C# game logic
ilspycmd -p -o work/decompiled_cs work/managed/assets/bin/Data/Managed/Assembly-CSharp.dll
```
- **What to inspect first:** `PlayerController`, `GameManager`, `EnemyAI`, `UIManager`, and `SaveSystem` (`PlayerPrefs` / JSON schemas).

### LÖVE2D / RPG Maker / Raw ZIP Assets
```bash
unzip -q game.apk "assets/*" -d work/raw_assets
# Or for .ipa:
unzip -q game.ipa "Payload/*.app/*" -d work/raw_assets
```
- For RPG Maker MV/MZ: parse `www/data/{Actors,Classes,Enemies,Items,MapInfos,MapXXX,Skills,System}.json` directly into `const`/`constexpr` C++20 data tables in ROM `.rodata`.

---

## 3. Asset Downscaling Rules (`1080p`/`720p` -> GBA `240x160`)

Mobile games routinely ship `1280x720`, `1920x1080`, or portrait `1080x1920` textures that far exceed GBA's **96 KB VRAM** and **32 MB ROM**. Apply these strict rules before handing assets to [prepare_gba_assets.py](../../jar-to-gba-port/resources/prepare_gba_assets.py):

1. **Resolution & Camera Mapping (`GbaDisplay`):**
   - **Landscape 16:9 (`1280x720`, `1920x1080`):** Scale gameplay world by `~0.22x` (`1080 -> 240` or `720 -> 160`) or use `PanCamera` over a larger `256x256` / `512x256` Mode 0 tilemap.
   - **Portrait 9:16 (`480x800`, `1080x1920`):** Re-layout HUD bars onto the left/right edges of `240x160` (`48px` side HUD + `192x160` playfield), or use `GbaDisplay::Mode::PanCamera` for vertical scrolling stages.
2. **Sprite Size & OAM Rules:**
   - Downscale characters/enemies to **`16x16`**, **`16x32`**, **`32x32`**, or **`64x64`** (never oversized `256x256` mobile sprites).
   - Use **nearest-neighbor** resizing for pixel art; for smooth HD vector/painted art, resize + posterize cleanly to **15 visible colors + index `0` transparent (`#FF00FF`)** (`4bpp`).
   - Strip redundant animation frames (e.g., 24-frame 60fps mobile spine/tween animations -> 4–6 crisp keyframe sprites).
3. **Tilemap Reuse:**
   - Deduplicate `8x8` background tiles; keep level tilemaps under **2048 unique 4bpp tiles** (64 KB BG VRAM) and split multi-layer parallax into max 2–3 Mode 0 `regular_bg_ptr` layers.
4. **Audio Compression & Budget:**
   - Keep only essential SFX (`<= 20–40` short clips), converted to **mono, 8-bit PCM, 16000 Hz** `.wav`.
   - Transcribe or replace multi-MB `.mp3`/`.ogg` voice lines and streamed BGM with compact `.mod`/`.xm`/`.it` tracker modules for Maxmod.

---

## 4. Touch-to-GBA Control Redesign Patterns

| Mobile Touch Pattern | GBA Hardware Constraint | Redesigned GBA Input Pattern (`GbaInput` + `GbaQuickWheel`) |
| :--- | :--- | :--- |
| **Virtual Analog Stick / Floating D-Pad** | 8-way digital D-Pad only | Map directly to GBA `D-Pad` (`bn::keypad::up/down/left/right`) with fixed-point speed. |
| **Tap-to-Attack / Primary Action Button** | `A` & `B` face buttons | `A` = Primary Attack / Confirm (`FIRE -5`); `B` = Jump / Dodge / Cancel (`RSK -7`). |
| **Tap-to-Move / Point-and-Click** | No touchscreen | Switch to direct D-Pad hero control, OR cursor-snap movement between interactive hotspots (`D-Pad` + `A`). |
| **Multi-Slot Bottom Skill Bar (4–10 icons)** | Only `A/B/L/R` | Hold **`L`** or **`R`** to open `GbaQuickWheel`, pick slot with `D-Pad` + release/`A` (maps cleanly to `0..9`, `*`, `#`). |
| **Swipe Left/Right/Up (Dash/Parry/Page)** | Digital buttons | Map Dash/Parry to `R` tap or `B`, and menu page flips to `L` / `R` shoulder tabs. |
| **Drag-and-Drop Inventory / Equipment** | No drag pointer | Two-step D-Pad cursor: `A` picks item, `D-Pad` moves to target slot, `A` drops/equips, `B` cancels. |
| **Pinch-to-Zoom / Minimap Tap** | Fixed `240x160` | Toggle Minimap / Pause / Zoom preset via **`Select`** or **`Start`**. |
| **IAP Shop / Rewarded Video Ads** | Offline ROM | Strip completely; convert paid unlocks into in-game gold/progression milestones. |
