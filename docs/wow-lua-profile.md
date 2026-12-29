# Target profile: Vanilla Lua on WoW (`vanillalua-wow`)

The primary output target triple is `vanillalua-wow` (architecture
`vanillalua`, target/OS `wow`): the Lua 5.1 environment embedded in World of
Warcraft, as used by AddOns (including vanilla-era clients). Generated code
must run without LuaJIT, without compiled native modules, and without access
to host I/O.

The generated module uses a browser-WebAssembly-style API surface:
`module.instantiate(imports)` with a nested import object
(`imports[module_name][field_name]`) returning an instance table with
`instance.exports`. The compiler does not provide platform or WASI APIs; any
host imports are supplied by the AddOn/user (like a browser page supplying
its own `importObject`).

## Language and sandbox rules

Generated Lua must use only syntax and library features available in Lua 5.1
and present in the WoW AddOn sandbox.

### Forbidden syntax (newer Lua or LuaJIT)

- `goto` and `::label::` (Lua 5.2+) — this is why wasm control flow cannot be
  emitted as labels/gotos.
- Bitwise operators `&`, `|`, `~`, `<<`, `>>` and integer division `//`
  (Lua 5.3+).
- Hex string escapes `\xHH` and line-break escape `\z` (Lua 5.2+) — use
  three-digit decimal escapes `\ddd` (and escape quotes/backslashes) in
  string literals.
- `<const>` / `<close>` variable attributes (Lua 5.4).
- `table.pack`, `table.unpack`, `rawlen`, `math.tointeger`, `string.pack`,
  `string.unpack`, `string.packsize`, `utf8` library (Lua 5.2+/5.3+). Use
  Lua 5.1 equivalents (`unpack` if needed, `#`, manual byte handling).
- `bit32` library, LuaJIT-only `bit` functions (`bit.rol`, `bit.ror`,
  `bit.bswap`, `bit.tobit`, `bit.tohex`, ...), `ffi`, `jit`, `ffi`
  cdata/structs. WoW's own `bit` library subset (`bit.band`, `bit.bor`,
  `bit.bxor`, `bit.bnot`, `bit.lshift`, `bit.rshift`) is available; cache
  those functions in locals rather than looking up `bit.*` on every use.
- Integer subtype behavior; all numbers are IEEE-754 doubles.
- `math.log(x, base)` — do not rely on the optional base argument; use
  `math.log(x) / math.log(2)` or other helpers if needed.

### Forbidden host APIs

Generated modules must not touch:

- `io`, `os`, `package`, `debug`, `arg`, `require` for runtime libraries;
- `dofile`, `loadfile`, `load`, `loadstring` for runtime code generation;
- `_G` (no global pollution); generated code runs in a local scope and
  returns its module table by default, or with `--wow-namespace=<path>`
  assigns it to the WoW AddOn `ns` namespace (recommended:
  `ns.wasm2lua.<Name>`, leaving `ns.wasm` reserved for future Blizzard native
  WebAssembly support);
- WoW-specific APIs (CreateFrame, C_* namespaces, etc.) inside generated
  runtime helpers. AddOn bindings belong to import functions supplied by the
  host.

Available basics include Lua 5.1 `math` (`floor`, `ceil`, `abs`, `min`, `max`,
`sqrt`, `pow`, `ldexp`, `frexp`, `log`, `huge`), `string` (`byte`, `char`,
`len`, `sub`, `format`, `find`, `gsub`), `table` (`insert`, `remove`,
`concat`, `sort`), `pairs`, `ipairs`, `next`, `type`, `tostring`, `tonumber`,
`setmetatable`, `getmetatable`, `pcall`, `xpcall`, `error`, `assert`, `select`,
`unpack`, `coroutine`. Feature-detect anything nonessential; do not depend on
`string.format` `%q` edge cases or locale-dependent formatting for numeric
semantics.

## Observed WoW PTR environment

[`wow-lua-runtime.md`](wow-lua-runtime.md) records a live `/wowccbench dump`
capture from WoW PTR: 8 `bit` operations (`arshift`, `band`, `bnot`, `bor`,
`bxor`, `lshift`, `mod`, `rshift`) returning unsigned 32-bit numbers, 40
`math` keys including Blizzard extensions, and per-call timing baselines.
Generated code still targets the documented common subset unless a target
profile explicitly allows retail/PTR-only extensions.

## Number representation

Lua 5.1 numbers are doubles, and WoW Lua does not provide a distinct integer
type.

- **i32**: canonical unsigned 32-bit value stored as a double in
  `[0, 4294967295]`, representing the 32-bit two's-complement bit pattern.
  - `u32(x)` normalizes a value into `[0, 4294967295]`; `i32(x)` converts a
    bit pattern to its signed value only inside operations that need signed
    semantics.
  - `i32.add`/`i32.sub` use single-sided wrap checks from canonical unsigned
    inputs: subtract `4294967296` if `>= 4294967296`, add `4294967296` if `< 0`.
  - Bit operations consume and return canonical unsigned 32-bit values. WoW's
    `bit` subset returns unsigned values; normalize raw LuaJIT-style signed bit
    results with a single-sided `< 0` check. Use WoW's `bit` subset where
    available and compiler/runtime helpers for operations WoW lacks (`rotl`,
    `rotr`, `clz`, `ctz`, `popcnt`, arithmetic shifts, etc.).
