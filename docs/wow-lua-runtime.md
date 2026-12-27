# WoW PTR Lua runtime capability dump

Captured from the live WoW PTR client with the `WowccBench` AddOn
(`/wowccbench dump`) on the retail PTR client (Interface `120200, 120107`).

This is a point-in-time snapshot of Blizzard's Lua environment and its
operation costs. Generated `vanillalua-wow` code should still rely only on the
documented common Lua 5.1 + `bit` subset unless a target profile explicitly
allows PTR/retail-only extensions.

## Key observations

- Available globals: `bit`, `math`, `string`, `table`; no `bit32`, `jit`,
  `ffi`, `os`, or `debug`.
- `bit` provides 8 operations: `arshift`, `band`, `bnot`, `bor`, `bxor`,
  `lshift`, `mod`, `rshift`.
  - Bit results are unsigned 32-bit Lua doubles (`0 .. 4294967295`), not
    signed 32-bit.
  - Negative inputs are treated as two's-complement 32-bit patterns
    (`bit.band(-1, 0xFF) == 255`).
  - Shift counts are masked modulo 32 (`lshift(1, 32) == 1`,
    `lshift(1, 33) == 2`, `lshift(1, -1) == 2147483648`).
  - `rshift` is logical (`rshift(0xFFFFFFFF, 1) == 2147483647`).
  - LuaJIT-only `rol`, `ror`, `bswap`, `tobit`, `tohex` are absent.
- `math` provides 40 keys, including Blizzard extensions: `clamp`, `isfinite`,
  `isinf`, `isnan`, `lerp`, `normalize`, `remap`, `round`, `saturate`,
  `sign`, `wrap`.
  - `math.log(8, 2)` ignores the base argument and returns the natural log.
  - `math.randomseed` and `math.trunc` are absent.
- Performance context from the same dump (50,000 iterations, median of 3):
  - Empty Lua function call baseline: `77.3-83.0 ns/iter`.
  - Inline arithmetic: `x=x+1.25` = `13.5 ns/iter`,
    `x=(x+37)%1024` = `22.8 ns/iter`.
  - `bit.*` calls: `92.5-109.1 ns` raw, roughly `11.9-26.1 ns` net of call
    overhead.
  - `math.floor` / `math.ceil` / `math.abs`: about `90-95 ns` raw,
    `9.4-14.8 ns` net.
  - `math.frexp`: `114.7 ns` raw (`34.1` net); `math.ldexp`: `131.9 ns` raw
    (`48.9` net); `math.pow`: `124.8 ns` raw (`41.9` net).
  - `math.random`: `183.0 ns` raw (`100.0` net).
  - Function-call dispatch overhead is therefore the dominant per-call cost
    in WoW's interpreter; helper calls should be minimized or inlined.

## Raw dump

