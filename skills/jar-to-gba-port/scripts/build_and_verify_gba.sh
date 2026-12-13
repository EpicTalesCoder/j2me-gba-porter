#!/usr/bin/env bash
set -euo pipefail

# Build & Verify GBA ROM (Butano C++20 + devkitARM) + Optional Host C++20 QA Tests
# Usage:
#   ./build_and_verify_gba.sh [options] [project_dir] [test_cpp ...]
#
# Options:
#   --host-tests       Run host C++20 (-DHOST_QA_TEST) unit QA tests without devkitARM/Butano
#   --with-host-tests  Run host QA tests AND full GBA build/budget/mGBA verification
#   --check-only       Verify DEVKITARM/BUTANO env, tools, and existing ELF/GBA budgets without building
#   -h, --help         Show this help message

MODE="gba"
WITH_HOST_TESTS=0
PROJ_DIR=""
TEST_FILES=()

usage() {
    cat <<'EOF'
Usage: build_and_verify_gba.sh [options] [project_dir] [test_cpp ...]

Options:
  --host-tests       Run host C++20 unit QA tests (-DHOST_QA_TEST) without devkitARM
  --with-host-tests  Run host QA tests first, then build and verify GBA ROM
  --check-only       Check DEVKITARM/BUTANO environment, toolchain, and existing ELF/GBA budgets
  -h, --help         Show this help message

GBA Hardware Budgets Enforced:
  IWRAM : <= 32768 bytes (32 KiB)
  EWRAM : <= 262144 bytes (256 KiB)
  ROM   : <= 33554432 bytes (32 MiB)
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --host-tests)
            MODE="host_only"
            shift
            ;;
        --with-host-tests)
            WITH_HOST_TESTS=1
            shift
            ;;
        --check-only)
            MODE="check_only"
            shift
            ;;
        --)
            shift
            while [ $# -gt 0 ]; do
                if [ -z "$PROJ_DIR" ] && [ -d "$1" ]; then
                    PROJ_DIR="$1"
                else
                    TEST_FILES+=("$1")
                fi
                shift
            done
            ;;
        -*)
            echo "[ERROR] Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
        *)
            if [ -z "$PROJ_DIR" ] && [ -d "$1" ]; then
                PROJ_DIR="$1"
            else
                TEST_FILES+=("$1")
            fi
            shift
            ;;
    esac
done

PROJ_DIR="${PROJ_DIR:-$(pwd)}"
cd "$PROJ_DIR"

cpu_jobs() {
    if command -v nproc >/dev/null 2>&1; then
        nproc
    elif command -v sysctl >/dev/null 2>&1; then
        sysctl -n hw.ncpu 2>/dev/null || echo 4
    else
        echo 4
    fi
}

check_gba_env() {
    local missing=0
    if [ -z "${DEVKITARM:-}" ]; then
        echo "[ERROR] DEVKITARM environment variable is not set." >&2
        echo "  Action: Install devkitPro / devkitARM and export:" >&2
        echo "    export DEVKITPRO=/opt/devkitpro" >&2
        echo "    export DEVKITARM=\$DEVKITPRO/devkitARM" >&2
        echo "    export PATH=\"\$DEVKITARM/bin:\$DEVKITPRO/tools/bin:\$PATH\"" >&2
        missing=1
    elif [ ! -d "$DEVKITARM" ]; then
        echo "[ERROR] DEVKITARM points to missing directory: $DEVKITARM" >&2
        missing=1
    fi

    if [ -z "${BUTANO:-}" ]; then
        echo "[ERROR] BUTANO environment variable is not set." >&2
        echo "  Action: Clone Butano (https://github.com/GValiente/butano) and export:" >&2
        echo "    export BUTANO=/path/to/butano" >&2
        missing=1
    elif [ ! -d "$BUTANO/butano" ]; then
        echo "[ERROR] BUTANO/butano directory not found under: $BUTANO" >&2
        echo "  Action: Verify BUTANO points to the root of the Butano repository." >&2
        missing=1
    fi

    if [ "$missing" -ne 0 ]; then
        echo "" >&2
        echo "Tip: To run host C++20 QA unit tests without devkitARM/Butano, pass --host-tests." >&2
        return 1
    fi

    export PATH="$DEVKITARM/bin:${DEVKITPRO:-/opt/devkitpro}/tools/bin:$PATH"

    local tool
    for tool in arm-none-eabi-g++ arm-none-eabi-size make; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "[ERROR] Required GBA build tool '$tool' not found on PATH." >&2
            return 1
        fi
    done

    for tool in grit mmutil; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "[WARN] Optional/asset tool '$tool' not found on PATH (needed if graphics/ or audio/ assets are present)." >&2
        fi
    done
    return 0
}

