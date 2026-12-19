# Building wowcc

CMake is the bootstrap/development build system for now. A dedicated
`wowcc-build` build driver is planned for the future compiler build; until it
exists, CMake is canonical.

## Requirements

- CMake >= 3.25 and Ninja (recommended).
- Clang++ with C++26 and Herbceptions support (`-fherbceptions`). This
  workspace uses the herbceptions Clang fork under
  `$HOME/toolchains_build/llvm-project`; the helper config is
  `$HOME/herbcfgs/x86_64-linux-gnu-libcxx.cfg`.
- fast_io at `$HOME/libraries/fast_io` (include directory
  `$HOME/libraries/fast_io/include` by default). Override with
  `-DWOWCC_FAST_IO_INCLUDE_DIR=...`.

Reference material (not build dependencies):

- `$HOME/libraries/PLDI-2027-Herbceptions` — Herbceptions paper/design.
- `$HOME/toolchains_build/llvm-project/clang/docs/Herbceptions.rst`
- `$HOME/toolchains_build/llvm-project/clang/docs/HerbceptionsImplementation.rst`

## Configure and build

```sh
cmake -S . -B build -G Ninja \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="--config=$HOME/herbcfgs/x86_64-linux-gnu-libcxx.cfg" \
    -DWOWCC_FAST_IO_INCLUDE_DIR=$HOME/libraries/fast_io/include
cmake --build build
```

Notes:

- `--config=...` points Clang at the libc++/libunwind/sysroot setup for this
  machine. If your config does not include `-fherbceptions`, CMakeLists adds
  `-fherbceptions` itself when using Clang (see `WOWCC_ENABLE_HERBCEPTIONS`).
- The fast_io include path configured by `WOWCC_FAST_IO_INCLUDE_DIR` is added
  as a target include directory. If the Clang `--config` file also injects a
  different fast_io path, prefer overriding the config or verify the include
  order with `clang++ -E -v`; the build should always use
  `$HOME/libraries/fast_io/include`.
- The compiler binary itself is a host tool, but its source code follows the
  project freestanding discipline: only freestanding standard headers and
  fast_io. It is built with `-fno-exceptions -fherbceptions`: legacy C++
  exceptions are unavailable on target platforms such as `vanillalua-wow`;
  Herbceptions are the only error/exception mechanism. Error codes use system
  domains (`::std::errc`, `::std::parse_errc`, `::std::win32_errc`, ...).
  Diagnostics with messages/locations are heap-allocated by the tool and
  reported at the top-level handler.

## Run tests

```sh
ctest --test-dir build --output-on-failure
```

See [`testing.md`](testing.md). Tests that execute generated Lua need a
Lua 5.1 interpreter (set `WOWCC_LUA51` if it is not named `lua5.1`); tests
must not treat Lua 5.5 or LuaJIT as authoritative for Lua 5.1 compatibility.

## Install and tool symlinks

```sh
cmake --install build --prefix "$HOME/.local"
```

Installation places `wowcc` in `bin/` and creates symlinks `wowcc-cc`,
`wowcc-c++`, `wowcc-wasm2lua`, `wowcc-objdump` (plus future tools listed in
`WOWCC_TOOL_ALIASES`). The installed binary dispatches by `argv[0]` basename
so the symlinks behave identically to `wowcc --<tool>`. `DESTDIR` staging is
supported. On platforms without symlink support, CMake copies the binary (on
Windows with `.exe` names) instead.

## Direct verification of one translation unit

```sh
clang++ --config=$HOME/herbcfgs/x86_64-linux-gnu-libcxx.cfg \
    -fherbceptions -std=c++2c -fsyntax-only \
    -I"$HOME/libraries/fast_io/include" -Iinclude \
    -Wall -Wextra -Wpedantic -Wmisleading-indentation -Wunused \
    -Wuninitialized -Wshadow -Wconversion your_file.cc
```

Zero warnings is the bar. Use `clang-format` with the repository
`.clang-format` before committing.

## Coding rules recap

- No hosted C++ standard-library facilities in project code; use fast_io
  containers/utilities and freestanding headers.
- Herbceptions only: `throws` specifiers, `throw throws ...;`,
  `catch throws(::std::error e)`; never `catch(...)`.
- No third-party dependencies or code copied from `referenced/`.
- No AI attribution in commits or files.

## Future `wowcc-build`

A separate `wowcc-build` tool will eventually drive the compiler build
(bootstrap/self-hosting stages and tool symlink layout) instead of relying on
CMake alone. Its interface and staging are not defined yet; do not add
speculative CMake hooks for it beyond keeping build rules simple and
deterministic.
