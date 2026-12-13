# Mobile 2D Package Matrix, Extractors, Downscaling & Touch Redesign

Reference for evaluating `.apk`/`.aab`/`.xapk`/`.apks` (Android) and `.ipa` (iOS) packages before demaking them onto the shared `../jar-to-gba-port/` GBA Backend.

> [!IMPORTANT]
> Only decompile/extract games you own or are licensed to port. App Store `.ipa` files are FairPlay-encrypted (the Mach-O / `UnityFramework` code will not disassemble); do not strip DRM — use a decrypted build supplied by the rights holder.

---

## 1. APK / IPA Architecture & Feasibility Matrix

Verdicts below are exactly what [inspect_mobile_pkg.sh](../scripts/inspect_mobile_pkg.sh) prints (checked in this precedence order, top first).

| Engine / Runtime | Archive Signatures (`unzip -l`) | Code Readability | Gate Verdict | Extraction / Action |
| :--- | :--- | :--- | :--- | :--- |
| **Unreal Engine** | `lib/*/libUE4.so` / `libUnreal.so`, `*/Content/Paks/*.pak` (generic `xwalk.pak`/`resources.pak` are *not* Unreal) | N/A | **`REJECT_INFEASIBLE_NATIVE_3D`** | **Hard stop.** |
| **3D content** (any engine) | 3+ of `.obj`, `.fbx`, `.glb`, `.gltf`, `.dae`, `.3ds`, `.blend`, `.g3db`, `.g3dj`, `.usdz`, `.scn` | N/A | **`REJECT_INFEASIBLE_NATIVE_3D`** | **Hard stop.** GBA ARM7TDMI has no 3D GPU/FPU. Shaders (`.frag`, `.vert`, `.glsl`, `.metallib`, `.spv`) are only counted — 2D engines ship them too. |
| **Unity Mono** | `assets/bin/Data/Managed/Assembly-CSharp.dll` (iOS legacy: `Payload/*.app/Data/Managed/`), `libmonobdwgc-2.0.so`, `data.unity3d` | High (`ilspycmd`) | **`PASS_2D_READABLE`** | Decompile `Assembly-CSharp.dll`; confirm 2D (`SpriteRenderer`, `Tilemap`, `Rigidbody2D`); export sprites/audio with AssetRipper. |
| **Unity IL2CPP** | `lib/*/libil2cpp.so` or `Frameworks/UnityFramework.framework/` + `Data/Managed/Metadata/global-metadata.dat` | Low (native ARM; names only via `Il2CppDumper`) | **`WARN_HARD_DEMAKE`** (**`REJECT`** if `global-metadata.dat` is missing/encrypted) | Clean-room demake from AssetRipper assets + data tables only, after user approval. Unity iOS is always IL2CPP. |
| **RPG Maker MV / MZ** | `www/js/rpg_core.js` (MV) or `www/js/rmmz_core.js` (MZ), `www/data/System.json` | Direct JS + JSON | **`PASS_2D_READABLE`** | `unzip` `www/data/*.json`, `www/img/`, `www/audio/`. Encrypted `.rpgmvp`/`.png_`/`.ogg_` need the `encryptionKey` from `System.json`. |
| **LÖVE2D** | `assets/game.love` + `lib/*/liblove.so` (iOS: `Payload/*.app/game.love`) | Direct Lua source | **`PASS_2D_READABLE`** | `game.love` is a ZIP: `unzip` it for `.lua` + PNG/OGG (the inspector lists it one level deep). |
| **Cocos2d-x Lua / JS** | `lib/*/libcocos2dlua.so` / `libcocos2djs.so` + plain `src/*.lua` / `*.js` | Direct source | **`PASS_2D_READABLE`** | `unzip` `assets/src/` + `assets/res/`. |
| **Cocos2d-x compiled scripts** | `libcocos*.so` + `.luac` / `.jsc` (XXTEA-encrypted) | Low (key in `.so`) | **`WARN_HARD_DEMAKE`** | Decrypt only for your own/licensed game; else clean-room from `res/`. |
| **Cocos2d-x C++** | `lib/*/libcocos2dcpp.so`, `res/*.png/.plist/.tmx`, no scripts | None (logic in `.so`) | **`WARN_HARD_DEMAKE`** | Clean-room demake from readable assets/levels. |
| **Godot** | `lib/*/libgodot_android.so`, `assets/*.pck` (a `.pck` inside Unity/Unreal is Wwise audio, not Godot) | Medium (`gdre_tools`) | **`WARN_HARD_DEMAKE`** | Recover project with GDRE Tools; confirm 2D; strip HD effects. |
| **GameMaker** | `lib/*/libyoyo.so`, `assets/game.droid` | VM: medium (UndertaleModTool GUI); YYC: none | **`WARN_HARD_DEMAKE`** | Open `game.droid` in UndertaleModTool; clean-room if YYC. |
| **Defold / Solar2D** | `libdmengine.so` + `game.arcd` / `libcorona.so` + `resource.car` | Low (packed bytecode) | **`WARN_HARD_DEMAKE`** | Clean-room from assets. |
| **Flutter** (Flame) | `lib/*/libflutter.so` + `libapp.so`, `assets/flutter_assets/` (iOS: `Flutter.framework` + `App.framework`) | None (Dart AOT) | **`WARN_HARD_DEMAKE`** | Clean-room from `flutter_assets/` only. |
| **React Native** | `assets/index.android.bundle` / `main.jsbundle`, `libreactnativejni.so`, `libhermes.so` | JS: medium; Hermes bytecode: low (`hbc-decompiler`) | **`WARN_HARD_DEMAKE`** | Usually an app, not a game — confirm with the user. |
| **HTML5 / Cordova** (Phaser, Construct) | `assets/www/index.html` + `www/**/*.js` (iOS: `Payload/*.app/www/`) | Direct JS | **`PASS_2D_READABLE`** | `unzip` `assets/www/`. |
| **LibGDX** | `lib/*/libgdx.so` + `classes*.dex` | High (`jadx`) | **`PASS_2D_READABLE`** | Logic is Java in DEX; `libgdx.so` is only the backend. |
| **iOS native** (Swift/Obj-C, SpriteKit, Metal) | `Payload/*.app/<MachO>` with no engine/script signature above | None (stripped, FairPlay) | **`REJECT_INFEASIBLE_NATIVE_3D`** | Stop early; do not disassemble multi-MB ARM64 binaries. |
| **Android Java/Kotlin 2D** (`Canvas`, `SurfaceView`) | `classes*.dex`, no `lib/*/*.so` | High (`jadx` / `apktool`) | **`PASS_2D_READABLE`** | Decompile `.dex` -> Java; extract `res/` & `assets/`. |
| **Java/Kotlin + native libs** | `classes*.dex` + `lib/*/*.so` (no engine signature) | Depends | **`WARN_HARD_DEMAKE`** | `jadx` first: if the `.so` files are only SDKs (crash reporting, ads), treat as PASS; if gameplay is in the `.so`, reject. |
| **Native NDK only** | `lib/*/*.so`, no `classes*.dex`, no scripts | None | **`REJECT_INFEASIBLE_NATIVE_3D`** | Stop early. |

