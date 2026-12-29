# wasm2lua design

This document describes the first real tool of wowcc: a WebAssembly to pure
Lua 5.1 translator for the World of Warcraft AddOn sandbox.

The older Node.js `wasm2lua` in `../referenced/wasm2lua` is used only as a
behavioral reference. It is MIT-licensed, depends on LuaJIT's `bit` library,
uses `goto` labels (Lua 5.2+), and uses Lua 5.2+ string escapes; none of those
are acceptable for vanilla Lua 5.1. Its code must not be copied into wowcc.

## Layers and boundaries

```text
wasm bytes
  -> wasm::reader      section decoding, LEB128, bounds checking
  -> wasm::validator   module + function body type/stack validation
  -> wasm::module      validated in-memory module model
  -> ir / translator   (initial: direct module -> Lua lowering; later: wowcc IR)
  -> lua51::emitter    Lua 5.1 source generation + runtime preamble
  -> output file/stdout
```

Keep the binary reader and validator independent of Lua emission. The module
model owns decoded sections and typed instructions; it must not contain Lua
syntax strings.

## Binary reader

- Read the entire input into memory using fast_io file APIs, then decode from
  a byte span with explicit cursor and error reporting by byte offset.
- Implement unsigned/signed LEB128 with width limits and overflow detection
  (including 64-bit constants and 33-bit block types/indices), section size
  checks, and strict bounds checks before every read.
- Validate section ordering and multiplicity, function/code count matching,
  data/element segment encodings, table/memory limits, UTF-8 names (at least
  reject invalid encodings where required), and reject malformed/truncated
  input without out-of-bounds access or integer overflow.
- All errors are Herbceptions (`throws`) converted at the tool boundary into
  user-facing diagnostics with byte offsets. Never crash or assert on
  untrusted input.

## Validation

Validate fully before code generation so the emitter can rely on stack types
and control structure:

- type indices, function/table/memory/global/local indices in range;
- import/export name uniqueness; start function signature `() -> ()`;
- limits (`min <= max`, page limits, table size limits chosen by the target);
- function body type checking with WebAssembly's polymorphic stack after
  unreachable instructions, branch target label arity, block result types,
  `br_table` target consistency, `call_indirect` table presence, and
  alignment/offset validation;
- memory/table operations only when the module declares them;
- feature gating with clear "unsupported" diagnostics for proposals outside
  the initial profile.

## Internal representation before IR

For the initial milestone, lower validated functions to a simple explicit
form rather than emitting Lua directly from the stack machine:

- **Basic blocks** with typed virtual registers (or stack slots) for locals,
  operands, and multi-value results.
- Explicit branch edges for `block`/`loop`/`if`/`else`/`end`/`br`/`br_if`/
  `br_table`/`return`/`unreachable`.
- Explicit memory operations, global accesses, calls, and `call_indirect`.
- Type-directed lowering of numeric ops into runtime helper calls or inline
  arithmetic.

This representation is intentionally small and local to wasm2lua at first; it
follows the shape of the future wowcc IR ([`ir.md`](ir.md)) so it can be
replaced/augmented by IR dialects and passes later.

## Code generation strategy

Follow [`wow-lua-profile.md`](wow-lua-profile.md) for the target restrictions.

1. **Callable unit**: emit each WebAssembly function as a Lua local function
   (module-level namespace table for function references and exports).
   Functions with many values/locals use Lua locals up to a safe threshold and
   spill the rest to a frame table to respect Lua 5.1's 200-local limit.
2. **Locals and stack**: parameters are Lua function parameters mapped to
   virtual registers; non-parameter locals default to zero (each scalar or
   flattened i64/v128 lane starts at 0). `tee_local` writes and leaves the
   value on the stack. Preserve
   overwrite semantics for cached stack expressions; do not alias a stack
   value to a mutable local unless it was copied.
3. **Control flow**: lower to a state machine with `pc` dispatch (no labels,
   no `goto`). Every branch sets `pc` (or executes the branch condition and
   sets `pc`). Blocks/loops push/pop result values according to validation.
   `unreachable` calls `__trap("unreachable")`. The function returns when
   `pc == nil` or at an explicit return block.
