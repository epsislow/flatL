#!/data/data/com.termux/files/usr/bin/bash
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CXX=${CXX:-clang++}
GLSLANG=${GLSLANG:-glslangValidator}
TMP_BASE=${TMPDIR:-${PREFIX:-/data/data/com.termux/files/usr}/tmp}
mkdir -p "$TMP_BASE"
BIN=$(mktemp "$TMP_BASE/flatl-vulkan-compute.XXXXXX")
SPV=$(mktemp "$TMP_BASE/flatl-vulkan-compute.XXXXXX.spv")
cleanup() { rm -f "$BIN" "$SPV"; }
trap cleanup EXIT HUP INT TERM

command -v "$CXX" >/dev/null 2>&1 || { echo "C++ compiler not found: $CXX" >&2; exit 2; }
command -v "$GLSLANG" >/dev/null 2>&1 || { echo "GLSL compiler not found: $GLSLANG" >&2; exit 2; }
[ -e "${PREFIX:-/data/data/com.termux/files/usr}/lib/libvulkan.so" ] || {
    echo 'Termux Vulkan loader symlink is missing.' >&2
    exit 2
}

printf '%s\n' '== Compile compute shader to SPIR-V =='
"$GLSLANG" -V --target-env vulkan1.0 "$SCRIPT_DIR/add.comp" -o "$SPV"
printf '\n%s\n' '== Compile Vulkan host program =='
"$CXX" -std=c++17 -O2 -Wall -Wextra \
    "$SCRIPT_DIR/compute_vulkan.cpp" -lvulkan -o "$BIN"
printf '\n%s\n' '== Dispatch compute shader and verify output =='
"$BIN" "$SPV"
