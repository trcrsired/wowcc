# WoW WebAssembly proof-of-concept AddOns

This directory contains four WoW AddOns used as a proof of concept:

1. `HelloCpp` — minimal C++ → WebAssembly → pure Lua 5.1 AddOn.
2. `HelloWorld` — C++ `fast_io::io::print(fast_io::out(), ...)` routed through
   a host-implemented WASI `fd_write` syscall and printed to the chat frame.
3. `WowccBench` — C++/fast_io workloads and Lua baselines, including
   linear-memory, container, and Lua-table GC benchmarks.
4. `FastioFstream` — unmodified fast_io
   `examples/0007.legacy/construct_fstream_from_syscall.cc` compiled as a
   complete WASI program (`_start` → `main`) with host WASI preview1 syscalls
   backed by a `WowccFstreamDB` SavedVariables pseudo filesystem.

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
    HelloCppModule.lua         # generated module, exports ns.wasm2lua.HelloCpp
    HelloCppWrapper.lua        # WoW UI/event wrapper, consumes ns.wasm2lua.HelloCpp
    rebuild.sh
  HelloWorld/
    HelloWorld.cpp
    HelloWorld.toc
    HelloWorld.wasm            # imports wasi_snapshot_preview1.fd_write
    HelloWorldModule.lua       # generated module, exports ns.wasm2lua.HelloWorld
    HelloWorldWrapper.lua      # implements fd_write and prints stdout to chat
    rebuild.sh
  FastioFstream/
    FastioFstream.toc
    FastioFstream.wasm         # unmodified fast_io fstream example, WASI _start
    FastioFstreamModule.lua    # generated module, exports ns.wasm2lua.FastioFstream
    FastioFstreamWrapper.lua   # WASI preview1 syscalls + SavedVariables pseudo FS
    rebuild.sh
  WowccBench/
    WowccBench.cpp
    WowccBench.toc
    WowccBench.wasm            # generated wasm32-wasip1 module
    WowccBenchModule.lua       # generated module, exports ns.wasm2lua.WowccBench
    WowccBenchWrapper.lua      # WoW UI/event/benchmark wrapper, consumes ns.wasm2lua.WowccBench
    rebuild.sh
```

The generated `.lua` and `.wasm` artifacts are included so the AddOns can be
copied directly into a WoW client without rebuilding.

## Install and run

Copy `HelloCpp/`, `HelloWorld/`, `FastioFstream/`, and `WowccBench/` into:

```text
World of Warcraft/_ptr_/Interface/AddOns/
```

Then in WoW PTR:

1. `/reload`
2. Enable `HelloCpp` and `WowccBench` if not already enabled.
3. Run `/hellocpp` to show the C++ hello test.
4. Run `/helloworld` to call C++ `fast_io` print via WASI `fd_write`; the wrapper
   prints the captured stdout to the chat frame.
5. Run `/wowccbench` or click **Relaunch Benchmark** in the bridge window.
6. Run `/wowccbench dump` for the live WoW `bit`/`math` capability dump.
7. Run `/fastiofstream` to execute the fast_io `std::ofstream`/`FILE*` example;
   its `posix_file.txt` output is stored in `WowccFstreamDB.files` and shown in
   the window.

Both UIs are movable and show copyable text in a multiline `EditBox`. No
work runs at login/reload; the benchmark UI is only created when requested.

## How it was built

To rebuild these examples, download the latest compiler from
[trcrsired/llvm-releases releases](https://github.com/trcrsired/llvm-releases/releases);
on Windows MSVC, the required sysroot is
[trcrsired/windows-msvc-sysroot](https://github.com/trcrsired/windows-msvc-sysroot).

- `FastioFstream` compiles `fast_io/examples/0007.legacy/construct_fstream_from_syscall.cc`
  unchanged with the libc WASI startup (`_start` calls `main`), exports
  `_start`, and implements the imported WASI preview1 syscalls
  (`environ_*`, `clock_time_get`, `fd_*`, `path_open`, `proc_exit`) in the
  wrapper; the pseudo filesystem is stored in the addon's SavedVariables table
  `WowccFstreamDB`
- `HelloWorld` exports the WASI entrypoint `_start()` and uses `::fast_io::io::print(::fast_io::out(), "Hello World\n")`;
  the wasm module imports only `wasi_snapshot_preview1.fd_write`, and
  `HelloWorldWrapper.lua` implements that syscall against the module's linear
  memory and forwards the bytes to the WoW chat frame
- C++ compiled with Clang to `wasm32-wasip1` (`wasm32-wasip1-noeh-nomtg.cfg`)
- Compiled with `-msimd128`; `wowcc` scalarizes the generated `v128` code to
  direct 32-bit lane/memory operations (no native SIMD)
- Translated to pure Lua 5.1 with `wowcc --wasm2lua --target=vanillalua-wow`
- Each generated module is emitted as its own TOC-loaded Lua file with
  `--wow-namespace=wasm2lua.<Name>` and registers on `ns.wasm2lua.<Name>`; the
  wrapper files consume `ns.wasm2lua.<Name>` (the `ns.wasm` name is reserved
  for future Blizzard WebAssembly support)
- Memory tagging disabled (`-fno-sanitize=memtag`)
- Runtime stripped/minified with `-s` for the AddOn artifacts
- `WowccBench` is built with `-fno-bounds-check` to measure the optimistic
  upper bound with direct aligned cell accesses (runtime alignment-fallback
  branches omitted when the Wasm alignment hint is at least 4 bytes). The
  normal compiler mode keeps alignment-safe fallback paths.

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
| `inner_product` (100k u32 memory loads) | 145.0 ns/point | 37.9 ns/point | **3.83×** |
| `arith_loop` (100k LCG/xor-shift updates) | 447.1 ns/iter | 452.9 ns/iter | **0.99×** |

Linear memory after the inner-product run:

```text
memory: wasm=589824 bytes (9 pages), cells=147456
results: sum=51147856 arith=3477474402
```

`arith` is a canonical unsigned i32 result in `[0, 4294967295]` (the same
two's-complement bit pattern as its former signed printout `-817492894`).

### Memory indexing arithmetic microbenchmark

```text
index_ops: div4=28.0 ns, mul4=31.5 ns, mod4=27.6 ns,
           bit.rshift=128.3 ns, bit.band=127.2 ns
