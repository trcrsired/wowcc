#pragma once

namespace wowcc::wasm2lua
{

inline constexpr char wow_lua_runtime[] = R"W2L(
local W = {}
local __u32mod = 4294967296
local __MAXU32 = 4294967295
local __i32sign = 2147483648
local __bit_band = bit.band
local __bit_bor = bit.bor
local __bit_bxor = bit.bxor
local __bit_lshift = bit.lshift
local __bit_rshift = bit.rshift

local function __trap(msg)
  error("wasm trap: " .. msg, 0)
end
W.trap = __trap

local function __u32(x)
  if x < 0 then
    if x > -__u32mod then return x + __u32mod end
  elseif x < __u32mod then
    return x
  end
  return x % __u32mod
end
local function __i32(x)
  if x >= -__i32sign and x < __i32sign then return x end
  if x >= __i32sign and x < __u32mod then return x - __u32mod end
  x = x % __u32mod
  if x >= __i32sign then x = x - __u32mod end
  return x
end
W.u32 = __u32
W.i32 = __i32

local function __bit_result_u32(r)
  if r < 0 then return r + __u32mod end
  return r
end
local function __band(a, b) return __bit_result_u32(__bit_band(a, b)) end
local function __bor(a, b) return __bit_result_u32(__bit_bor(a, b)) end
local function __bxor(a, b) return __bit_result_u32(__bit_bxor(a, b)) end
local function __bnot(a) return __MAXU32 - __u32(a) end
W.band = __bit_band
W.bor = __bit_bor
W.bxor = __bit_bxor
W.bnot = __bnot

local function __shl(a, c)
  return __bit_result_u32(__bit_lshift(a, c))
end
local function __shr_u(a, c)
  return __bit_result_u32(__bit_rshift(a, c))
end
local function __shr_s(a, c)
  c = __u32(c) % 32
  if c == 0 then return a end
  return math.floor(a / (2 ^ c))
end
local function __rotl(a, c)
  a = __u32(a)
  c = __u32(c) % 32
  if c == 0 then return a end
  return __u32(__shl(a, c) + __shr_u(a, 32 - c))
end
local function __rotr(a, c)
  a = __u32(a)
  c = __u32(c) % 32
  if c == 0 then return a end
  return __u32(__shr_u(a, c) + __shl(a, 32 - c))
end
W.shl = __bit_lshift
W.shr_u = __bit_rshift
W.shr_s = __shr_s
W.rotl = __rotl
W.rotr = __rotr

local function __clz32(a)
  a = __u32(a)
  if a == 0 then return 32 end
  local n = 0
  local bit = 2147483648
  while a < bit do
    a = a * 2
    n = n + 1
  end
  return n
end
local function __ctz32(a)
  a = __u32(a)
  if a == 0 then return 32 end
  local n = 0
  while a % 2 == 0 do
    a = a / 2
    n = n + 1
  end
  return n
end
local function __popcnt32(a)
  a = __u32(a)
  local n = 0
  while a > 0 do
    local r = a % 2
    if r == 1 then n = n + 1 end
    a = (a - r) / 2
  end
  return n
end
W.clz32 = __clz32
W.ctz32 = __ctz32
W.popcnt32 = __popcnt32

local function __iadd(a, b)
  local r = a + b
  if r > __i32sign - 1 then r = r - __u32mod
  elseif r < -__i32sign then r = r + __u32mod end
  return r
end
local function __isub(a, b)
  local r = a - b
  if r > __i32sign - 1 then r = r - __u32mod
  elseif r < -__i32sign then r = r + __u32mod end
  return r
end
local function __imul(a, b)
  if a < 0 then
    if a > -__u32mod then a = a + __u32mod else a = a % __u32mod end
  elseif a >= __u32mod then
    a = a % __u32mod
  end
  if b < 0 then
    if b > -__u32mod then b = b + __u32mod else b = b % __u32mod end
  elseif b >= __u32mod then
    b = b % __u32mod
  end
  local a0 = a % 65536
  local b0 = b % 65536
  local a1 = (a - a0) / 65536
  local b1 = (b - b0) / 65536
  local cross = (a0 * b1 + a1 * b0) % 65536
  local r = (a0 * b0 + cross * 65536) % __u32mod
  if r >= __i32sign then r = r - __u32mod end
  return r
end
local function __idiv_s(a, b)
  if b == 0 then __trap("integer divide by zero") end
  if a == -2147483648 and b == -1 then __trap("integer overflow") end
  local neg = (a < 0) ~= (b < 0)
  local aa = a < 0 and -a or a
  local bb = b < 0 and -b or b
  local q = math.floor(aa / bb)
  if neg then q = -q end
  return __i32(q)
end
local function __idiv_u(a, b)
  a = __u32(a)
  b = __u32(b)
  if b == 0 then __trap("integer divide by zero") end
  return __i32(math.floor(a / b))
end
local function __irem_s(a, b)
  if b == 0 then __trap("integer divide by zero") end
  if a == -2147483648 and b == -1 then return 0 end
  local r = math.abs(a) % math.abs(b)
  if a < 0 then r = -r end
  return __i32(r)
end
local function __irem_u(a, b)
  a = __u32(a)
  b = __u32(b)
  if b == 0 then __trap("integer divide by zero") end
  return __i32(a % b)
end
W.iadd = __iadd
W.isub = __isub
W.imul = __imul
local function __imul_u(a, b)
  local r = __imul(a, b)
  if r < 0 then r = r + __u32mod end
  return r
end
W.imul_u = __imul_u
W.idiv_s = __idiv_s
W.idiv_u = __idiv_u
W.irem_s = __irem_s
W.irem_u = __irem_u

local function __i64(lo, hi)
  return { __u32(lo), __u32(hi) }
end
local function __i64_lo(a) return a[1] end
local function __i64_add(a, b)
  local l = a[1] + b[1]
  local h = a[2] + b[2]
  if l >= __u32mod then
    l = l - __u32mod
    h = h + 1
  end
  return { l, h % __u32mod }
end
local function __i64_sub(a, b)
  local l = a[1] - b[1]
  local h = a[2] - b[2]
  if l < 0 then
    l = l + __u32mod
    h = h - 1
  end
  local hi = h % __u32mod
  if hi < 0 then hi = hi + __u32mod end
  return { l, hi }
end
local function __i64_neg(a)
  return __i64_sub({ 0, 0 }, a)
end
local function __i64_mul(a, b)
  local al, ah = a[1], a[2]
  local bl, bh = b[1], b[2]
  local a0 = al % 65536
  local a1 = (al - a0) / 65536
  local a2 = ah % 65536
  local a3 = (ah - a2) / 65536
  local b0 = bl % 65536
  local b1 = (bl - b0) / 65536
  local b2 = bh % 65536
  local b3 = (bh - b2) / 65536
  local t0 = a0 * b0
  local t1 = a0 * b1 + a1 * b0
  local t2 = a0 * b2 + a1 * b1 + a2 * b0
  local t3 = a0 * b3 + a1 * b2 + a2 * b1 + a3 * b0
  local r0 = t0 % 65536
  local c = math.floor(t0 / 65536)
  t1 = t1 + c
  local r1 = t1 % 65536
  c = math.floor(t1 / 65536)
  t2 = t2 + c
  local r2 = t2 % 65536
  c = math.floor(t2 / 65536)
  t3 = t3 + c
  local r3 = t3 % 65536
  return { r0 + r1 * 65536, r2 + r3 * 65536 }
end
local function __u64_add_lanes(al, ah, bl, bh)
  local l = al + bl
  local carry = 0
  if l >= __u32mod then
    l = l - __u32mod
    carry = 1
  end
  local h = ah + bh + carry
  if h >= __u32mod then
    h = h - __u32mod
    carry = 1
  else
    carry = 0
  end
  return l, h, carry
end
local function __u64_sub_lanes(al, ah, bl, bh)
  local borrow = 0
  local l = al - bl
  if l < 0 then
    l = l + __u32mod
    borrow = 1
  end
  local h = ah - bh - borrow
  if h < 0 then
    h = h + __u32mod
    borrow = 1
  else
    borrow = 0
  end
  return l, h, borrow
end
local function __i64_add128(alo, ahi, blo, bhi)
  local ll, lh, carry =
    __u64_add_lanes(alo[1], alo[2], blo[1], blo[2])
  local hl, hh, unused =
    __u64_add_lanes(ahi[1], ahi[2], bhi[1], bhi[2])
  if carry ~= 0 then
    hl = hl + 1
    if hl >= __u32mod then
      hl = hl - __u32mod
      hh = hh + 1
      if hh >= __u32mod then hh = hh - __u32mod end
    end
  end
  return { ll, lh }, { hl, hh }
end
local function __i64_sub128(alo, ahi, blo, bhi)
  local ll, lh, borrow =
    __u64_sub_lanes(alo[1], alo[2], blo[1], blo[2])
  local hl, hh, unused =
    __u64_sub_lanes(ahi[1], ahi[2], bhi[1], bhi[2])
  if borrow ~= 0 then
    hl = hl - 1
    if hl < 0 then
      hl = hl + __u32mod
      hh = hh - 1
      if hh < 0 then hh = hh + __u32mod end
    end
  end
  return { ll, lh }, { hl, hh }
end
local function __i64_mul_wide_u(a, b)
  local a0 = a[1] % 65536
  local a1 = math.floor(a[1] / 65536)
  local a2 = a[2] % 65536
  local a3 = math.floor(a[2] / 65536)
  local b0 = b[1] % 65536
  local b1 = math.floor(b[1] / 65536)
  local b2 = b[2] % 65536
  local b3 = math.floor(b[2] / 65536)
  local p0 = a0 * b0
  local p1 = a0 * b1 + a1 * b0
  local p2 = a0 * b2 + a1 * b1 + a2 * b0
  local p3 = a0 * b3 + a1 * b2 + a2 * b1 + a3 * b0
  local p4 = a1 * b3 + a2 * b2 + a3 * b1
  local p5 = a2 * b3 + a3 * b2
  local p6 = a3 * b3
  local r0 = p0 % 65536
  local c = math.floor(p0 / 65536)
  p1 = p1 + c
  local r1 = p1 % 65536
  c = math.floor(p1 / 65536)
  p2 = p2 + c
  local r2 = p2 % 65536
  c = math.floor(p2 / 65536)
  p3 = p3 + c
  local r3 = p3 % 65536
  c = math.floor(p3 / 65536)
  p4 = p4 + c
  local r4 = p4 % 65536
  c = math.floor(p4 / 65536)
  p5 = p5 + c
  local r5 = p5 % 65536
  c = math.floor(p5 / 65536)
  p6 = p6 + c
  local r6 = p6 % 65536
  local r7 = math.floor(p6 / 65536)
  return { r0 + r1 * 65536, r2 + r3 * 65536 },
    { r4 + r5 * 65536, r6 + r7 * 65536 }
end
local function __i64_mul_wide_s(a, b)
  local an = a[2] >= __i32sign
  local bn = b[2] >= __i32sign
  local aa = a
  local bb = b
  if an then aa = __i64_neg(a) end
  if bn then bb = __i64_neg(b) end
  local lo, hi = __i64_mul_wide_u(aa, bb)
  if an ~= bn then
    local nlo = __i64_neg(lo)
    local nhi = __i64_neg(hi)
    if lo[1] ~= 0 or lo[2] ~= 0 then
      nhi = __i64_sub(nhi, { 1, 0 })
    end
    return nlo, nhi
  end
  return lo, hi
end
W.i64_add128 = __i64_add128
W.i64_sub128 = __i64_sub128
W.i64_mul_wide_u = __i64_mul_wide_u
W.i64_mul_wide_s = __i64_mul_wide_s

local function __i64_band(a, b)
  return { __band(a[1], b[1]), __band(a[2], b[2]) }
end
local function __i64_bor(a, b)
  return { __bor(a[1], b[1]), __bor(a[2], b[2]) }
end
local function __i64_bxor(a, b)
  return { __bxor(a[1], b[1]), __bxor(a[2], b[2]) }
end
local function __i64_shift_count(count)
  if type(count) == "table" then
    return count[1] % 64
  end
  return __u32(count) % 64
end
local function __i64_shl(a, count)
  local c = __i64_shift_count(count)
  if c == 0 then return { a[1], a[2] } end
  if c < 32 then
    local nl = __shl(a[1], c)
    local nh = __u32(__shl(a[2], c) + __shr_u(a[1], 32 - c))
    return { nl, nh }
  end
  return { 0, __shl(a[1], c - 32) }
end
local function __i64_shr_u(a, count)
  local c = __i64_shift_count(count)
  if c == 0 then return { a[1], a[2] } end
  if c < 32 then
    local nl = __u32(__shr_u(a[1], c) + __shl(a[2], 32 - c))
    local nh = __shr_u(a[2], c)
    return { nl, nh }
  end
  return { __shr_u(a[2], c - 32), 0 }
end
local function __i64_shr_s(a, count)
  local c = __i64_shift_count(count)
  if c == 0 then return { a[1], a[2] } end
  if c < 32 then
    local nl = __u32(__shr_u(a[1], c) + __shl(a[2], 32 - c))
    local nh = __u32(__shr_s(__i32(a[2]), c))
    return { nl, nh }
  end
  local sign = a[2] >= __i32sign and __MAXU32 or 0
  local nl = __u32(__shr_s(__i32(a[2]), c - 32))
  return { nl, sign }
end
local function __i64_rotl(a, count)
  local c = __i64_shift_count(count)
  if c == 0 then return { a[1], a[2] } end
  return __i64_bor(__i64_shl(a, c), __i64_shr_u(a, 64 - c))
end
local function __i64_rotr(a, count)
  local c = __i64_shift_count(count)
  if c == 0 then return { a[1], a[2] } end
  return __i64_bor(__i64_shr_u(a, c), __i64_shl(a, 64 - c))
end
local function __i64_eq(a, b) return (a[1] == b[1] and a[2] == b[2]) and 1 or 0 end
local function __i64_lt_u(a, b)
  if a[2] ~= b[2] then return a[2] < b[2] end
  return a[1] < b[1]
end
local function __i64_lt_s(a, b)
  local ah = __i32(a[2])
  local bh = __i32(b[2])
  if ah ~= bh then return ah < bh end
  return __u32(a[1]) < __u32(b[1])
end
local function __i64_le_u(a, b)
  if a[2] ~= b[2] then return a[2] < b[2] end
  return a[1] <= b[1]
end
local function __i64_le_s(a, b)
  local ah = __i32(a[2])
  local bh = __i32(b[2])
  if ah ~= bh then return ah < bh end
  return __u32(a[1]) <= __u32(b[1])
end
local function __i64_udiv(a, b)
  if b[1] == 0 and b[2] == 0 then __trap("integer divide by zero") end
  local ql, qh = 0, 0
  local rl, rh = 0, 0
  local al, ah = a[1], a[2]
  local bl, bh = b[1], b[2]
  for i = 63, 0, -1 do
    local overflow = rh >= __i32sign
    local nl = rl * 2
    local nh = (rh * 2) % __u32mod
    if nl >= __u32mod then
      nl = nl - __u32mod
      nh = nh + 1
    end
    if nh >= __u32mod then nh = nh - __u32mod end
    local bit
    if i >= 32 then
      bit = math.floor(ah / (2 ^ (i - 32))) % 2
    else
      bit = math.floor(al / (2 ^ i)) % 2
    end
    nl = nl + bit
    rl, rh = nl, nh
    local ge = overflow or rh > bh or (rh == bh and rl >= bl)
    if ge then
      local dl = rl - bl
      local dh = rh - bh
      if dl < 0 then
        dl = dl + __u32mod
        dh = dh - 1
      end
      dh = dh % __u32mod
      if dh < 0 then dh = dh + __u32mod end
      rl, rh = dl, dh
      if i >= 32 then
        qh = qh + 2 ^ (i - 32)
      else
        ql = ql + 2 ^ i
      end
    end
  end
  return { ql, qh }, { rl, rh }
end
local function __i64_div_u(a, b)
  local q = __i64_udiv(a, b)
  return q
end
local function __i64_rem_u(a, b)
  local q, r = __i64_udiv(a, b)
  return r
end
local function __i64_div_s(a, b)
  if b[1] == 0 and b[2] == 0 then __trap("integer divide by zero") end
  if a[1] == 0 and a[2] == 2147483648 and b[1] == __MAXU32 and b[2] == __MAXU32 then
    __trap("integer overflow")
  end
  local neg = false
  local aa = a
  local bb = b
  if a[2] >= __i32sign then
    aa = __i64_neg(a)
    neg = not neg
  end
  if b[2] >= __i32sign then
    bb = __i64_neg(b)
    neg = not neg
  end
  local q = __i64_udiv(aa, bb)
  if neg then q = __i64_neg(q) end
  return q
end
local function __i64_rem_s(a, b)
  if b[1] == 0 and b[2] == 0 then __trap("integer divide by zero") end
  if a[1] == 0 and a[2] == 2147483648 and b[1] == __MAXU32 and b[2] == __MAXU32 then
    return { 0, 0 }
  end
  local neg = false
  local aa = a
  local bb = b
  if a[2] >= __i32sign then
    aa = __i64_neg(a)
    neg = true
  end
  if b[2] >= __i32sign then
    bb = __i64_neg(b)
  end
  local q, r = __i64_udiv(aa, bb)
  if neg then r = __i64_neg(r) end
  return r
end
local function __i64_clz(a)
  local n
  if a[2] ~= 0 then
    n = __clz32(a[2])
  else
    n = 32 + __clz32(a[1])
  end
  return { n, 0 }
end
local function __i64_ctz(a)
  local n
  if a[1] ~= 0 then
    n = __ctz32(a[1])
  else
    n = 32 + __ctz32(a[2])
  end
  return { n, 0 }
end
local function __i64_popcnt(a)
  return { __popcnt32(a[1]) + __popcnt32(a[2]), 0 }
end
W.i64 = __i64
W.i64_lo = __i64_lo
W.i64_add = __i64_add
W.i64_sub = __i64_sub
W.i64_mul = __i64_mul
W.i64_band = __i64_band
W.i64_bor = __i64_bor
W.i64_bxor = __i64_bxor
W.i64_shl = __i64_shl
W.i64_shr_u = __i64_shr_u
W.i64_shr_s = __i64_shr_s
W.i64_rotl = __i64_rotl
W.i64_rotr = __i64_rotr
W.i64_eq = __i64_eq
W.i64_ne = function(a, b) return __i64_eq(a, b) == 0 and 1 or 0 end
W.i64_lt_u = function(a, b) return __i64_lt_u(a, b) and 1 or 0 end
W.i64_le_u = function(a, b) return __i64_le_u(a, b) and 1 or 0 end
W.i64_gt_u = function(a, b) return __i64_lt_u(b, a) and 1 or 0 end
W.i64_ge_u = function(a, b) return __i64_le_u(b, a) and 1 or 0 end
W.i64_lt_s = function(a, b) return __i64_lt_s(a, b) and 1 or 0 end
W.i64_le_s = function(a, b) return __i64_le_s(a, b) and 1 or 0 end
W.i64_gt_s = function(a, b) return __i64_lt_s(b, a) and 1 or 0 end
W.i64_ge_s = function(a, b) return __i64_le_s(b, a) and 1 or 0 end
W.i64_div_u = __i64_div_u
W.i64_rem_u = __i64_rem_u
W.i64_div_s = __i64_div_s
W.i64_rem_s = __i64_rem_s
W.i64_clz = __i64_clz
W.i64_ctz = __i64_ctz
W.i64_popcnt = __i64_popcnt

local function __round_even(x)
  local f = math.floor(x)
  local d = x - f
  if d > 0.5 then return f + 1 end
  if d < 0.5 then return f end
  if f % 2 == 1 then return f + 1 end
  return f
end

local function __f32(x)
  if x ~= x then return x end
  if x == 0 then return x end
  local neg = x < 0
  local ax = neg and -x or x
  if ax == 1 / 0 then return x end
  local m, e = math.frexp(ax)
  local e2 = e - 1
  local sign = neg and -1 or 1
  if e2 > 127 then return sign * (1 / 0) end
  if e2 < -126 then
    local r = __round_even(m * 2 ^ (e + 149))
    if r == 0 then return sign * 0 end
    if r >= 8388608 then return sign * 2 ^ (-126) end
    return sign * r * 2 ^ (-149)
  end
  local r = __round_even(m * 2 ^ 24)
  if r >= 16777216 then
    r = r / 2
    e2 = e2 + 1
    if e2 > 127 then return sign * (1 / 0) end
  end
  return sign * r * 2 ^ (e2 - 23)
end
local function __f32_from_bits(bits)
  bits = __u32(bits)
  local neg = bits >= 2147483648
  if neg then bits = bits - 2147483648 end
  local exp = math.floor(bits / 8388608) % 256
  local frac = bits % 8388608
  local val
  if exp == 255 then
    if frac == 0 then val = 1 / 0 else val = 0 / 0 end
  elseif exp == 0 then
    if frac == 0 then val = 0 else val = frac * 2 ^ (-149) end
  else
    val = (1 + frac / 8388608) * 2 ^ (exp - 127)
  end
  if neg then return -val end
  return val
end
local function __f32_to_bits(x)
  x = __f32(x)
  if x ~= x then return 2143289344 end
  local neg = (x < 0) or (x == 0 and (1 / x) < 0)
  local ax = neg and -x or x
  local bits
  if ax == 1 / 0 then
    bits = 2139095040
  elseif ax == 0 then
    bits = 0
  else
    local m, e = math.frexp(ax)
    local e2 = e - 1
    if e2 < -126 then
      bits = __round_even(m * 2 ^ (e + 149))
    else
      local frac = __round_even(m * 2 ^ 24) - 8388608
      if frac < 0 then frac = 0 end
      if frac >= 8388608 then
        frac = 0
        e2 = e2 + 1
      end
      bits = (e2 + 127) * 8388608 + frac
    end
  end
  if neg then bits = bits + 2147483648 end
  return __u32(bits)
end
local function __f64_from_bits(lo, hi)
  lo = __u32(lo)
  hi = __u32(hi)
  local neg = hi >= 2147483648
  if neg then hi = hi - 2147483648 end
  local exp = math.floor(hi / 1048576) % 2048
  local fh = hi % 1048576
  local val
  if exp == 2047 then
    if fh == 0 and lo == 0 then val = 1 / 0 else val = 0 / 0 end
  elseif exp == 0 then
    if fh == 0 and lo == 0 then
      val = 0
    else
      local frac = fh * __u32mod + lo
      val = math.ldexp(frac, -1074)
    end
  else
    local frac = fh * __u32mod + lo
    val = math.ldexp(1 + frac / 4503599627370496, exp - 1023)
  end
  if neg then return -val end
  return val
end
local function __f64_to_bits(x)
  if x ~= x then return 0, 2146959360 end
  local neg = (x < 0) or (x == 0 and (1 / x) < 0)
  local ax = neg and -x or x
  local lo, hi = 0, 0
  if ax == 1 / 0 then
    hi = 2146435072
  elseif ax ~= 0 then
    local m, e = math.frexp(ax)
    local e2 = e - 1
    local frac
    if e2 < -1022 then
      frac = math.floor(m * 2 ^ (e + 1074) + 0.5)
    else
      frac = m * 2 ^ 53 - 4503599627370496
      hi = (e2 + 1023) * 1048576
    end
    lo = frac % __u32mod
    hi = hi + math.floor(frac / __u32mod)
  end
  if neg then hi = hi + 2147483648 end
  return __u32(lo), __u32(hi)
end
W.f32 = __f32
W.f32_from_bits = __f32_from_bits
W.f32_to_bits = __f32_to_bits
W.f64_from_bits = __f64_from_bits
W.f64_to_bits = __f64_to_bits

local function __isnegzero(x)
  return x == 0 and (1 / x) < 0
end
local function __fabs(x)
  if x ~= x then return x end
  if x == 0 then return 0.0 end
  if x < 0 then return -x end
  return x
end
local function __fneg(x)
  return -x
end
local function __fceil(x)
  if x ~= x or x == 1 / 0 or x == -1 / 0 or x == 0 then return x end
  local r = math.ceil(x)
  if r == 0 and x < 0 then return -0.0 end
  return r
end
local function __ffloor(x)
  if x ~= x or x == 1 / 0 or x == -1 / 0 or x == 0 then return x end
  local r = math.floor(x)
  if r == 0 and __isnegzero(x) then return -0.0 end
  return r
end
local function __ftrunc(x)
  if x ~= x or x == 1 / 0 or x == -1 / 0 or x == 0 then return x end
  if x < 0 then return math.ceil(x) end
  return math.floor(x)
end
local function __fnearest(x)
  if x ~= x or x == 1 / 0 or x == -1 / 0 or x == 0 then return x end
  local r = __round_even(x)
  if r == 0 and x < 0 then return -0.0 end
  return r
end
local function __fsqrt(x)
  if x ~= x then return x end
  if x < 0 then return 0 / 0 end
  if x == 0 then return x end
  return math.sqrt(x)
end
local function __fmin(x, y)
  if x ~= x or y ~= y then return 0 / 0 end
  if x == 0 and y == 0 then
    if __isnegzero(x) or __isnegzero(y) then return -0.0 end
    return 0.0
  end
  if x < y then return x end
  return y
end
local function __fmax(x, y)
  if x ~= x or y ~= y then return 0 / 0 end
  if x == 0 and y == 0 then
    if __isnegzero(x) and __isnegzero(y) then return -0.0 end
    return 0.0
  end
  if x > y then return x end
  return y
end
local function __fcopysign32(x, y)
  local xb = __f32_to_bits(x)
  local yb = __f32_to_bits(y)
  xb = xb % 2147483648
  if yb >= 2147483648 then xb = xb + 2147483648 end
  return __f32_from_bits(xb)
end
local function __fcopysign64(x, y)
  local xl, xh = __f64_to_bits(x)
  local yl, yh = __f64_to_bits(y)
  xh = xh % 2147483648
  if yh >= 2147483648 then xh = xh + 2147483648 end
  return __f64_from_bits(xl, xh)
end
W.fabs = __fabs
W.fneg = __fneg
W.fceil = __fceil
W.ffloor = __ffloor
W.ftrunc = __ftrunc
W.fnearest = __fnearest
W.fsqrt = __fsqrt
W.fmin = __fmin
W.fmax = __fmax
W.fcopysign32 = __fcopysign32
W.fcopysign64 = __fcopysign64

local function __i64_extend_s(x)
  if x < 0 then return { __u32(x), __MAXU32 } end
  return { __u32(x), 0 }
end
local function __i64_extend_u(x)
  return { __u32(x), 0 }
end
local function __i64_to_f64_s(a)
  local hi = __i32(a[2])
  local lo = a[1]
  local mag
  if hi < 0 then
    local n = __i64_neg(a)
    mag = n[1] + n[2] * __u32mod
    return -mag
  end
  return lo + hi * __u32mod
end
local function __i64_to_f64_u(a)
  return a[1] + a[2] * __u32mod
end
W.i64_extend_s = __i64_extend_s
W.i64_extend_u = __i64_extend_u
W.i64_to_f64_s = __i64_to_f64_s
W.i64_to_f64_u = __i64_to_f64_u

local function __trunc_i32_s(x)
  if x ~= x then __trap("invalid conversion to integer") end
  local t = __ftrunc(x)
  if t < -2147483648 or t >= 2147483648 then __trap("integer overflow") end
  return __i32(t)
end
local function __trunc_i32_u(x)
  if x ~= x then __trap("invalid conversion to integer") end
  local t = __ftrunc(x)
  if t < 0 or t >= __u32mod then __trap("integer overflow") end
  return __i32(t)
end
local function __trunc_i64_s(x)
  if x ~= x then __trap("invalid conversion to integer") end
  local t = __ftrunc(x)
  if t < -9223372036854775808 or t >= 9223372036854775808 then __trap("integer overflow") end
  if t < 0 then
    local mag = -t
    local lo = mag % __u32mod
    local hi = math.floor(mag / __u32mod)
    return __i64_neg({ lo, hi })
  end
  local lo = t % __u32mod
  local hi = math.floor(t / __u32mod)
  return { lo, hi }
end
local function __trunc_i64_u(x)
  if x ~= x then __trap("invalid conversion to integer") end
  local t = __ftrunc(x)
  if t < 0 or t >= 18446744073709551616 then __trap("integer overflow") end
  local lo = t % __u32mod
  local hi = math.floor(t / __u32mod)
  return { lo, hi }
end
W.trunc_i32_s = __trunc_i32_s
W.trunc_i32_u = __trunc_i32_u
W.trunc_i64_s = __trunc_i64_s
W.trunc_i64_u = __trunc_i64_u

local function __trunc_sat_i32_s(x)
  if x ~= x then return 0 end
  local t = __ftrunc(x)
  if t < -2147483648 then return -2147483648 end
  if t > 2147483647 then return 2147483647 end
  return __i32(t)
end
local function __trunc_sat_i32_u(x)
  if x ~= x then return 0 end
  local t = __ftrunc(x)
  if t < 0 then return 0 end
  if t >= __u32mod then return -1 end
  return __i32(t)
end
local function __trunc_sat_i64_s(x)
  if x ~= x then return { 0, 0 } end
  local t = __ftrunc(x)
  if t < -9223372036854775808 then return { 0, 2147483648 } end
  if t >= 9223372036854775808 then return { 4294967295, 2147483647 } end
  if t < 0 then
    local mag = -t
    local lo = mag % __u32mod
    local hi = math.floor(mag / __u32mod)
    return __i64_neg({ lo, hi })
  end
  local lo = t % __u32mod
  local hi = math.floor(t / __u32mod)
  return { lo, hi }
end
local function __trunc_sat_i64_u(x)
  if x ~= x then return { 0, 0 } end
  local t = __ftrunc(x)
  if t < 0 then return { 0, 0 } end
  if t >= 18446744073709551616 then return { 4294967295, 4294967295 } end
  local lo = t % __u32mod
  local hi = math.floor(t / __u32mod)
  return { lo, hi }
end
W.trunc_sat_i32_s = __trunc_sat_i32_s
W.trunc_sat_i32_u = __trunc_sat_i32_u
W.trunc_sat_i64_s = __trunc_sat_i64_s
W.trunc_sat_i64_u = __trunc_sat_i64_u

local function __mem_zero_range(mem, first, last)
  for cell = first, last - 1 do
    mem[cell] = 0
  end
end
local function __mem_read8(mem, addr)
  local b = addr % 4
  local v = mem[(addr - b) * 0.25]
  return math.floor(v / (2 ^ (b * 8))) % 256
end
local function __mem_write8(mem, addr, val)
  val = __u32(val) % 256
  local b = addr % 4
  local cell = (addr - b) * 0.25
  local old = mem[cell]
  local factor = 2 ^ (b * 8)
  local oldb = math.floor(old / factor) % 256
  local nv = old - oldb * factor + val * factor
  mem[cell] = nv % __u32mod
end
local function __mem_read16(mem, addr)
  return __mem_read8(mem, addr) + __mem_read8(mem, addr + 1) * 256
end
local function __mem_write16(mem, addr, val)
  val = __u32(val)
  __mem_write8(mem, addr, val % 256)
  __mem_write8(mem, addr + 1, math.floor(val / 256) % 256)
end
local function __mem_read32(mem, addr)
  if addr % 4 == 0 then
    return mem[addr * 0.25]
  end
  return __mem_read8(mem, addr)
    + __mem_read8(mem, addr + 1) * 256
    + __mem_read8(mem, addr + 2) * 65536
    + __mem_read8(mem, addr + 3) * 16777216
end
local function __mem_write32(mem, addr, val)
  val = __u32(val)
  if addr % 4 == 0 then
    mem[addr * 0.25] = val
    return
  end
  __mem_write8(mem, addr, val % 256)
  __mem_write8(mem, addr + 1, math.floor(val / 256) % 256)
  __mem_write8(mem, addr + 2, math.floor(val / 65536) % 256)
  __mem_write8(mem, addr + 3, math.floor(val / 16777216) % 256)
end
local function __mem_read8_unchecked(mem, addr)
  local b = addr % 4
  local v = mem[(addr - b) * 0.25]
  return math.floor(v / (2 ^ (b * 8))) % 256
end
local function __mem_write8_unchecked(mem, addr, val)
  val = __u32(val) % 256
  local b = addr % 4
  local cell = (addr - b) * 0.25
  local old = mem[cell]
  local factor = 2 ^ (b * 8)
  local oldb = math.floor(old / factor) % 256
  local nv = old - oldb * factor + val * factor
  mem[cell] = nv % __u32mod
end
local function __mem_read16_unchecked(mem, addr)
  return __mem_read8_unchecked(mem, addr) + __mem_read8_unchecked(mem, addr + 1) * 256
end
local function __mem_write16_unchecked(mem, addr, val)
  val = __u32(val)
  __mem_write8_unchecked(mem, addr, val % 256)
  __mem_write8_unchecked(mem, addr + 1, math.floor(val / 256) % 256)
end
local function __mem_read32_unchecked(mem, addr)
  return mem[addr * 0.25]
end
local function __mem_write32_unchecked(mem, addr, val)
  if val < 0 then val = val + __u32mod end
  mem[addr * 0.25] = val
end
W.mem_read8_unchecked = __mem_read8_unchecked
W.mem_read16_unchecked = __mem_read16_unchecked
W.mem_read32_unchecked = __mem_read32_unchecked
W.mem_write8_unchecked = __mem_write8_unchecked
W.mem_write16_unchecked = __mem_write16_unchecked
W.mem_write32_unchecked = __mem_write32_unchecked
local function __memtag_tags(mem)
  local tags = mem.tags
  if tags == nil then
    tags = {}
    tags[0] = 7
    mem.tags = tags
  end
  return tags
end
local function __memtag_check(mem, addr, n)
  local p = __u32(addr)
  local tag = math.floor(p / 268435456) % 16
  local u = p % 268435456
  local tags = __memtag_tags(mem)
  local first = math.floor(u / 16)
  local last = first
  if n > 1 then last = math.floor((u + n - 1) / 16) end
  for g = first, last do
    if (tags[g] or 0) ~= tag then __trap("invalid memory tag access") end
  end
  return u
end
local function __memtag_store_range(mem, addr, n, tag)
  local u = __u32(addr) % 268435456
  local bytes = __u32(n)
  bytes = bytes - (bytes % 16)
  if bytes == 0 then return u end
  local tags = __memtag_tags(mem)
  local first = math.floor(u / 16)
  local last = math.floor((u + bytes + 15) / 16) - 1
  local value = __u32(tag) % 16
  for g = first, last do tags[g] = value end
  return u
end
local function __memtag_zero(mem, addr, n)
  local u = __u32(addr) % 268435456
  local bytes = __u32(n)
  bytes = bytes - (bytes % 16)
  for i = 0, bytes - 1 do __mem_write8(mem, u + i, 0) end
  return u
end
local function __memtag_read8(mem, addr)
  if not mem.tagging then return __mem_read8(mem, addr) end
  return __mem_read8(mem, __memtag_check(mem, addr, 1))
end
local function __memtag_read16(mem, addr)
  if not mem.tagging then return __mem_read16(mem, addr) end
  return __mem_read16(mem, __memtag_check(mem, addr, 2))
end
local function __memtag_read32(mem, addr)
  if not mem.tagging then return __mem_read32(mem, addr) end
  return __mem_read32(mem, __memtag_check(mem, addr, 4))
end
local function __memtag_write8(mem, addr, val)
  if not mem.tagging then
    __mem_write8(mem, addr, val)
    return
  end
  __mem_write8(mem, __memtag_check(mem, addr, 1), val)
end
local function __memtag_write16(mem, addr, val)
  if not mem.tagging then
    __mem_write16(mem, addr, val)
    return
  end
  __mem_write16(mem, __memtag_check(mem, addr, 2), val)
end
local function __memtag_write32(mem, addr, val)
  if not mem.tagging then
    __mem_write32(mem, addr, val)
    return
  end
  __mem_write32(mem, __memtag_check(mem, addr, 4), val)
end
local function __memtag_extract(p)
  return __i32(math.floor(__u32(p) / 268435456) % 16)
end
local function __memtag_insert(p, tag)
  return __i32((__u32(p) % 268435456) + ((__u32(tag) % 16) * 268435456))
end
local function __memtag_copy(dst, src)
  return __i32((__u32(dst) % 268435456) +
    ((math.floor(__u32(src) / 268435456) % 16) * 268435456))
end
local function __memtag_sub(a, b)
  return __i32((__u32(a) % 268435456) - (__u32(b) % 268435456))
end
local function __memtag_untag(p)
  return __i32(__u32(p) % 268435456)
end
local function __memtag_load(mem, p)
  local u = __u32(p) % 268435456
  local tags = __memtag_tags(mem)
  local tag = (tags[math.floor(u / 16)] or 0) % 16
  return __i32(u + tag * 268435456)
end
local function __memtag_untagstore(mem, p, n)
  return __i32(__memtag_store_range(mem, p, n, 0))
end
local function __memtag_untagstorez(mem, p, n)
  local u = __memtag_store_range(mem, p, n, 0)
  __memtag_zero(mem, u, n)
  return __i32(u)
end
local function __memtag_store(mem, p, n)
  __memtag_store_range(mem, p, n, math.floor(__u32(p) / 268435456) % 16)
end
local function __memtag_storez(mem, p, n)
  __memtag_store(mem, p, n)
  __memtag_zero(mem, p, n)
end
local function __memtag_random(rng, p)
  local tag = __u32(rng()) % 16
  return __memtag_insert(p, tag)
end
local function __memtag_randomstore(mem, rng, p, n)
  local tag = __u32(rng()) % 16
  local u = __memtag_store_range(mem, p, n, tag)
  return __i32(u + tag * 268435456)
end
local function __memtag_randomstorez(mem, rng, p, n)
  local tag = __u32(rng()) % 16
  local u = __memtag_store_range(mem, p, n, tag)
  __memtag_zero(mem, u, n)
  return __i32(u + tag * 268435456)
end
local function __memtag_add(p, off, toff)
  local u = (__u32(p) % 268435456 + __u32(off)) % 268435456
  local tag = (math.floor(__u32(p) / 268435456) + __u32(toff)) % 16
  return __i32(u + tag * 268435456)
end
local function __memtag_hint_color(h, idx)
  return (math.floor(__u32(h) / 268435456) + __u32(idx)) % 16
end
local function __memtag_hint(p, h, idx)
  local u = __u32(p) % 268435456
  return __i32(u + __memtag_hint_color(h, idx) * 268435456)
end
local function __memtag_hintstore(mem, p, n, h, idx)
  local tag = __memtag_hint_color(h, idx)
  local u = __memtag_store_range(mem, p, n, tag)
  return __i32(u + tag * 268435456)
end
local function __memtag_hintstorez(mem, p, n, h, idx)
  local tag = __memtag_hint_color(h, idx)
  local u = __memtag_store_range(mem, p, n, tag)
  __memtag_zero(mem, u, n)
  return __i32(u + tag * 268435456)
end
local function __mem_grow(mem, delta)
  delta = __u32(delta)
  local old = math.floor(mem.len / 65536)
  local mx = mem.max or 65536
  if mx > 65536 then mx = 65536 end
  if mem.tagging and mx > 4096 then mx = 4096 end
  if delta > mx - old then return -1 end
  local old_len = mem.len
  local new_len = old_len + delta * 65536
  __mem_zero_range(mem, old * 16384, (old + delta) * 16384)
  mem.len = new_len
  return old
end
local function __mem_init(mem, offset, data)
  offset = __u32(offset)
  local len = #data
  local i = 1
  local a = offset
  while i <= len and a % 4 ~= 0 do
    __mem_write8(mem, a, string.byte(data, i))
    i = i + 1
    a = a + 1
  end
  while i + 3 <= len do
    local b1, b2, b3, b4 = string.byte(data, i, i + 3)
    mem[a * 0.25] = b1 + b2 * 256 + b3 * 65536 + b4 * 16777216
    i = i + 4
    a = a + 4
  end
  while i <= len do
    __mem_write8(mem, a, string.byte(data, i))
    i = i + 1
    a = a + 1
  end
end
local function __mem_init_range(mem, dst, data, src, n)
  dst = __u32(dst)
  src = __u32(src)
  n = __u32(n)
  if n == 0 then return end
  while n > 0 and dst % 4 ~= 0 do
    __mem_write8(mem, dst, string.byte(data, src + 1))
    dst = dst + 1
    src = src + 1
    n = n - 1
  end
  local cells = math.floor(n * 0.25)
  for c = 0, cells - 1 do
    local b1, b2, b3, b4 = string.byte(data, src + 1, src + 4)
    mem[dst * 0.25] = b1 + b2 * 256 + b3 * 65536 + b4 * 16777216
    dst = dst + 4
    src = src + 4
    n = n - 4
  end
  while n > 0 do
    __mem_write8(mem, dst, string.byte(data, src + 1))
    dst = dst + 1
    src = src + 1
    n = n - 1
  end
end
local function __mem_fill(mem, dst, val, n)
  dst = __u32(dst)
  val = __u32(val) % 256
  n = __u32(n)
  if n == 0 then return end
  local pattern = val * 16777216 + val * 65536 + val * 256 + val
  while n > 0 and dst % 4 ~= 0 do
    __mem_write8(mem, dst, val)
    dst = dst + 1
    n = n - 1
  end
  local cells = math.floor(n * 0.25)
  local idx = dst * 0.25
  for c = 0, cells - 1 do
    mem[idx + c] = pattern
  end
  local used = cells * 4
  dst = dst + used
  n = n - used
  for c = 0, n - 1 do
    __mem_write8(mem, dst + c, val)
  end
end
local function __mem_copy(mem, dst, src, n)
  dst = __u32(dst)
  src = __u32(src)
  n = __u32(n)
  if n == 0 then return end
  if not (dst > src and dst < src + n) then
    local head = (4 - dst % 4) % 4
    if head > n then head = n end
    if head > 0 then
      for i = 0, head - 1 do
        __mem_write8(mem, dst + i, __mem_read8(mem, src + i))
      end
      dst = dst + head
      src = src + head
      n = n - head
    end
    local words = math.floor(n * 0.25)
    if words > 0 then
      local di = dst * 0.25
      local b = src % 4
      if b == 0 then
        local si = src * 0.25
        for i = 0, words - 1 do
          mem[di + i] = mem[si + i]
        end
      elseif b == 1 then
        local si = (src - 1) * 0.25
        for i = 0, words - 1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 0.00390625) + (hi % 256) * 16777216
        end
      elseif b == 2 then
        local si = (src - 2) * 0.25
        for i = 0, words - 1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 0.0000152587890625) + (hi % 65536) * 65536
        end
      else
        local si = (src - 3) * 0.25
        for i = 0, words - 1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 5.960464477539063e-8) + (hi % 16777216) * 256
        end
      end
      local used = words * 4
      dst = dst + used
      src = src + used
      n = n - used
    end
    for i = 0, n - 1 do
      __mem_write8(mem, dst + i, __mem_read8(mem, src + i))
    end
  else
    local tail = (dst + n) % 4
    if tail > n then tail = n end
    if tail > 0 then
      for i = n - 1, n - tail, -1 do
        __mem_write8(mem, dst + i, __mem_read8(mem, src + i))
      end
      n = n - tail
    end
    local words = math.floor(n * 0.25)
    if words > 0 then
      local di = (dst + n) * 0.25 - words
      local src_base = src + n - words * 4
      local b = src_base % 4
      if b == 0 then
        local si = src_base * 0.25
        for i = words - 1, 0, -1 do
          mem[di + i] = mem[si + i]
        end
      elseif b == 1 then
        local si = (src_base - 1) * 0.25
        for i = words - 1, 0, -1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 0.00390625) + (hi % 256) * 16777216
        end
      elseif b == 2 then
        local si = (src_base - 2) * 0.25
        for i = words - 1, 0, -1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 0.0000152587890625) + (hi % 65536) * 65536
        end
      else
        local si = (src_base - 3) * 0.25
        for i = words - 1, 0, -1 do
          local lo = mem[si + i]
          local hi = mem[si + i + 1]
          mem[di + i] = math.floor(lo * 5.960464477539063e-8) + (hi % 16777216) * 256
        end
      end
      n = n - words * 4
    end
    for i = n - 1, 0, -1 do
      __mem_write8(mem, dst + i, __mem_read8(mem, src + i))
    end
  end
