# `math_gpu` — design and implementation plan

**Status:** implemented in-tree (Vulkan compute backend; `calc_list` + scalar aggregates and `filter()` in `calc()` per §15–§15.9; user docs: `doc_src/natives/math_gpu.md`)
**Scope:** optional GPU-accelerated numeric expression evaluation
**Public module name:** `math_gpu`

## 1. Goals

- Add an optional native module for evaluating numeric expressions on a GPU.
- Keep the public API small and consistent with the existing `math.calc()` expression model.
- Make scalar and element-wise/list results explicit in the API.
- Preserve predictable FlatL value types, validation, and error behavior.
- Avoid requiring a GPU at build time or runtime for the rest of FlatL.
- Measure end-to-end performance, including data preparation and host/device transfers; do not assume that GPU execution is faster for small inputs.

## 2. Non-goals for the first version

- Replacing or changing `math`, `math.stats`, or `math.mdim`.
- Automatically moving arbitrary FlatL program execution to the GPU.
- Supporting arbitrary FlatL code, native calls, side effects, or callbacks inside GPU expressions.
- Promising acceleration for scalar or small workloads.
- Committing to a GPU vendor, API, or hardware family before the backend evaluation.
- Introducing implicit CPU/GPU data residency or a general-purpose tensor subsystem in v1.

## 3. Proposed public API

```flat
use native math_gpu with G

G.calc('a * b + c') -> result
G.calc_list('a * b + c') -> results
```

Canonical names are `math_gpu.calc()` and `math_gpu.calc_list()`.

### `math_gpu.calc(expression)`

- Accepts only the expression string; there is no separate `variables` argument.
- Identifiers are resolved from the current FlatL execution context using the same language-level variable lookup model as `math.calc()`.
- Object paths are resolved using the existing FlatL object-path semantics.
- Evaluates one scalar expression and returns one `NUMBER`.
- The result is not wrapped in a list.
- Reductions are not implicit. If reductions are later supported, they must be explicit in the expression/API contract.

### `math_gpu.calc_list(expression)`

- Accepts only the expression string; there is no separate `variables` argument.
- Identifiers are resolved from the current FlatL execution context, as for `calc()`.
- Evaluates an element-wise expression and returns a FlatL `LIST` of `NUMBER` values.
- At least one referenced variable must be a one-dimensional list and supplies the iteration domain.
- Referenced list variables must have equal lengths. No implicit broadcasting **between lists** is performed (two lists of different lengths in one expression are rejected).
- Referenced **scalar** numeric variables are constant across all elements (scalar broadcast is allowed, as in `a + 2` or `values - offset`).
- The result is a list even when the input contains one element. An empty iteration domain produces an empty list.
- The expression is parsed once into backend-neutral IR and that IR is evaluated for each element; identifiers remain references in the IR and are not resolved during parsing.

These signatures are final for v1: `calc(expression)` and `calc_list(expression)`. Do not add a variables object/map or positional variable arguments. Variable resolution is part of the FlatL language execution context, not a separate API input.

## 4. Expression language

- Reuse the established `math.calc()` expression concepts where practical: numeric literals, identifiers, parentheses, unary operators, arithmetic operators, and documented precedence.
- Parse expressions on the host into a validated, backend-neutral expression representation (AST or equivalent IR).
- Keep identifiers and object paths as unresolved references in the IR; resolve them against the active FlatL execution context during evaluation.
- For `calc_list()`, reuse one parsed IR across the element loop, substituting the current element only when reading a list-valued variable.
- Do not pass raw expression text to a GPU driver/compiler as an unrestricted source fragment.
- Define the supported functions/operators as an explicit whitelist. Each operation must have documented domain, exceptional-value, and precision behavior.
- Reject unsupported syntax and non-numeric variables before dispatching work to the device.
- Keep expression semantics consistent between scalar and list evaluation, apart from the list iteration model.

## 5. Execution model

1. Validate the expression argument and parse it, or reuse a cached validated representation.
2. Resolve referenced FlatL identifiers from the active execution context; do not accept a separate variables argument.
3. For `calc_list()`, determine the iteration length from referenced list variables, verify equal lengths, and retain scalar variables as constants.
4. Select an available backend and prepare its inputs.
5. Execute the generated kernel.
6. Read back the result and convert it to FlatL `NUMBER` or `LIST` values.
7. Release temporary device and host resources on every success and failure path.

