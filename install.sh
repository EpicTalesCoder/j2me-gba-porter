#!/usr/bin/env bash
set -euo pipefail

# Installer for j2me-gba-porter (Plugin, standalone Skills + Rules, Workspace, or Cloud Personal Skills bundle)
# Usage:
#   ./install.sh [--plugin | --skills | --workspace <dir> | --cloud-bundle <dir>] [--dry-run]

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="plugin"
WORKSPACE_DIR=""
CLOUD_BUNDLE_DIR=""
DRY_RUN=0

usage() {
    echo "Usage: $0 [--plugin | --skills | --workspace <dir> | --cloud-bundle <dir>] [--dry-run]"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --plugin)
            MODE="plugin"
            shift
            ;;
        --skills)
            MODE="skills"
            shift
            ;;
        --workspace)
            MODE="workspace"
            WORKSPACE_DIR="${2:-}"
            if [ -z "$WORKSPACE_DIR" ] || [[ "$WORKSPACE_DIR" == -* ]]; then
                echo "Error: --workspace requires a directory path" >&2
                usage >&2
                exit 1
            fi
            shift 2
            ;;
        --cloud-bundle)
            MODE="cloud-bundle"
            CLOUD_BUNDLE_DIR="${2:-}"
            if [ -z "$CLOUD_BUNDLE_DIR" ] || [[ "$CLOUD_BUNDLE_DIR" == -* ]]; then
                echo "Error: --cloud-bundle requires a directory path" >&2
                usage >&2
                exit 1
            fi
            shift 2
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

resolve_abs_path() {
    local p="$1"
    local suffix=""
    while [ ! -d "$p" ]; do
        local base parent
        base="$(basename "$p")"
        parent="$(dirname "$p")"
        if [ "$parent" = "$p" ]; then
            break
        fi
        suffix="/${base}${suffix}"
        p="$parent"
    done
    local root
    root="$(cd "$p" && pwd -P)"
    if [ "$root" = "/" ]; then
        echo "${suffix:-/}"
    else
        echo "${root}${suffix}"
    fi
}

install_dir() {
    local src="$1"
    local dst="$2"
    if [ ! -d "$src" ]; then
        echo "Error: source directory not found: $src" >&2
        exit 1
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] Copy $src -> $dst"
        return 0
    fi
    local src_abs dst_abs
    src_abs="$(cd "$src" && pwd -P)"
    dst_abs="$(resolve_abs_path "$dst")"
    # Never delete the source tree (e.g. running ./install.sh from the installed copy itself).
    if [ "$src_abs" = "$dst_abs" ]; then
        echo "[SKIP] Source is already the install target: $dst_abs"
        return 0
    fi
    case "$src_abs/" in
        "$dst_abs/"*)
            echo "Error: source $src_abs is inside the install target $dst_abs" >&2
            exit 1
            ;;
    esac
    case "$dst_abs/" in
        "$src_abs/"*)
            echo "Error: install target $dst_abs is inside the source tree $src_abs" >&2
            exit 1
            ;;
    esac
    mkdir -p "$(dirname "$dst")"
    rm -rf "$dst"
    cp -R "$src" "$dst"
    # Strip VCS metadata and OS/Python junk from the installed copy.
    rm -rf "$dst/.git"
    find "$dst" \( -name ".DS_Store" -o -name "__pycache__" -o -name "*.pyc" \) -prune -exec rm -rf {} + 2>/dev/null || true
    find "$dst" \( -name "*.sh" -o -name "*.py" \) -type f -exec chmod 0755 {} + 2>/dev/null || true
    echo "[OK] Installed: $dst"
}

