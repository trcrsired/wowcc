# wowcc

A GPLv3 C/C++ compiler collection, starting as an experiment targeting World
of Warcraft AddOns and growing toward a multi-platform compiler built on an
in-tree MLIR-style infrastructure.

## Current milestone

The first tool is `wowcc --wasm2lua` (also installed as `wowcc-wasm2lua`): a
freestanding WebAssembly-to-Lua translator. Unlike the old JavaScript
`wasm2lua`, it targets vanilla Lua 5.1 as embedded in World of Warcraft
AddOns:

- target triple `vanillalua-wow` (`--target=vanillalua-wow`);
- browser-WebAssembly-style API: `local instance = module.instantiate(imports)`
  then `instance.exports...` (no platform/WASI APIs provided);
- uses only WoW's `bit` subset (`band`, `bor`, `bxor`, `bnot`, `lshift`,
  `rshift`), never LuaJIT-only `bit` functions or `ffi`/`jit` dependencies;
- no `goto` labels (Lua 5.2+), no Lua 5.3+ bitwise operators or integer
  division, no Lua 5.1-unsupported escape syntax;
- self-contained generated Lua with no `io`, `os`, `package`, or `debug`
  access;
- pure-Lua implementations of WebAssembly integer/float semantics, linear
  memory, tables, and indirect calls.

Implementation currently lives in the `wowcc-wasm2lua/` subproject and will
be replaced later by the MLIR-style IR-based compiler implementation.

```sh
wowcc-wasm2lua --target=vanillalua-wow module.wasm -o module.lua -O2
# equivalent:
wowcc --wasm2lua --target=vanillalua-wow module.wasm -o module.lua -O2
```

## Tool dispatch

`wowcc` is one binary with BusyBox-style tool selection:

| Invocation | Equivalent to |
| --- | --- |
| `wowcc-cc ...` | `wowcc --cc ...` |
| `wowcc-c++ ...` | `wowcc --c++ ...` |
| `wowcc-wasm2lua ...` | `wowcc --wasm2lua ...` |
| `wowcc-objdump ...` | `wowcc --objdump ...` |

The C/C++ frontends, `objdump`, and the MLIR-style IR infrastructure are
planned. `wasm2lua` is the first implemented tool.

## Documentation

- [`AGENTS.md`](AGENTS.md) — rules for contributors and coding agents
- [`docs/architecture.md`](docs/architecture.md) — repository and compiler architecture
- [`docs/cli.md`](docs/cli.md) — multicall driver and command contracts
- [`docs/wow-lua-profile.md`](docs/wow-lua-profile.md) — Lua 5.1 / WoW AddOn target profile
- [`docs/wow-lua-runtime.md`](docs/wow-lua-runtime.md) — captured WoW PTR `bit`/`math` capability and timing dump
- [`docs/wasm2lua.md`](docs/wasm2lua.md) — wasm2lua translation design
- [`docs/ir.md`](docs/ir.md) — planned MLIR-style IR
- [`docs/build.md`](docs/build.md) — building with CMake and the herbceptions toolchain
- [`docs/testing.md`](docs/testing.md) — test strategy
- [`examples/wow-wasm-poc/README.md`](examples/wow-wasm-poc/README.md) — WoW AddOn WebAssembly proof of concept and benchmark results

## Build

Building requires the latest LLVM/Clang from
[trcrsired/llvm-releases releases](https://github.com/trcrsired/llvm-releases/releases)
(with Herbceptions support) and, on Windows MSVC, the sysroot from
[trcrsired/windows-msvc-sysroot](https://github.com/trcrsired/windows-msvc-sysroot).
fast_io is also required at `$HOME/libraries/fast_io`.

CMake is the current build system; a dedicated `wowcc-build` driver will come
later. See [`docs/build.md`](docs/build.md).

```sh
cmake -S . -B build -G Ninja \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="--config=$HOME/herbcfgs/x86_64-linux-gnu-libcxx.cfg" \
    -DWOWCC_FAST_IO_INCLUDE_DIR=$HOME/libraries/fast_io/include
cmake --build build
```

## License

GPLv3. See [`LICENSE`](LICENSE).
