#!/usr/bin/env bash
set -euo pipefail

# Unpack a J2ME / Java .jar into decompiled_java/{raw_assets,src_vineflower,src_cfr}
# Usage: ./decompile_jar.sh <path/to/game.jar> [project_dir]

if [ $# -lt 1 ] || [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
    echo "Usage: $0 <game.jar> [project_dir]" >&2
    echo "Unpacks raw assets and runs dual decompilation (Vineflower + CFR)." >&2
    if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
        exit 0
    fi
    exit 1
fi

if [ ! -f "$1" ]; then
    echo "[ERROR] JAR file not found: $1" >&2
    exit 1
fi

for cmd in unzip java; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "[ERROR] Required tool '$cmd' not found on PATH." >&2
        exit 1
    fi
done

JAR_PATH="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
PROJ_DIR="${2:-$(pwd)}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [ ! -f "$SCRIPT_DIR/vineflower-1.12.0.jar" ] || [ ! -f "$SCRIPT_DIR/cfr-0.152.jar" ]; then
    echo "[ERROR] Missing decompiler JARs in $SCRIPT_DIR (vineflower-1.12.0.jar, cfr-0.152.jar)." >&2
    exit 1
fi

mkdir -p "$PROJ_DIR/decompiled_java/raw_assets" \
         "$PROJ_DIR/decompiled_java/src_vineflower" \
         "$PROJ_DIR/decompiled_java/src_cfr"

echo "[1/3] Unpacking raw assets & classes from $JAR_PATH..."
unzip -q -o "$JAR_PATH" -d "$PROJ_DIR/decompiled_java/raw_assets"

echo "[2/3] Decompiling with Vineflower..."
java -jar "$SCRIPT_DIR/vineflower-1.12.0.jar" "$JAR_PATH" "$PROJ_DIR/decompiled_java/src_vineflower"

echo "[3/3] Decompiling with CFR (cross-check decompiler for obfuscated bytecode)..."
java -jar "$SCRIPT_DIR/cfr-0.152.jar" "$JAR_PATH" --outputdir "$PROJ_DIR/decompiled_java/src_cfr"

echo "Done! MANIFEST.MF:"
cat "$PROJ_DIR/decompiled_java/raw_assets/META-INF/MANIFEST.MF" 2>/dev/null || true
echo ""
echo "Summary of extracted directories:"
find "$PROJ_DIR/decompiled_java/raw_assets" -maxdepth 3 -type d | sort