Any PASS candidate is downgraded to **`WARN_HARD_DEMAKE`** when raw images+audio exceed `24 MB` or `500` images. Split bundles (`.xapk`, `.apks`, `.apkm`) and ZIPs wrapping an `.apk`/`.ipa` are scanned one level deep; `.aab` is scanned directly (`base/dex/`, `base/lib/`, `base/assets/`). `.obb` expansion files are counted but not opened.

---

## 2. Extractor Commands

`.apk`, `.aab`, `.xapk`, `.apks` and `.ipa` are all standard ZIP archives (`.ipa` stores the app under `Payload/<AppName>.app/`). Quote every `unzip` member pattern so the shell does not expand it; Info-ZIP's `*` also matches across `/`.

### Bundles (`.xapk` / `.apks` / `.aab`)
```bash
# XAPK / APKS: pull the base + ABI split APKs out first, then treat each as an .apk
unzip -q game.xapk '*.apk' -d work/apks            # XAPK: <package>.apk + config.<abi>.apk
unzip -q game.apks 'splits/*.apk' -d work/apks     # bundletool APKS: splits/base-master.apk, ...
# AAB: modules are plain directories (base/dex, base/lib, base/assets, base/res)
unzip -q game.aab 'base/*' -d work/aab
```

### Android Java / Kotlin / LibGDX (`.apk`)
```bash
# Decompile Dalvik bytecode into readable Java (--deobf renames obfuscated a/b/c symbols)
jadx --deobf -d work/decompiled_java game.apk

# Decode AndroidManifest.xml, layouts, strings.xml, and smali
apktool d -f game.apk -o work/apktool_out
```
- **What to inspect first:** `AndroidManifest.xml` (launch `Activity`, orientation lock), `res/values/strings.xml`, main `GameView`/`Screen` classes, and asset loaders under `assets/`.

### Unity Mono (`.apk` / legacy `.ipa`)
```bash
# Extract Managed DLLs (Android: assets/bin/Data/Managed/, iOS: Payload/*.app/Data/Managed/)
unzip -q game.apk 'assets/bin/Data/Managed/*.dll' -d work/managed

# Decompile C# game logic into a .csproj (-r lets ILSpy resolve UnityEngine*.dll references)
ilspycmd -p -o work/decompiled_cs -r work/managed/assets/bin/Data/Managed \
  work/managed/assets/bin/Data/Managed/Assembly-CSharp.dll
```
- **What to inspect first:** `PlayerController`, `GameManager`, `EnemyAI`, `UIManager`, and `SaveSystem` (`PlayerPrefs` / JSON schemas).
- **Assets:** open the APK (or `assets/bin/Data/`) in **AssetRipper** (GUI) and export `Texture2D`, `Sprite`, `AudioClip`, `TextAsset`.