4. **Calls**: direct calls use local function references. Imported calls look
   up the resolved import stored in module state. Multi-value results are Lua
   multiple returns; callers unpack into registers immediately. `call_indirect`
   checks table index, bounds, non-null, and signature/type id before calling,
   trapping on mismatch; use a table of functions plus parallel type-id table.
5. **Globals**: stored in a module-local table (or locals for internal
   immutable constants only if aliasing cannot matter). Imported globals are
   bound from the host import table during initialization; mutable globals
   obey read/write semantics.
6. **Memory**: use the single flat dense cell table from the target profile
   (cells physically zero-filled on allocation/growth, byte length in `mem.len`). Emit helper
   functions only once per module (or inline simple aligned cases after
   correctness). Bounds checks trap with a clear message; address arithmetic
   is modulo 2^32 as unsigned addresses. Data segments are written in `init()`.
7. **Numeric semantics**:
   - i32 values are canonical unsigned 32-bit doubles in
     `[0, 4294967295]` representing the two's-complement bit pattern.
     Implement all bit ops (`and`, `or`, `xor`, `shl`, `shr_u`, `shr_s`,
     `rotl`, `rotr`, `clz`, `ctz`, `popcnt`) using WoW's `bit` subset
     (`bit.band`, `bit.bor`, `bit.bxor`, `bit.bnot`, `bit.lshift`,
     `bit.rshift`) plus pure-Lua helpers for operations WoW lacks (rotates,
     counts, etc.). Never use `bit32` or LuaJIT-only `bit` functions.
   - i32 add/sub use single-sided wrap checks from canonical unsigned inputs;
     multiply uses exact small-operand products or 16-bit partial products to
     stay within double precision before wrapping modulo 2^32.
   - div/rem implement traps for zero and signed overflow (`INT_MIN / -1`),
     truncation toward zero (Lua `%` is floor modulo, so write explicit
     helpers).
   - shifts use shift count modulo 32; rotate handles 0 and 32 correctly;
     unsigned comparisons compare canonical operand values directly, while
     signed comparisons combine the unsigned comparison with the operand sign
     bits.
   - i64 values are flattened to a low/high pair of scalar registers, and i64
     helpers implement add/sub/mul/div/rem/comparisons/bit ops/shifts/rotates/
     clz/ctz/popcnt over scalar `(lo, hi)` parameters/results with exact 32-bit
     lane math and no per-value tables.
   - f32 rounding after every f32 op; float comparisons and `min`/`max` follow
     WebAssembly NaN and signed-zero rules; `nearest` rounds ties to even;
     `trunc`, `floor`, `ceil`, `abs`, `copysign` handle NaN/inf/signed zero.
   - conversions: signed/unsigned integer to float, float to int with traps,
     demote/promote (f32 rounding), reinterpret via bit helpers.
8. **Runtime preamble**: generated file includes only needed local helpers,
   with unique local names/prefixes (e.g. `__w2l_`) and no global writes. The
   helpers are written in Lua 5.1 syntax only. Make the preamble generated
   from C++ source strings/templates kept in the repository (not read from
   `referenced/` at build/runtime).
9. **Strings/data**: emit binary data using decimal escapes `\ddd` for
   non-printable/high bytes, escape `'` and `\\`; chunk huge data segments
   into multiple literals if needed. Never emit `\xHH`.

## Module initialization and browser-style host API

The emitted chunk returns a module table, matching browser WebAssembly API
style without platform/WASI bindings:

```lua
local module = dofile("module.lua") -- returns the compiled module table
local instance = module.instantiate(importObject)
local result = instance.exports.some_func(args...)
```