install_file() {
    local src="$1"
    local dst="$2"
    if [ ! -f "$src" ]; then
        echo "Error: source file not found: $src" >&2
        exit 1
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] Copy $src -> $dst"
        return 0
    fi
    if [ -d "$dst" ]; then
        echo "Error: install target is a directory: $dst" >&2
        exit 1
    fi
    local src_abs dst_abs
    src_abs="$(resolve_abs_path "$src")"
    dst_abs="$(resolve_abs_path "$dst")"
    if [ "$src_abs" = "$dst_abs" ] || [ "$src" -ef "$dst" ]; then
        echo "[SKIP] Source is already the install target: $dst_abs"
        return 0
    fi
    mkdir -p "$(dirname "$dst")"
    rm -f "$dst"
    cp "$src" "$dst"
    chmod 0644 "$dst"
    echo "[OK] Installed: $dst"
}

SKILLS=(
    "jar-to-gba-port"
    "gba-port-qa-debug"
    "mobile-2d-to-gba-demake"
)

RULES=(
    "strict-1to1-fidelity.md"
)

if [ "$MODE" = "plugin" ]; then
    for rule in "${RULES[@]}"; do
        if [ ! -f "$SCRIPT_DIR/rules/$rule" ]; then
            echo "Error: required bundled rule not found: $SCRIPT_DIR/rules/$rule" >&2
            exit 1
        fi
    done
    PLUGIN_DST="${HOME}/.gemini/config/plugins/j2me-gba-porter"
    install_dir "$SCRIPT_DIR" "$PLUGIN_DST"
    if [ "$DRY_RUN" -eq 0 ] && [ "$(cd "$SCRIPT_DIR" && pwd -P)" != "$(resolve_abs_path "$PLUGIN_DST")" ]; then
        rm -rf "$PLUGIN_DST/.agents"
    fi
elif [ "$MODE" = "skills" ]; then
    for skill in "${SKILLS[@]}"; do
        install_dir "$SCRIPT_DIR/skills/$skill" "${HOME}/.gemini/config/skills/$skill"
    done
    for rule in "${RULES[@]}"; do
        install_file "$SCRIPT_DIR/rules/$rule" "${HOME}/.gemini/config/rules/$rule"
    done
elif [ "$MODE" = "workspace" ]; then
    for skill in "${SKILLS[@]}"; do
        install_dir "$SCRIPT_DIR/skills/$skill" "$WORKSPACE_DIR/.agents/skills/$skill"
    done
    for rule in "${RULES[@]}"; do
        install_file "$SCRIPT_DIR/rules/$rule" "$WORKSPACE_DIR/.agents/rules/$rule"
    done
elif [ "$MODE" = "cloud-bundle" ]; then
    for skill in "${SKILLS[@]}"; do
        dst_skill="$CLOUD_BUNDLE_DIR/$skill"
        if [ "$DRY_RUN" -eq 0 ] && [ "$(cd "$SCRIPT_DIR/skills/$skill" && pwd -P)" = "$(resolve_abs_path "$dst_skill")" ]; then
            echo "Error: --cloud-bundle target cannot be the source skills directory: $dst_skill" >&2
            exit 1
        fi
        install_dir "$SCRIPT_DIR/skills/$skill" "$dst_skill"
        if [ "$skill" = "jar-to-gba-port" ]; then
            check_root="$SCRIPT_DIR/skills/$skill"
            [ "$DRY_RUN" -eq 0 ] && check_root="$dst_skill"
            for req_file in \
                "references/strict-1to1-fidelity-rules.md" \
                "references/port-audit-manifest-schema.md" \
                "scripts/verify_port_fidelity.py" \
                "resources/qa/test_parity_template.cpp"; do
                if [ ! -f "$check_root/$req_file" ]; then
                    echo "Error: cloud bundle missing required fidelity file: $check_root/$req_file" >&2
                    exit 1
                fi
            done
        fi
        if [ "$DRY_RUN" -eq 0 ]; then
            # Omit bundled decompiler JARs (> 2 MiB limit for Cloud Personal Skills);
            # decompile_jar.sh auto-downloads & SHA-256 verifies them on first run.
            rm -f "$dst_skill/scripts/vineflower-1.12.0.jar" "$dst_skill/scripts/cfr-0.152.jar"
            size_kb="$(du -sk "$dst_skill" | awk '{print $1}')"
            file_count="$(find "$dst_skill" -type f | wc -l | tr -d ' ')"
            if [ "$size_kb" -ge 2048 ] || [ "$file_count" -gt 100 ]; then
                echo "Error: $skill exceeds Cloud Personal Skill limits (${size_kb} KiB, ${file_count} files; max 2048 KiB / 100 files)" >&2
                exit 1
            fi
            echo "  [CLOUD-OK] $skill -> ${size_kb} KiB, ${file_count} files (ready for Customizations > Skills > + Add Skill)"
        else
            echo "  [DRY-RUN] Strip vineflower-1.12.0.jar & cfr-0.152.jar from $dst_skill (< 2 MiB Cloud Personal Skill)"
        fi
    done
