#!/usr/bin/env bash
set -euo pipefail

# Build & Verify GBA ROM (Butano + devkitARM) + Optional Host C++20 QA Tests
# Usage:
#   ./build_and_verify_gba.sh [options] [project_dir] [test_cpp ...]
#
# Verified against a real devkitARM (devkitpro/devkitarm docker image) + Butano 21.x build:
#   - Butano's makefile writes <TARGET>.elf and <TARGET>.gba to the PROJECT ROOT (objects go to build/,
#     map file to build/<TARGET>.map). The Butano template uses TARGET := $(notdir $(CURDIR)).
#   - devkitARM gba_cart.ld section placement (arm-none-eabi-size -A):
#       ROM   0x08000000 : .crt0 .init .text .fini .rodata .ctors .dtors .eh_frame (+ LMA copies of RAM data)
#       IWRAM 0x03000000 : .iwram .bss .data .init_array .fini_array .iwram0-9 (stacks at the top: __sp_usr 0x03007F00)
#       EWRAM 0x02000000 : .ewram .sbss (!) .pad  (Butano's BN_DATA_EWRAM_BSS / .sbss lives in EWRAM, not IWRAM)

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"

MODE="gba"
WITH_HOST_TESTS=0
FIDELITY_GATE=0
USE_DOCKER=0
DOCKER_IMAGE="${GBA_DOCKER_IMAGE:-devkitpro/devkitarm}"
ALLOW_WARNINGS=0
RUN_EMU=1
SMOKE_FRAMES=120
PROJ_DIR=""
TEST_FILES=()
EXTRA_SUPPORT_SRCS=()

usage() {
    cat <<'EOF'
Usage: build_and_verify_gba.sh [options] [project_dir] [test_cpp ...]

Options:
  --host-tests         Run host C++20 unit QA tests (-DHOST_QA_TEST) only; no devkitARM/Butano needed
  --with-host-tests    Run host QA tests first, then build and verify the GBA ROM
  --support <cpp>      Extra C++ source file linked into every host QA test (e.g. src/game/MapLoader.cpp). Repeatable
  --fidelity-gate      Run verify_port_fidelity.py --strict on project_dir and fail on any 1:1 violation
  --check-only         Check toolchain/Butano and budget-check an already built ELF/GBA (no build)
  --docker[=IMAGE]     Run make/arm-none-eabi-size inside a devkitARM docker image
                       (default IMAGE: devkitpro/devkitarm, or $GBA_DOCKER_IMAGE). Needs BUTANO or a
                       LIBBUTANO path in the Makefile; project + Butano are bind-mounted at the same paths.
  --allow-warnings     Do not fail when the compiler emits warnings in project sources
  --frames N           mGBA smoke test: require N calls of bn::core::update() (default 120 = 2 s @ 60 Hz)
  --no-emu             Skip the mGBA smoke test
  -h, --help           Show this help message

Environment:
  DEVKITPRO / DEVKITARM   devkitPro install (native mode), or WONDERFUL_TOOLCHAIN (Butano also supports it)
  BUTANO                  Butano repository root (the dir containing butano/butano.mak)
  MGBA                    Path to an mGBA executable (default: mgba, /usr/games/mgba, mgba-sdl, mgba-qt)

GBA Hardware Budgets Enforced (from arm-none-eabi-size -A section addresses):
  IWRAM : <= 32768 bytes (32 KiB, warn > 28 KiB: stacks live at the top of IWRAM)
  EWRAM : <= 262144 bytes (256 KiB, warn > 240 KiB)
  ROM   : <= 33554432 bytes (32 MiB, size of the .gba file)
EOF
}

add_positional() {
    if [ -z "$PROJ_DIR" ] && [ -d "$1" ]; then
        PROJ_DIR="$1"
    else
        TEST_FILES+=("$1")
    fi
}

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --host-tests) MODE="host_only"; shift ;;
        --with-host-tests) WITH_HOST_TESTS=1; shift ;;
        --support)
            [ $# -ge 2 ] || { echo "[ERROR] --support needs a file path" >&2; exit 1; }
            EXTRA_SUPPORT_SRCS+=("$2"); shift 2 ;;
        --support=*) EXTRA_SUPPORT_SRCS+=("${1#--support=}"); shift ;;
        --fidelity-gate) FIDELITY_GATE=1; shift ;;
        --check-only) MODE="check_only"; shift ;;
        --docker) USE_DOCKER=1; shift ;;
        --docker=*) USE_DOCKER=1; DOCKER_IMAGE="${1#--docker=}"; shift ;;
        --allow-warnings) ALLOW_WARNINGS=1; shift ;;
        --no-emu) RUN_EMU=0; shift ;;
        --frames)
            [ $# -ge 2 ] || { echo "[ERROR] --frames needs a value" >&2; exit 1; }
            SMOKE_FRAMES="$2"; shift 2 ;;
        --frames=*) SMOKE_FRAMES="${1#--frames=}"; shift ;;
        --)
            shift
            while [ $# -gt 0 ]; do add_positional "$1"; shift; done
            ;;
        -*)
            echo "[ERROR] Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
        *) add_positional "$1"; shift ;;
    esac
