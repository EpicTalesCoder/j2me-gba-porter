#!/usr/bin/env bash
# Unpack a J2ME / Java .jar into <project_dir>/decompiled_java/{raw_assets,src_vineflower,src_cfr}
#
# Usage: ./decompile_jar.sh [--lib <midp.jar>]... [--keep] <game.jar> [project_dir]
#
#   raw_assets/      every file of the jar (classes + PNG/MIDI/bin resources + META-INF/MANIFEST.MF)
#   src_vineflower/  primary decompilation (Vineflower 1.12.0, needs Java 17+)
#   src_cfr/         cross-check decompilation (CFR 0.152), useful when Vineflower fails on obfuscated bytecode
#
# Exit codes: 0 = both decompilers succeeded, 1 = usage / input / unpack error,
#             2 = only one decompiler succeeded (the other one's output is incomplete),
#             3 = both decompilers failed (raw_assets/ is still usable for Phase 2).
set -euo pipefail

usage() {
    cat <<EOF
Usage: $(basename "$0") [--lib <library.jar>]... [--keep] <game.jar> [project_dir]

Unpacks raw assets and runs dual decompilation (Vineflower + CFR) into
<project_dir>/decompiled_java/{raw_assets,src_vineflower,src_cfr}.
project_dir defaults to the current directory.

Options:
  --lib <jar>   Add a library jar (e.g. MIDP 2.0 / CLDC 1.1 stubs, Nokia UI API) to the
                decompilers' classpath so javax.microedition.* types resolve. Repeatable.
  --keep        Do not wipe previous src_vineflower/ and src_cfr/ output before decompiling.
  -h, --help    Show this help.

Exit codes: 0 ok, 1 usage/input/unpack error, 2 one decompiler failed, 3 both failed.
EOF
}

LIBS=()
KEEP=0
POSITIONAL=()
while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --lib)
            if [ $# -lt 2 ]; then echo "[ERROR] --lib needs a path" >&2; exit 1; fi
            LIBS+=("$2"); shift 2 ;;
        --lib=*) LIBS+=("${1#--lib=}"); shift ;;
        --keep) KEEP=1; shift ;;
        --) shift; while [ $# -gt 0 ]; do POSITIONAL+=("$1"); shift; done ;;
        -*) echo "[ERROR] Unknown option: $1" >&2; usage >&2; exit 1 ;;
        *) POSITIONAL+=("$1"); shift ;;
    esac
done