The host-side parser and semantic validation must be independent of the selected GPU backend. Backend-specific code generation consumes only the validated representation.

## 6. Backend strategy

- Keep a backend abstraction so the public API and expression semantics do not depend on one GPU API.
- Evaluate candidate technologies (initially OpenCL and Vulkan compute; consider CUDA or WebGPU only if platform requirements justify them).
- Compare availability, driver/runtime deployment, Android/Linux/Windows support, build complexity, maintenance burden, kernel compilation, memory management, and testability.
- Do not select a backend in this plan. Record the decision, supported platforms, and reasons in a follow-up decision document after a small feasibility prototype.
- Backend absence or initialization failure must produce a clear, deterministic error unless an explicit CPU fallback policy is later approved.
- CPU fallback must not be silently presented as GPU execution. If added, its selection and reporting behavior must be explicit.

## 7. Resource and concurrency rules

- Define ownership for backend contexts, devices, compiled kernels, buffers, and per-call resources.
- No FlatL VM/list pointers may be retained by asynchronous device work after the native call returns unless a separately specified lifetime mechanism guarantees their validity.
- Initial implementation should use a synchronous native-call boundary unless asynchronous execution is separately designed and justified.
- Ensure cleanup is safe after partial initialization, allocation failure, compilation failure, dispatch failure, and readback failure.
- Avoid global mutable backend state without an explicit thread-safety and shutdown design.

## 8. Numeric behavior

- Document the device numeric representation and conversion from/to FlatL `NUMBER`.
- Define behavior for division by zero, invalid function domains, NaN, infinity, overflow, and underflow.
- Define whether results are compared with CPU evaluation using exact or tolerance-based checks; tolerance must be operation- and precision-aware.
- Do not promise bit-for-bit equivalence with CPU `libm` where GPU implementations may differ.
- Preserve deterministic validation errors for malformed expressions and invalid input types, regardless of backend.

## 9. Performance policy

- Benchmark the full call, not only kernel execution: parsing/cache lookup, allocation, upload, dispatch, synchronization, readback, and FlatL result construction.
- Include small, medium, and large workloads to identify the crossover point where GPU execution is beneficial.
- Keep benchmarks separate from correctness tests.
- Consider a documented minimum workload threshold only after measurements on supported platforms.
- Kernel caching may be added after the initial execution path is correct. Cache keys must include the normalized expression/IR, backend/device identity, and relevant compilation options.

## 10. Testing strategy

- Parser and semantic tests independent of hardware.
- Expression precedence, unary operators, parentheses, and supported-function tests.
- Scalar result type and list result type tests, including a one-element list and an empty list.
- Identifier and object-path resolution from the active FlatL execution context, without a separate variables argument.
- Scalar variables mixed with equal-length list variables; mismatched list lengths and invalid-type tests.
- Numeric edge cases: zero divisors, domain errors, NaN/infinity, and large/small magnitudes.
- CPU reference comparisons with documented tolerances.
- Backend lifecycle and failure-path tests, including unavailable device and partial initialization.
- Concurrency and teardown tests before enabling concurrent calls.
- Performance benchmarks across workload sizes and supported devices.
- Test suites must distinguish “backend unavailable/skipped” from a successful GPU execution.

## 11. Implementation phases

### Phase 0 — semantic specification

- Finalize argument shape for `calc()` and `calc_list()`.
- Define expression grammar and supported operations.
- Define list iteration, shape compatibility, and empty-list behavior.
- Define numeric precision and error semantics.
- Decide whether v1 requires a GPU or permits an explicitly visible CPU fallback.

**Exit criteria:** API and semantics are documented with examples and testable acceptance criteria.

### Phase 1 — backend feasibility spike

- Build a minimal standalone probe for the leading backend candidates.
- Verify device discovery, buffer allocation, kernel compilation, dispatch, readback, and clean teardown.
- Measure deployment and build implications on target platforms.

**Exit criteria:** one backend is selected with documented platform support and rationale, or the project is stopped/re-scoped based on feasibility.

### Phase 2 — host expression pipeline

- Implement a backend-neutral parser and validated IR.
- Keep identifiers and object paths unresolved until evaluation against the active FlatL context.
- Evaluate the IR independently of parsing; keep existing `math.calc()` behavior unchanged.
- Add parser and semantic tests without requiring a GPU.

**Exit criteria:** deterministic parse/validation behavior and complete host-side tests. The independent `math_gpu` parser, IR, and IR evaluator have been implemented; runtime validation remains tracked by the repository test results.

