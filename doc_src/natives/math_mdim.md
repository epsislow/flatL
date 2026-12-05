# Native module `math.mdim`

Operations on **rectangular**, **homogeneously numeric** LIST values (vectors, matrices, small tensors). **Optional** — declare before use:

```text
use native math.mdim with D
```

Shape comes from list **stamp** or **walk** (same infrastructure as `list.is_rect` / `list.dims`). For list mutation and introspection only, use **`list`**.

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `D.add(A, B) -> C` |
| Assignment (alias form) | `s = D.sum(M)` |
| Canonical name (without alias declaration) | `math.mdim.matmul(A, B) -> C` |

**Operands:** LIST trees that are **rect** and whose leaves are **NUMBER** (AM-NUM). Element-wise ops (`add`, `subtract`, `multiply`, `divide`) use **NumPy-style trailing broadcast**; incompatible shapes → **`type.mdim.broadcast`**. Same-shape and broadcast cases for **rank 1–3** are covered by tests `math_mdim` 001–010 and **021–024**. The shape metadata supports ranks up to **4**. Rank ≥3 builds use **`flat_list_build_disjoint`** so list pool ids are not reused over live subtrees (see `FLAT_MDIM_DEBUG` below).

**Debug:** set `FLAT_MDIM_DEBUG=1` when running `flvm` to trace broadcast layout, sublist ids, per-depth builds, and list trees on stderr (`[mdim] …`).

## Functions

### Element-wise (same shape)

| Call | Returns | Description |
|------|---------|-------------|
| `add(a, b)` | LIST | Pairwise `a[i…] + b[i…]` |
| `subtract(a, b)` | LIST | Pairwise difference |
| `multiply(a, b)` | LIST | Hadamard product (not matrix multiply) |
| `divide(a, b)` | LIST | Pairwise division; **divide by zero** → **`math.mdim.divzero`** (same error family as `math.calc.divzero`) |

### Reductions (one operand)

| Call | Returns | Description |
|------|---------|-------------|
| `sum(x)` | NUMBER | Sum of all numeric leaves |
| `min(x)` | NUMBER | Minimum leaf |
| `max(x)` | NUMBER | Maximum leaf |
| `avg(x)` | NUMBER | Mean of all leaves |

### Linear algebra

| Call | Returns | Description |
|------|---------|-------------|
| `dot(u, v)` | NUMBER | 1D vectors, same length: inner product |
| `transpose(m)` | LIST | Rank-2 swap rows/columns |
| `matmul(A, B)` | LIST | Rank-2; inner dimensions must match |
| `reshape(x, shape)` | LIST | Same element count; `shape` is a 1D list of positive integers (target `dims[]`) |
| `determinant(m)` | NUMBER | Rank-2 **square** matrix; singular → `0` |
| `inverse(m)` | LIST | Rank-2 square; **`type.mdim.singular`** if not invertible (order ≤ 64) |

### Tags (AM-TAGURI v3.0 on `math.mdim`)

Optional trailing section after operands:

```text
D.sum(v ; "u32")
D.dot(u, v ; "vector")
D.matmul(A, B ; "matrix")
D.add(A, B ; "f64")
D.matmul(A, B ; "f64 matrix")
```

| Token kind | Example | Effect |
|------------|---------|--------|
| Numeric type | `; "u32"`, `; "f64"` | Coerce scalar result (`sum`, `dot`, …) or numeric leaves of LIST result (`add`, …) |
| Shape role | `; "vector"`, `; "matrix"` | Operand shape must match (rank 1 / 2); else **`type.mdim.tag_shape`** |
| Unknown token | `; "tensor"` | **`type.tag.not_accepted`** |
| Role not on whitelist | `; "matrix"` on `sum` / `dot` | **`type.tag.not_accepted`** |

**Whitelist role per native**