```

WoW's `bit.*` functions are C function calls; inline Lua arithmetic is much
faster than `bit.band`/`bit.rshift` for simple alignment/index math.

### `fast_io::vector<size_t>` benchmarks (4096 elements)

| Step | Generated wasm→Lua | Lua table baseline |
|---|---:|---:|
| unreserved `push_back` | 7.026 ms | — |
| `reserve(4096)` allocation | 0.232 ms | — |
| reserved `push_back` | 4.485 ms | — |
| reserved `push_back_unchecked` | 1.293 ms | — |
| Lua table create + append | — | 0.447 ms |
| Lua table append only | — | 0.447 ms |

Vector range-for sum: **0.578 ms** vs Lua table sum loop **0.177 ms** (~**3.3×** slower).

Scoped local vector tests with destructor between runs:

| Test | First run | Second run |
|---|---:|---:|
| `vec_scope_build` (unreserved + destructor) | 5.713 ms | 5.794 ms |
| `vec_scope_reserved` (reserve + unchecked + destructor) | 1.540 ms | 1.547 ms |

Vector memory:

```text
memory_vec: wasm=720896 bytes (11 pages), cells=180224
```

### `fast_io::deque<size_t>` benchmarks (4096 elements)

| Step | Generated wasm→Lua | Lua table baseline | Slowdown |
|---|---:|---:|---:|
| `deque_scope` push + destructor, first run | 3.908 ms | — | — |
| `deque_scope` push + destructor, second run | 3.911 ms | — | — |
| `push_back` 0..N-1 | 3.997 ms | 0.336 ms | **~11.9×** |
| range-for sum loop | 2.209 ms | 0.152 ms | **~14.5×** |
| combined simple test | 6.206 ms | 0.488 ms | **~12.7×** |

Checksum result for the simple test: `sum=8386560`.

### Lua table allocation / GC churn

100,000 ephemeral Lua tables vs equivalent C++/wasm arithmetic with no Lua
tables:

| Variant | Median | Min | Max | Max/median |
|---|---:|---:|---:|---:|
| Lua table churn | 81.874 ms | 63.769 ms | 101.248 ms | 1.24× |
| wasm churn, no Lua tables | 37.396 ms | 36.899 ms | 41.344 ms | 1.11× |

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
   (`malloc`, `free`, `dlfree`, `prepend_alloc`, `sbrk`). Unchecked memory
   and bulk-memory fast paths reduced one 16 KB `vector::reserve` from ~11 ms
   to ~0.23 ms, but allocation and zero-fill still dominate reserved vector
   tests; a custom freestanding allocator is required for further gains.
4. **Lua tables are native C in WoW**: Lua table indexing, resizing, and
   numeric iteration are implemented directly in the host VM and remain much
   faster than generated C++ container code.
5. **GC pressure**: per-operation Lua tables inside translated runtime helpers
   (such as container metadata and temporary tables) create GC spikes. i64
   values are already flattened to low/high scalar pairs to avoid such tables.

## Why it can still be useful

Even though generated Lua is not competitive with hand-written Lua for tight
scalar loops, the WebAssembly path is useful when the cost is dominated by
development effort, data size, or memory behavior instead of raw per-iteration
interpretation speed:

1. **Port existing C/C++ without rewriting it.** Complex code — parsers,
   simulation or math code, codecs, serializers, existing fast_io containers,
   and libraries with years of tests and edge-case fixes — can be compiled to
   WebAssembly and run without manually reimplementing it in Lua. This avoids
   translation bugs and keeps a single C++ implementation/test suite; the Lua
   runtime cost is often irrelevant for infrequent operations or large chunks
   of work per call.
2. **Use data structures and algorithms that are awkward in Lua.** Lua 5.1 has
   no value types, operator overloading, generics/templates, integer types,
   destructors/RAII, or userdata arrays with cheap fields. Graphs, matrices,
   intrusive containers, bitsets, allocators, and template-heavy algorithms
   are verbose and slow to express with Lua tables and metatables. C++ gives
   typed layout, deterministic structure sizes, and generic algorithms that
   translate to WebAssembly as ordinary loads, stores, and loops.
3. **Avoid Lua GC nondeterminism and make latency predictable.** Lua tables are
   GC-managed objects, so allocating many small `t.x`/`t.y`/`t.z` tables causes
   collection pauses and sawtooth memory behavior (visible in the table-churn
   benchmark). C++ objects live inside one dense wasm linear-memory table,
   allocated and reused explicitly by C++ code; a workload can avoid creating
   per-operation Lua tables and GC spikes, giving more predictable timing and
   memory use. (i64 values are flattened to scalar low/high pairs; runtime
   helpers that still create temporary Lua tables must be avoided or optimized
   for this benefit to hold.)
4. **Use C++ `constexpr` to bake data and validate it at compile time.** Static
   tables, lookup tables, geometry, spell/item mappings, state machines, hash
   tables, and string data can be computed and validated with `constexpr` in
   C++ and emitted directly into WebAssembly data segments. Porting data and
   small code tables becomes much easier, initialization work happens at
   compile time rather than login/reload, and mistakes fail the build instead
   of appearing at runtime.
5. **Keep hot data compact and cache-friendly.** In Lua, an array of objects
   with `t.x`, `t.y`, `t.z` fields usually means many separate Lua tables,
   each with its own hash/array storage and GC overhead, plus pointer chasing
   during iteration. The same `struct { float x, y, z; }` in wasm is a compact
   contiguous block of 32-bit cells in linear memory: iterating it walks dense
   numeric indices with much less object overhead and better locality — the
   same motivation behind inline/value classes in Java (Project Valhalla).
   The data is still stored in a Lua table in this PoC, but it is one dense
   table of primitive cells instead of many per-object tables.
6. **Reuse existing cryptography code.** Audited C/C++ hash, cipher, MAC,
   big-integer, and protocol implementations rely on exact integer widths,
   fixed shifts/rotations, explicit endianness, key zeroization, and often
   constant-time control flow and table access. Reimplementing those primitives
   in Lua tables/numbers risks subtle bugs and timing/data-dependent behavior.
   Compiling the existing C++ implementation keeps the exact algorithm,
   test vectors, and memory handling; Lua GC/table allocation is avoided for
   key material and working state by using fixed linear-memory buffers.

## Conclusion

The proof of concept works: C++ compiled to WebAssembly runs inside WoW's
Lua 5.1 AddOn sandbox, including memory operations, fast_io containers, and
UI integration.

It is **not a production replacement for native Lua AddOns**. It is suitable
for:

- porting existing C/C++/WebAssembly code into WoW,
- prototyping and algorithm reuse,
- workloads with complex data layout or predictable-memory requirements,
- demonstrating to Blizzard why native WebAssembly support in WoW (with a
  host API similar to browser WebAssembly) would be valuable.

A native WebAssembly engine inside WoW, like browsers provide, would remove
the Lua translation/interpreter overhead, let compiled C/C++/Rust code run at
near-native speed, and preserve a sandboxed memory model.
