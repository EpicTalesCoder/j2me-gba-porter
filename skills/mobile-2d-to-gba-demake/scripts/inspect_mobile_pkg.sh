#!/usr/bin/env bash
# Inspects an Android (.apk/.aab/.xapk/.apks/.apkm) or iOS (.ipa) archive and outputs a
# Feasibility Gate verdict for demaking onto the shared GBA (Butano C++20) Backend.
#
# Portable: bash 3.2+ (macOS) / bash 4-5 (Linux), POSIX awk (gawk, mawk, BSD awk, busybox),
# Info-ZIP `unzip`. No python, no GNU-only flags.
set -euo pipefail

usage() {
  cat <<'EOF'
Usage: inspect_mobile_pkg.sh [--strict] [--] <path/to/game.apk|game.ipa|game.aab|game.xapk|game.apks>

Lists the mobile package with `unzip -qql` (no full extraction), detects the
runtime/engine signature, counts textures/audio/3D/shader/script assets, and
prints a Feasibility Gate verdict:
  - PASS_2D_READABLE             readable game logic (DEX, C# IL, Lua, JS); proceed
  - WARN_HARD_DEMAKE             2D-capable but compiled/packed logic or HD bloat;
                                 confirm scope cuts / clean-room demake with the user
  - REJECT_INFEASIBLE_NATIVE_3D  3D engine/meshes or stripped native code with no
                                 readable logic; stop

Bundles (.xapk/.apks/.apkm or any ZIP wrapping .apk/.ipa/.love files) are
inspected one level deep: nested .apk/.ipa/.love entries are extracted to a
temporary directory (removed on exit) and their listings merged into the report.
App Store .ipa files are FairPlay-encrypted; only a decrypted IPA you have the
rights to will decompile.

Options:
  --strict   Exit with code 2 when the verdict is REJECT_INFEASIBLE_NATIVE_3D
  -h, --help Show this help message

Exit codes:
  0  Report printed (any verdict, unless --strict and REJECT)
  1  Usage error, missing file/tool, or unreadable/corrupt/empty archive
  2  --strict was given and the verdict is REJECT_INFEASIBLE_NATIVE_3D
EOF
}

STRICT=0
PKG_PATH=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --strict)
      STRICT=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    --)
      shift
      if [[ $# -gt 0 ]]; then
        if [[ -n "$PKG_PATH" || $# -gt 1 ]]; then
          echo "Error: Expected exactly one package path." >&2
          usage >&2
          exit 1
        fi
        PKG_PATH="$1"
        shift
      fi
      ;;
    -*)
      echo "Error: Unknown option '$1' (use '--' before paths starting with '-')." >&2
      usage >&2
      exit 1
      ;;
    *)
      if [[ -n "$PKG_PATH" ]]; then
        echo "Error: Unexpected extra argument '$1'" >&2
        usage >&2
        exit 1
      fi
      PKG_PATH="$1"
      shift
      ;;
  esac
done

if [[ -z "$PKG_PATH" ]]; then
  usage >&2
  exit 1
fi

if [[ -d "$PKG_PATH" ]]; then
  echo "Error: '$PKG_PATH' is a directory; pass the .apk/.ipa archive file itself." >&2
  exit 1
fi
if [[ ! -f "$PKG_PATH" ]]; then
  echo "Error: File not found: $PKG_PATH" >&2
  exit 1
fi
if [[ ! -r "$PKG_PATH" ]]; then
  echo "Error: File not readable: $PKG_PATH" >&2
  exit 1
fi
if [[ ! -s "$PKG_PATH" ]]; then
  echo "Error: '$PKG_PATH' is empty (0 bytes), not a ZIP/APK/IPA archive." >&2
  exit 1
fi

if ! command -v unzip >/dev/null 2>&1; then
  echo "Error: 'unzip' (Info-ZIP) is required but not installed." >&2
  exit 1
fi

PKG_BASENAME="${PKG_PATH##*/}"
EXT_LOWER=""
case "$PKG_BASENAME" in
  *.*) EXT_LOWER="$(printf '%s' "${PKG_BASENAME##*.}" | tr '[:upper:]' '[:lower:]')" ;;
esac

PKG_TYPE="UNKNOWN"
case "$EXT_LOWER" in
  apk) PKG_TYPE="Android APK" ;;
  aab) PKG_TYPE="Android App Bundle (AAB)" ;;
  xapk|apks|apkm) PKG_TYPE="Android split-APK bundle (.$EXT_LOWER)" ;;
  ipa) PKG_TYPE="iOS IPA" ;;
  zip) PKG_TYPE="ZIP archive" ;;
  *)
    echo "Warning: Expected .apk/.aab/.xapk/.apks/.ipa extension, got '${EXT_LOWER:+.}${EXT_LOWER:-<none>}' (attempting ZIP inspection)." >&2
    ;;