fi

echo ""
echo "--- Checking host prerequisites ---"
# devkitPro tools (and Ubuntu's /usr/games/mgba from mgba-sdl) often live outside default PATH.
CHECK_PATH="$PATH:/usr/games"
[ -n "${DEVKITARM:-}" ] && CHECK_PATH="${DEVKITARM}/bin:${CHECK_PATH}"
CHECK_PATH="${DEVKITPRO:-/opt/devkitpro}/tools/bin:${CHECK_PATH}"
check_cmd() {
    local label="$1"; shift
    local c
    for c in "$@"; do
        [ -n "$c" ] || continue
        if PATH="$CHECK_PATH" command -v "$c" >/dev/null 2>&1; then
            echo "  [OK] $c -> $(PATH="$CHECK_PATH" command -v "$c")"
            return 0
        fi
    done
    echo "  [MISSING] $* ($label)"
}
check_cmd "devkitARM, gói gba-dev" arm-none-eabi-g++
check_cmd "devkitARM, gói gba-dev" arm-none-eabi-size
check_cmd "devkitPro tools, gói gba-dev" grit
check_cmd "devkitPro tools, gói gba-dev" mmutil
check_cmd "devkitPro tools, gói gba-dev" gbafix
check_cmd "GNU make" make
check_cmd "Python 3 cho Butano asset tools và script Phase 2" python3
check_cmd "g++ host cho --host-tests" g++
check_cmd "Java cho Vineflower/CFR (Phase 1)" java
check_cmd "giả lập mGBA cho smoke test" ${MGBA:+"$MGBA"} mgba mgba-sdl mgba-qt
check_cmd "tùy chọn: chuyển đổi audio" ffmpeg sox
check_cmd "tùy chọn: frontend .apk" apktool
check_cmd "tùy chọn: frontend .apk" jadx

echo ""
echo "--- Checking GBA SDK environment ---"
if [ -n "${DEVKITPRO:-}" ] && [ -d "${DEVKITPRO}" ]; then
    echo "  [OK] DEVKITPRO -> ${DEVKITPRO}"
else
    echo "  [MISSING] DEVKITPRO (vd: export DEVKITPRO=/opt/devkitpro)"
fi
if [ -n "${DEVKITARM:-}" ] && [ -d "${DEVKITARM}" ]; then
    echo "  [OK] DEVKITARM -> ${DEVKITARM}"
else
    echo "  [MISSING] DEVKITARM (vd: export DEVKITARM=\$DEVKITPRO/devkitARM)"
fi

if [ -n "${BUTANO:-}" ] && [ -f "${BUTANO}/butano/butano.mak" ]; then
    echo "  [OK] BUTANO -> ${BUTANO} (tìm thấy butano/butano.mak)"
elif [ -n "${BUTANO:-}" ]; then
    echo "  [MISSING] BUTANO=${BUTANO} không phải thư mục gốc repo Butano (thiếu \$BUTANO/butano/butano.mak)"
else
    echo "  [MISSING] BUTANO (trỏ tới thư mục gốc repo Butano đã clone, vd: export BUTANO=\$HOME/butano)"
fi

echo "Done! Start a new chat turn for your agent to load the installed plugin/skills/rules."