### Phase 3 — minimal GPU `calc_list()` path

- Implement one-dimensional element-wise execution for a deliberately small operator set.
- Add backend resource ownership and failure cleanup.
- Validate result conversion and CPU-reference tolerances.

**Exit criteria:** correctness tests pass on an available supported device; unavailable-device behavior is tested separately.

### Phase 4 — scalar `calc()` path

- Implement scalar evaluation using the same expression semantics.
- Confirm whether GPU dispatch is useful for scalar work; avoid dispatch overhead if measurements show no benefit, but do not misrepresent CPU execution as GPU execution.

**Exit criteria:** scalar return contract and performance behavior are documented and tested.

### Phase 5 — expansion and optimization

- Expand the operator/function whitelist based on demand.
- Add kernel caching only after profiling demonstrates value.
- Evaluate batching, reusable buffers, and explicit CPU fallback as separate decisions.
- Add additional ranks/broadcasting only through a separately specified extension.

**Exit criteria:** every added capability has semantic tests, failure-path coverage, and benchmark evidence.

## 12. Open decisions

1. Which numeric precision is required in v1 (`f64`, `f32`, or an explicit mode)?
2. Which operators/functions are in the initial whitelist?
3. Which platforms and minimum GPU capabilities are mandatory?
4. Is CPU fallback desirable, and how should it be made observable?
5. Should scalar `calc()` use the GPU only when an expression/workload justifies it, or should the API strictly require GPU execution?

## 13. Acceptance principles

- The API names and result types are unambiguous: `calc()` returns `NUMBER`; `calc_list()` returns `LIST`.
- Existing math modules and their behavior remain unchanged.
- Expression parsing and validation are backend-neutral and tested without hardware.
- GPU execution is never claimed unless a GPU backend actually ran the work.
- Every device resource has a clear owner and all failure paths release resources.
- Performance claims are based on end-to-end measurements on identified hardware and software versions.

## 14. Decisions recorded for typed `calc_list()` and nested expressions

The following decisions extend the original v1 plan. They are implementation requirements, not a change to the public API.

### 14.1 Supported FlatL element types

`math_gpu.calc_list()` is to support only concrete types that already exist in FlatL:

- Signed integers: `s8`, `s16`, `s32`, `s64`.
- Unsigned integers: `u8`, `u16`, `u32`, `u64`.
- Floating point: `f32`, `f64`.
- Boolean: `b`.

Do not add `s2`, `s4`, `u2`, or `u4`; these are not part of the current FlatL slot-type set. Do not introduce any new FlatL language types as part of this work.

### 14.2 Explicit typed-list contract

- A list variable referenced by `calc_list()` must have an explicit FlatL list type declaration, for example `a:s32[] = [1, 2, 3]` or `flags:b[] = [true, false]`.
- The declared element type is authoritative. `calc_list()` must not infer the contract by scanning list elements.
- Reject untyped list variables rather than accepting them based on their current contents.
- Type-contract validation must use existing runtime slot metadata and remain O(1) with respect to list length. Do not add a per-element O(n) validation pass.
- Existing equal-length list requirements and scalar broadcasting rules remain unchanged.

### 14.3 Typed nested-expression pipeline

- Nested expressions must be supported for all listed types, subject to the operator's defined type and device-capability requirements.
- Every IR node must retain its concrete semantic type. Do not normalize all integer nodes to S32 or all comparison nodes to an integer type.
- Extend the RPN/IR-to-shader path so nested operations preserve signedness, bit width, floating-point precision, and Boolean semantics from leaves through intermediate results.
- The direct/simple-expression path and nested-expression path must follow the same documented type rules. A type must not be accepted by validation if the selected execution path cannot preserve its semantics.
- Do not silently narrow, reinterpret, or lose precision. Unsupported type/operator combinations must fail through the existing `math_gpu` panic/error mapping.

### 14.4 Boolean semantics

- `b` is a distinct semantic type; it is not an alias for `u8`, `u32`, or another numeric type.
- Boolean values may use a wider physical GPU transport representation when required by the shader/storage layout, but that representation must not change their FlatL type.
- Boolean list inputs must be validated from their declared `b[]` type metadata without scanning the list. Values produced or stored through the normal FlatL typed-list rules must retain Boolean validity.
- Comparisons continue to produce S32 `0`/`1` results, preserving the established `math_gpu` contract; do not change comparison results to `b`.
- FlatL does not currently define `&&`, `||`, or `!`; do not add logical operators as part of this work.
- Do not add implicit conversions between Boolean and numeric types. Any future explicit conversion must be separately specified.