### Unity IL2CPP (`WARN_HARD_DEMAKE`, clean-room only)
```bash
unzip -q game.apk 'lib/arm64-v8a/libil2cpp.so' 'assets/bin/Data/Managed/Metadata/global-metadata.dat' -d work/il2cpp
# Il2CppDumper <executable-file> <global-metadata> <output-directory>
#   (Windows: Il2CppDumper.exe ...; Linux/macOS: dotnet Il2CppDumper.dll ...)
Il2CppDumper work/il2cpp/lib/arm64-v8a/libil2cpp.so \
  work/il2cpp/assets/bin/Data/Managed/Metadata/global-metadata.dat work/il2cpp_dump
```
- Produces `dump.cs` + `DummyDll/` (type/field/method signatures, **no method bodies**). Use it only to name data structures; reimplement gameplay from observed behaviour and extracted data. For iOS the executable is `Payload/*.app/Frameworks/UnityFramework.framework/UnityFramework` (must be a decrypted build).

### Godot (`WARN_HARD_DEMAKE`)
```bash
unzip -q game.apk 'assets/*.pck' -d work/raw
gdre_tools --headless --recover=work/raw/assets/game.pck --output=work/godot_project
# (older GDRE Tools releases spell the output flag --output-dir=)
```

### React Native / Flutter (`WARN_HARD_DEMAKE`)
```bash
unzip -q game.apk 'assets/index.android.bundle' -d work/rn
hbc-decompiler work/rn/assets/index.android.bundle work/rn/decompiled.js   # only if Hermes bytecode (hermes-dec)
unzip -q game.apk 'assets/flutter_assets/*' -d work/flutter                # Flutter: assets only, Dart AOT is not decompilable
```

### LÖVE2D / RPG Maker / Cocos Lua-JS / HTML5 (raw ZIP assets)
```bash
unzip -q game.apk 'assets/*' -d work/raw_assets
# Or for .ipa:
unzip -q game.ipa 'Payload/*.app/*' -d work/raw_assets
# LÖVE: the game itself is a nested ZIP
unzip -q work/raw_assets/assets/game.love -d work/love_src
```
- For RPG Maker MV/MZ: parse `www/data/{Actors,Classes,Enemies,Items,MapInfos,MapXXX,Skills,System}.json` directly into `const`/`constexpr` C++20 data tables in ROM `.rodata`.

---

## 3. Asset Downscaling Rules (`1080p`/`720p` -> GBA `240x160`)

Mobile games routinely ship `1280x720`, `1920x1080`, or portrait `1080x1920` textures that far exceed GBA's **96 KB VRAM** and **32 MB ROM**. Apply these strict rules before handing assets to [prepare_gba_assets.py](../../jar-to-gba-port/resources/prepare_gba_assets.py):

1. **Resolution & Camera Mapping (`GbaDisplay`):**
   - **Landscape 16:9 (`1280x720`, `1920x1080`):** Fit by width — scale `min(240/W, 160/H)`, i.e. `~0.19x` for `1280x720` and `0.125x` for `1920x1080` (both -> `240x135`, letterboxed to `240x160`; when using `prepare_gba_assets.py --resize-mode fit`, always pass `--source-res WxH`) — or keep a larger world (`--resize-mode none`) and use `PanCamera` over a `256x256` / `512x256` Mode 0 tilemap.
   - **Portrait 9:16 (`480x800`, `1080x1920`):** Re-layout HUD bars onto the left/right edges of `240x160` (`48px` side HUD + `192x160` playfield), or use `GbaDisplay::init(srcW, srcH, ViewportMode::PanCamera)` for vertical scrolling stages.
2. **Sprite Size & OAM Rules:**
   - Downscale characters/enemies to legal `bn::sprite_shape_size` dimensions (`8x8`–`64x64`, typically **`16x16`**, **`16x32`**, **`32x32`**, or **`64x64`**; never oversized `256x256` mobile sprites). `prepare_gba_assets.py` pads single sprites to the smallest containing legal shape (or slices sheets via `--sprite-frame GLOB=WxH`).
   - Use **nearest-neighbor** resizing for pixel art; for smooth HD vector/painted art, resize + posterize cleanly to **15 visible colors + index `0` transparent (`#FF00FF`)** (`4bpp`).
   - Strip redundant animation frames (e.g., 24-frame 60fps mobile spine/tween animations -> 4–6 crisp keyframe sprites).
3. **Tilemap Reuse:**
   - Deduplicate `8x8` background tiles (with H/V-flip reuse); Butano `regular_bg` canvases must be multiples of `256x256` (`prepare_gba_assets.py` pads them automatically, setting `"big": true` above `512`). A Mode 0 regular BG can address at most **1024 unique tiles** (10-bit tile index; `1024 x 32 B = 32 KB` at 4bpp), and all BG tiles **plus** tilemaps share the **64 KB BG VRAM**. Split multi-layer parallax into max 2–3 Mode 0 `regular_bg_ptr` layers.
4. **Audio Compression & Budget:**
   - Keep only essential SFX (`<= 20–40` short clips), converted to **mono, 8-bit PCM, 16000 Hz** `.wav` (default Butano mixing rate; `--sample-rate 22050` for higher quality).
   - Transcribe or replace multi-MB `.mp3`/`.ogg` voice lines and streamed BGM with compact `.mod`/`.xm`/`.s3m`/`.it` tracker modules for Maxmod.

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