done

case "$SMOKE_FRAMES" in
    ''|*[!0-9]*) echo "[ERROR] --frames must be a positive integer: $SMOKE_FRAMES" >&2; exit 1 ;;
esac
[ "$SMOKE_FRAMES" -ge 1 ] || SMOKE_FRAMES=1

# Resolve file paths before changing directory.
if [ ${#TEST_FILES[@]} -gt 0 ]; then
    for i in "${!TEST_FILES[@]}"; do
        if [ -f "${TEST_FILES[$i]}" ]; then
            TEST_FILES[$i]="$(cd "$(dirname -- "${TEST_FILES[$i]}")" && pwd -P)/$(basename -- "${TEST_FILES[$i]}")"
        fi
    done
fi
if [ ${#EXTRA_SUPPORT_SRCS[@]} -gt 0 ]; then
    for i in "${!EXTRA_SUPPORT_SRCS[@]}"; do
        if [ -f "${EXTRA_SUPPORT_SRCS[$i]}" ]; then
            EXTRA_SUPPORT_SRCS[$i]="$(cd "$(dirname -- "${EXTRA_SUPPORT_SRCS[$i]}")" && pwd -P)/$(basename -- "${EXTRA_SUPPORT_SRCS[$i]}")"
        fi
    done
fi

PROJ_DIR="${PROJ_DIR:-$(pwd)}"
cd "$PROJ_DIR"
PROJ_DIR="$(pwd -P)"

TMP_FILES=()
cleanup() {
    if [ ${#TMP_FILES[@]} -gt 0 ]; then
        rm -f "${TMP_FILES[@]}"
    fi
}
trap cleanup EXIT

cpu_jobs() {
    if command -v nproc >/dev/null 2>&1; then
        nproc
    elif command -v sysctl >/dev/null 2>&1; then
        sysctl -n hw.ncpu 2>/dev/null || echo 4
    else
        echo 4
    fi
}

# --- Makefile introspection ---------------------------------------------------------------------

makefile_var() {
    # Prints the raw value of `VAR := value` / `VAR = value` / `VAR ?= value` (first match, comments stripped).
    [ -f Makefile ] || return 0
    sed -n "s/^[[:space:]]*$1[[:space:]]*[:?]\{0,1\}=[[:space:]]*\([^#]*\).*/\1/p" Makefile | head -n1 | sed 's/[[:space:]]*$//'
}

find_target_name() {
    local t
    t="$(makefile_var TARGET)"
    case "$t" in
        '') ;;
        '$(notdir $(CURDIR))') echo "$(basename "$PROJ_DIR")"; return 0 ;;
        *'$('*) ;;
        *) echo "$t"; return 0 ;;
    esac
    basename "$PROJ_DIR"
}

BUTANO_ROOT=""
resolve_butano_root() {
    # Butano repo root = parent of the dir holding butano.mak.
    local lib
    lib="$(makefile_var LIBBUTANO)"
    if [ -n "${BUTANO:-}" ] && [ -f "$BUTANO/butano/butano.mak" ]; then
        BUTANO_ROOT="$(cd "$BUTANO" && pwd -P)"
    elif [ -n "$lib" ] && [[ "$lib" != *'$('* ]] && [ -f "$lib/butano.mak" ]; then
        BUTANO_ROOT="$(cd "$lib/.." && pwd -P)"
    elif [ -n "${LIBBUTANOABS:-}" ] && [ -f "$LIBBUTANOABS/butano.mak" ]; then
        BUTANO_ROOT="$(cd "$LIBBUTANOABS/.." && pwd -P)"
    fi
}

# --- Toolchain checks ---------------------------------------------------------------------------

check_butano() {
    resolve_butano_root
    if [ -z "$BUTANO_ROOT" ]; then
        echo "[ERROR] Butano not found." >&2
        if [ -n "${BUTANO:-}" ]; then
            echo "  BUTANO=$BUTANO does not contain butano/butano.mak (point it at the repository root)." >&2
        else
            echo "  Action: git clone https://github.com/GValiente/butano && export BUTANO=/path/to/butano" >&2
        fi
        return 1
    fi
    if grep -q '$(BUTANO)' Makefile 2>/dev/null && [ -z "${BUTANO:-}" ]; then
        export BUTANO="$BUTANO_ROOT"
    fi
    echo "Butano: $BUTANO_ROOT"
}

check_native_env() {
    if [ -n "${DEVKITARM:-}" ]; then
        if [ ! -d "$DEVKITARM" ]; then
            echo "[ERROR] DEVKITARM points to missing directory: $DEVKITARM" >&2
            return 1
        fi
        export DEVKITPRO="${DEVKITPRO:-$(dirname "$DEVKITARM")}"
        export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
    elif [ -n "${WONDERFUL_TOOLCHAIN:-}" ]; then
        export PATH="$WONDERFUL_TOOLCHAIN/toolchain/gcc-arm-none-eabi/bin:$WONDERFUL_TOOLCHAIN/bin:$PATH"
    else
        echo "[ERROR] Neither DEVKITARM nor WONDERFUL_TOOLCHAIN is set." >&2
        echo "  Action (devkitPro pacman): sudo dkp-pacman -S gba-dev, then:" >&2
        echo "    export DEVKITPRO=/opt/devkitpro" >&2
        echo "    export DEVKITARM=\$DEVKITPRO/devkitARM" >&2
        echo "  Or build inside docker without installing anything: pass --docker (image devkitpro/devkitarm)." >&2
        return 1
    fi

    local tool
    for tool in arm-none-eabi-g++ arm-none-eabi-size make; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "[ERROR] Required GBA build tool '$tool' not found on PATH." >&2
            return 1
        fi
    done
    for tool in grit mmutil gbafix; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "[WARN] devkitPro tool '$tool' not on PATH (Butano finds it via \$DEVKITPRO/tools/bin)." >&2
        fi
    done
    local py_bin
    py_bin="$(makefile_var PYTHON)"
    py_bin="${py_bin:-python}"
    if ! command -v "$py_bin" >/dev/null 2>&1; then
        echo "[WARN] Makefile PYTHON interpreter '$py_bin' not found; Butano's asset tools need Python 3." >&2
    fi
}

check_docker_env() {
    if ! command -v docker >/dev/null 2>&1; then
        echo "[ERROR] --docker given but 'docker' is not installed." >&2
        return 1
    fi
    if ! docker image inspect "$DOCKER_IMAGE" >/dev/null 2>&1; then
        echo "Pulling $DOCKER_IMAGE ..."
        docker pull "$DOCKER_IMAGE" >/dev/null
    fi
}

check_gba_env() {
    local rc=0
    if [ "$USE_DOCKER" -eq 1 ]; then
        check_docker_env || rc=1
    else
        check_native_env || rc=1
    fi
    check_butano || rc=1
    if [ "$rc" -ne 0 ]; then
        echo "" >&2
        echo "Tip: To run host C++20 QA unit tests without devkitARM/Butano, pass --host-tests." >&2
    fi
    return "$rc"
}

# Runs a shell command with the devkitARM toolchain on PATH (natively or inside docker).
tc_run() {
    if [ "$USE_DOCKER" -eq 1 ]; then
        local mounts=(-v "$PROJ_DIR:$PROJ_DIR")
        if [ -n "$BUTANO_ROOT" ] && [[ "$BUTANO_ROOT/" != "$PROJ_DIR/"* ]]; then
            mounts+=(-v "$BUTANO_ROOT:$BUTANO_ROOT")
        fi
        docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
            -e BUTANO="$BUTANO_ROOT" "${mounts[@]}" -w "$PROJ_DIR" "$DOCKER_IMAGE" \
            bash -c 'export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"; '"$1"
    else
        bash -c "$1"
    fi
}

# --- Host QA ------------------------------------------------------------------------------------

run_host_tests() {
    echo "=== Running Host C++20 QA Unit Tests (-DHOST_QA_TEST) ==="
    if ! command -v g++ >/dev/null 2>&1; then
        echo "[ERROR] Host 'g++' compiler not found on PATH." >&2
        return 1
    fi

    local discovered=()
    if [ ${#TEST_FILES[@]} -gt 0 ]; then
        discovered=("${TEST_FILES[@]}")
    else
        local d f
        for d in qa src/qa tests; do
            [ -d "$d" ] || continue
            while IFS= read -r f; do
                discovered+=("$f")
            done < <(find "$d" -maxdepth 2 -type f -name 'test_*.cpp' | sort)
        done
    fi

    if [ ${#discovered[@]} -eq 0 ]; then
        echo "[ERROR] No host QA test files found (expected qa/test_*.cpp, src/qa/test_*.cpp, tests/test_*.cpp or explicit paths)." >&2
        return 1
    fi

    local support_srcs=()
    local seen_srcs=$'\n'
    append_unique_src() {
        local p="$1" real_p
        real_p="$(CDPATH='' cd -- "$(dirname -- "$p")" && pwd -P)/$(basename -- "$p")"
        case "$seen_srcs" in
            *$'\n'"$real_p"$'\n'*) return 0 ;;
        esac
        seen_srcs="${seen_srcs}${real_p}"$'\n'
        support_srcs+=("$p")
    }
    local dir s
    for dir in src/platform src/engine src/gba_platform src/gba_engine gba_platform gba_engine; do
        if [ -d "$dir" ]; then
            while IFS= read -r s; do
                append_unique_src "$s"
            done < <(find "$dir" -maxdepth 2 -type f -name "*.cpp" ! -name "main.cpp" | sort)
        fi
    done
    for s in ${EXTRA_SUPPORT_SRCS[@]+"${EXTRA_SUPPORT_SRCS[@]}"}; do
        if [ ! -f "$s" ]; then
            echo "[ERROR] --support file not found: $s" >&2
            return 1
        fi
        append_unique_src "$s"
    done

    local inc_flags=(-I. -Isrc)
    for dir in src/platform src/engine src/gba_platform src/gba_engine gba_platform gba_engine qa src/qa; do
        if [ -d "$dir" ]; then inc_flags+=("-I$dir"); fi
    done

    # Mirror Butano's own warning set (butano/tools/codegen_options.mak) so host QA catches what the real
    # build will reject. -Wuseless-cast is deliberately omitted: int32_t is `long` on arm-none-eabi but
    # `int` on x86-64 hosts, so a cast that is required on GBA would be flagged as useless on the host.
    local warn_flags=(-Wall -Wextra -Werror -Wpedantic -Wshadow -Wundef -Wunused-parameter
        -Wmisleading-indentation -Wduplicated-cond -Wduplicated-branches -Wlogical-op
        -Wnull-dereference -Wswitch-default -Wnon-virtual-dtor -Woverloaded-virtual)

    local probe
    probe="$(mktemp "${TMPDIR:-/tmp}/gba_san_probe.XXXXXX")"
    TMP_FILES+=("$probe")
    local san_flags=()
    if echo 'int main(){return 0;}' | g++ -x c++ -std=c++20 -fsanitize=address,undefined -o "$probe" - >/dev/null 2>&1; then
        san_flags=("-fsanitize=address,undefined" -fno-sanitize-recover=all)
    fi

    local tcpp tbin
    for tcpp in "${discovered[@]}"; do
        if [ ! -f "$tcpp" ]; then
            echo "[ERROR] Test file not found: $tcpp" >&2
            return 1
        fi
        echo "--- Compiling & Running: $tcpp ---"
        tbin="$(mktemp "${TMPDIR:-/tmp}/gba_host_qa_$(basename "$tcpp" .cpp).XXXXXX")"
        TMP_FILES+=("$tbin")
        g++ -std=c++20 -O1 -g -fno-omit-frame-pointer \
            -fno-exceptions -fno-rtti "${warn_flags[@]}" \
            -DHOST_QA_TEST \
            ${san_flags[@]+"${san_flags[@]}"} \
            "${inc_flags[@]}" \
            "$tcpp" ${support_srcs[@]+"${support_srcs[@]}"} \
            -o "$tbin"
        ASAN_OPTIONS=detect_leaks=0 "$tbin"
    done
    echo "Host C++20 QA unit tests PASSED!"
}

# --- Budgets ------------------------------------------------------------------------------------

enforce_gba_budgets() {
    local elf_file="$1"
    local gba_file="$2"

    if [ -z "$elf_file" ] || [ ! -f "$elf_file" ]; then
        echo "[ERROR] Built ELF not found: ${elf_file:-<none>}" >&2
        return 1
    fi

    echo "=== Verifying GBA Hardware Memory Budgets ($elf_file) ==="
    local size_out="" elf_q
    elf_q="$(printf '%q' "$elf_file")"
    if size_out="$(tc_run "arm-none-eabi-size -A $elf_q" 2>/dev/null)"; then
        tc_run "arm-none-eabi-size $elf_q" || true
        printf '%s\n' "$size_out" | grep -v '^\.debug' || true
    else
        size_out=""
        echo "[WARN] arm-none-eabi-size unavailable; falling back to pure-Python ELF section parsing." >&2
    fi

    python3 - "$elf_file" "$gba_file" "$size_out" <<'PY'
import os
import re
import struct
import sys

elf_path, gba_path, size_out = sys.argv[1], sys.argv[2], sys.argv[3]

MAX_IWRAM = 32768      # 32 KiB  (0x03000000-0x03007FFF)
MAX_EWRAM = 262144     # 256 KiB (0x02000000-0x0203FFFF)
MAX_ROM   = 33554432   # 32 MiB  (0x08000000-0x09FFFFFF)
WARN_IWRAM = 28672     # leave >= 4 KiB for the user/IRQ stacks at the top of IWRAM
WARN_EWRAM = 245760    # 240 KiB

iwram_bytes = 0
ewram_bytes = 0
rom_sec_bytes = 0
SKIP = {".comment", ".ARM.attributes", "Total"}

def classify(sec, sz, addr):
    global iwram_bytes, ewram_bytes, rom_sec_bytes
    if 0x03000000 <= addr < 0x03008000:
        iwram_bytes += sz
    elif 0x02000000 <= addr < 0x02040000:
        ewram_bytes += sz
    elif 0x08000000 <= addr < 0x0A000000:
        rom_sec_bytes += sz
    else:
        # Fallback by devkitARM gba_cart.ld section names if the VMA is unexpected.
        low = sec.lower()
        if low.startswith(".iwram") or low in (".data", ".bss", ".init_array", ".fini_array"):
            iwram_bytes += sz
        elif low.startswith(".ewram") or low in (".sbss", ".pad"):
            ewram_bytes += sz
        elif low in (".crt0", ".init", ".text", ".fini", ".rodata", ".ctors", ".dtors", ".eh_frame"):
            rom_sec_bytes += sz

if size_out.strip():
    for line in size_out.splitlines():
        m = re.match(r"^\s*(\S+)\s+(\d+)\s+(0x[0-9a-fA-F]+|\d+)\s*$", line)
        if not m:
            continue
        sec, sz, addr_s = m.group(1), int(m.group(2)), m.group(3)
        addr = int(addr_s, 16) if addr_s.startswith("0x") else int(addr_s)
        if sz == 0 or sec.startswith(".debug") or sec in SKIP:
            continue
        classify(sec, sz, addr)
else:
    # Pure-Python ELF32 section header fallback (SHF_ALLOC sections only).
    data = open(elf_path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1:
        raise SystemExit(f"[ERROR] {elf_path} is not a valid 32-bit ELF file")
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)
    str_off = struct.unpack_from("<I", data, e_shoff + e_shstrndx * e_shentsize + 16)[0]
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, _, sh_size = struct.unpack_from("<IIIIII", data, off)
        if not (sh_flags & 0x2) or sh_size == 0:  # SHF_ALLOC
            continue
        name = data[str_off + sh_name:data.index(b"\0", str_off + sh_name)].decode("ascii", "replace")
        classify(name, sh_size, sh_addr)

if gba_path and os.path.isfile(gba_path):
    rom_bytes = os.path.getsize(gba_path)
else:
    # No .gba yet: ROM image = ROM sections + load images of initialised IWRAM/EWRAM data (approx.).
    rom_bytes = rom_sec_bytes
    print("[WARN] .gba not found; ROM size estimated from ELF ROM sections only.", file=sys.stderr)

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
elif iwram_bytes > WARN_IWRAM:
    print(f"[WARN] IWRAM static usage > 28 KiB ({iwram_bytes} bytes); < 4 KiB left for the ARM7 stacks.", file=sys.stderr)

if ewram_bytes > MAX_EWRAM:
    print(f"[FAIL] EWRAM overflow: {ewram_bytes} > {MAX_EWRAM} bytes!", file=sys.stderr)
    failed = True
elif ewram_bytes > WARN_EWRAM:
    print(f"[WARN] EWRAM static usage > 240 KiB ({ewram_bytes} bytes).", file=sys.stderr)

if rom_bytes > MAX_ROM:
    print(f"[FAIL] ROM overflow: {rom_bytes} > {MAX_ROM} bytes!", file=sys.stderr)
    failed = True

if failed:
    raise SystemExit(1)
print("GBA hardware memory budget checks PASSED!")
PY
}

# --- Emulator smoke test ------------------------------------------------------------------------

find_emulator() {
    local c
    for c in "${MGBA:-}" mgba /usr/games/mgba mgba-sdl mgba-qt /usr/games/mgba-qt; do
        [ -n "$c" ] || continue
        if command -v "$c" >/dev/null 2>&1; then
            command -v "$c"
            return 0
        fi
    done
    return 1
}

find_gdb() {
    local c
    for c in gdb-multiarch arm-none-eabi-gdb "${DEVKITARM:-/nonexistent}/bin/arm-none-eabi-gdb"; do
        if command -v "$c" >/dev/null 2>&1; then
            command -v "$c"
            return 0
        fi
    done
    return 1
}

run_mgba_smoke() {
    local gba_file="$1"
    local elf_file="$2"
    if [ -z "$gba_file" ] || [ ! -f "$gba_file" ]; then
        echo "[WARN] GBA ROM not found for mGBA smoke test: ${gba_file:-<none>}" >&2
        return 0
    fi

    local emu gdb=""
    if ! emu="$(find_emulator)"; then
        echo "[INFO] mGBA not found (tried \$MGBA, mgba, /usr/games/mgba, mgba-sdl, mgba-qt); skipping emulator smoke test."
        echo "       Ubuntu/Debian: sudo apt-get install mgba-sdl gdb-multiarch   (binary: /usr/games/mgba)"
        return 0
    fi
    gdb="$(find_gdb || true)"

    python3 - "$emu" "$gba_file" "$elf_file" "$gdb" "$SMOKE_FRAMES" <<'PY'
import os
import shutil
import signal
import socket
import subprocess
import sys
import time

emu, rom, elf, gdb, frames = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5])
GDB_PORT = 2345  # mGBA's fixed default GDB stub port for -g

env = dict(os.environ)
env.setdefault("SDL_VIDEODRIVER", "dummy")
env.setdefault("SDL_AUDIODRIVER", "dummy")
env.setdefault("QT_QPA_PLATFORM", "offscreen")

def launch(extra):
    cmd = [emu] + extra + [rom]
    if "qt" in os.path.basename(emu) and not env.get("DISPLAY") and shutil.which("xvfb-run"):
        cmd = ["xvfb-run", "-a"] + cmd
    return subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            stderr=subprocess.PIPE, start_new_session=True)

def stop(proc):
    if proc.poll() is None:
        try:
            os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(timeout=4)
        except Exception:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except Exception:
                pass
            proc.wait(timeout=2)

def port_busy(port):
    # Never probe mGBA's stub with connect(): a stray connection desyncs its GDB packet stream
    # ("Ignoring packet error") and the real gdb session then hangs. Read the LISTEN table instead.
    hexport = f":{port:04X}"
    found_table = False
    for table in ("/proc/net/tcp", "/proc/net/tcp6"):
        try:
            with open(table) as f:
                found_table = True
                for line in f.readlines()[1:]:
                    parts = line.split()
                    if len(parts) > 3 and parts[1].endswith(hexport) and parts[3] == "0A":
                        return True
        except OSError:
            pass
    if not found_table:  # non-Linux host: bind test (fails if something already listens)
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", port))
                return False
            except OSError:
                return True
    return False

def timed_launch():
    print(f"=== mGBA timed launch smoke test ({os.path.basename(emu)}, 3s alive check) ===")
    proc = launch([])
    try:
        rc = proc.wait(timeout=3)
        err = proc.stderr.read().decode("utf-8", errors="replace").strip()
        if rc != 0:
            raise SystemExit(f"[FAIL] {emu} exited early with code {rc}: {err[-600:]}")
        print(f"[WARN] {emu} exited cleanly before the 3s timeout (rc=0); boot not verified.")
    except subprocess.TimeoutExpired:
        stop(proc)
        print("mGBA timed launch PASSED (emulator stayed alive 3s). Install gdb-multiarch for a frame-count check.")

if not (gdb and elf and os.path.isfile(elf)):
    timed_launch()
    raise SystemExit(0)
if port_busy(GDB_PORT):
    print(f"[WARN] TCP port {GDB_PORT} busy; cannot use the mGBA GDB stub.", file=sys.stderr)
    timed_launch()
    raise SystemExit(0)

# Frame-count smoke test: break on bn::core::update() (called once per VBlank frame by every Butano game)
# and require it to be hit `frames` times. A hang, crash, or BN_ASSERT error screen never gets there.
print(f"=== mGBA + GDB smoke test ({os.path.basename(emu)}): require {frames} x bn::core::update() ===")
proc = launch(["-g"])
deadline = time.time() + 10
while time.time() < deadline and not port_busy(GDB_PORT):
    if proc.poll() is not None:
        err = proc.stderr.read().decode("utf-8", errors="replace").strip()
        raise SystemExit(f"[FAIL] {emu} exited before opening its GDB stub (rc={proc.returncode}): {err[-600:]}")
    time.sleep(0.1)
if not port_busy(GDB_PORT):
    stop(proc)
    raise SystemExit(f"[FAIL] mGBA GDB stub did not open on port {GDB_PORT} within 10s")

timeout = 15 + frames / 30.0
cmd = [gdb, "-q", "-nx", "-batch", elf,
       "-ex", "set pagination off", "-ex", "set confirm off",
       "-ex", f"target remote 127.0.0.1:{GDB_PORT}",
       "-ex", "break _ZN2bn4core6updateEv",
       "-ex", f"ignore 1 {frames - 1}",
       "-ex", "continue",
       "-ex", "info breakpoints",
       "-ex", "bt 4",
       "-ex", "kill"]
try:
    res = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, timeout=timeout)
    out = res.stdout
except subprocess.TimeoutExpired:
    stop(proc)
    raise SystemExit(f"[FAIL] ROM did not reach {frames} frames of bn::core::update() within {timeout:.0f}s "
                     f"(hang, crash or BN_ASSERT error screen). Debug: mgba -g {rom} + gdb-multiarch {elf}")
finally:
    stop(proc)

if "Function \"_ZN2bn4core6updateEv\" not defined" in out or "No symbol table" in out:
    print("[WARN] bn::core::update() symbol not found in ELF; frame-count check skipped.", file=sys.stderr)
    timed_launch()
    raise SystemExit(0)
hit = f"already hit {frames} time" in out
if not hit:
    raise SystemExit(f"[FAIL] GDB smoke test did not confirm {frames} frames:\n{out[-1500:]}")
print("\n".join(l for l in out.splitlines() if l.startswith("#")))
print(f"mGBA smoke test PASSED: booted and ran {frames} frames ({frames / 60.0:.1f}s @ 60 Hz) without hang/crash.")
PY
}

# --- 1:1 Port Fidelity Gate ---------------------------------------------------------------------

run_fidelity_gate() {
    local validator="$SCRIPT_DIR/verify_port_fidelity.py"
    if [ ! -f "$validator" ]; then
        echo "[ERROR] Fidelity gate validator not found: $validator" >&2
        return 1
    fi
    if ! command -v python3 >/dev/null 2>&1; then
        echo "[ERROR] 'python3' is required to run --fidelity-gate." >&2
        return 1
    fi
    echo "=== Running 1:1 Port Fidelity Gate (verify_port_fidelity.py --strict) ==="
    python3 "$validator" --strict --project-dir "$PROJ_DIR"
}

# --- Main ---------------------------------------------------------------------------------------

if [ "$FIDELITY_GATE" -eq 1 ]; then
    run_fidelity_gate
elif [ -f "$PROJ_DIR/PORT_AUDIT_MANIFEST.json" ]; then
    echo "[INFO] PORT_AUDIT_MANIFEST.json found in $PROJ_DIR; pass --fidelity-gate to enforce strict 1:1 fidelity checks."
else
    echo "[INFO] PORT_AUDIT_MANIFEST.json not found in $PROJ_DIR; pass --fidelity-gate once audit manifest is ready to enforce 1:1 fidelity."
fi

if [ "$MODE" = "host_only" ]; then
    run_host_tests
    exit 0
fi

if [ "$WITH_HOST_TESTS" -eq 1 ]; then
    run_host_tests
fi

if [ ! -f "Makefile" ] && [ "$MODE" != "check_only" ]; then
    echo "[ERROR] No Makefile found in $PROJ_DIR (copy resources/Makefile.butano.tmpl to Makefile first)." >&2
    exit 1
fi

check_gba_env

TARGET_NAME="$(find_target_name)"
ELF_FILE="$PROJ_DIR/${TARGET_NAME}.elf"
GBA_FILE="$PROJ_DIR/${TARGET_NAME}.gba"

newest_output() {
    # Newest ./*.<ext> in the project root, ignoring multiboot (_mb) builds.
    local f best=""
    for f in ./*."$1"; do
        [ -f "$f" ] || continue
        case "$f" in *_mb."$1") continue ;; esac
        if [ -z "$best" ] || [ "$f" -nt "$best" ]; then best="$f"; fi
    done
    echo "$best"
}

locate_outputs() {
    # Butano writes <TARGET>.elf/.gba to the project root; fall back to the newest one if TARGET is computed.
    if [ ! -f "$ELF_FILE" ]; then ELF_FILE="$(newest_output elf)"; fi
    if [ ! -f "$GBA_FILE" ]; then GBA_FILE="$(newest_output gba)"; fi
}

check_rom_hygiene() {
    local elf_file="$1"
    local gba_file="$2"
    local elf_q nm_raw="" nm_out=""
    elf_q="$(printf '%q' "$elf_file")"
    if nm_raw="$(tc_run "if ! command -v arm-none-eabi-nm >/dev/null 2>&1; then exit 127; fi; arm-none-eabi-nm $elf_q")"; then
        nm_out="$(printf '%s\n' "$nm_raw" | grep -E '__aeabi_(c?[fd](add|sub|rsub|mul|div|cmp|rcmp|neg|2)|u?[ilh]2[fd])' || [ $? -eq 1 ])"
        if [ -n "$nm_out" ]; then
            echo "[FAIL] Soft-float helper symbols found in $elf_file (replace float/double with bn::fixed/FixedQ12):" >&2
            printf '%s\n' "$nm_out" >&2
            return 1
        fi
        echo "Soft-float check PASSED (0 __aeabi_f*/__aeabi_d* symbols)."
    else
        echo "[WARN] arm-none-eabi-nm unavailable or failed; soft-float check skipped." >&2
    fi
    if [ -n "$gba_file" ] && [ -f "$gba_file" ]; then
        local sram_tag=""
        sram_tag="$(grep -ao 'SRAM_V[0-9]*' "$gba_file" | head -n1 || true)"
        if [ -n "$sram_tag" ]; then
            echo "SRAM save tag: $sram_tag"
        else
            echo "[WARN] No SRAM_V* save signature found in $gba_file." >&2
        fi
    fi
}