### 14.5 GPU capability and error behavior

- `f64` execution requires the device's `shaderFloat64` capability. Enable the feature only when supported; otherwise report the established unsupported-GPU error. Do not fall back to CPU.
- Other type/operation capability requirements must be checked before dispatch. Do not claim GPU execution when the device did not execute the expression.
- Preserve the existing FlatL panic mechanism and established `math_gpu` panic reasons; do not introduce a separate user-facing error channel.
- Preserve the existing `math.calc()` implementation and behavior. This work is confined to `math_gpu` and its tests/plan.

### 14.6 Implementation and validation order

1. Audit and document the existing FlatL slot representations and the current `math_gpu` IR, RPN, serialization, and shader paths for all eleven types.
2. Extend the IR with concrete per-node type information and explicit Boolean node semantics.
3. Extend the GPU representation/serialization and RPN evaluator for the integer types, including correct signed and unsigned behavior and width limits.
4. Extend floating-point nested expressions, with `f64` guarded by `shaderFloat64`.
5. Add Boolean inputs and equality/inequality comparisons; keep Boolean distinct from numeric types and do not add logical operators.
6. Add tests for every supported declared list type, nested operations, type mismatches, overflow/range behavior, Boolean semantics, unsupported device capabilities, and existing panic mapping.
7. Run the `math_gpu` suite on available hardware; capability-dependent tests must be reported as skipped when the device lacks the required feature. Keep the existing F64 capability-gated test behavior.

### 14.7 Existing and nested 64-bit integer execution

- Keep the existing direct `s64`/`u64` arithmetic path and its 32-bit-limb overflow checks; do not reimplement or weaken those checks.
- Nested `s64`/`u64` RPN expressions use a separate shader that requires Vulkan `shaderInt64`. Check the selected device capability before creating/dispatching that pipeline.
- This integer path is independent of `shaderFloat64`; a device may execute nested `s64`/`u64` while `f64` remains unavailable.
- Preserve exact 64-bit values through constants, list serialization, intermediate RPN values, and result decoding. Never route them through `double`.
- If `shaderInt64` is unavailable, report the existing unsupported-GPU error. Do not fall back to CPU or silently use the direct path for a nested expression.
- Preserve per-node signedness and detect signed overflow, unsigned overflow/underflow, and division by zero in the shader. Comparisons across signed and unsigned 64-bit operands must use mathematically correct signed/unsigned ordering.

The implementation must be delivered in strictly incremental patches against the latest agreed source state. Each patch must be checked against that exact base before delivery. Do not modify unrelated modules or add build-time/runtime dependencies as part of this work.

#### 14.7.1 64-bit RPN boundary regression coverage

- Add a regression for unary negation of `INT64_MIN`; it must report the existing `math_gpu.calc.range` panic.
- Exercise mixed `s64`/`u64` ordering at the signed minimum, zero, signed maximum, and unsigned maximum.
- Exercise exact equality between signed and unsigned values, including values above the binary64 exact-integer range.
- Keep comparisons mathematically signed/unsigned; never reinterpret a negative `s64` as a large positive `u64`.


## 14.8 Single-dispatch numeric validation

- Do not perform per-element numeric evaluation or preflight on the CPU. The CPU may parse the expression, construct and type-check the IR, validate list lengths and declared slot types, check device capabilities, and serialize inputs/program data.
- Numeric evaluation and value-dependent validation must happen in the GPU shader during the same dispatch. This includes overflow/underflow, invalid conversions, division or modulo by zero, non-finite floating-point results, and the defined FlatL numeric range checks.
- Use a dedicated GPU status buffer, separate from the result buffer. The shader reports failure status atomically; the host reads the status after the single dispatch and maps it through the existing `math_gpu` panic mechanism.
- Do not reserve an extra result element for status, and do not let status writes alias result storage.
- A failed element must not cause CPU reevaluation or a CPU fallback. If an operation cannot yet be validated correctly on the GPU, keep that operation unsupported until its shader-side validation is implemented.
- Preserve one dispatch per `calc_list()` evaluation. Do not add a second validation dispatch.

## 15. Scalar aggregate expressions in `math_gpu.calc()`

