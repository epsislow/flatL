# FFI14 — ELF Exported Symbol Discovery

## Scope

FFI14 adds metadata-only discovery for exported symbols from an already-open
FFI library. It does not invoke discovered symbols and does not infer or
construct ABI signatures.

The supported implementation in this stage is ELF on Linux and Android
(including Termux). PE and Mach-O discovery are explicitly unsupported and
return `ffi.exports.unsupported-platform`; their loaders may still support
ordinary symbol resolution independently.

## FlatL API

- `ffi.exports(lib)` returns a list of objects for all discovered exported
  dynamic symbols.
- `ffi.symbolInfo(lib, name)` returns the metadata object for one exact name;
  an unknown name fails with `ffi.symbol-not-found`.
- `ffi.find(lib, pattern)` returns entries whose names contain `pattern`
  (case-sensitive substring match).
- `ffi.hasSymbol(lib, name)` returns the string `"true"` or `"false"`.

Each result object contains only string values:

| Field | Meaning |
|---|---|
| `name` | ELF dynamic symbol name |
| `kind` | `function`, `object`, or `unknown` |
| `address` | Process address formatted as hexadecimal (`0x...`) |
| `size` | ELF `st_size` formatted as unsigned decimal |

Discovery includes defined, externally visible global/weak dynamic symbols
of type FUNC, OBJECT, NOTYPE, and GNU_IFUNC. Undefined, local, hidden,
internal, TLS, and other non-addressable symbol kinds are excluded. Results
are sorted by name.

## Validation and bounds

The ELF dynamic table, SysV/GNU hash metadata, symbol table, and string table
are checked against the loaded object's PT_LOAD memory ranges before they are
read. Symbol-count walks are bounded (maximum one million entries), and
malformed or unsupported metadata fails closed. FlatL collection limits still
apply: `ffi.exports` and `ffi.find` cannot return more than the runtime object
capacity (256 entries; the list limit is 1024); they fail rather than silently
truncating.

## Tests

`mod_ffi#9` checks function and global-object metadata, hexadecimal addresses,
missing-symbol detection, and substring filtering. The FFI13 opaque-struct
case was renumbered to `mod_ffi#8` because its old directory collided with
`mod_ffi#7`.
