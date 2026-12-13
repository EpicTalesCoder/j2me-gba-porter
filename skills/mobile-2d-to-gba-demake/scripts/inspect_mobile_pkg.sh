#!/usr/bin/env bash
# Inspects an Android (.apk) or iOS (.ipa) archive and outputs a Feasibility Gate
# verdict for demaking onto the shared GBA (Butano C++20) Backend.
set -euo pipefail

usage() {
  cat <<'EOF'
Usage: inspect_mobile_pkg.sh [--strict] <path/to/game.apk|game.ipa>

Inspects mobile package contents via `unzip -l` without full extraction, detects
runtime/engine signatures, counts textures/audio/3D/script assets, and prints a
Feasibility Gate verdict:
  - PASS_2D_READABLE
  - WARN_HARD_DEMAKE
  - REJECT_INFEASIBLE_NATIVE_3D

Options:
  --strict   Exit with code 2 when verdict is REJECT_INFEASIBLE_NATIVE_3D
  -h, --help Show this help message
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
    -*)
      echo "Error: Unknown option '$1'" >&2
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

if [[ ! -f "$PKG_PATH" ]]; then
  echo "Error: File not found: $PKG_PATH" >&2
  exit 1
fi

if ! command -v unzip >/dev/null 2>&1; then
  echo "Error: 'unzip' is required but not installed." >&2
  exit 1
fi