- **i64**: two adjacent scalar registers, low then high, each a canonical
  unsigned 32-bit value in `[0, 4294967295]`. All i64 operations are pure-Lua
  helpers taking and returning scalar `(lo, hi)` pairs; internal values never
  allocate `{lo, hi}` tables. Wide arithmetic (`i64.add128`, `i64.sub128`,
  `i64.mul_wide_s`, `i64.mul_wide_u`) returns two i64 pairs flattened as low
  then high lane values, matching WebAssembly multi-value results.
- **f32/f64**: Lua doubles hold f64 exactly. Every f32-producing operation,
  load, and store must round to IEEE-754 binary32 via an explicit `f32_round`
  helper (using `frexp`/`ldexp` arithmetic or equivalent pure-Lua code) so
  NaN/infinity/signed-zero/subnormal behavior matches WebAssembly.
- **Conversions**: follow WebAssembly trapping semantics for
  `trunc_f*_s/u` (out-of-range or NaN traps), and preserve bit patterns for
  `reinterpret` using arithmetic bit helpers (no `string.pack`, which is not
  in Lua 5.1).

## Control flow without `goto`

WebAssembly body control flow is structured, but `br`/`br_if`/`br_table` can
target any enclosing block and carry result values. Lua 5.1 has no labeled
break or goto.

Initial correctness-first strategy:

1. Parse each function into basic blocks and explicit branch targets
   (including block/loop parameters and result values).
2. Model the operand stack as explicit virtual registers (SSA-like values or
   stack slots).
3. Emit a per-function **basic-block state machine**:

   ```lua
   local pc = <entry>
   while pc do
       if pc == <id> then
           -- block body; sets pc, or returns
       elseif pc == <id2> then
           ...
       else
           error("invalid pc")
       end
   end
   ```

   To avoid O(N) linear dispatch in large functions, emit a balanced binary
   search tree over `pc` comparisons (or an equivalent table dispatch when
   it does not violate Lua 5.1 limits). No `goto` appears anywhere.

Later, a structuring/relooper-style pass can recover `while`/`if` nested Lua
control flow for hot functions while preserving the same semantics. The
initial implementation should prioritize correctness and compatibility over
speed.

## Lua 5.1 limits to respect in codegen

- Maximum 200 local variables per function; capture upvalues and function
  parameter limits apply. Do not emit one Lua local per SSA value blindly.
  Use liveness/destination reuse for temporaries, and spill excess virtual
  registers to a per-frame table beyond a safe local threshold (e.g. reserve
  headroom for runtime temporaries).
- No `goto`; avoid extremely deep expression nesting (Lua parser/stack
  limits) by materializing temporaries.
- Strings are byte strings; binary data is handled via decimal escapes or
  byte tables. Keep generated line lengths and chunk functions within reason;
  very large modules may need multiple emitted helper functions.
- Circular references and `__index` metatables work in Lua 5.1, but prefer
  explicit tables and functions for runtime state.

## Memory model

- WebAssembly linear memory is a byte-addressed array of pages (64 KiB each),
  little-endian, initially zeroed, with optional maximum from the memory type.
- Representation: one flat linear-memory table with 32-bit cells at numeric
  keys `addr >> 2`, stored directly on the memory object. Cells are physically
  zero-filled on allocation and `memory.grow`; reads do not need a missing-cell
  fallback. Byte length is tracked in `mem.len`; 64 KiB pages are only the Wasm
  limit/grow unit, not a storage layer. Modules support only one linear memory.
- Store raw 32-bit bit patterns in cells for all types, including f32/f64:
  - `write32` stores a 32-bit cell; `read32` returns it.
  - f32 store converts the Lua number to b32 bits, then writes a cell; f32
    load reads bits and converts back to a Lua number (f64 load reads two
    cells and reconstructs).
  - This keeps integer and floating-point memory aliasing exact without the
    old wasm2lua `_fp_map` fast path. A later optimization may cache floats
    while preserving aliasing invalidation.
- Linear-memory accesses are unchecked for speed: out-of-bounds accesses are
  undefined behavior (UB), not traps. Misaligned accesses use the byte helper
  path; with `-fno-bounds-check`, accesses whose Wasm alignment hint is at
  least 4 bytes emit direct cell access (UB if the hint is wrong), while
  lower-hint accesses use the unchecked unaligned helper path.
- `memory.grow` returns the old page count or `-1` on failure/maximum
  violation; new pages are zero.