esac

# Access the archive through a symlink with a fixed, safe name in a private temp dir so that
# paths starting with '-' are never parsed as unzip options and Info-ZIP wildcard characters
# ([ ] * ?) in the archive name are never treated as patterns.
WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/inspect_mobile_pkg.XXXXXX")"
# shellcheck disable=SC2317  # invoked via trap
cleanup() { rm -rf "$WORK_DIR"; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

case "$PKG_PATH" in
  /*) PKG_ABS="$PKG_PATH" ;;
  *)  PKG_ABS="$PWD/$PKG_PATH" ;;
esac
SAFE_PKG="$WORK_DIR/pkg.zip"
ln -s "$PKG_ABS" "$SAFE_PKG"

# `unzip -qql` prints only the member rows (no header, footer or archive comment).
# Exit codes: 0 = OK, 1 = warnings (e.g. prepended data) but listing usable,
# >= 2 = corrupt / not a zip.
list_zip() {
  local rc=0
  unzip -qql "$1" 2>/dev/null || rc=$?
  if [[ "$rc" -gt 1 ]]; then
    return "$rc"
  fi
  return 0
}

UNZIP_LIST=""
if ! UNZIP_LIST="$(list_zip "$SAFE_PKG")"; then
  echo "Error: Failed to read '$PKG_PATH' as a valid ZIP/APK/IPA archive (corrupt, truncated, or not a ZIP)." >&2
  exit 1
fi

# Shared awk row parser for `unzip -qql` output (one member per line, no header,
# footer or archive comment that could spoof rows); each row is "<size> <date> <time> <name>", where <name> may contain any spaces.
# Uses only POSIX awk features (no interval expressions, no gensub) for mawk/BSD awk.
# shellcheck disable=SC2016  # awk program, $0 etc. must not expand
AWK_PARSE='
function parse_row(   pre) {
  if (match($0, /^ *[0-9]+ +[0-9][0-9\/.-]* +[0-9][0-9]*:[0-9][0-9] +/)) {
    pre = substr($0, 1, RLENGTH)
    row_size = pre + 0
    row_path = substr($0, RLENGTH + 1)
    return 1
  }
  return 0
}
'

if [[ -z "$(printf '%s\n' "$UNZIP_LIST" | awk "$AWK_PARSE"'
parse_row() && substr(row_path, length(row_path), 1) != "/" { print "x"; exit }
')" ]]; then
  echo "Error: '$PKG_PATH' is an empty ZIP archive (no files)." >&2
  exit 1
fi

# One level of nesting: split-APK bundles (.xapk/.apks/.apkm), ZIPs wrapping an .apk/.ipa,
# and LÖVE .love game archives. Inner listings are appended so the awk pass sees them.
NESTED_NOTE=""
NESTED_ENTRIES="$(printf '%s\n' "$UNZIP_LIST" | awk "$AWK_PARSE"'
parse_row() {
  l = tolower(row_path)
  if (l ~ /\.(apk|ipa|love)$/) print row_path
}
' | head -n 64)"

NESTED_LIST_FILE="$WORK_DIR/nested_names.txt"
: > "$NESTED_LIST_FILE"
if [[ -n "$NESTED_ENTRIES" ]]; then
  n=0
  while IFS= read -r entry; do
    [[ -z "$entry" ]] && continue
    n=$((n + 1))
    inner="$WORK_DIR/nested_$n.zip"
    # Escape Info-ZIP wildcard characters in the member name.
    pattern="$(printf '%s' "$entry" | sed -e 's/\[/[[]/g' -e 's/\*/[*]/g' -e 's/?/[?]/g')"
    if unzip -p "$SAFE_PKG" "$pattern" > "$inner" 2>/dev/null && [[ -s "$inner" ]]; then
      if inner_list="$(list_zip "$inner")"; then
        UNZIP_LIST="$UNZIP_LIST
$inner_list"
        NESTED_NOTE="${NESTED_NOTE}${NESTED_NOTE:+, }$entry"
        printf '%s\n' "$entry" >> "$NESTED_LIST_FILE"
      fi
    fi
    rm -f "$inner"
  done <<EOF_NESTED
$NESTED_ENTRIES
EOF_NESTED
fi

# Single awk pass: signatures, asset classes, engine and verdict.
REPORT="$(printf '%s\n' "$UNZIP_LIST" | awk -v pkg_type="$PKG_TYPE" -v nested_note="$NESTED_NOTE" -v nested_file="$NESTED_LIST_FILE" "$AWK_PARSE"'
BEGIN {
  while ((getline nl < nested_file) > 0) {
    if (nl != "") nested_outer[nl] = 1
  }
  close(nested_file)
  total_files = 0; total_bytes = 0
  img_count = 0; img_bytes = 0
  audio_count = 0; audio_bytes = 0
  mesh_count = 0; mesh_bytes = 0
  shader_count = 0
  video_count = 0; video_bytes = 0
  dex_count = 0; dll_count = 0; lua_count = 0; luac_count = 0; gd_count = 0
  js_count = 0; jsc_count = 0; json_count = 0; so_count = 0; pck_count = 0; pak_count = 0
  apk_count = 0; obb_count = 0; enc_rpgm = 0
}
parse_row() {
  sz = row_size
  path = row_path
  lpath = tolower(path)

  # Skip directory entries
  if (substr(lpath, length(lpath), 1) == "/") next

  # Avoid double-counting outer nested archives whose inner contents were appended.
  if (path in nested_outer) {
    if (lpath ~ /\.apk$/) apk_count++
    if (lpath ~ /\.love$/) has_love = 1
    next
  }

  total_files++
  total_bytes += sz

  # Container signatures
  if (lpath ~ /^payload\/[^\/]+\.app\//) has_ios_payload = 1
  if (lpath ~ /(^|\/)androidmanifest\.xml$/) has_android_manifest = 1
  if (lpath ~ /(^|\/)bundleconfig\.pb$/) has_aab = 1
  if (lpath ~ /libswiftcore\.dylib$/ || lpath ~ /\/frameworks\/libswift[^\/]*\.dylib$/) has_swift = 1

  # Unity
  if (lpath ~ /(^|\/)assembly-csharp\.dll$/) has_assembly_csharp = 1
  if (lpath ~ /(^|\/)libil2cpp\.so$/ || lpath ~ /unityframework\.framework\//) has_il2cpp = 1
  if (lpath ~ /(^|\/)global-metadata\.dat$/) has_global_metadata = 1
  if (lpath ~ /(^|\/)libunity\.so$/ || lpath ~ /(^|\/)data\.unity3d$/ || lpath ~ /(^|\/)globalgamemanagers$/ || lpath ~ /unity default resources$/) has_unity = 1
  # Unreal: engine library or cooked .pak under Content/Paks (generic .pak files such as
  # Crosswalk/Chromium xwalk.pak or resources.pak are NOT Unreal).
  if (lpath ~ /(^|\/)lib(ue4|ue5|unreal)[^\/]*\.so$/ || lpath ~ /(^|\/)content\/paks\/[^\/]*\.pak$/ || lpath ~ /(^|\/)ue4commandline\.txt$/) has_unreal = 1
  # LÖVE: liblove.so (Android), the "love" binary/framework (iOS) or a .love game archive
  if (lpath ~ /\.love$/ || lpath ~ /(^|\/)liblove\.so$/ || lpath ~ /love\.framework\//) has_love = 1
  # RPG Maker MV (rpg_*.js) / MZ (rmmz_*.js)
  if (lpath ~ /(^|\/)js\/(rpg|rmmz)_(core|managers|objects|scenes|sprites|windows)\.js$/) has_rpg_maker = 1
  if (lpath ~ /\.(rpgmvp|rpgmvo|rpgmvm|png_|ogg_|m4a_)$/) enc_rpgm++
  if (lpath ~ /(^|\/)libgodot[^\/]*\.so$/ || lpath ~ /(^|\/)project\.binary$/ || lpath ~ /godot\.framework\//) has_godot = 1
  if (lpath ~ /(^|\/)libgdx[^\/]*\.so$/) has_libgdx = 1
  if (lpath ~ /(^|\/)libcocos[^\/]*\.so$/) has_cocos = 1
  if (lpath ~ /(^|\/)libflutter\.so$/ || lpath ~ /flutter\.framework\// || lpath ~ /(^|\/)flutter_assets\//) has_flutter = 1
  if (lpath ~ /(^|\/)libreactnativejni\.so$/ || lpath ~ /(^|\/)index\.android\.bundle$/ || lpath ~ /(^|\/)main\.jsbundle$/ || lpath ~ /react\.framework\//) has_react_native = 1
  if (lpath ~ /(^|\/)libhermes[^\/]*\.so$/ || lpath ~ /hermes\.framework\//) has_hermes = 1
  if (lpath ~ /(^|\/)libyoyo\.so$/ || lpath ~ /(^|\/)game\.(droid|ios|unx|win)$/) has_gamemaker = 1
  if (lpath ~ /(^|\/)libdmengine[^\/]*\.so$/ || lpath ~ /(^|\/)game\.(arcd|arci|dmanifest)$/) has_defold = 1
  if (lpath ~ /(^|\/)libcorona\.so$/ || lpath ~ /(^|\/)resource\.car$/) has_solar2d = 1
  if (lpath ~ /(^|\/)www\/index\.html$/) has_html5 = 1
  if (lpath ~ /(admob|unityads|applovin|ironsource|vungle|chartboost|play-services-ads|billing|firebase|crashlytics|appsflyer)/) has_ads_or_iap = 1

  # Extension classification
  ext = ""
  base = lpath
  sub(/.*\//, "", base)
  if (match(base, /\.[^.]+$/)) {
    ext = substr(base, RSTART + 1, RLENGTH - 1)
  }

  if (ext ~ /^(png|jpg|jpeg|webp|bmp|tga|gif|ktx|ktx2|astc|pvr|pkm|dds|rpgmvp|png_)$/) {
    img_count++; img_bytes += sz
  } else if (ext ~ /^(wav|ogg|mp3|m4a|aac|flac|opus|mid|midi|mod|xm|it|s3m|rpgmvo|rpgmvm|ogg_|m4a_)$/) {
    audio_count++; audio_bytes += sz
  } else if (ext ~ /^(obj|fbx|glb|gltf|dae|3ds|blend|g3db|g3dj|usdz|scn|md2|md3|ms3d|b3d|x3d)$/) {
    mesh_count++; mesh_bytes += sz
  } else if (ext ~ /^(metallib|spv|shader|cginc|hlsl|glsl|frag|vert|fsh|vsh)$/) {
    shader_count++
  } else if (ext ~ /^(mp4|mov|webm|avi|mkv|m4v)$/) {
    video_count++; video_bytes += sz
  }

  if (ext == "dex") dex_count++
  else if (ext == "dll") dll_count++
  else if (ext == "lua") lua_count++
  else if (ext == "luac") luac_count++
  else if (ext == "gd" || ext == "gdc" || ext == "tscn") gd_count++
  else if (ext == "js") js_count++
  else if (ext == "jsc") jsc_count++
  else if (ext == "so") so_count++
  else if (ext == "pck") pck_count++
  else if (ext == "pak") pak_count++
  else if (ext == "json") json_count++
  else if (ext == "apk") apk_count++
  else if (ext == "obb") obb_count++
}
END {
  total_mb = total_bytes / 1048576.0
  img_mb = img_bytes / 1048576.0
  audio_mb = audio_bytes / 1048576.0
  mesh_mb = mesh_bytes / 1048576.0
  video_mb = video_bytes / 1048576.0
  if (has_godot == 0 && pck_count > 0 && !has_unity && !has_il2cpp && !has_unreal) has_godot = 1
  native_engine_hint = (has_unity || has_il2cpp || has_cocos || has_godot || has_flutter || has_react_native || has_gamemaker || has_defold || has_solar2d || has_love || has_libgdx)

  engine = "Unknown / Custom"
  verdict = "WARN_HARD_DEMAKE"
  reason = "Mixed or non-standard structure; no known engine signature found."
  next_step = "Extract with unzip and inspect manually before committing to a demake."
  pass_candidate = 0

  if (has_unreal) {
    engine = "Unreal Engine (native 3D)"
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Unreal Engine runtime/cooked .pak detected. GBA (16.78 MHz ARM7TDMI, no FPU/3D GPU) cannot run 3D titles."
    next_step = "STOP. Report infeasibility to the user; do not attempt extraction or a GBA port."
  } else if (mesh_count >= 3) {
    engine = "3D content (" mesh_count " mesh/scene files)"
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = sprintf("Detected %d 3D mesh/scene files (%.1f MB). GBA has no 3D GPU/FPU.", mesh_count, mesh_mb)
    next_step = "STOP. Report infeasibility to the user; do not attempt extraction or a GBA port."
  } else if (has_assembly_csharp) {
    engine = "Unity Mono (Assembly-CSharp.dll)"
    pass_candidate = 1
    reason_pass = "Unity Mono C# IL is decompilable (ilspycmd)."
    next_hint = " Confirm the Unity project is 2D (SpriteRenderer/Tilemap/Rigidbody2D in the decompiled C#) - 3D Unity scenes are not visible in the file list."
  } else if (has_il2cpp || has_global_metadata) {
    engine = "Unity IL2CPP (native ARM code)"
    if (has_global_metadata) {
      verdict = "WARN_HARD_DEMAKE"
      reason = "Unity IL2CPP: C# compiled to native code; only type/method names are recoverable (Il2CppDumper + global-metadata.dat). Gameplay must be clean-room reimplemented from extracted 2D assets/data tables."
      next_step = "Ask the user to approve a clean-room 2D demake; recover signatures with Il2CppDumper and assets with AssetRipper, confirm the game is 2D, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
    } else {
      verdict = "REJECT_INFEASIBLE_NATIVE_3D"
      reason = "Unity IL2CPP native binary without a readable global-metadata.dat (missing, renamed or encrypted) - no recoverable game logic."
      next_step = "STOP. Report infeasibility unless the user explicitly requests a clean-room demake from assets alone."
    }
  } else if (has_unity) {
    engine = "Unity (scripting backend not identified)"
    reason = "Unity runtime found, but neither Assembly-CSharp.dll nor IL2CPP metadata is visible."
    next_step = "Check for split APKs/OBB (inspect the .xapk/.apks bundle) before deciding."
  } else if (has_rpg_maker) {
    engine = "RPG Maker MV/MZ (JS + JSON)"
    pass_candidate = 1
    reason_pass = "RPG Maker data (www/data/*.json) and JS are directly readable."
    if (enc_rpgm > 0) next_hint = sprintf(" %d encrypted assets (.rpgmvp/.png_/.ogg_) need decrypting with the key from www/data/System.json (encryptionKey) first.", enc_rpgm)
  } else if (has_love) {
    engine = "LOVE2D / Lua"
    pass_candidate = 1
    reason_pass = "LOVE .love archive is a plain ZIP of Lua source + assets."
  } else if (has_cocos) {
    if (luac_count > 0 || jsc_count > 0) {
      engine = "Cocos2d-x (compiled/encrypted " (luac_count > 0 ? ".luac" : ".jsc") " scripts)"
      reason = "Cocos2d-x with compiled/XXTEA-encrypted scripts; the key must be recovered from the native .so before logic is readable."
      next_step = "Confirm with the user; decrypt scripts only if you have the rights, else clean-room demake from assets. Author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
    } else if (lua_count > 0 || js_count > 0) {
      engine = "Cocos2d-x (" (lua_count > 0 ? "Lua" : "JS") " scripts)"
      pass_candidate = 1
      reason_pass = "Cocos2d-x game logic shipped as plain Lua/JS scripts."
    } else {
      engine = "Cocos2d-x C++ (native .so)"
      reason = "Cocos2d-x C++: gameplay is compiled into libcocos2dcpp.so; assets (png/plist/tmx/json) are readable but logic must be clean-room reimplemented."
      next_step = "Confirm a clean-room demake + scope cuts with the user, extract assets, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
    }
  } else if (has_godot) {
    engine = "Godot Engine (.pck)"
    reason = "Godot detected; .pck must be unpacked (gdsdecomp/GDRE Tools) and scenes/assets heavily reduced for 240x160. Confirm the project is 2D."
    next_step = "Confirm scope cuts with the user, unpack .pck, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (has_gamemaker) {
    engine = "GameMaker (game.droid/libyoyo.so)"
    reason = "GameMaker data file found; VM bytecode builds are readable with UndertaleModTool, YYC builds are native (clean-room only)."
    next_step = "Open game.droid in UndertaleModTool; if code is present, confirm scope cuts, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (has_defold || has_solar2d) {
    engine = has_defold ? "Defold (Lua bytecode in game.arcd)" : "Solar2D/Corona (compiled Lua in resource.car)"
    reason = "2D engine with packed/compiled Lua; logic recovery is partial at best."
    next_step = "Confirm a clean-room demake with the user, extract assets, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (has_flutter) {
    engine = "Flutter (Dart AOT in libapp.so / App.framework)"
    reason = "Flutter: Dart compiled AOT to native code (not decompilable to source); only flutter_assets/ are readable. Clean-room demake only."
    next_step = "Confirm a clean-room demake with the user, extract flutter_assets/, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (has_react_native) {
    engine = "React Native" (has_hermes ? " (Hermes bytecode bundle)" : " (JS bundle)")
    reason = has_hermes ? "React Native with Hermes: index.android.bundle is Hermes bytecode (needs hermes-dec); UI-framework app, rarely a game." : "React Native JS bundle is readable (minified); UI-framework app, rarely a game."
    next_step = "Confirm with the user that this is a 2D game worth demaking; beautify/decompile the bundle, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (has_html5) {
    engine = "HTML5 / Cordova (www/*.js)"
    pass_candidate = 1
    reason_pass = "HTML5 game logic in www/ JavaScript is directly readable."
  } else if (has_libgdx && dex_count > 0) {
    engine = "LibGDX (Java DEX + native backend)"
    pass_candidate = 1
    reason_pass = "LibGDX game logic is Java bytecode in DEX (jadx); libgdx.so is only the engine backend."
  } else if (has_ios_payload) {
    engine = "iOS Native Mach-O" (has_swift ? " (Swift)" : " (Obj-C/C++/Swift)")
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Stripped (and usually FairPlay-encrypted) iOS Mach-O binary with no readable script layer (Lua/JS/C# IL)."
    next_step = "STOP. No readable game logic to port; reject early."
  } else if (dex_count > 0 && so_count == 0) {
    engine = "Android Java/Kotlin (DEX)"
    pass_candidate = 1
    reason_pass = "Java/Kotlin DEX bytecode is decompilable (jadx/apktool)."
  } else if (dex_count > 0 && so_count > 0) {
    engine = "Android Java/Kotlin DEX + NDK .so"
    reason = "Android DEX + " so_count " native .so libs. Verify gameplay logic is in readable DEX rather than stripped C++ .so."
    next_step = "Run jadx on the APK; if game logic lives in DEX (and .so files are only SDKs), treat as PASS; if it is inside the .so, reject."
  } else if (so_count > 0) {
    engine = "Android NDK native (.so only)"
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Stripped Android NDK .so native binary with no DEX or readable script layer."
    next_step = "STOP. No readable game logic; reject early."
  } else if (lua_count >= 3 || js_count >= 3) {
    engine = "Script-based (" (lua_count >= 3 ? "Lua" : "JS") ", engine not identified)"
    reason = "Readable scripts found but the host engine is unknown."
    next_step = "Inspect the scripts to confirm they hold the game logic, then decide PASS/REJECT with the user."
  }

  if (pass_candidate) {
    if ((img_bytes + audio_bytes) > 25165824 || img_count > 500) {
      verdict = "WARN_HARD_DEMAKE"
      reason = sprintf("%s Heavy HD asset load (%d images / %.1f MB images+audio) needs major downscaling for 32 MB ROM & 96 KB VRAM.", reason_pass, img_count, img_mb + audio_mb)
      next_step = "Confirm asset cuts & 240x160 sprite/tile reduction in DEMAKE_SPEC.md before the GBA Backend." next_hint
    } else {
      verdict = "PASS_2D_READABLE"
      reason = sprintf("%s Within practical demake scope (%d images, %.1f MB total).", reason_pass, img_count, total_mb)
      next_step = "Proceed to Step 3: decompile/extract logic, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/." next_hint
    }
  }

  container = pkg_type
  if (container == "UNKNOWN" || container == "ZIP archive") {
    if (has_ios_payload) container = "iOS IPA (by layout)"
    else if (has_aab) container = "Android App Bundle (by layout)"
    else if (apk_count > 0 && nested_note != "") container = "ZIP wrapping APK(s)"
    else if (has_android_manifest) container = "Android APK (by layout)"
  }

  printf "Container:        %s\n", container
  if (nested_note != "") printf "Nested Inspected: %s\n", nested_note
  printf "Detected Engine:  %s\n", engine
  printf "Total Files:      %d (%.2f MB uncompressed)\n", total_files, total_mb
  printf "Images/Textures:  %d (%.2f MB)\n", img_count, img_mb
  printf "Audio Files:      %d (%.2f MB)\n", audio_count, audio_mb
  printf "3D Mesh Files:    %d (%.2f MB)\n", mesh_count, mesh_mb
  printf "Shader Files:     %d\n", shader_count
  printf "Video Files:      %d (%.2f MB)\n", video_count, video_mb
  printf "Code Signatures:  dex=%d dll=%d lua=%d luac=%d gd/tscn=%d js=%d jsc=%d json=%d so=%d pck=%d pak=%d obb=%d\n", dex_count, dll_count, lua_count, luac_count, gd_count, js_count, jsc_count, json_count, so_count, pck_count, pak_count, obb_count
  if (obb_count > 0) {
    printf "Expansion Files:  %d .obb (not inspected; may hold extra assets)\n", obb_count
  }
  if (has_ads_or_iap) {
    printf "Bloat Hints:      Ads/IAP/Analytics SDK patterns found (must strip during demake)\n"
  }
  printf "------------------------------------------------------------\n"
  printf "FEASIBILITY_VERDICT: %s\n", verdict
  printf "REASON: %s\n", reason
  printf "NEXT:   %s\n", next_step
}
')"

echo "=== Mobile Package Inspection: $PKG_BASENAME ==="
printf '%s\n' "$REPORT"

case "$REPORT" in
  *"FEASIBILITY_VERDICT: REJECT_INFEASIBLE_NATIVE_3D"*)
    if [[ "$STRICT" -eq 1 ]]; then
      exit 2
    fi
    ;;
esac
exit 0