if [ "$MODE" = "check_only" ]; then
    echo "=== Check-Only Mode: Toolchain Verified ==="
    locate_outputs
    if [ -n "$ELF_FILE" ] && [ -f "$ELF_FILE" ]; then
        enforce_gba_budgets "$ELF_FILE" "$GBA_FILE"
        check_rom_hygiene "$ELF_FILE" "$GBA_FILE"
    else
        echo "[INFO] No built .elf found yet; environment & tools are ready."
    fi
    exit 0
fi

JOBS="$(cpu_jobs)"
BUILD_LOG="$(mktemp "${TMPDIR:-/tmp}/gba_build_log.XXXXXX")"
TMP_FILES+=("$BUILD_LOG")
echo "=== [1/3] Building Butano GBA ROM ($TARGET_NAME, -j$JOBS$( [ "$USE_DOCKER" -eq 1 ] && echo ", docker $DOCKER_IMAGE")) ==="
if ! tc_run "make -j$JOBS" 2>&1 | tee "$BUILD_LOG"; then
    echo "[FAIL] make failed (see errors above)." >&2
    exit 1
fi

# Zero-warning gate for project code (warnings inside the Butano library itself are ignored).
LIBBUTANO_RAW="$(makefile_var LIBBUTANO)"
BUTANO_FILTER_ARGS=(-F -e "$BUTANO_ROOT/")
if [ -n "${BUTANO:-}" ] && [ "${BUTANO%/}" != "$BUTANO_ROOT" ]; then
    BUTANO_FILTER_ARGS+=(-e "${BUTANO%/}/")
