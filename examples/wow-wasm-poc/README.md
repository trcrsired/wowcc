# WoW WebAssembly proof-of-concept AddOns

This directory contains two WoW AddOns used as a proof of concept:

1. `HelloCpp` — minimal C++ → WebAssembly → pure Lua 5.1 AddOn.
2. `WowccBench` — C++/fast_io workloads and Lua baselines, including
   linear-memory, container, and Lua-table GC benchmarks.

The goal is to show that existing C/C++/WebAssembly code can run inside the
World of Warcraft AddOn sandbox through `wowcc-wasm2lua`, and to provide data
for a future request to Blizzard to support native WebAssembly execution in
WoW similarly to how browsers run WebAssembly.

**Status: experimental proof of concept only.**

The generated Lua interpreter path is still very slow compared with native
Lua and native WebAssembly. It is **not recommended for normal daily AddOn
development** unless you are porting existing C/C++/WebAssembly code or
evaluating the concept. The practical answer for performance-sensitive WoW
AddOns remains native Lua tables and native Lua code.

## Contents

```text
examples/wow-wasm-poc/
  HelloCpp/
    HelloCpp.cpp
    HelloCpp.toc
    HelloCpp.wasm              # generated wasm32-wasip1 module
    HelloCppModule.lua         # raw wowcc --wasm2lua output
    HelloCppWrapper.lua        # WoW UI/event wrapper
    HelloCpp.lua               # combined AddOn loaded by WoW
    rebuild.sh
  WowccBench/
    WowccBench.cpp
    WowccBench.toc
    WowccBench.wasm            # generated wasm32-wasip1 module
    WowccBenchModule.lua       # raw wowcc --wasm2lua output
    WowccBenchWrapper.lua      # WoW UI/event/benchmark wrapper
    WowccBench.lua             # combined AddOn loaded by WoW
    rebuild.sh
```

The generated `.lua` and `.wasm` artifacts are included so the AddOns can be
copied directly into a WoW client without rebuilding.

## Install and run

Copy `HelloCpp/` and `WowccBench/` into:

```text
World of Warcraft/_ptr_/Interface/AddOns/
```

Then in WoW PTR:

1. `/reload`
2. Enable `HelloCpp` and `WowccBench` if not already enabled.
3. Run `/hellocpp` to show the C++ hello test.
4. Run `/wowccbench` or click **Relaunch Benchmark** in the bridge window.
5. Run `/wowccbench dump` for the live WoW `bit`/`math` capability dump.

Both UIs are movable and show copyable text in a multiline `EditBox`. No
work runs at login/reload; the benchmark UI is only created when requested.

## How it was built

- C++ compiled with Clang to `wasm32-wasip1` (`wasm32-wasip1-noeh-nomtg.cfg`)
- Translated to pure Lua 5.1 with `wowcc --wasm2lua --target=vanillalua-wow`
- Memory tagging disabled (`-fno-sanitize=memtag`)
- Runtime stripped/minified with `-s` for the AddOn artifacts
- `WowccBench` is built with `-fno-bounds-check` to measure the optimistic
  upper bound with linear-memory bounds/alignment checks removed. The normal
  compiler mode keeps Wasm bounds and alignment semantics.

See each `rebuild.sh` for the exact commands. Generated Lua uses only the WoW
Lua 5.1 sandbox: no `io`, `os`, `package`, `debug`, `_G` pollution, `goto`, or
Lua 5.2+ syntax.

## Measured WoW PTR results

Environment: WoW PTR client, Interface `120200, 120107`, Lua 5.1, no `bit32`,
`jit`, `ffi`, `os`, or `debug`. Timings are from the in-game
`debugprofilestop` timer, 5 trials unless noted.

### Core generated-code benchmarks

| Benchmark | Generated wasm→Lua | Handwritten Lua | Slowdown |
|---|---:|---:|---:|
| `inner_product` (100k u32 memory loads) | 215.8 ns/point | 36.9 ns/point | **5.85×** |
| `arith_loop` (100k LCG/xor-shift updates) | 445.0 ns/iter | 445.8 ns/iter | **1.00×** |

Linear memory after the inner-product run:

```text
memory: wasm=589824 bytes (9 pages), cells=147456
```

### Memory indexing arithmetic microbenchmark

