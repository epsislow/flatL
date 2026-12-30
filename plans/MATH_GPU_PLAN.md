# `math_gpu` — design and implementation plan

**Status:** proposal / design phase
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

### `math_gpu.calc(expression, variables)`

- Evaluates one scalar expression and returns one `NUMBER`.
- Inputs referenced by the expression are scalar numeric values.
- The result is a scalar; it is not wrapped in a list.
- Reductions are not implicit. If reductions are later supported, they must be explicit in the expression/API contract.

### `math_gpu.calc_list(expression, variables)`

- Evaluates an element-wise expression and returns a FlatL `LIST` of `NUMBER` values.
- At least one variable supplies the iteration domain; the exact accepted input forms and shape rules must be fixed in the semantic-design phase.
- Initial design should prefer simple, explicit shape compatibility over implicit or surprising broadcasting.
- The result is a list even when the input contains one element.

The exact argument representation (for example, a variables object/map versus positional inputs) remains to be specified against FlatL native argument conventions before implementation. The examples above illustrate the intended expression-oriented API, not a finalized signature.

## 4. Expression language

- Reuse the established `math.calc()` expression concepts where practical: numeric literals, identifiers, parentheses, unary operators, arithmetic operators, and documented precedence.
- Parse expressions on the host into a validated, backend-neutral expression representation (AST or equivalent IR).
- Do not pass raw expression text to a GPU driver/compiler as an unrestricted source fragment.
- Define the supported functions/operators as an explicit whitelist. Each operation must have documented domain, exceptional-value, and precision behavior.
- Reject unsupported syntax and non-numeric variables before dispatching work to the device.
- Keep expression semantics consistent between scalar and list evaluation, apart from the list iteration model.

## 5. Execution model

1. Validate native arguments and resolve referenced FlatL variables.
2. Parse and validate the expression, or reuse a cached validated representation.
3. Determine scalar/list mode, element count, and input compatibility.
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
- Scalar result type and list result type tests, including a one-element list.
- Input length/shape mismatch and invalid-type tests.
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

- Implement/reuse a backend-neutral parser and validated IR.
- Add parser and semantic tests without requiring a GPU.
- Keep existing `math.calc()` behavior unchanged; share code only where doing so does not alter its compatibility contract.

**Exit criteria:** deterministic parse/validation behavior and complete host-side tests.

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

1. What exact FlatL value carries the `variables` argument: object, map-like value, or positional arguments?
2. For `calc_list()`, are inputs restricted to one-dimensional lists in v1, and must all list inputs have equal length?
3. What should happen for an empty iteration domain?
4. Which numeric precision is required in v1 (`f64`, `f32`, or an explicit mode)?
5. Which operators/functions are in the initial whitelist?
6. Which platforms and minimum GPU capabilities are mandatory?
7. Is CPU fallback desirable, and how should it be made observable?
8. Should scalar `calc()` use the GPU only when an expression/workload justifies it, or should the API strictly require GPU execution?

## 13. Acceptance principles

- The API names and result types are unambiguous: `calc()` returns `NUMBER`; `calc_list()` returns `LIST`.
- Existing math modules and their behavior remain unchanged.
- Expression parsing and validation are backend-neutral and tested without hardware.
- GPU execution is never claimed unless a GPU backend actually ran the work.
- Every device resource has a clear owner and all failure paths release resources.
- Performance claims are based on end-to-end measurements on identified hardware and software versions.