fi
if [ -n "$LIBBUTANO_RAW" ] && [[ "$LIBBUTANO_RAW" != *'$('* ]]; then
    LIBBUTANO_TRIM="${LIBBUTANO_RAW%/}"
    BUTANO_FILTER_ARGS+=(-e "${LIBBUTANO_TRIM}/")
    if [ "$(basename -- "$LIBBUTANO_TRIM")" = "butano" ]; then
        LIBBUTANO_PARENT="$(dirname -- "$LIBBUTANO_TRIM")"
        [ "$LIBBUTANO_PARENT" = "." ] || [ "$LIBBUTANO_PARENT" = "/" ] || BUTANO_FILTER_ARGS+=(-e "${LIBBUTANO_PARENT%/}/")
    fi
fi
PROJECT_WARNINGS="$(grep -E ':[0-9]+:([0-9]+:)? warning:' "$BUILD_LOG" | grep -v "${BUTANO_FILTER_ARGS[@]}" | sort -u || true)"
if [ -n "$PROJECT_WARNINGS" ]; then
    echo "$PROJECT_WARNINGS" >&2
    if [ "$ALLOW_WARNINGS" -eq 1 ]; then
        echo "[WARN] $(printf '%s\n' "$PROJECT_WARNINGS" | wc -l) compiler warning(s) in project sources (--allow-warnings)." >&2
    else
        echo "[FAIL] Compiler warnings in project sources (fix them, or pass --allow-warnings)." >&2
        exit 1
    fi
fi

locate_outputs
if [ -z "$GBA_FILE" ] || [ ! -f "$GBA_FILE" ]; then
    echo "[FAIL] make succeeded but no .gba was produced in $PROJ_DIR." >&2
    exit 1
fi
echo "ROM: $GBA_FILE"

echo "=== [2/3] Enforcing GBA Hardware Memory Budgets ==="
enforce_gba_budgets "$ELF_FILE" "$GBA_FILE"
check_rom_hygiene "$ELF_FILE" "$GBA_FILE"

echo "=== [3/3] Emulator Smoke Verification ==="
if [ "$RUN_EMU" -eq 1 ]; then
    run_mgba_smoke "$GBA_FILE" "$ELF_FILE"
else
    echo "[INFO] --no-emu: skipping mGBA smoke test."
fi

echo "ALL GBA BUILD & VERIFICATION CHECKS PASSED!"