```text
== WowccBench: WoW Lua bit/math capability dump ==
lua_version=Lua 5.1
globals: bit=table bit32=nil jit=nil ffi=nil math=table string=table table=table os=nil debug=nil
timers: debugprofilestop=function GetTime=function
bit keys (8): arshift, band, bnot, bor, bxor, lshift, mod, rshift
math keys (40): abs, acos, asin, atan, atan2, ceil, clamp, cos, cosh, deg, exp, floor, fmod, frexp, huge, isfinite, isinf, isnan, ldexp, lerp, log, log10, max, min, modf, normalize, pi, pow, rad, random, remap, round, saturate, sign, sin, sinh, sqrt, tan, tanh, wrap
string keys (24): byte, char, concat, contains, endswith, find, format, gfind, gmatch, gsub, join, len, lower, ltrim, match, rep, reverse, rtgsub, rtrim, split, startswith, sub, trim, upper
table keys (23): concat, contains, count, create, foreach, foreachi, freeze, getcountinfo, getn, indexof, insert, isempty, isfrozen, keys, maxn, remove, removemulti, removeunordered, removevalue, setn, sort, values, wipe
-- wowcc runtime dependencies --
globals_used: error=function pcall=function type=function tostring=function tonumber=function rawget=function setmetatable=function getmetatable=function next=function pairs=function ipairs=function select=function unpack=function
bit_used: bit.band=function bit.bor=function bit.bxor=function bit.bnot=function bit.lshift=function bit.rshift=function
math_used: math.abs=function math.ceil=function math.floor=function math.frexp=function math.ldexp=function math.sqrt=function math.huge=number
other_used: string.byte=function string.char=function table.concat=function table.sort=function
-- bit basic properties --
bit.band(0xF0F0F0F0,0x0FF00FF0): 15728880
bit.bor(0xF0F0F0F0,0x0FF00FF0): 4293984240
bit.bxor(0xF0F0F0F0,0x0FF00FF0): 4278255360
bit.bxor(0x80000000,0): 2147483648
bit.band(0x80000000,0x80000000): 2147483648
bit.bnot(0): 4294967295
bit.bnot(0x80000000): 2147483647
bit.lshift(1,31): 2147483648
bit.lshift(1,32): 1
bit.lshift(1,33): 2
bit.lshift(-1,1): 4294967294
bit.lshift(1,-1): 2147483648
bit.rshift(0x80000000,1): 1073741824
bit.rshift(0xFFFFFFFF,1): 2147483647
bit.rshift(-1,1): 2147483647
bit.band(-1,0xFF): 255
bit.arshift: function sample=0
bit.mod: function sample=1
-- math basic properties --
math.abs(-3.5): 3.5
math.acos(1): 0
math.asin(0): 0
math.atan(1): 0.78539816339745
math.atan2(1,1): 0.78539816339745
math.ceil(-1.5): -1
math.cos(0): 1
math.cosh(0): 1
math.deg(pi): 180
math.exp(1): 2.718281828459
math.floor(-1.5): -2
math.fmod(-7,3): -1
math.frexp(8): 0.5, 4
math.ldexp(0.5,4): 8
math.log(8): 2.0794415416798
math.log(8,2): 2.0794415416798
math.log10(1000): 3
math.max(3,2): 3
math.min(3,2): 2
math.modf(3.5): 3, 0.5
math.pow(2,10): 1024
math.rad(180): 3.1415926535898
math.random(1,1): 1
math.sin(0): 0
math.sinh(0): 0
math.sqrt(2): 1.4142135623731
math.tan(0): 0
math.tanh(0): 0
math.huge=+inf
math.pi=3.1415926535898
math.randomseed type=nil
math.trunc type=nil
math.atan2 type=function
math.log10 type=function
math.modf type=function
-- performance: N=50000, median of 3 --
baseline noop0: raw=77.3 ns/iter
baseline noop(a): raw=80.6 ns/iter
baseline noop(a,b): raw=83.0 ns/iter
inline x=x+1.25: 13.5 ns/iter
inline x=(x+37)%1024: 22.8 ns/iter
bit.arshift: raw=101.8 ns/call, net=18.8 ns/call
bit.band: raw=104.0 ns/call, net=21.0 ns/call
bit.bnot: raw=92.5 ns/call, net=11.9 ns/call
bit.bor: raw=109.1 ns/call, net=26.1 ns/call
bit.bxor: raw=108.2 ns/call, net=25.2 ns/call
bit.lshift: raw=106.9 ns/call, net=24.0 ns/call
bit.rshift: raw=102.4 ns/call, net=19.4 ns/call
math.abs: raw=91.9 ns/call, net=11.3 ns/call
math.acos: raw=95.2 ns/call, net=14.5 ns/call
math.asin: raw=116.5 ns/call, net=35.8 ns/call
math.atan: raw=104.0 ns/call, net=23.3 ns/call
math.atan2: raw=120.7 ns/call, net=37.7 ns/call
math.ceil: raw=95.4 ns/call, net=14.8 ns/call
math.cos: raw=105.4 ns/call, net=24.8 ns/call
math.cosh: raw=106.2 ns/call, net=25.5 ns/call
math.deg: raw=91.9 ns/call, net=11.2 ns/call
math.exp: raw=93.4 ns/call, net=12.8 ns/call
math.floor: raw=90.1 ns/call, net=9.4 ns/call
math.fmod: raw=106.9 ns/call, net=23.9 ns/call
math.frexp: raw=114.7 ns/call, net=34.1 ns/call
math.ldexp: raw=131.9 ns/call, net=48.9 ns/call
math.log: raw=94.4 ns/call, net=13.8 ns/call
math.log10: raw=94.2 ns/call, net=13.6 ns/call
math.max: raw=103.6 ns/call, net=20.7 ns/call
math.min: raw=104.6 ns/call, net=21.7 ns/call
math.modf: raw=98.7 ns/call, net=18.1 ns/call
math.pow: raw=124.8 ns/call, net=41.9 ns/call
math.rad: raw=91.7 ns/call, net=11.1 ns/call
math.random: raw=183.0 ns/call, net=100.0 ns/call
math.sin: raw=104.7 ns/call, net=24.0 ns/call
math.sinh: raw=106.3 ns/call, net=25.7 ns/call
math.sqrt: raw=95.6 ns/call, net=15.0 ns/call
math.tan: raw=105.0 ns/call, net=24.4 ns/call
math.tanh: raw=99.8 ns/call, net=19.2 ns/call
```