end
local function __new_memory(pages, max)
  local mem = { len = pages * 65536, max = max or 65536 }
  __mem_zero_range(mem, 0, pages * 16384)
  mem.read8 = function(addr) return __mem_read8(mem, addr) end
  mem.read16 = function(addr) return __mem_read16(mem, addr) end
  mem.read32 = function(addr) return __mem_read32(mem, addr) end
  mem.write8 = function(addr, val) __mem_write8(mem, addr, val) end
  mem.write16 = function(addr, val) __mem_write16(mem, addr, val) end
  mem.write32 = function(addr, val) __mem_write32(mem, addr, val) end
  mem.grow = function(delta) return __mem_grow(mem, delta) end
  mem.read_bytes = function(addr, len)
    local out = {}
    for i = 1, len do out[i] = __mem_read8(mem, addr + i - 1) end
    return out
  end
  mem.write_bytes = function(addr, bytes)
    for i = 1, #bytes do __mem_write8(mem, addr + i - 1, bytes[i]) end
  end
  return mem
end
local function __new_table(initial, max)
  return { cells = {}, size = initial, max = max or initial }
end
W.mem_read8 = __mem_read8
W.mem_read16 = __mem_read16
W.mem_read32 = __mem_read32
W.mem_write8 = __mem_write8
W.mem_write16 = __mem_write16
W.mem_write32 = __mem_write32
W.mem_read8_tagged = __memtag_read8
W.mem_read16_tagged = __memtag_read16
W.mem_read32_tagged = __memtag_read32
W.mem_write8_tagged = __memtag_write8
W.mem_write16_tagged = __memtag_write16
W.mem_write32_tagged = __memtag_write32
W.mem_grow = __mem_grow
W.mem_init = __mem_init
W.mem_init_range = __mem_init_range
W.mem_fill = __mem_fill
W.mem_copy = __mem_copy
W.new_memory = __new_memory
W.new_table = __new_table
W.memtag_zero = __memtag_zero
W.memtag_store_range = __memtag_store_range
W.memtag_extract = __memtag_extract
W.memtag_insert = __memtag_insert
W.memtag_copy = __memtag_copy
W.memtag_sub = __memtag_sub
W.memtag_load = __memtag_load
W.memtag_untag = __memtag_untag
W.memtag_untagstore = __memtag_untagstore
W.memtag_untagstorez = __memtag_untagstorez
W.memtag_store = __memtag_store
W.memtag_storez = __memtag_storez
W.memtag_random = __memtag_random
W.memtag_randomstore = __memtag_randomstore
W.memtag_randomstorez = __memtag_randomstorez
W.memtag_add = __memtag_add
W.memtag_hint = __memtag_hint
W.memtag_hintstore = __memtag_hintstore
W.memtag_hintstorez = __memtag_hintstorez

local function __i32_extend8_s(x)
  local b = __u32(x) % 256
  if b >= 128 then return b - 256 end
  return b
end
local function __i32_extend16_s(x)
  local b = __u32(x) % 65536
  if b >= 32768 then return b - 65536 end
  return b
end
local function __i64_extend8_s(a)
  local b = __u32(a[1]) % 256
  if b >= 128 then return { b + 4294967040, __MAXU32 } end
  return { b, 0 }
end
local function __i64_extend16_s(a)
  local b = __u32(a[1]) % 65536
  if b >= 32768 then return { b + 4294901760, __MAXU32 } end
  return { b, 0 }
end
local function __i64_extend32_s(a)
  local b = __u32(a[1])
  if b >= __i32sign then return { b, __MAXU32 } end
  return { b, 0 }
end
W.i32_extend8_s = __i32_extend8_s
W.i32_extend16_s = __i32_extend16_s
W.i64_extend8_s = __i64_extend8_s
W.i64_extend16_s = __i64_extend16_s
W.i64_extend32_s = __i64_extend32_s
local function __simd_byte(v, off)
  return math.floor(__u32(v) / (2 ^ (off * 8))) % 256
end
W.simd_byte = __simd_byte
)W2L";

} // namespace wowcc::wasm2lua