`importObject` is nested by module and field name, exactly like the browser
`WebAssembly.instantiate(module, importObject)` convention
(`{ env = { foo = fn }, wasi_snapshot_preview1 = { ... } }`). No platform APIs
are implemented by the compiler; user code/AddOns provide imports (as in
WasmPass's JS page supplying its own `wasi_snapshot_preview1` functions).
`module.instantiate()` performs initialization in browser order:

1. Create fresh per-instance state (functions, globals, tables, memory).
2. Resolve imports from the nested import object; error clearly if a module or
   field is missing or has the wrong kind.
3. Allocate defined memories/tables with declared bounds.
4. Evaluate global initializers in order (constant expressions may refer
   to imported immutable globals).
5. Define/initialize function references and table elements.
6. Apply element segments to tables and data segments to memory.
7. Bind exports into `instance.exports`.
8. Run the WebAssembly `start` function, if any.
9. Return `{ exports = ... }`.

The current implementation emits the Wasm translator in a separate
`wowcc-wasm2lua/` subproject/library. It will be replaced later by the
MLIR-style IR/optimizer implementation; the CLI and generated module API stay
stable across that replacement. `-O...` flags are accepted and ignored for
now.

Imported functions receive raw Lua values (i32 as canonical unsigned doubles
in `[0, 4294967295]`, i64 as two consecutive scalar `(lo, hi)` values, f32/f64
as numbers) and must return values in the same representation. Exported i32
results follow the same unsigned range; exported i64 results are two
consecutive scalar values. Exported and imported i64 globals use `{lo, hi}`
lane tables because a Lua metatable proxy can return only one value. Document
the exact calling convention prominently in generated output header comments
or the addon guide; keep it stable across compiler versions.

Trap behavior: use `error(message, 0)` (or a small table error object) so
unwinding through Lua hosts is predictable; avoid `pcall` inside generated
runtime unless a feature requires it.

## Error model and output guarantees

- All parser/validator/emitter failures use Herbceptions internally; the CLI
  prints `wowcc-wasm2lua: error: file:offset: message` on stderr and exits 1.
- Validate before writing; do not leave a truncated output file on failure.
- Deterministic output (no hash-map iteration order leaking into generated
  code; use ordered containers or explicit index order).
- Generated output must not contain `goto`, `::`, bitwise operators, `//`,
  `\x`, LuaJIT-only identifiers, or hosted APIs. Add a test/lint check for
  forbidden tokens outside generated string/comment data.

## Initial tool scope

- CLI per [`cli.md`](cli.md): `wowcc --wasm2lua input.wasm -o output.lua`.
- Support WebAssembly MVP core features with full validation, plus `name`
  custom sections ignored safely. Clearly reject unsupported proposals.
- Include tests for: LEB128 edge cases, malformed inputs, validator errors,
  each numeric op group, control flow (nested blocks, br/br_if/br_table,
  multi-value blocks if supported), memory little-endian/unaligned/float
  aliasing/bounds traps, tables/call_indirect, globals/imports/exports,
  data/element segments, start function, and generated-Lua 5.1 compatibility.
- Avoid WASI/WebIDL/minification scope creep in the first milestone; WASI
  shims or host bindings can be added later as optional generated or
  host-side helpers.

## Memory tagging

`-fsanitize=memtag` enables the experimental WebAssembly memory-tagging
instructions (`0xFC 20`-`2F`, `0xFC 33`, `0xFC 36`-`38`) and tag checks on
memory loads/stores. The target uses 4-bit tags in bits 28-31 of wasm32
pointers (`tag.mask = 0x0FFFFFFF`, `tagbits = 4`, `startbit = 28`), one shadow
byte per 16-byte granule, and a non-zero tag for granule zero (null page).

Because the generated Lua runs in a sandbox without a native RNG, tagged
modules require a host import:

```lua
local inst = module.instantiate({
    wowcc = {
        memtag_random = function() return 1 end, -- any integer; masked to 4 bits
    },
})
```

The runtime reads the `memtag.globals` custom section emitted by wasm-ld and
assigns each listed global range a nonzero tag at instantiation.

Without `-fsanitize=memtag`, the `memtag.*` opcodes are decoded and treated as
WAVM-style no-ops: tag queries return disabled values, pointer operations pass
through, stores do nothing, and zeroing variants still clear their aligned
memory range. This lets tagged modules run without tag checks when the host does
not supply `wowcc.memtag_random`.
