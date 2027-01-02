# FlatL `math_gpu` — Android/Termux feasibility probe

This is the first, dependency-light diagnostic step. It records the Android
runtime, likely Vulkan loader/driver locations, installed GPU-related Termux
packages, and (when already installed) Vulkan/OpenCL device enumeration.

It intentionally does **not** install packages, change loader selection, set
`VK_ICD_FILENAMES`, modify system files, or claim that a compute kernel ran.
The output is used to decide which backend can be tested safely on this device.

## Run on Android/Termux

```sh
bash test/math_gpu/probe_android.sh
```

If the repository is not the current directory, pass the script's full path.

## What the result means

- A Vulkan loader library existing is not proof that a usable physical GPU is
  visible to the Termux process.
- A Vulkan physical device is not proof that it exposes a compute-capable queue.
- A software Vulkan device (for example, lavapipe/llvmpipe) must not be reported
  as hardware GPU execution.
- OpenCL is only enumerated if `clinfo` is already installed; no OpenCL package
  is installed or selected by this probe.
- A successful enumeration is still only a prerequisite. A separate test must
  compile and dispatch a compute shader, read back its output, and verify it.

## Compute regression cases

- `003_compute_two_inputs`: element-wise operation over two inputs (packed into
  one storage buffer for this backend probe).
- `004_compute_boundaries`: guarded dispatch at 1, 63, 64, 65, 256, and 1024
  elements. Zero-length lists are intentionally not dispatched; the future
  FlatL API should handle those without a GPU submission.
- `005_repeat_dispatch`: repeated submissions reuse the same pipeline and
  command buffer and verify cumulative results.

The current native probes validate Vulkan mechanics, not the future FlatL
expression parser or `math_gpu` public API.
- `006_device_lifecycle`: creates and destroys a Vulkan instance, logical
  device, and compute command pool 16 times in one process.
- `007_invalid_shader`: supplies a deliberately missing SPIR-V path to the
  existing compute probe and verifies its expected error exit after partial
  Vulkan initialization. The probe's common teardown path must release all
  resources created before shader loading failed.
- `008_invalid_shader_size`: rejects a 3-byte SPIR-V input before calling `vkCreateShaderModule`, after the compute probe has already created Vulkan resources; verifies the error exit and shared cleanup path.
- `009_fence_sync`: submits the same recorded compute command buffer eight
  times, waits for each submission with a Vulkan fence, resets the fence
  between submissions, and verifies the final host-visible buffer contents.
  This exercises explicit completion synchronization without using
  `vkQueueWaitIdle` for each dispatch.

### 010 — C runtime context

Builds and exercises the same C Vulkan runtime context that is linked into the
optional FlatL VM build. The context owns one Vulkan instance, selected compute
physical device, logical device, compute queue, and resettable command pool.
The test creates and destroys eight independent contexts and checks that the
selected queue supports compute. It does not depend on a vendor, device name,
fixed queue-family index, or memory-heap layout.
- `011_buffer_memory`: allocates host-visible storage/transfer buffers, writes
  and reads data through persistent mappings, checks out-of-range and zero-size
  requests, and verifies that runtime teardown releases a still-owned buffer.
  Coherent memory is preferred but non-coherent memory is handled with flush
  and invalidate operations; no memory-type index or vendor-specific heap is
  assumed.

## FlatL regression suite (`run_tests -e math_gpu`)

Build the optional GPU stack and refresh the test harness after toggling `math_gpu`:

```sh
make math_gpu=1 flvm flc mkfb bin/libflat_math_gpu.so run_tests -j4
bin/run_tests -e math_gpu -y4
```

Desktop/WSL prerequisites for the full suite: `libvulkan-dev`, a usable Vulkan
compute device, and `glslang-tools` (for SPIR-V generation when shaders change).

Each `case.toml` may declare capability gates read from `bin/flvm --gpuflags`:

- `mods = "gpu:f64"` — skip the case when `shaderFloat64` is not available
  (typical on some Android/Termux devices).
- `mods = "gpu:s64"` / `mods = "gpu:u64"` — skip when `shaderInt64` is not available.
- `mods = "gpu:s16"` / `mods = "gpu:u16"` — skip when `shaderInt16` is not available.
- `mods_absent = "gpu:f64"` — skip when `shaderFloat64` **is** available, for
  cases that document the no-F64 GPU gap (for example lossy integer-to-F64 RPN).
- `mods_absent = "gpu:s64"` — skip when `shaderInt64` **is** available, for cases
  such as `#266` that document the no-int64 aggregate gap.
- `mods_absent = "gpu:s16"` — skip when `shaderInt16` **is** available, for cases
  such as `#277` (S16 broadcast aggregates without int16 RPN).

Strict `calc_list` (without the `lossy` tag) permits S64/U64 values that are
exactly representable as binary64 and rejects values that would lose integer
precision with `math_gpu.calc.type` (`#20`, `#22`, `#288`, `#289`). The `lossy`
tag permits precision-losing S64/U64-to-F64 promotion (`#21`, `#23`), but it
does not bypass GPU capability checks: without `shaderFloat64`, the expression
still fails with `math_gpu.calc.gpu_unsupported` (`#216`, `#217`). Integer
arithmetic overflow remains an error in either mode.