`math_gpu.calc()` is intended for GPU-heavy work over lists that produces one scalar result. It is not intended to offload ordinary scalar-only arithmetic, where dispatch and transfer overhead would dominate. `math_gpu.calc_list()` remains the element-wise API and returns a list.

### 15.1 Initial public API

The first aggregate-expression version supports these functions:

- `sum(expr)` — sum all values produced by the element-wise expression.
- `min(expr)` — minimum value produced by the expression.
- `max(expr)` — maximum value produced by the expression.
- `avg(expr)` — arithmetic mean of the values produced by the expression.
- `count(expr)` — number of values produced by the expression (not a count of nonzero values).

Examples:

```flat
 total = math_gpu.calc('sum(values)')
 total = math_gpu.calc('sum(values - pi)')
 total = math_gpu.calc('sum(a+1-b) - min(c)')
 total = math_gpu.calc('sum(a) + max(b) * avg(c) - count(d)')
```

Whitespace in the examples is illustrative; normal FlatL expression whitespace rules apply.

### 15.2 Reduction argument and scalar rules

- Every reduction call must contain at least one list-valued variable/path in its argument expression. A scalar-only argument such as `sum(pi + 10)` or `min(scale)` is invalid.
- Scalar variables and numeric literals are allowed alongside list variables. They are broadcast over the list elements, e.g. `sum(values - pi)`.
- Each reduction argument is evaluated element-wise first, then reduced to one scalar.
- Arithmetic outside reduction calls operates on scalar results. Multiple independent reductions may use lists of different lengths, e.g. `sum(a) + min(b)`.
- Within one reduction argument, all referenced lists must have the same length. Scalar values broadcast; lists of different lengths in the same element-wise expression are a structural/type error.
- The same list-length rule applies to nested element-wise subexpressions within one reduction argument.
- `calc()` returns one scalar `NUMBER`; `calc_list()` continues to return a `LIST` and does not gain aggregate-call semantics as part of this work.

### 15.3 Empty-list behavior

- `sum(expr)` over an empty list returns numeric zero.
- `count(expr)` over an empty list returns integer zero.
- `min(expr)`, `max(expr)`, and `avg(expr)` over an empty list report the established `math_gpu` range/error panic; they must not invent a value.

### 15.4 Explicitly out of scope for the first aggregate version (superseded for `filter` by §15.9)

- Conditional aggregates such as `sumif`, `countif`, and `minif` (use `filter` + aggregate instead where applicable).
- ~~Filtering expressions such as `filter(condition, expr)`.~~ — see §15.9.
- ~~Conditions/predicates inside aggregate arguments.~~ — allowed when wrapped in `filter(cond, expr)`.
- Grouping by keys, `GROUP BY`, or keyed aggregation.
- Additional aggregates beyond `sum`, `min`, `max`, `avg`, and `count`.
- CPU fallback or CPU per-element numeric evaluation.

Keep the parser/IR design extensible enough for conditional aggregate aliases (`sumif`, …) and further `filter` typing without breaking §15.9 semantics.

### 15.5 GPU execution and numeric semantics

- The CPU parses the full expression, resolves identifiers and declared types, builds/types the expression plan, checks structural constraints (including per-reduction list lengths), checks device capabilities, and prepares GPU inputs. It must not evaluate list elements or perform CPU numeric preflight.
- List element-wise operations and aggregate reductions execute on the GPU. Input lists and intermediate element-wise/reduction values remain GPU-resident where practical; only the final scalar and status are read back to the CPU.
- A reduction over a large list may require hierarchical/multi-stage GPU dispatches. Do not promise a single dispatch when the reduction size or device workgroup limits require multiple stages. Do not copy intermediate arrays back to the CPU between stages.
- Every value-dependent numeric validation (overflow, invalid conversion, division by zero, non-finite result, and range checks) remains on the GPU and is reported through the existing `math_gpu` panic mechanism. No CPU fallback is permitted.
- Preserve exact integer semantics and per-node types. `f64` requires `shaderFloat64`; `s64`/`u64` require `shaderInt64` for the relevant shader path. Unsupported capabilities must be reported explicitly, not emulated on the CPU.
- Floating-point `sum`/`avg` reductions are parallel and may use a different association/order than sequential CPU arithmetic. Tests and documented semantics must account for normal floating-point reduction-order differences without weakening overflow/range validation.

### 15.6 Implementation approach based on `calc_list()`

