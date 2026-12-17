# Stage1055 — Format-1 FlatL Value API Coverage

## Scope

Add correctness coverage for the existing `dblm.setVal`, `dblm.getVal`,
`dblm.setPathVal`, and `dblm.getPathVal` APIs. No production implementation,
public API, FLJ1 wire format, LMDB durability, or transaction behavior changes.

## Added tests

- 245: round-trip JSON scalar categories, nested objects/arrays, empty values,
  UTF-8 strings, and scalar/array root documents.
- 246: `getPathVal` reads scalar categories, JSON null, nested arrays/objects,
  and quoted object keys.
- 247: `setPathVal` replacement, final-property creation, array prepend/append,
  quoted keys, and root replacement.
- 248: explicit write transaction commit/abort and read snapshot behavior.
- 249–250: missing path and missing primary key errors for `getPathVal`.
- 251–254: all four `*Val` APIs reject `jsonFormat:0` handles.
- 255: `setVal` and `setPathVal` maintain scalar and multi-value secondary indexes.
- 256: `setPathVal` rejects a missing intermediate path.

Test 244's description is corrected to match its actual coverage: it checks
`getVal` on a missing primary key and confirms that a stored JSON null is valid.

## Validation

Run the focused tests first:

```sh
bin/run_tests 'dblm[243-256]' -v -o
```

Then run the complete DBLM suite:

```sh
bin/run_tests dblm -v -o
```

No test result is claimed until run against the target environment.