```text
index_ops: div4=28.2 ns, mul4=26.6 ns, mod4=27.3 ns,
           bit.rshift=125.1 ns, bit.band=139.4 ns
```

WoW's `bit.*` functions are C function calls; inline Lua arithmetic is much
faster than `bit.band`/`bit.rshift` for simple alignment/index math.

### `fast_io::vector<size_t>` benchmarks (4096 elements)

| Step | Generated wasm→Lua | Lua table baseline |
|---|---:|---:|
| unreserved `push_back` | 89.064 ms | — |
| `reserve(4096)` allocation | 11.237 ms | — |
| reserved `push_back` | 4.471 ms | — |
| reserved `push_back_unchecked` | 1.631 ms | — |
| Lua table create + append | — | 0.536 ms |
| Lua table append only | — | 0.529 ms |

Scoped local vector tests with destructor between runs:

| Test | First run | Second run |
|---|---:|---:|
| `vec_scope_build` (unreserved + destructor) | 89.464 ms | 89.347 ms |
| `vec_scope_reserved` (reserve + unchecked + destructor) | 15.956 ms | 14.104 ms |

Vector memory:

```text
memory_vec: wasm=720896 bytes (11 pages), cells=180224
```

### `fast_io::deque<size_t>` benchmarks (4096 elements)

| Step | Generated wasm→Lua | Lua table baseline | Slowdown |
|---|---:|---:|---:|
| `deque_scope` push + destructor, first run | 5.118 ms | — | — |
| `deque_scope` push + destructor, second run | 4.979 ms | — | — |
| `push_back` 0..N-1 | 5.003 ms | 0.406 ms | **~12.3×** |
| range-for sum loop | 2.789 ms | 0.190 ms | **~14.7×** |
| combined simple test | 7.792 ms | 0.596 ms | **~13.1×** |

Checksum result for the simple test: `sum=8386560`.

### Lua table allocation / GC churn

100,000 ephemeral Lua tables vs equivalent C++/wasm arithmetic with no Lua
tables:

| Variant | Median | Min | Max | Max/median |
|---|---:|---:|---:|---:|
| Lua table churn | 74.367 ms | 61.301 ms | 105.204 ms | 1.41× |
| wasm churn, no Lua tables | 52.707 ms | 43.971 ms | 53.509 ms | 1.02× |

The Lua table version shows large GC pause spikes while the wasm/no-table
loop stays flat. Note that the wasm translation itself still uses the dense
Lua linear-memory table, so this is a comparison against per-operation Lua
table churn, not against native machine code.

## Why it is still slow

1. **Interpreter overhead**: generated Lua is executed by WoW's Lua 5.1
   interpreter; every Wasm instruction becomes several Lua statements and a
   per-function `pc` state machine.
2. **Memory model**: linear memory is represented as a Lua table of dense
   32-bit cells. Direct cell access is reasonable after the optimizations, but
   each access still goes through Lua table semantics and generated address
   handling.
3. **Allocator overhead**: fast_io's default `native_global_allocator` maps to
   wasi-libc `c_malloc_allocator`, which pulls in translated `dlmalloc`
   (`malloc`, `free`, `dlfree`, `prepend_alloc`, `sbrk`). One 16 KB
   `vector::reserve` costs about 11 ms in WoW, dominating reserved vector
   tests. A custom freestanding allocator is required for better results.
4. **Lua tables are native C in WoW**: Lua table indexing, resizing, and
   numeric iteration are implemented directly in the host VM and remain much
   faster than generated C++ container code.
5. **GC pressure**: per-operation Lua tables inside translated runtime helpers
   (especially i64 `{lo, hi}` values and container metadata) create GC spikes.

## Conclusion

The proof of concept works: C++ compiled to WebAssembly runs inside WoW's
Lua 5.1 AddOn sandbox, including memory operations, fast_io containers, and
UI integration.

It is **not a production replacement for native Lua AddOns**. It is suitable
for:

- porting existing C/C++/WebAssembly code into WoW,
- prototyping and algorithm reuse,
- demonstrating to Blizzard why native WebAssembly support in WoW (with a
  host API similar to browser WebAssembly) would be valuable.

A native WebAssembly engine inside WoW, like browsers provide, would remove
the Lua translation/interpreter overhead, let compiled C/C++/Rust code run at
near-native speed, and preserve a sandboxed memory model.