Reuse the existing `calc_list()` foundations rather than creating a second independent GPU expression engine:

1. **Audit and isolate reusable pieces.** Identify the parser/IR, identifier and object-path resolution, declared-slot-type resolution, GPU input serialization, typed RPN lowering, runtime/pipeline setup, status handling, and result decoding already used by `calc_list()`. Keep the existing `calc_list()` behavior unchanged.
2. **Extend the expression grammar and IR.** Add function-call/reduction nodes for the five aggregate names and parse nested calls plus ordinary arithmetic around reduction results. Represent reduction boundaries explicitly in the IR; do not flatten away the distinction between element-wise and scalar subexpressions.
3. **Build a typed execution plan.** Classify nodes as element-wise or scalar. For each reduction argument, collect its list dependencies and determine its own length. Permit different lengths across independent reductions, but require equal lengths among lists within a single reduction argument. Require at least one list dependency per reduction.
4. **Lower each reduction argument to the existing typed GPU expression machinery.** Reuse the current `calc_list()` type rules, typed RPN/shader paths, scalar broadcast, and GPU-side validation wherever possible. Avoid copying or forking arithmetic semantics.
5. **Add GPU reduction primitives.** Start with `sum` and `count`, then `min` and `max`, then `avg` (or implement `avg` from a validated sum plus element count if that preserves the required type/range semantics). Use hierarchical reduction buffers/dispatches as needed, keeping intermediate data on the GPU.
6. **Compose scalar results.** Evaluate arithmetic between aggregate results on the GPU when possible, preserving typed semantics and avoiding a CPU-only expression evaluator becoming a hidden computation path. Read back only the final scalar and status.
7. **Add focused tests incrementally.** Cover one reduction, scalar broadcast, two reductions over different-sized lists, multiple reductions composed with arithmetic, equal-length enforcement inside one reduction, rejection of scalar-only reduction arguments, empty-list rules, type/overflow/division errors, and capability-gated types.

The first implementation milestone should be a minimal vertical slice: `sum(list)` and `count(list)` using the existing typed input/dispatch/status infrastructure, followed by scalar broadcast (`sum(list - scalar)`). Do not start with the full nested-reduction grammar or all aggregate operators at once.

**Status (F32 slice):** `sum`/`min`/`max`/`avg`/`count`, scalar broadcast, multiple independent reductions, composed scalar glue, empty-list rules, and rejection of scalar-only reduction arguments are covered by `test/cases/math_gpu` cases `#214`–`#235`. `avg` is implemented as GPU `sum` plus host divide-by-length; arithmetic between reduction results is host-side F32 glue.

**Status (F64 slice):** the same aggregate set on `f64[]` uses `flat_math_gpu_reduce_f64` for `sum`/`min`/`max`, F64 RPN for element-wise arguments, host-side F64 glue, and the same `avg` / `count` / empty-list rules. Cases `#236`–`#239` cover happy paths (`mods = "gpu:f64"`) and `gpu_unsupported` without `shaderFloat64` (`mods_absent = "gpu:f64"`).

### 15.7 Integer aggregate slice (`calc()` parity with `calc_list`)

Integer `calc()` aggregates reuse the same grammar (`sum` / `min` / `max` / `avg` / `count`) and §15.2–§15.3 rules as the F32/F64 slices. Element-wise reduction arguments lower through the existing typed RPN paths (`calc_try_gpu_rpn` for ≤32-bit integers, `calc_try_gpu_rpn64` when the typed plan requires S64/U64 and `shaderInt64`). Scalar results compose on the host with the same per-node slot kinds as `calc_list()` (including `count` as S64 glued to integer reductions). GPU work is a dedicated hierarchical integer reducer (32-bit limbs with explicit signed/unsigned semantics; overflow and invalid reductions reported through the status buffer), not the float reduce shaders. **Status (S32 slice, step 1):** `sum` / `count`, scalar broadcast, and `sum + count` glue on `s32[]` via `flat_math_gpu_reduce_i32` and typed32 RPN for element-wise arguments — cases `#240`–`#243`.

**Status (S32 slice, step 2):** `min` / `max` / `avg`, empty-list rules, broadcast, and multi-reduction glue on `s32[]` — cases `#244`–`#253`.

**Status (U32 slice, step 3):** same aggregate set on `u32[]` via `flat_math_gpu_reduce_i32` with unsigned push-constant semantics, shared width-32 validation/eval, and host glue — cases `#254`–`#259`.