- Data segments are applied during module initialization at their constant or
  imported-global-based offsets without bounds checks (OOB is UB).

## Module interface (browser-style API)

Generated Lua is a chunk that returns a module table resembling the browser
WebAssembly API:

```lua
local module = dofile("example.lua")
local instance = module.instantiate({
    env = { log = function(x) print(x) end },
    wasi_snapshot_preview1 = { proc_exit = function(code) error("exit " .. code) end },
})
local result = instance.exports.add(2, 3)
```

- `module.instantiate([imports])`: creates a fresh, isolated instance
  (function state, memory, globals, and tables are per-instance). `imports`
  is nested by module name and field name, like a browser `importObject`.
  Instantiation resolves imports, allocates memories/tables, evaluates global
  initializers, applies element/data segments, and runs the WebAssembly
  `start` function if present.
- Returns `{ exports = ... }`; exported functions are callable as
  `instance.exports.name(...)`, multi-value returns follow normal Lua
  multiple-return semantics. Exported memories are flat memory objects with
  `len`, `read8/16/32`, `write8/16/32`, `read_bytes`, `write_bytes`, and
  `grow`. Exported tables expose their `cells`/`size`; exported globals are
  proxy objects whose `.value` reads/writes the global (immutable globals
  reject writes).
- `module.new_memory(initial, max)` and `module.new_table(initial, max)` are
  helpers for constructing values to pass as imported memories/tables.
- All internal state and helpers are `local` inside the chunk; nothing is
  assigned to `_G`. No platform APIs (WASI, WoW APIs, `io`/`os`/`package`/
  `debug`) are provided by generated code; user imports supply any host
  behavior.
- For WoW AddOns, emit the generated module as its own Lua file listed in the
  `.toc` before the wrapper and pass `--wow-namespace=wasm2lua.<Name>` (for
  example `wasm2lua.HelloCpp`). The module file receives
  `local addon_name, ns = ...` from the WoW loader and registers itself as
  `ns.wasm2lua.<Name>`. Wrapper files consume `ns.wasm2lua.<Name>` instead of
  inlining the generated chunk inside an IIFE. Do not use `ns.wasm`; that
  namespace is reserved for Blizzard future native WebAssembly support.
- Trap errors are Lua errors with a clear message (e.g. `wasm trap: unreachable`).
  Linear-memory OOB is UB and does not trap. The chunk ignores AddOn loader
  varargs (`...`) and does not perform host I/O itself.
- Calling `instantiate` multiple times produces independent instances; host
  import functions and exported functions use flattened Lua values in the Wasm
  representation: i32 is a canonical unsigned number in `[0, 4294967295]`,
  i64 is passed and returned as two consecutive scalar values `(lo, hi)`, and
  f32/f64 are numbers. Exported and imported i64 globals use a `{lo, hi}` lane
  table because a Lua metatable proxy can return only one value.

## Scope of WebAssembly support (initial)

Target WebAssembly core 1.0 (MVP) features plus common toolchain extensions
covered by tests:

- sections: type, import, function, table, memory, global, export, start,
  element, code, data, data count, custom;
- value types i32, i64, f32, f64; all MVP numeric/control/memory/variable ops;
- scalarized WebAssembly SIMD subset for `-msimd128` toolchains: `v128`
  locals/stack values flattened to four unsigned 32-bit lanes, `v128.const`,
  `v128.load`/`v128.store`, lane-wise `i32x4` add/sub/mul/neg/shifts/splat/
  replace/extract, `i32x4` bitmask/all-true, `v128` bitwise/bitselect/any-true,
  `i8x16` equality/ordering comparisons (signed and unsigned) and
  `i8x16.bitmask`, and `i8x16.shuffle` (with a fast path for common 32-bit
  lane permutations);
  function parameters/results and globals of type `v128` are still rejected;
- `call_indirect` with type checks and null/trap behavior;
- multi-value function/block results;
- sign-extension operators (`i32.extend8_s` ... `i64.extend32_s`);
- non-trapping saturating float-to-int conversions (`0xFC 0`-`7`);
- bulk memory operations: passive data segments, `memory.init`, `data.drop`,
  `memory.copy`, `memory.fill` (`0xFC 8`-`11`);
- wide arithmetic: `i64.add128`, `i64.sub128`, `i64.mul_wide_s`,
  `i64.mul_wide_u` (`0xFC 19`-`22`);
- experimental WebAssembly memory tagging ops `memtag.status` through
  `memtag.hintstorez` (`0xFC 20`-`2F`, `0xFC 33`, `0xFC 36`-`38`), with
  software shadow tags and pointer tag checks enabled by `-fsanitize=memtag`;
- one memory (multi-memory rejected cleanly), one table in the current MVP
  shape;
- reject with diagnostic: unsupported SIMD opcodes/function signatures,
  threads/atomics/shared memory, GC, typed function references, exception
  handling, memory64, multiple memories, table bulk/reference proposals, and
  unknown/unsupported sections/opcodes.
