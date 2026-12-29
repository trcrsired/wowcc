# Architecture

## Goals

wowcc is a GPLv3 compiler collection with these phases:

1. **Bootstrap / first milestone** — a freestanding WebAssembly-to-Lua
   translator (`wasm2lua`) targeting vanilla Lua 5.1 inside World of Warcraft
   AddOns.
2. **Compiler collection** — `wowcc-cc` and `wowcc-c++` drivers, C/C++26
   frontends with Herbceptions support, `objdump`, linker/archiver tools, and
   a multi-target backend.
3. **MLIR-style infrastructure** — an in-tree operation/region/dialect IR
   with a pass manager, textual IR format, verifier, and lowering pipeline
   shared by all frontends and backends. This is MLIR-*style*, implemented
   inside wowcc; no LLVM/MLIR dependency is part of the current dependency
   policy.

## Constraints

- Freestanding C++ code: only freestanding C++ headers and
  `$HOME/libraries/fast_io`.
- C++26 with Herbceptions.
- No hosted C++ standard-library facilities in project code; hosted
  functionality goes through fast_io.
- GPLv3.
- No AI attribution trailers or comments.

## Repository layout (planned)

```text
include/wowcc/          public project headers
src/
  main.cc               multicall entry point
  driver/               argv[0] / --tool dispatch and shared CLI helpers
  wasm/                 WebAssembly binary reader, validation, module model
  emit/lua51/           Lua 5.1 / WoW target emitter
  ir/                   MLIR-style IR core (future)
  dialects/             dialects (future)
  passes/               IR passes (future)
  runtime/lua51/        Lua runtime templates embedded into generated output
docs/                   design and contributor documentation
tests/                  unit, golden, and execution tests
```

During initial wasm2lua work, `src/wasm/` and `src/emit/lua51/` may use a small
internal representation; keep the parsed module model independent of the Lua
emitter so an IR lowering stage can be inserted without rewriting the parser.

## Single binary, multiple tools

`wowcc` is a multicall binary:

- If `argv[0]` has basename `wowcc-<tool>` (or `wowcc-<tool>.exe` on Windows),
  dispatch to `<tool>` exactly as if `--<tool>` were the first argument.
- `wowcc --<tool> args...` dispatches explicitly.
- Unknown tools or missing tool name print usage to stderr and exit nonzero.
- Tools are implemented as separate functions in a dispatch table, not as
  separate executables. Installing symlinks is cheap and keeps one code base,
  one set of shared helpers, and one binary to bootstrap.
- Tool names cover the usual compiler collection set while avoiding
  mirroring LLVM/MLIR wholesale: `cc`, `c++`, `wasm2lua`, `objdump`,
  `readobj`, `readelf`, `c++filt`, `nm`, `ar`, `ranlib`, `strip`, `size`,
  `strings`, `addr2line`, `symbolizer`, `dwarfdump`, `objcopy`, `as`, `ld`,
  and project-specific tools such as `stubify` (DOS/DJGPP-style stubs).
  LLVM `llvm-*` names map to GNU/project spellings (for example
  `llvm-readobj` -> `wowcc-readobj`, `llvm-cxxfilt` -> `wowcc-c++filt`).
  Only advertised/implemented commands are exposed by default; placeholders
  return a clear "not implemented" diagnostic.

See [`cli.md`](cli.md).

## wasm2lua pipeline

```text
.wasm bytes
  -> binary reader (LEB128, sections, names, code bodies)
  -> validation (types, indices, stack typing, limits, feature gates)
  -> module model (imports, funcs, tables, memories, globals, elems, data)
  -> [future: IR lowering + passes]
  -> Lua 5.1 emitter + embedded runtime preamble
  -> .lua text (pure Lua 5.1, WoW AddOn safe)
```

The initial milestone translates directly from the validated module model to
Lua. The design keeps the boundaries above clean so the same model can later
target the MLIR-style IR.

Key mapping decisions:

- **Control flow**: Lua 5.1 has no `goto`. Control flow is lowered through a
  structured/state-machine scheme; see [`wow-lua-profile.md`](wow-lua-profile.md)
  and [`wasm2lua.md`](wasm2lua.md).
- **Numbers**: Lua 5.1 has only IEEE-754 doubles. WebAssembly i32 values are
  canonical unsigned 32-bit doubles in `[0, 4294967295]`; i64 values are
  flattened low/high pairs of scalar registers (no per-value tables); f32
  rounding is explicit.
- **WoW `bit` subset only**: use `bit.band`, `bit.bor`, `bit.bxor`,
  `bit.bnot`, `bit.lshift`, and `bit.rshift` where available; implement
  missing operations (`rotl`, `rotr`, `clz`, `ctz`, `popcnt`, etc.) in pure
  Lua.
- **Memory**: flat dense 32-bit cell storage with byte-level read/write helpers and
  explicit little-endian semantics; bounds and overflow checks on every
  access (unless explicitly disabled with `-fno-bounds-check`).
- **Self-contained runtime**: generated files carry only the helpers they need
  (or a shared fixed preamble), use only locals, and return a module table.
  They do not touch `_G`, `io`, `os`, `package`, or `debug`.

## Planned compiler collection direction

The C/C++ drivers will share:

- the multicall driver and diagnostics infrastructure;
- an MLIR-style IR core with verifier and pass manager;
- dialect definitions for control flow, arithmetic, memory, and target
  profiles;
- backends for Lua 5.1/WoW and native targets.

Herbceptions support is a first-class requirement for the C++ frontend: the
front-end IR and backends must represent the deterministic `throws` error
channel (return-value-plus-flag ABI), `throw throws`, `try`/`catch throws`,
and `return_failure{E}` rather than depending on Itanium/MSVC unwinding.