| Native | `; "vector"` | `; "matrix"` |
|--------|--------------|--------------|
| `add`, `subtract`, `multiply`, `divide`, `reshape` | yes (rank 1) | yes (rank 2) |
| `dot` | yes | no |
| `transpose`, `matmul`, `determinant`, `inverse` | no | yes |
| `sum`, `min`, `max`, `avg` | no | no |

Type tags (`u32`, `f64`, …) are allowed on **all** `math.mdim` functions above.

Without `;`, **M3 promotion** infers the result element type: `u32`+`u32`→`u32`, mixed integer widths→wider integer, integer↔`f64` or signed↔unsigned mix→`f64`. Unknown/homogeneous `f64` literals stay `f64`. Failure → **`type.mdim.incompatible`**.

### Example

```text
use native math.mdim with D

#main
  A:f64[][] = [[1, 2], [3, 4]]
  B:f64[][] = [[5, 6], [7, 8]]
  D.add(A, B) -> C
  D.sum(C) -> s
  io.outln(s)
  OK
```

Output: `36`

### Example (`determinant` / `inverse`)

```text
use native math.mdim with D

#main
  A:f64[][] = [[1, 2], [3, 4]]
  D.determinant(A) -> d
  D.inverse(A) -> I
  D.matmul(A, I) -> E
  io.outln(d)
  D.sum(E) -> s
  io.outln(s)
  OK
```

Output:

```text
-2
2
```

`d` is **-2** for this `2×2` matrix. `A · inverse(A)` is (numerically) the identity; **`sum(E)` = 2** is the sum of the diagonal ones (off-diagonal ≈ 0).

## Errors

### Shape / tip operanzi (`type.mdim.*`)

| Code | When |
|------|------|
| `type.mdim.not_rect` | Operand not rectangular |
| `type.mdim.not_numeric` | Non-numeric leaf |
| `type.mdim.dim_mismatch` | Incompatible shapes or bad args |
| `type.mdim.rank` | Wrong rank (e.g. `matmul` on 1D) |
| `type.mdim.tag_shape` | Role tag (`vector` / `matrix`) incompatible with operand shape |
| `type.mdim.incompatible` | Operand element types cannot be promoted together (or explicit `;` tag cannot coerce result) |
| `type.tag.not_accepted` | A supplied role/type tag is not accepted by that native |
| `type.calc.range` | A scalar result cannot be represented in the requested numeric type |
| `type.mdim.broadcast` | Trailing-aligned dimensions are incompatible for element-wise broadcasting |
| `type.mdim.singular` | `inverse(m)` on a singular square matrix |

### Arithmetic operation (aligned with `math.calc.*`)

| Code | When |
|------|------|
| `math.mdim.divzero` | `divide(a, b)` when any divisor element selected by broadcasting is zero |

## Implementation map

| Piece | Location |
|-------|----------|
| IDs | `include/flat_native.h` (`FLAT_NATIVE_MATH_MDIM_*`) |
| Handlers | `src/lib/mod_math_mdim.c` |
| RHS parse (multi-arg) | `flat_native_parse_rhs` + `release` (`native_parse_rhs.c`) — pins LIST/OBJECT operands between argument parses; scalar/final operand → `flat_native_parse_expr` |
| Plugin | `bin/libflat_math_mdim.so` (embedded on Windows / WASM) |

Runnable example: [`examples/math_mdim_broadcast.fl`](../../examples/math_mdim_broadcast.fl).

## See also

- [list.md](./list.md) — `is_rect`, `dims`, COW
- [math.md](./math.md) — scalar `math.sum` / `min` / `max`
- [TYPED_BIND.md](../TYPED_BIND.md) — `f64[][]` slots and literals
## Shape, limits, and operation contracts

Every operand is a LIST, not a scalar NUMBER. The module walks the complete
list tree and requires numeric leaves and a rectangular shape. The supported
shape metadata has a maximum rank of **4**. A vector is rank 1, a matrix rank
2, and higher-rank lists are tensors. The per-level list capacity is bounded
by `FLAT_LIST_MAX_ELEMS` (1024); `reshape` additionally requires the product
of the requested dimensions to fit within that element limit.

