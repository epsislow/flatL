#!/data/data/com.termux/files/usr/bin/bash
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CXX=${CXX:-clang++}
TMP_BASE=${TMPDIR:-${PREFIX:-/data/data/com.termux/files/usr}/tmp}
mkdir -p "$TMP_BASE"
BIN=$(mktemp "$TMP_BASE/flatl-vulkan-probe.XXXXXX")
trap 'rm -f "$BIN"' EXIT HUP INT TERM

if ! command -v "$CXX" >/dev/null 2>&1; then
    echo "C++ compiler not found: $CXX" >&2
    exit 2
fi
if [ ! -e "${PREFIX:-/data/data/com.termux/files/usr}/lib/libvulkan.so" ]; then
    echo 'Termux Vulkan loader symlink is missing.' >&2
    exit 2
fi

printf '%s\n' '== Compile Vulkan enumeration probe =='
"$CXX" -std=c++17 -O2 -Wall -Wextra \
    "$SCRIPT_DIR/probe_vulkan.cpp" -lvulkan -o "$BIN"
printf '\n%s\n' '== Run Vulkan enumeration probe =='
"$BIN"