run_host_tests() {
    echo "=== Running Host C++20 QA Unit Tests (-DHOST_QA_TEST) ==="
    if ! command -v g++ >/dev/null 2>&1; then
        echo "[ERROR] Host 'g++' compiler not found on PATH." >&2
        return 1
    fi

    local discovered=("${TEST_FILES[@]}")
    if [ ${#discovered[@]} -eq 0 ]; then
        while IFS= read -r f; do
            discovered+=("$f")
        done < <(find . -maxdepth 4 -type f \( -path "./qa/test_*.cpp" -o -path "./src/qa/test_*.cpp" -o -path "./tests/test_*.cpp" -o -name "test_*_qa*.cpp" -o -name "test_gba_*.cpp" \) | sort)
    fi

    if [ ${#discovered[@]} -eq 0 ]; then
        echo "[ERROR] No host QA test files found (expected qa/test_*.cpp or explicit test .cpp paths)." >&2
        return 1
    fi

    local support_srcs=()
    local dir
    for dir in src/platform src/engine src/gba_platform src/gba_engine gba_platform gba_engine; do
        if [ -d "$dir" ]; then
            while IFS= read -r s; do
                support_srcs+=("$s")
            done < <(find "$dir" -maxdepth 2 -type f -name "*.cpp" ! -name "main.cpp" | sort)
        fi
    done

    local inc_flags=(-I. -Isrc -Iresources)
    for dir in src/platform src/engine gba_platform gba_engine qa src/qa; do
        [ -d "$dir" ] && inc_flags+=("-I$dir")
    done

    local san_flags=()
    if echo 'int main(){return 0;}' | g++ -x c++ -std=c++20 -fsanitize=address,undefined -o /tmp/.gba_san_probe - >/dev/null 2>&1; then
        san_flags=(-fsanitize=address,undefined -fno-sanitize-recover=all)
        rm -f /tmp/.gba_san_probe
    fi

    local tcpp tbin
    for tcpp in "${discovered[@]}"; do
        if [ ! -f "$tcpp" ]; then
            echo "[ERROR] Test file not found: $tcpp" >&2
            return 1
        fi
        echo "--- Compiling & Running: $tcpp ---"
        tbin="/tmp/gba_host_qa_$(basename "$tcpp" .cpp)_$$"
        g++ -std=c++20 -O1 -g -fno-omit-frame-pointer \
            -fno-exceptions -fno-rtti -Wall -Wextra -Werror \
            -DHOST_QA_TEST \
            "${san_flags[@]}" \
            "${inc_flags[@]}" \
            "$tcpp" "${support_srcs[@]}" \
            -o "$tbin"
        ASAN_OPTIONS=detect_leaks=0 "$tbin"
        rm -f "$tbin"
    done
    echo "Host C++20 QA unit tests PASSED!"
}

find_target_name() {
    if [ -f "Makefile" ]; then
        local t
        t="$(sed -n 's/^[[:space:]]*TARGET[[:space:]]*:=[[:space:]]*\([^[:space:]#]*\).*/\1/p' Makefile | head -n1)"
        if [ -n "$t" ] && [[ "$t" != *'$('* ]]; then
            echo "$t"
            return 0
        fi
    fi
    basename "$PROJ_DIR"
}

enforce_gba_budgets() {
    local elf_file="$1"
    local gba_file="$2"

    if [ ! -f "$elf_file" ]; then
        echo "[ERROR] Built ELF not found: $elf_file" >&2
        return 1
    fi

    echo "=== Verifying GBA Hardware Memory Budgets ==="
    if command -v arm-none-eabi-size >/dev/null 2>&1; then
        arm-none-eabi-size "$elf_file"
        arm-none-eabi-size -A "$elf_file"
    fi

    local size_out=""
    if command -v arm-none-eabi-size >/dev/null 2>&1; then
        size_out="$(arm-none-eabi-size -A "$elf_file")"
    fi

    python3 - "$elf_file" "$gba_file" "$size_out" <<'PY'
import os
import re
import struct
import sys

elf_path, gba_path, size_out = sys.argv[1], sys.argv[2], sys.argv[3]

MAX_IWRAM = 32768      # 32 KiB
MAX_EWRAM = 262144     # 256 KiB
MAX_ROM   = 33554432   # 32 MiB

iwram_bytes = 0
ewram_bytes = 0
rom_sec_bytes = 0

if size_out.strip():
    for line in size_out.splitlines():
        m = re.match(r"^\s*(\S+)\s+(\d+)\s+(0x[0-9a-fA-F]+|\d+)\s*$", line)
        if not m:
            continue
        sec, sz_s, addr_s = m.group(1), m.group(2), m.group(3)
        sz = int(sz_s)
        addr = int(addr_s, 16) if addr_s.startswith("0x") else int(addr_s)
        if sz == 0 or sec.startswith(".debug") or sec in ("Total", ".comment", ".ARM.attributes"):
            continue
        if 0x03000000 <= addr < 0x03008000:
            iwram_bytes += sz
        elif 0x02000000 <= addr < 0x02040000:
            ewram_bytes += sz
        elif 0x08000000 <= addr < 0x0A000000:
            rom_sec_bytes += sz
        else:
            # Fallback by common GBA/Butano section naming if VMA is unmapped/zero
            low = sec.lower()
            if "iwram" in low or low in (".data", ".bss", ".sbss"):
                iwram_bytes += sz
            elif "ewram" in low:
                ewram_bytes += sz
            elif low in (".crt0", ".text", ".rodata", ".init_array", ".fini_array"):
                rom_sec_bytes += sz
else:
    # Pure-Python ELF32 section header fallback
    data = open(elf_path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1:
        raise SystemExit(f"[ERROR] {elf_path} is not a valid 32-bit ELF file")
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", data, 46)
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_type, sh_flags, sh_addr, _, sh_size = struct.unpack_from("<IIIII", data, off + 4)
        if not (sh_flags & 0x2) or sh_size == 0:  # SHF_ALLOC
            continue
        if 0x03000000 <= sh_addr < 0x03008000:
            iwram_bytes += sh_size
        elif 0x02000000 <= sh_addr < 0x02040000:
            ewram_bytes += sh_size
        elif 0x08000000 <= sh_addr < 0x0A000000:
            rom_sec_bytes += sh_size

rom_bytes = os.path.getsize(gba_path) if (gba_path and os.path.isfile(gba_path)) else rom_sec_bytes

print(
    f"GBA Budget Summary:\n"
    f"  IWRAM : {iwram_bytes:>8} / {MAX_IWRAM} bytes ({iwram_bytes * 100.0 / MAX_IWRAM:.1f}%)\n"
    f"  EWRAM : {ewram_bytes:>8} / {MAX_EWRAM} bytes ({ewram_bytes * 100.0 / MAX_EWRAM:.1f}%)\n"
    f"  ROM   : {rom_bytes:>8} / {MAX_ROM} bytes ({rom_bytes * 100.0 / MAX_ROM:.2f}%)"
)

failed = False
if iwram_bytes > MAX_IWRAM:
    print(f"[FAIL] IWRAM overflow: {iwram_bytes} > {MAX_IWRAM} bytes!", file=sys.stderr)
    failed = True
elif iwram_bytes > 28672:
    print(f"[WARN] IWRAM usage > 28 KiB ({iwram_bytes} bytes); < 4 KiB left for ARM7 stack.", file=sys.stderr)

if ewram_bytes > MAX_EWRAM:
    print(f"[FAIL] EWRAM overflow: {ewram_bytes} > {MAX_EWRAM} bytes!", file=sys.stderr)
    failed = True

if rom_bytes > MAX_ROM:
    print(f"[FAIL] ROM overflow: {rom_bytes} > {MAX_ROM} bytes!", file=sys.stderr)
    failed = True

if failed:
    raise SystemExit(1)
print("GBA hardware memory budget checks PASSED!")
PY
}

run_mgba_smoke() {
    local gba_file="$1"
    if [ ! -f "$gba_file" ]; then
        echo "[WARN] GBA ROM not found for mGBA smoke test: $gba_file" >&2
        return 0
    fi

    local emu=""
    if command -v mgba >/dev/null 2>&1; then
        emu="mgba"
    elif command -v mgba-qt >/dev/null 2>&1; then
        emu="mgba-qt"
    else
        echo "[INFO] Neither 'mgba' nor 'mgba-qt' found on PATH; skipping emulator smoke test."
        return 0
    fi

    echo "=== Running Headless/Timed mGBA Smoke Test ($emu, 2.5s) ==="
    python3 - "$emu" "$gba_file" <<'PY'
import os
import shutil
import signal
import subprocess
import sys

emu, rom = sys.argv[1], sys.argv[2]
env = dict(os.environ)
env.setdefault("SDL_VIDEODRIVER", "dummy")
env.setdefault("SDL_AUDIODRIVER", "dummy")
env.setdefault("QT_QPA_PLATFORM", "offscreen")

cmd = [emu, rom]
if emu == "mgba-qt" and not env.get("DISPLAY") and shutil.which("xvfb-run"):
    cmd = ["xvfb-run", "-a", emu, rom]

proc = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
try:
    rc = proc.wait(timeout=2.5)
    err = proc.stderr.read().decode("utf-8", errors="replace").strip()
    if rc != 0:
        raise SystemExit(f"[FAIL] {emu} exited early with code {rc}: {err}")
    print(f"[WARN] {emu} exited cleanly before 2.5s timeout (rc=0)")
except subprocess.TimeoutExpired:
    proc.send_signal(signal.SIGTERM)
    try:
        rc = proc.wait(timeout=4)
    except subprocess.TimeoutExpired:
        proc.kill()
        rc = proc.wait(timeout=2)
    print(f"mGBA 2.5s smoke test PASSED ({emu}, exit={rc})!")
PY
}

if [ "$MODE" = "host_only" ]; then
    run_host_tests
    exit 0
fi

if [ "$WITH_HOST_TESTS" -eq 1 ]; then
    run_host_tests
fi

check_gba_env

TARGET_NAME="$(find_target_name)"
ELF_FILE="${TARGET_NAME}.elf"
GBA_FILE="${TARGET_NAME}.gba"

if [ "$MODE" = "check_only" ]; then
    echo "=== Check-Only Mode: Toolchain Verified ==="
    if [ ! -f "$ELF_FILE" ]; then
        ELF_FILE="$(find . -maxdepth 2 -name '*.elf' | head -n1 || true)"
    fi
    if [ ! -f "$GBA_FILE" ]; then
        GBA_FILE="$(find . -maxdepth 2 -name '*.gba' | head -n1 || true)"
    fi
    if [ -n "$ELF_FILE" ] && [ -f "$ELF_FILE" ]; then
        enforce_gba_budgets "$ELF_FILE" "$GBA_FILE"
    else
        echo "[INFO] No built .elf found yet; environment & tools are ready."
    fi
    exit 0
fi

if [ ! -f "Makefile" ]; then
    echo "[ERROR] No Makefile found in $PROJ_DIR (copy resources/Makefile.butano.tmpl to Makefile first)." >&2
    exit 1
fi

JOBS="$(cpu_jobs)"
echo "=== [1/3] Building Butano GBA ROM ($TARGET_NAME, -j$JOBS) ==="
make -j"$JOBS"

if [ ! -f "$ELF_FILE" ]; then
    ELF_FILE="$(find . -maxdepth 2 -name '*.elf' | head -n1 || true)"
fi
if [ ! -f "$GBA_FILE" ]; then
    GBA_FILE="$(find . -maxdepth 2 -name '*.gba' | head -n1 || true)"
fi

echo "=== [2/3] Enforcing GBA Hardware Memory Budgets ==="
enforce_gba_budgets "$ELF_FILE" "$GBA_FILE"

echo "=== [3/3] Emulator Smoke Verification ==="
run_mgba_smoke "$GBA_FILE"

echo "ALL GBA BUILD & VERIFICATION CHECKS PASSED!"