**Status (S64/U64 slice, step 4):** `flat_math_gpu_reduce_i64` (shaderInt64), typed64 RPN for element-wise arguments (`calc_try_gpu_rpn64` with aggregate `root_override`), width-64 validation/eval, host glue — cases `#260`–`#265` (`mods = "gpu:s64"` / `gpu:u64`); `#266` documents `gpu_unsupported` without `shaderInt64` (`mods_absent = "gpu:s64"`).

**Status (narrow slice, step 5):** `s8` / `u8` / `s16` / `u16[]` reuse `flat_math_gpu_reduce_i32` and typed32 RPN (`calc_try_gpu_rpn` with `root_override`), shared width-32 validation/eval with narrow range on host glue — cases `#267`–`#278` (parity: `avg`/`empty`/`compose` on u16/u8/s8; `#277` documents broadcast `gpu_unsupported` without `shaderInt16`, `mods_absent = "gpu:s16"`). `avg` on integers is GPU `sum` plus exact integer division by length on the host unless widened later.

### 15.8 Aggregate implementation notes (performance and gaps)

**What runs on the GPU for large lists:** element-wise evaluation inside each reduction argument (typed32/typed64/F64 RPN as appropriate) and hierarchical `sum` / `min` / `max` via the reduce shaders. Numeric validation for those paths uses the existing GPU status buffer; there is no silent CPU fallback.

**What runs on the host (by design in v1):** expression parse and IR type resolution; packing FlatL lists into upload buffers (O(n) per reduction argument); arithmetic between independent reduction results (“scalar glue”), including `count()` combined with typed reductions; integer `avg` divide-by-length after GPU `sum`. Glue is O(1) in list length and is not the bottleneck for million-element lists.

**Known performance characteristics (not semantic gaps):** each `math_gpu.calc()` call currently creates and destroys a Vulkan runtime and pipelines for the aggregate path; broadcast arguments may additionally create a separate runtime for RPN inside `calc_try_gpu_rpn`. Multiple reductions over the same list repeat upload/lowering work. Kernel/IR caching, buffer pooling, shared runtime across calls, and fusion of identical reduction arguments are future optimizations (plan §9 / Phase 5) and are not required for correctness.

**Out of scope (unchanged):** `sumif`/`countif` aliases, grouping, `b[]` aggregates, GPU-resident lists without a separate residency design.

**`filter` compaction (§15.9):** predicate and value expressions run on the GPU over domain length **N**; the compacted length-**K** list is assembled on the host from GPU buffers (not per-element CPU arithmetic on the original domain). This host gather is correct but adds O(N) readback work; a future GPU compact pass could remove it without changing API semantics.

### 15.9 `filter(condition, expr)` in `calc()` and `calc_list()`

`filter(cond, expr)` evaluates `cond` and `expr` element-wise over a common domain length **N** (from list variables referenced in `cond`, with the same equal-length rules as a single reduction argument). For each index `i` where `cond(i)` is true (non-zero numeric comparison result), the result list includes `expr(i)`. The returned list has length **K** with **0 ≤ K ≤ N** (compaction/gather; rejected indices are omitted, not zero-filled).

- **`cond` must depend on at least one list** (same structural rule as reduction arguments without lists).
- **List references in `cond` and `expr`** must have equal length **N** within the `filter` call.
- **Result element type** is the resolved type of `expr`.
- **`math_gpu.calc_list('filter(cond, expr)')`** returns that compacted list (intended for debugging and parity checks). Domain **N = 0** yields an empty list.
- **`math_gpu.calc()`** uses `filter` only inside aggregate arguments (not as the calc root). Examples: `sum(filter(b > 1, a + b))`, `count(filter(b > 1, a + b))`, `sum(filter(b > 1, a + b) - 2)` (element-wise ops apply after compaction). **`sum` / `count` on an empty filtered list** follow §15.3 (0). **`min` / `max` / `avg`** on **K = 0** follow §15.3 (range error).

**GPU note:** `cond` and `expr` are evaluated with the existing typed RPN paths; compaction to length **K** is performed on the host from GPU-produced per-index buffers (no per-element CPU arithmetic on the original domain). A future GPU compact pass may remove this host gather without changing semantics.

**Status:** initial implementation — `f32[]` / `calc_list` + `sum`/`count`/`sum`+broadcast on `calc()`; regression cases `#279`+.