### Scalar `math_gpu.calc()` aggregates (F32 slice)

`mg.calc('…')` with `sum(...)` / `count(...)` is a separate path from
`calc_list`: aggregate expressions are typed and validated on the host, each
`sum` argument is lowered through the existing typed RPN machinery, and
reductions run on the GPU. Current milestone coverage:

- F32 element-wise arguments and `sum` / `min` / `max` / `avg` / `count`.
- F64 aggregates on `calc()` (`#236`–`#239`): same operators on `f64[]`, gated with
  `mods = "gpu:f64"`; without `shaderFloat64`, `#239` expects `math_gpu.calc.gpu_unsupported`.
- S32 aggregates: step 1 `#240`–`#243` (`sum` / `count`, broadcast, glue); step 2
  `#244`–`#253` (`min` / `max` / `avg`, empty-list rules, multi-reduction compose).
- U32 aggregates (step 3): `#254`–`#259` — same operators on `u32[]` using the i32 reduce
  shader with unsigned mode.
- S64/U64 aggregates (step 4): `#260`–`#265` with `mods = "gpu:s64"` or `gpu:u64`; `#266`
  expects `gpu_unsupported` without `shaderInt64` (`mods_absent = "gpu:s64"`).
- Narrow integer aggregates (step 5): `#267`–`#278` on `s8`/`u8`/`s16`/`u16[]` via the i32
  reducer; `#268`/`#270`/`#273`/`#275` gate on `mods = "gpu:s16"` when broadcast or
  compose needs int16 RPN; `#276` uses `mods = "gpu:u16"`; `#277` expects
  `gpu_unsupported` without `shaderInt16` (`mods_absent = "gpu:s16"`).
- `avg` uses the GPU `sum` reduction, then divides by the list length on the host
  (parallel sum order may differ slightly from sequential mean within normal `f32` tolerance).
- Empty list: `sum` and `count` → `0`; `min`, `max`, and `avg` → range error (`#228`, `#235`).
- Scalar broadcast inside one reduction argument (e.g. `sum(values - offset)`).
- Multiple independent reductions may use lists of different lengths; arithmetic
  between reduction results is evaluated on the host in F32 (`count` is coerced).
  Examples: two `max`/`min` calls, or `sum + max - min` in one expression (`#229`–`#231`).
- Within one reduction argument, all lists must have the same length (`#224`).
- Scalar-only reduction arguments are rejected (`#223`).
- `sum` + `count` may appear in the same expression (`#221`).
- Empty lists: `sum` → `0`, `count` → `0` (`#220`).
- Floating-point `sum` uses parallel GPU reduction; association order may differ
  from sequential CPU summation within normal `f32` tolerance.

#### `calc()` aggregate coverage matrix (regression anchors)

| Kind | Sum / count / glue | min / max / avg / empty / compose | Capability gap test |
|------|-------------------|-----------------------------------|---------------------|
| `f32[]` | `#214`–`#221`, `#280`–`#282` (`filter`) | `#222`–`#235` | — |
| `f32[]` `calc_list` `filter` | — | — | `#279` |
| `f64[]` | — | `#236`–`#238` | `#239` (`mods_absent = "gpu:f64"`) |
| `s32[]` | `#240`–`#243` | `#244`–`#253` | — |
| `u32[]` | `#254` | `#255`–`#259` | — |
| `s64[]` / `u64[]` | `#260`–`#262` / `#263` | `#264`–`#265` | `#266` (`mods_absent = "gpu:s64"`) |
| `s8[]` / `u8[]` | `#267`, `#272` / `#269` | `#271`, `#274`, `#278` | — |
| `s16[]` / `u16[]` | `#268` / `#276` | `#270`, `#273`, `#275` | `#277` (`mods_absent = "gpu:s16"`) |

Implementation status and performance notes for aggregates: plan §15.8.

User-facing API reference (with examples): [doc_src/natives/math_gpu.md](../../doc_src/natives/math_gpu.md) (also in offline docs site under **Math natives**).

### 126 — concurrent runtime-worker dispatch

Starts four FlatL child tasks before waiting for any of them, then runs the
program with four native runtime workers. Each child calls `math_gpu.calc_list`
with independent `f32` inputs. The C harness repeats the worker-pool run three
times, checks that all four tasks complete successfully, and verifies all four
distinct result lists. The case requires the optional `libflat_math_gpu.so`
plugin and a working Vulkan compute device.

### 127 — concurrent runtime-worker dispatch stress

Starts eight FlatL child tasks before waiting for any of them, then runs the
program with eight native runtime workers. Each child performs ten independent
`math_gpu.calc_list` calls using its own `f32` input lists. The C harness checks
that all eight tasks complete successfully and that each of the eight distinct
result lists is emitted exactly ten times (80 dispatches total), then verifies
worker shutdown and runtime teardown. The case requires the optional
`libflat_math_gpu.so` plugin and a working Vulkan compute device.