if [ ${#POSITIONAL[@]} -lt 1 ] || [ ${#POSITIONAL[@]} -gt 2 ]; then
    usage >&2
    exit 1
fi

JAR_ARG="${POSITIONAL[0]}"
PROJ_ARG="${POSITIONAL[1]:-.}"

if [ ! -f "$JAR_ARG" ]; then
    echo "[ERROR] JAR file not found: $JAR_ARG" >&2
    exit 1
fi

for cmd in unzip java; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "[ERROR] Required tool '$cmd' not found on PATH." >&2
        exit 1
    fi
done

# Absolute paths (CDPATH-safe; works for names with spaces or a leading '-').
abs_dir() { (CDPATH='' cd -- "$1" && pwd -P); }
JAR_PATH="$(abs_dir "$(dirname -- "$JAR_ARG")")/$(basename -- "$JAR_ARG")"
SCRIPT_DIR="$(abs_dir "$(dirname -- "${BASH_SOURCE[0]}")")"
mkdir -p -- "$PROJ_ARG"
PROJ_DIR="$(abs_dir "$PROJ_ARG")"

VINEFLOWER_JAR="$SCRIPT_DIR/vineflower-1.12.0.jar"
CFR_JAR="$SCRIPT_DIR/cfr-0.152.jar"
if [ ! -f "$VINEFLOWER_JAR" ] || [ ! -f "$CFR_JAR" ]; then
    echo "[ERROR] Missing decompiler JARs in $SCRIPT_DIR (vineflower-1.12.0.jar, cfr-0.152.jar)." >&2
    exit 1
fi

if ! unzip -tqq "$JAR_PATH" >/dev/null 2>&1; then
    echo "[WARN] '$JAR_PATH' failed the zip integrity test (unzip -t); extraction may be partial." >&2
fi

ABS_LIBS=()
for lib in ${LIBS[@]+"${LIBS[@]}"}; do
    if [ ! -f "$lib" ]; then
        echo "[ERROR] --lib file not found: $lib" >&2
        exit 1
    fi
    ABS_LIBS+=("$(abs_dir "$(dirname -- "$lib")")/$(basename -- "$lib")")
done

# Vineflower 1.12 requires a Java 17+ runtime; CFR runs on Java 6+.
JAVA_MAJOR="$(java -version 2>&1 | awk -F'"' '/version/ { split($2, v, "."); print (v[1] == "1") ? v[2] : v[1]; exit }')"
JAVA_MAJOR="${JAVA_MAJOR%%[!0-9]*}"
RUN_VINEFLOWER=1
if [ -n "$JAVA_MAJOR" ] && [ "$JAVA_MAJOR" -lt 17 ]; then
    echo "[WARN] Java $JAVA_MAJOR detected; Vineflower 1.12.0 needs Java 17+. Skipping Vineflower (CFR only)." >&2
    RUN_VINEFLOWER=0
fi

OUT="$PROJ_DIR/decompiled_java"
RAW="$OUT/raw_assets"
VF_OUT="$OUT/src_vineflower"
CFR_OUT="$OUT/src_cfr"

if [ "$KEEP" -eq 0 ]; then
    rm -rf -- "$VF_OUT" "$CFR_OUT"
fi
mkdir -p -- "$RAW" "$VF_OUT" "$CFR_OUT"

echo "[1/3] Unpacking raw assets & classes from $JAR_PATH -> $RAW"
# unzip exit 1 = warnings only (e.g. odd J2ME zip headers, skipped '../' entries): keep going.
set +e
unzip -q -o "$JAR_PATH" -d "$RAW"
UNZIP_RC=$?
set -e
if [ "$UNZIP_RC" -eq 1 ]; then
    echo "[WARN] unzip reported warnings (exit 1); extracted what it could." >&2
elif [ "$UNZIP_RC" -ne 0 ]; then
    echo "[ERROR] unzip failed (exit $UNZIP_RC) on $JAR_PATH" >&2
    exit 1
fi

VF_OK=0
CFR_OK=0

if [ "$RUN_VINEFLOWER" -eq 1 ]; then
    echo "[2/3] Decompiling with Vineflower -> $VF_OUT"
    VF_ARGS=(--log-level=warn --folder)
    for lib in ${ABS_LIBS[@]+"${ABS_LIBS[@]}"}; do
        VF_ARGS+=("--add-external=$lib")
    done
    if java -jar "$VINEFLOWER_JAR" "${VF_ARGS[@]}" "$JAR_PATH" "$VF_OUT"; then
        if find "$VF_OUT" -name '*.java' -print -quit | grep -q .; then
            VF_OK=1
        else
            echo "[WARN] Vineflower produced no .java files." >&2
        fi
    else
        echo "[WARN] Vineflower failed; use src_cfr/ instead." >&2
    fi
else
    echo "[2/3] Vineflower skipped."
fi

echo "[3/3] Decompiling with CFR (cross-check decompiler for obfuscated bytecode) -> $CFR_OUT"
# --caseinsensitivefs: ProGuard'ed J2ME jars often contain both a.class and A.class, which collide on
# macOS/Windows file systems. --renameillegalidents: obfuscators emit identifiers like 'do'/'if'.
CFR_ARGS=(--outputdir "$CFR_OUT" --silent true --caseinsensitivefs true --renameillegalidents true)
if [ ${#ABS_LIBS[@]} -gt 0 ]; then
    CP="$(IFS=:; echo "${ABS_LIBS[*]}")"
    CFR_ARGS+=(--extraclasspath "$CP")
fi
if java -jar "$CFR_JAR" "$JAR_PATH" "${CFR_ARGS[@]}"; then
    if find "$CFR_OUT" -name '*.java' -print -quit | grep -q .; then
        CFR_OK=1
    else
        echo "[WARN] CFR produced no .java files." >&2
    fi
else
    echo "[WARN] CFR failed." >&2
fi

echo ""
echo "MANIFEST.MF:"
if [ -f "$RAW/META-INF/MANIFEST.MF" ]; then
    cat "$RAW/META-INF/MANIFEST.MF"
else
    echo "  (none found)"
fi
echo ""
echo "Summary of extracted directories:"
find "$RAW" -maxdepth 3 -type d | sort
echo ""
echo "Java sources: vineflower=$(find "$VF_OUT" -name '*.java' | wc -l | tr -d ' ') cfr=$(find "$CFR_OUT" -name '*.java' | wc -l | tr -d ' ')"

if [ "$VF_OK" -eq 1 ] && [ "$CFR_OK" -eq 1 ]; then
    exit 0
elif [ "$VF_OK" -eq 1 ] || [ "$CFR_OK" -eq 1 ]; then
    echo "[WARN] Only one decompiler succeeded (vineflower=$VF_OK cfr=$CFR_OK)." >&2
    exit 2
fi
echo "[ERROR] Both decompilers failed; raw_assets/ is still available for Phase 2." >&2
exit 3