Element-wise `add`, `subtract`, `multiply`, and `divide` use trailing-axis
broadcasting. The two shapes are aligned from their final dimensions toward
the first. Each aligned dimension must be equal, or one side must be `1`; a
missing leading dimension is treated as `1`. For example, `[2, 3]` and `[3]`
produce `[2, 3]`, while `[2, 3]` and `[2]` are incompatible. A scalar NUMBER is
not a broadcast operand: wrap it in a one-element LIST when that shape is
appropriate. Division fails if any divisor selected by broadcasting is zero.

The binary operations build a result LIST; they do not mutate either input.
The reductions `sum`, `min`, `max`, and `avg` visit all numeric leaves of the
rectangular input. They require at least one leaf. `avg` divides the total by
the number of leaves, not by the number of top-level rows.

| Operation | Exact contract |
|---|---|
| `dot(u, v)` | Both operands are non-empty rank-1 vectors with equal length; returns Σ(uᵢ × vᵢ). |
| `transpose(m)` | Rank-2 matrix only; swaps row and column dimensions. |
| `matmul(A, B)` | Rank-2 matrices only; `A` columns must equal `B` rows; result shape is `[A rows, B columns]`. |
| `reshape(x, shape)` | Flattens the source in list traversal (row-major) order and rebuilds it with the requested positive-integer dimensions; total element count must be unchanged. Shape is a rank-1 LIST with 1–4 dimensions. |
| `determinant(m)` | Non-empty square rank-2 matrix, order at most 64. |
| `inverse(m)` | Non-empty square rank-2 matrix, order at most 64; singular/near-singular pivots produce `type.mdim.singular`. |

`determinant` and `inverse` use floating-point Gaussian elimination with
partial pivoting. Singularity is decided using a scale-relative pivot
threshold (`max_abs_element × order × 1e-12`, with a small absolute fallback
for an all-zero matrix). Consequently, a sufficiently ill-conditioned
matrix may be treated as singular even if it is mathematically invertible.
`determinant` returns `0` when a pivot is at or below this threshold;
`inverse` reports `type.mdim.singular`. Results are floating-point
approximations, not exact rational arithmetic.

## Type promotion and role tags

Without an explicit numeric type tag, typed list metadata can determine the
result element type. Equal numeric kinds remain unchanged; integer kinds of
the same signedness promote to the wider width; a floating kind or a mix of
signed and unsigned integer kinds promotes to `f64`. If only one operand has
known numeric element metadata, that known kind is used. If neither has known
metadata, the result remains ordinary NUMBER data.

An explicit type tag requests conversion of the scalar result or every leaf
of a LIST result. Values outside the requested type's range fail rather than
silently wrapping. Role tags are independent of numeric type tags:

- `; "vector"` requires the relevant source operand(s) to have rank 1.
- `; "matrix"` requires the relevant source operand(s) to have rank 2.
- `add`, `subtract`, `multiply`, `divide`, and `reshape` accept either role;
  `dot` accepts only `vector`; `transpose`, `matmul`, `determinant`, and
  `inverse` accept only `matrix`.
- `sum`, `min`, `max`, and `avg` do not accept role tags.

For `reshape`, the role check applies to the source list shape; the requested
shape is still independently validated as a 1D list of 1–4 positive integer
dimensions. An unsupported role token produces `type.tag.not_accepted`; a
supported role with the wrong rank produces `type.mdim.tag_shape`.

## Example: trailing broadcast and matrix multiplication

```text
use native math.mdim with D

#main
  matrix:f64[][] = [[1, 2, 3], [4, 5, 6]]
  row:f64[] = [10, 20, 30]
  D.add(matrix, row) -> shifted
  D.transpose(shifted) -> columns
  D.matmul([[1, 2], [3, 4]], [[5, 6], [7, 8]]) -> product
  D.sum(product) -> total
  io.outln(total)
  OK
```

`shifted` is `[[11, 22, 33], [14, 25, 36]]`, `columns` is its transpose,
and `total` is `134`.
