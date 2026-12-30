#!/data/data/com.termux/files/usr/bin/bash
# First-stage Android/Termux GPU environment probe for FlatL math_gpu.
# This script only inspects the installed Vulkan/OpenCL environment; it does
# not claim that a GPU kernel was executed.
set -u

say() { printf '%s\n' "$*"; }
section() { printf '\n== %s ==\n' "$*"; }

PREFIX_VALUE=${PREFIX:-}
if [ -z "$PREFIX_VALUE" ] && [ -n "${TERMUX_PREFIX:-}" ]; then
    PREFIX_VALUE=$TERMUX_PREFIX
fi

section 'Platform'
say "uname: $(uname -a 2>&1)"
say "PREFIX: ${PREFIX_VALUE:-<unset>}"
if command -v getprop >/dev/null 2>&1; then
    for key in ro.build.version.release ro.build.version.sdk ro.product.cpu.abi ro.hardware ro.hardware.vulkan; do
        value=$(getprop "$key" 2>/dev/null || true)
        [ -n "$value" ] && say "$key: $value"
    done
else
    say 'getprop: unavailable (not an Android shell or not in PATH)'
fi

section 'GPU / Vulkan system files'
for path in \
    /system/lib64/libvulkan.so /system/lib/libvulkan.so \
    /vendor/lib64/libvulkan.so /vendor/lib/libvulkan.so \
    /vendor/lib64/hw /vendor/lib/hw \
    "${PREFIX_VALUE:+$PREFIX_VALUE/lib/libvulkan.so}"; do
    [ -n "$path" ] || continue
    if [ -e "$path" ]; then
        ls -ld "$path" 2>&1
    else
        say "missing: $path"
    fi
done

section 'Relevant installed packages'
if command -v dpkg-query >/dev/null 2>&1; then
    dpkg-query -W -f='${binary:Package}\t${Version}\n' 2>/dev/null \
        | grep -Ei 'vulkan|opencl|ocl|shaderc|spirv|mesa|clinfo' || true
elif command -v pkg >/dev/null 2>&1; then
    pkg list-installed 2>/dev/null \
        | grep -Ei 'vulkan|opencl|ocl|shaderc|spirv|mesa|clinfo' || true
else
    say 'No dpkg-query/pkg package listing command found.'
fi

section 'Diagnostic tools'
for tool in vulkaninfo clinfo glslc glslangValidator spirv-as; do
    if command -v "$tool" >/dev/null 2>&1; then
        say "$tool: $(command -v "$tool")"
    else
        say "$tool: not installed"
    fi
done

section 'Vulkan enumeration'
if command -v vulkaninfo >/dev/null 2>&1; then
    tmp=$(mktemp "${TMPDIR:-/tmp}/flatl-vulkan-probe.XXXXXX") || exit 2
    if vulkaninfo >"$tmp" 2>&1; then
        say 'vulkaninfo: SUCCESS'
        grep -E '(^GPU[0-9]+:|deviceName[[:space:]]*=|driverName[[:space:]]*=|driverInfo[[:space:]]*=|apiVersion[[:space:]]*=|deviceType[[:space:]]*=|queueFlags[[:space:]]*=|queueCount[[:space:]]*=)' "$tmp" \
            | head -n 100 || true
        if grep -Eq 'queueFlags[[:space:]]*=.*(COMPUTE|VK_QUEUE_COMPUTE_BIT)' "$tmp"; then
            say 'compute_queue: PRESENT (according to vulkaninfo output)'
        else
            say 'compute_queue: NOT CONFIRMED (inspect full vulkaninfo output if needed)'
        fi
        if grep -Eiq 'deviceName[[:space:]]*=.*(llvmpipe|lavapipe|software)' "$tmp"; then
            say 'device_classification: POSSIBLE SOFTWARE RENDERER; verify before treating this as GPU compute'
        fi
    else
        rc=$?
        say "vulkaninfo: FAILED (exit=$rc)"
        tail -n 80 "$tmp" || true
    fi
    rm -f "$tmp"
else
    say 'vulkaninfo is not installed; Vulkan device enumeration was not attempted.'
fi

section 'OpenCL enumeration'
if command -v clinfo >/dev/null 2>&1; then
    tmp=$(mktemp "${TMPDIR:-/tmp}/flatl-opencl-probe.XXXXXX") || exit 2
    if clinfo >"$tmp" 2>&1; then
        say 'clinfo: SUCCESS'
        grep -Ei 'Number of platforms|Platform Name|Platform Vendor|Number of devices|Device Name|Device Type|Device Version|Driver Version|Device Available|Compiler Available' "$tmp" \
            | head -n 100 || true
    else
        rc=$?
        say "clinfo: FAILED (exit=$rc)"
        tail -n 60 "$tmp" || true
    fi
    rm -f "$tmp"
else
    say 'clinfo is not installed; OpenCL enumeration was not attempted.'
fi

section 'Result'
say 'This is an environment-discovery probe only. It does NOT compile or dispatch a compute kernel.'
say 'Send the complete output back before selecting the backend or adding GPU runtime dependencies to FlatL.'
