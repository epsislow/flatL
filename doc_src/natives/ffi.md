# ffi — Foreign Function Interface

The optional `ffi` module loads native shared libraries and resolves symbols.
Declare it with `use native ffi`. It requires a build with `ffi=1` and libffi
development files.

## Library and symbol discovery

- `ffi.open(path)` opens a shared library and returns a library handle.
- `ffi.symbol(lib, name)` resolves a callable symbol.
- `ffi.exports(lib)` returns a list of exported ELF dynamic symbols.
- `ffi.symbolInfo(lib, name)` returns one symbol metadata object.
- `ffi.find(lib, pattern)` filters exported symbols by case-sensitive name
  substring.
- `ffi.hasSymbol(lib, name)` returns the string `true` or `false`.

Discovery result objects have string fields `name`, `kind`, `address`, and
`size`. `kind` is `function`, `object`, or `unknown`; `address` is hexadecimal
and `size` is decimal. Enumeration is implemented for ELF on Linux and Android
(including Termux). PE and Mach-O enumeration are not supported. Each returned list is limited by
the runtime object capacity (256 entries); larger results fail rather than
silently truncating.

## Calls

- `ffi.signature(text)` parses a C ABI signature.
- `ffi.start(sym, signature, args)` starts a native call.
- `ffi.wait(call)` waits for and returns its result.
- `ffi.close(call)`, `ffi.closeSymbol(sym)`, `ffi.closeLibrary(lib)`, and
  `ffi.closeSignature(sig)` release their respective handles.

See the FFI stage plans in `plans/FFI*.md` for ABI, ownership, and lifecycle
details. Native symbol discovery never invokes a symbol and does not infer its
calling convention or signature.
