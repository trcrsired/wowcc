# Command-line interface

## Multicall dispatch

`wowcc` is a single executable. Tool selection follows BusyBox conventions:

1. Inspect the basename of `argv[0]`.
   - Strip a trailing `.exe` on Windows.
   - If it is `wowcc-<tool>`, dispatch as if `--<tool>` were `argv[1]`.
   - If it is exactly `wowcc` (or the real executable name when invoked
     through a path), use the explicit `--<tool>` argument.
2. Recognized tool names are listed in the dispatch table.
3. `wowcc --version` prints the version; `wowcc --help` prints the tool list
   and usage; `wowcc --help` with a tool name (`wowcc --help wasm2lua` or
   `wowcc-wasm2lua --help`) prints that tool's usage.
4. An unknown tool or missing arguments produce a diagnostic on stderr and a
   nonzero exit status. `--` stops option parsing.

Equivalent invocations:

```sh
wowcc-wasm2lua module.wasm -o module.lua
wowcc --wasm2lua module.wasm -o module.lua
```

Installed symlinks (POSIX; on Windows copies/aliases with `.exe`) are
created by the build/install step from one list so the driver and installation
cannot drift.

## Tools

| Tool | Status | Purpose |
| --- | --- | --- |
| `wasm2lua` | first milestone | Translate WebAssembly binary to pure Lua 5.1 for WoW AddOns (`--target=vanillalua-wow`) |
| `cc` | planned | C compiler driver |
| `c++` | planned | C++26 (Herbceptions) compiler driver |
| `objdump` | planned | Disassemble/target dump (wasm and native/IR objects) |
| `readobj` | planned | Object/executable header and section dumper (replaces `llvm-readobj`) |
| `readelf` | planned | ELF reader (replaces `llvm-readelf`) |
| `c++filt` | planned | C++ symbol demangler (GNU name; replaces `llvm-cxxfilt`) |
| `nm`, `ar`, `ranlib`, `strip`, `size`, `strings`, `addr2line`, `symbolizer`, `dwarfdump`, `objcopy` | planned | Binary toolchain utilities (replace `llvm-*` equivalents) |
| `as`, `ld` | planned | Assembler and linker drivers |
| `stubify` | planned | Specialized code/DOS/DJGPP-style stub utility (wowcc-specific) |

Tool naming follows GNU conventions where they exist (for example
`c++filt`) while LLVM's `llvm-*` names map to `wowcc-*` names such as
`wowcc-readobj`. LLVM and MLIR tools are not mirrored wholesale; wowcc will
provide its own IR tooling.

Planned tools that are not implemented yet return a clear diagnostic such as
`wowcc: error: tool 'cc' is not implemented yet` and exit nonzero. They must
not silently succeed or write empty outputs.

## Shared conventions

- Diagnostics go to stderr through fast_io (`::fast_io::io::perrln` or
  structured equivalents). Prefix format:
  - `wowcc-<tool>: error: ...`
  - `wowcc-<tool>: warning: ...`
  - location form: `wowcc-<tool>: error: <file>:<offset>: <message>` (byte
    offset for WebAssembly; line:column for text inputs).
- Exit codes: `0` success, `1` compilation/validation/I/O error, `2` command
  line usage error.
- Top-level error handling uses Herbceptions:
  `try { ... } catch throws(::std::error e) { perrln(e); return 1; }`.
- Tools never print debug output or progress to stdout unless the output is
  the requested artifact.

## `wasm2lua`

Initial interface:

```text
wowcc --wasm2lua --target=vanillalua-wow [options] <input.wasm> -o <output.lua>
wowcc-wasm2lua --target=vanillalua-wow [options] <input.wasm> -o <output.lua>
```

Options (initial set; extend deliberately):

- `--target=vanillalua-wow` (or `--target vanillalua-wow`) — target triple:
  `vanillalua` architecture, `wow` OS/target profile. Accepted as the default
  when omitted; other targets are rejected with a diagnostic until implemented.
- `-o <file>` — write Lua to `<file>`. `-o -` writes to stdout; if omitted,
  output goes to stdout.
- `--wow-namespace=<path>` — emit a WoW AddOn module file instead of a chunk
  that returns the module table. The output starts with
  `local addon_name, ns = ...`, creates any missing intermediate tables, and
  assigns the module table under `<path>` on the shared `ns` table. Use the
  `wasm2lua` namespace, e.g. `--wow-namespace=wasm2lua.HelloCpp` emits
  `ns.wasm2lua.HelloCpp = { ... }`. Reserve `ns.wasm` for future Blizzard
  native WebAssembly support. Normal AddOn wrapper files use
  `local addon_name, ns = ...` and read `ns.wasm2lua.HelloCpp` from the
  separate module file.
- `-s`, `--strip` — minify generated Lua and omit unused runtime helpers and
  `W` method aliases.
- `-fsanitize=memtag` — enable experimental WebAssembly memory tagging
  (4-bit tags in wasm32 pointer bits 28–31, 16-byte shadow granules). Requires
  host import `wowcc.memtag_random` returning a random integer for each tag.
  Without this flag, `memtag.*` opcodes decode and behave as no-ops (zeroing
  variants still zero memory), matching WAVM without memtag enabled.
  `-fno-sanitize=memtag` explicitly disables it (the default).
- `-fno-bounds-check`, `--no-bounds-check` — accepted for compatibility;
  linear-memory accesses are unchecked/UB by default. This flag additionally
  omits the runtime alignment fallback when the Wasm load/store alignment hint
  is at least 4 bytes, emitting direct 32-bit cell access (`__M[ea * 0.25]`).
  Accesses whose hint is smaller use the unchecked unaligned helper path
  (still without bounds checks). A misaligned access paired with an
  erroneously high alignment hint is UB under this flag.
- `-O0`, `-O1`, `-O2`, `-O3`, `-O...` — accepted and currently ignored.
- `--check` — parse and validate only, no output.
- `--help`, `--version`.

The generated module exposes a browser-WebAssembly-style API (`instantiate`
with a nested `imports` object returning an instance with `exports`), without
providing platform/WASI APIs itself. See
[`wasm2lua.md`](wasm2lua.md).

Behavior:

- Read the exact input file as bytes (fast_io file API). Reject unreadable
  files with the file name in the diagnostic.
- Parse and fully validate the module before writing output; on error, leave
  no partial output file (write to a temporary in the destination directory
  and rename, or generate in memory then write).
- Generated Lua must parse as Lua 5.1 and be safe for the WoW AddOn sandbox
  (see [`wow-lua-profile.md`](wow-lua-profile.md)).
- Deterministic output: same input and options produce byte-identical output.

Future flags can include `--emit-wir`/IR dumps, module naming, import binding
options, and optimization levels, but they should be designed together with
the IR work rather than copied blindly from the old Node implementation.

## Compatibility notes

The legacy `wasm2lua` Node CLI used `wasm2lua <in.wasm> <out.lua>` and options
such as `--pureLua`. We do not reproduce its JavaScript runtime or LuaJIT
extended `bit` assumptions. A positional output path may be accepted later for
migration convenience, but the documented interface is `-o`.
