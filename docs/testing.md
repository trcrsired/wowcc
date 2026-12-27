# Testing

Testing is part of the initial wasm2lua milestone even though the CMake test
targets are added as code lands.

## Test categories

1. **Unit tests (C++)**
   - LEB128 decoding: edge values, signed/unsigned widths, overflow/truncated
     input, non-canonical encodings where allowed/rejected.
   - Binary reader: bad magic/version, bad section order, overlapping/out-of-
     bounds sections, section size mismatches, malformed UTF-8 names,
     function/code count mismatch.
   - Validator: stack typing, unreachable/polymorphic stack, branch arity,
     `br_table` consistency, index out of range, limits validation, feature
     gates, `start` signature, `call_indirect` table checks.
   - Driver: `argv[0]` `wowcc-<tool>` dispatch equals `wowcc --<tool>`,
     unknown tool behavior, exit codes, diagnostics format.
   - Lua 5.1 compatibility lint on emitted text: forbidden tokens (`goto`,
     `::`, `&`, `|`, `<<`, `>>`, `//`, `\x`, `bit32`, `ffi`, `jit`,
     `bit.rol`, `bit.ror`, `bit.bswap`, `io.`, `os.`, `debug.`, etc.)
     outside strings/comments; no global assignments. WoW's `bit` subset
     (`band`, `bor`, `bxor`, `bnot`, `lshift`, `rshift`) is allowed.

2. **Golden tests**
   - Small `.wasm` inputs with expected Lua output (or stable semantic
     checks). Include modules for arithmetic, control flow, memory, tables,
     imports/exports, globals, data/elem, start. Keep expected output readable
     and deterministic.

3. **Execution tests**
   - Run generated Lua against a vanilla **Lua 5.1** interpreter
     (`WOWCC_LUA51`, default `lua5.1`) and compare results/traps with expected
     values.
   - Do not use Lua 5.5 or LuaJIT as the authoritative compatibility check:
     they accept syntax/APIs that Lua 5.1 (WoW) does not. LuaJIT may be used
     only for extra smoke checks of the generated semantics (it shares Lua
     5.1 syntax but adds `ffi`/`jit` and full LuaJIT `bit` including
     `rol`/`ror` that our output must not rely on). Stock interpreters without
     WoW's `bit` table should receive a restricted WoW-compatible `bit` shim
     in test scripts.
   - Test harness should build `.wasm` fixtures from small binary generators
     in C++ or hex files, avoiding a Node/npm dependency. A `wat2wasm`/Clang
     wasm target may be used optionally for integration fixtures, not as a
     required build dependency.
   - CLI tests invoke both `wowcc-wasm2lua --target=vanillalua-wow ...` and
     `wowcc --wasm2lua --target=vanillalua-wow ...`, including `-On` (accepted
     and ignored) and `--check`.

4. **Failure tests**
   - Verify invalid/unsupported `wasm` fails with a nonzero exit, a diagnostic
     on stderr including the input name/offset, and no partial output file.
   - Verify trap cases in generated Lua: OOB memory access, division by zero,
     integer overflow division, invalid `call_indirect` index/type/null,
     `unreachable`, float-to-int truncation NaN/overflow.
   - Verify browser-style API behavior: `module.instantiate(imports)` returns
     `{ exports = ... }`, missing/wrong imports fail clearly, `start` runs
     during instantiation, multiple instances are isolated, and generated code
     contains no platform/WASI API assumptions.

## Lua 5.1 environment

Generated code targets the WoW AddOn sandbox, which is stricter than a stock
Lua 5.1 installation (no `io`/`os`/`package`/`debug`). The execution test
runner should load generated modules with a minimal environment or assert
they do not touch forbidden globals. If `lua5.1` is unavailable on the
development machine, CMake should skip execution tests with a clear
message while still running C++/lint/golden tests; CI should provide Lua 5.1.

The `WowccBench` AddOn provides `/wowccbench dump` to inspect the live WoW
`bit`/`math` surface and per-call timings; see
[`wow-lua-runtime.md`](wow-lua-runtime.md) for a captured PTR result.

## Running

```sh
cmake -S . -B build ...
cmake --build build
ctest --test-dir build --output-on-failure
```

The current `tests/` tree contains binary `.wasm` fixtures, per-fixture
compile tests, a negative malformed-input test, and `check.lua` runtime
assertions. `WOWCC_LUA` selects the interpreter (`lua5.1`, `luajit`, or `lua`);
when no interpreter is found the runtime test is skipped and compile tests
still run.