EXT_LOWER="$(printf '%s' "${PKG_PATH##*.}" | tr '[:upper:]' '[:lower:]')"
if [[ "$EXT_LOWER" != "apk" && "$EXT_LOWER" != "ipa" ]]; then
  echo "Warning: Expected .apk or .ipa extension, got '.$EXT_LOWER' (attempting ZIP inspection)." >&2
fi

PKG_TYPE="UNKNOWN"
if [[ "$EXT_LOWER" == "apk" ]]; then
  PKG_TYPE="Android APK"
elif [[ "$EXT_LOWER" == "ipa" ]]; then
  PKG_TYPE="iOS IPA"
fi

UNZIP_LIST=""
if ! UNZIP_LIST="$(unzip -l "$PKG_PATH" 2>/dev/null)"; then
  echo "Error: Failed to read '$PKG_PATH' as a valid ZIP/APK/IPA archive." >&2
  exit 1
fi

# Parse unzip -l output in a single awk pass for speed and space-safe paths.
REPORT="$(printf '%s\n' "$UNZIP_LIST" | awk -v pkg_type="$PKG_TYPE" '
BEGIN {
  in_rows = 0
  total_files = 0
  total_bytes = 0

  img_count = 0; img_bytes = 0
  audio_count = 0; audio_bytes = 0
  model3d_count = 0; model3d_bytes = 0
  video_count = 0; video_bytes = 0

  dex_count = 0
  dll_count = 0
  lua_count = 0
  gd_count = 0
  js_count = 0
  so_count = 0
  pck_count = 0
  pak_count = 0
  json_count = 0

  has_assembly_csharp = 0
  has_il2cpp = 0
  has_global_metadata = 0
  has_unity_framework = 0
  has_love_sig = 0
  has_rpg_maker = 0
  has_godot_sig = 0
  has_unreal_sig = 0
  has_libgdx = 0
  has_cocos = 0
  has_ios_payload = 0
  has_swift = 0
  has_metallib = 0
  has_ads_or_iap = 0
}
/^[- ]+$/ {
  if (in_rows == 0) {
    in_rows = 1
    next
  } else {
    in_rows = 0
    next
  }
}
in_rows == 1 && NF >= 4 {
  sz = $1 + 0
  # Rebuild path from field 4 onward to preserve spaces
  path = $4
  for (i = 5; i <= NF; i++) {
    path = path " " $i
  }
  lpath = tolower(path)

  # Skip directory entries
  if (substr(lpath, length(lpath), 1) == "/") next

  total_files++
  total_bytes += sz

  # Container / SDK / Engine signatures
  if (lpath ~ /^payload\/[^\/]+\.app\//) has_ios_payload = 1
  if (lpath ~ /libswiftcore\.dylib/) has_swift = 1
  if (lpath ~ /assembly-csharp\.dll$/) has_assembly_csharp = 1
  if (lpath ~ /libil2cpp\.so$/ || lpath ~ /unityframework\.framework/) has_il2cpp = 1
  if (lpath ~ /unityframework\.framework/) has_unity_framework = 1
  if (lpath ~ /global-metadata\.dat$/) has_global_metadata = 1
  if (lpath ~ /(^|\/)(main|conf)\.lua$/ || lpath ~ /\.love$/ || lpath ~ /liblove\.so$/) has_love_sig = 1
  if (lpath ~ /www\/data\/system\.json$/ || lpath ~ /www\/js\/rpg_(core|managers|objects)\.js$/) has_rpg_maker = 1
  if (lpath ~ /libgodot.*\.so$/ || lpath ~ /\.pck$/ || lpath ~ /project\.binary$/) has_godot_sig = 1
  if (lpath ~ /lib(ue4|unreal).*\.so$/) has_unreal_sig = 1
  if (lpath ~ /libgdx.*\.so$/) has_libgdx = 1
  if (lpath ~ /libcocos.*\.so$/) has_cocos = 1
  if (lpath ~ /(admob|unityads|applovin|ironsource|billing|play\.core|facebook|firebase)/) has_ads_or_iap = 1

  # Extension classification
  ext = ""
  if (match(lpath, /\.[^\/.]+$/)) {
    ext = substr(lpath, RSTART + 1, RLENGTH - 1)
  }

  if (ext ~ /^(png|jpg|jpeg|webp|bmp|tga|gif|ktx|astc|pvr|dds)$/) {
    img_count++; img_bytes += sz
  } else if (ext ~ /^(wav|ogg|mp3|m4a|aac|flac|mid|midi|mod|xm|it|s3m)$/) {
    audio_count++; audio_bytes += sz
  } else if (ext ~ /^(obj|fbx|glb|gltf|dae|3ds|blend|mesh|metallib|spv|shader|cginc|hlsl|glsl|frag|vert)$/) {
    model3d_count++; model3d_bytes += sz
    if (ext == "metallib") has_metallib = 1
  } else if (ext ~ /^(mp4|mov|webm|avi|mkv)$/) {
    video_count++; video_bytes += sz
  }

  if (ext == "dex") dex_count++
  else if (ext == "dll") dll_count++
  else if (ext == "lua") lua_count++
  else if (ext == "gd" || ext == "tscn") gd_count++
  else if (ext == "js") js_count++
  else if (ext == "so") so_count++
  else if (ext == "pck") pck_count++
  else if (ext == "pak") pak_count++
  else if (ext == "json") json_count++
}
END {
  total_mb = total_bytes / 1048576.0
  img_mb = img_bytes / 1048576.0
  audio_mb = audio_bytes / 1048576.0
  model3d_mb = model3d_bytes / 1048576.0
  video_mb = video_bytes / 1048576.0

  engine = "Unknown / Custom"
  if (has_unreal_sig || pak_count > 0) engine = "Unreal Engine (Native 3D)"
  else if (has_assembly_csharp) engine = "Unity Mono (Assembly-CSharp.dll)"
  else if (has_il2cpp || has_global_metadata) engine = "Unity IL2CPP (Stripped Native)"
  else if (has_rpg_maker) engine = "RPG Maker MV/MZ (JS + JSON)"
  else if (has_love_sig || lua_count >= 3) engine = "LOVE2D / Lua"
  else if (has_godot_sig || gd_count > 0) engine = "Godot Engine"
  else if (has_libgdx && dex_count > 0) engine = "LibGDX (Java DEX + Native .so)"
  else if (has_cocos) engine = "Cocos2d-x (Native .so" (dex_count > 0 ? " + DEX" : "") ")"
  else if (dex_count > 0 && so_count > 0) engine = "Android Java/Kotlin DEX + NDK .so"
  else if (dex_count > 0) engine = "Android Java/Kotlin 2D (DEX)"
  else if (has_ios_payload) engine = "iOS Native Mach-O" (has_swift ? " (Swift)" : " (Obj-C/C++)")
  else if (so_count > 0) engine = "Android NDK Stripped Native (.so only)"

  # Feasibility Gate Decision
  verdict = "WARN_HARD_DEMAKE"
  reason = "Mixed or non-standard 2D structure; manual inspection required."
  next_step = "Inspect extracted files manually before committing to demake."

  if (has_unreal_sig || pak_count > 0 || has_metallib || model3d_count >= 3) {
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Detected 3D engine/meshes/shaders (" model3d_count " 3D/shader files, " pak_count " .pak). GBA (16.78MHz ARM7TDMI, no FPU/3D GPU) cannot port 3D titles."
    next_step = "STOP. Report infeasibility to user; do not attempt extraction or GBA port."
  } else if ((has_il2cpp || has_global_metadata) && !has_assembly_csharp) {
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Unity IL2CPP stripped native binary without readable Assembly-CSharp.dll IL."
    next_step = "STOP unless user explicitly approves a clean-room 2D demake from extracted sprites/JSON only."
  } else if (has_ios_payload && !has_assembly_csharp && !has_love_sig && !has_rpg_maker && lua_count == 0 && pck_count == 0) {
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Stripped iOS Mach-O/Swift binary with no readable scripts (Lua/JS/C# IL)."
    next_step = "STOP. No readable game logic to port; reject early."
  } else if (so_count > 0 && dex_count == 0 && !has_assembly_csharp && !has_love_sig && !has_rpg_maker && lua_count == 0 && pck_count == 0) {
    verdict = "REJECT_INFEASIBLE_NATIVE_3D"
    reason = "Stripped Android NDK .so native binary with no DEX or readable script layer."
    next_step = "STOP. No readable game logic; reject early."
  } else if (has_godot_sig || pck_count > 0) {
    verdict = "WARN_HARD_DEMAKE"
    reason = "Godot 2D detected; .pck unpacking and heavy 240x160 scene/asset reduction required."
    next_step = "Confirm scope cuts with user, unpack .pck, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  } else if (dex_count > 0 && so_count > 0 && !has_assembly_csharp && !has_love_sig && !has_rpg_maker) {
    verdict = "WARN_HARD_DEMAKE"
    reason = "Android DEX + native .so (" so_count " .so libs). Verify gameplay logic is in readable DEX rather than stripped C++ .so."
    next_step = "Run jadx on APK to verify logic readability; if stripped inside .so, reject."
  } else if ((img_bytes + audio_bytes) > 25165824 || img_count > 500) {
    verdict = "WARN_HARD_DEMAKE"
    reason = sprintf("Readable 2D (%s), but heavy HD asset load (%d images / %.1f MB images+audio) needs major downscaling for 32MB ROM & 96KB VRAM.", engine, img_count, img_mb + audio_mb)
    next_step = "Confirm asset cuts & 240x160 sprite/tile reduction in DEMAKE_SPEC.md before GBA Backend."
  } else if (has_assembly_csharp || has_love_sig || has_rpg_maker || dex_count > 0) {
    verdict = "PASS_2D_READABLE"
    reason = sprintf("Readable 2D game (%s) within practical demake scope (%d images, %.1f MB total).", engine, img_count, total_mb)
    next_step = "Proceed to Step 3: decompile/extract logic, author DEMAKE_SPEC.md, then hand off to ../jar-to-gba-port/."
  }

  printf "Container:        %s\n", (has_ios_payload && pkg_type == "UNKNOWN") ? "iOS IPA" : pkg_type
  printf "Detected Engine:  %s\n", engine
  printf "Total Files:      %d (%.2f MB uncompressed)\n", total_files, total_mb
  printf "Images/Textures:  %d (%.2f MB)\n", img_count, img_mb
  printf "Audio Files:      %d (%.2f MB)\n", audio_count, audio_mb
  printf "3D/Shader Files:  %d (%.2f MB)\n", model3d_count, model3d_mb
  printf "Video Files:      %d (%.2f MB)\n", video_count, video_mb
  printf "Code Signatures:  dex=%d dll=%d lua=%d gd/tscn=%d js=%d json=%d so=%d pck=%d pak=%d\n",
         dex_count, dll_count, lua_count, gd_count, js_count, json_count, so_count, pck_count, pak_count
  if (has_ads_or_iap) {
    printf "Bloat Hints:      Ads/IAP/Analytics SDK patterns found (must strip during demake)\n"
  }
  printf "------------------------------------------------------------\n"
  printf "FEASIBILITY_VERDICT: %s\n", verdict
  printf "REASON: %s\n", reason
  printf "NEXT:   %s\n", next_step
}
')"

echo "=== Mobile Package Inspection: $(basename "$PKG_PATH") ==="
printf '%s\n' "$REPORT"

if [[ "$STRICT" -eq 1 ]] && printf '%s\n' "$REPORT" | grep -q "^FEASIBILITY_VERDICT: REJECT_INFEASIBLE_NATIVE_3D$"; then
  exit 2
fi
