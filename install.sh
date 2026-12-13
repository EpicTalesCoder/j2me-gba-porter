#!/usr/bin/env bash
set -euo pipefail

# Installer for j2me-gba-porter (Plugin or standalone Skills)
# Usage:
#   ./install.sh [--plugin | --skills | --workspace <dir>] [--dry-run]

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="plugin"
WORKSPACE_DIR=""
DRY_RUN=0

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
                echo "Usage: $0 [--plugin | --skills | --workspace <dir>] [--dry-run]" >&2
                exit 1
            fi
            shift 2
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            echo "Usage: $0 [--plugin | --skills | --workspace <dir>] [--dry-run]"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 1
            ;;
    esac
done

install_dir() {
    local src="$1"
    local dst="$2"
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] Copy $src -> $dst"
        return 0
    fi
    if [ ! -d "$src" ]; then
        echo "Error: source directory not found: $src" >&2
        exit 1
    fi
    mkdir -p "$(dirname "$dst")"
    rm -rf "$dst"
    cp -R "$src" "$dst"
    find "$dst" \( -name "*.sh" -o -name "*.py" \) -exec chmod +x {} + 2>/dev/null || true
    find "$dst" \( -name ".DS_Store" -o -name "__pycache__" \) -exec rm -rf {} + 2>/dev/null || true
    echo "[OK] Installed: $dst"
}

SKILLS=(
    "jar-to-gba-port"
    "gba-port-qa-debug"
    "mobile-2d-to-gba-demake"
)

if [ "$MODE" = "plugin" ]; then
    install_dir "$SCRIPT_DIR" "${HOME}/.gemini/config/plugins/j2me-gba-porter"
elif [ "$MODE" = "skills" ]; then
    for skill in "${SKILLS[@]}"; do
        install_dir "$SCRIPT_DIR/skills/$skill" "${HOME}/.gemini/config/skills/$skill"
    done
elif [ "$MODE" = "workspace" ]; then
    for skill in "${SKILLS[@]}"; do
        install_dir "$SCRIPT_DIR/skills/$skill" "$WORKSPACE_DIR/.agents/skills/$skill"
    done
fi

echo ""
echo "--- Checking host prerequisites ---"
for cmd in arm-none-eabi-g++ grit mmutil mgba java python3 apktool jadx; do
    if command -v "$cmd" >/dev/null 2>&1; then
        echo "  [OK] $cmd -> $(command -v "$cmd")"
    else
        echo "  [MISSING] $cmd (cần cài nếu port/decompile/build GBA trên máy này)"
    fi
done

echo ""
echo "--- Checking GBA SDK environment ---"
if [ -n "${DEVKITARM:-}" ] && [ -d "${DEVKITARM}" ]; then
    echo "  [OK] DEVKITARM -> ${DEVKITARM}"
else
    echo "  [MISSING] DEVKITARM (cần trỏ tới devkitPro/devkitARM để biên dịch .gba)"
fi

if [ -n "${BUTANO:-}" ] && [ -d "${BUTANO}" ]; then
    echo "  [OK] BUTANO -> ${BUTANO}"
else
    echo "  [MISSING] BUTANO (cần trỏ tới thư mục butano/ để link libbutano)"
fi

echo "Done! Start a new chat turn for your agent to load the installed plugin/skills."
