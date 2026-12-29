# IR infrastructure (MLIR-style, planned)

The initial wasm2lua tool directly lowers a validated WebAssembly module to
Lua. That is a deliberate bootstrap step. The long-term compiler collection
uses an in-tree **MLIR-style IR** shared by frontends, passes, and backends.

"MLIR-style" means we adopt the useful structural ideas — operations with
names/attributes/operands/results, nested regions, typed values, dialects,
verification, textual round-trippable IR — implemented inside wowcc with our
freestanding C++26 code. We do not link LLVM/MLIR unless the dependency policy
is explicitly changed; third-party libraries are not allowed today.

## Core concepts (planned)

- **Type**: `i32`, `i64`, `f32`, `f64`, `index`, function types, memory/table
  refs, dialect-defined types. Target-independent core types plus dialect
  extensions.
- **Value / SSA**: operations produce typed values; block arguments replace
  WebAssembly stack values and block parameters. Explicit `load`/`store`
  only for WebAssembly linear memory and module globals; SSA values stay in
  registers/tables as lowered.
- **Operation**: name (`dialect.op`), operand list, result types, attributes,
  optional regions. Operations are owned in blocks inside regions; regions
  belong to operations (control-flow/structured ops).
- **Block / Region**: blocks have arguments and a terminator; regions model
  structured bodies or CFG islands. Verification enforces terminators, arity,
  dominance, and dialect invariants.
- **Dialect**: groups operations/types/attributes and their verifiers/passes,
  registered in a context. Start with `wasm`, `core` (arith/control/memory),
  and `lua51` (target-specific ops and constraints).
- **Pass manager**: ordered passes over modules/functions with verification
  between passes, pass options, and diagnostic reporting through Herbceptions.

## Initial dialects and lowering flow

```text
wasm dialect (structural stack/control, validated)
  -> core SSA dialect (arith, cmp, select, calls, memory, globals, tables)
  -> target Lua 5.1 dialect
  -> emitter
```

Planned passes:

1. `wasm` validation/lifting: convert stack/structured control ops to SSA
   values and explicit CFG with block parameters.
2. `core` optimizations: constant folding, algebraic simplifications
   (careful with wasm wrap/trap/NaN semantics), dead code elimination,
   local/store forwarding where legal.
3. `lua51` lowering:
   - control-flow structuring / state-machine lowering respecting Lua 5.1
     (no `goto`);
   - i64 two-lane lowering to flattened scalar low/high register pairs and
     helper calls;
   - bit-operation lowering to WoW `bit` primitives and pure arithmetic
     helper calls or inline ops;
   - memory lowering to flat-cell helpers;
   - register/virtual-value allocation with Lua 200-local limit and spill;
   - runtime helper pruning (include only helpers used).
4. Textual IR printer/parser for tests and `--emit-wir` debugging.

## Interaction with wasm2lua

To keep the bootstrap simple:

- Build the binary reader/validator/module model first with clean interfaces.
- Introduce the small internal basic-block/SSA form in wasm2lua that mirrors
  the planned `core` dialect.
- When the IR core lands, replace that internal form with actual `ir`
  operations and run passes before the Lua emitter; the front end and emitter
  should not need major rewrites.

## Future C/C++ and Herbceptions representation

The C/C++ frontends will target the same IR. Herbceptions requirements shape
the function type/calling convention in the IR:

- `throws` / `return_failure{E}` are part of function signatures and lowered
  as return-value-plus-error-flag channels, not as unwind tables;
- `throw throws` becomes an explicit error-edge return; `try`/`catch throws`
  becomes explicit control flow checking the error channel;
- destructors run on error edges according to Herbceptions semantics;
- packages/ABI boundaries follow the PLDI-2027-Herbceptions design and the
  clang documentation referenced in `AGENTS.md`.

Native backends (x86_64, AArch64, etc.) are future work; the IR must not bake
in Lua-specific assumptions. Lua 5.1/WoW remains the first backend and the
initial driver for IR design.
