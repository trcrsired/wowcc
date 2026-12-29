-- Runtime checks for wowcc-wasm2lua generated modules.
-- Host-side test script (not emitted target code).

local function assert_eq(name, got, want)
	if got ~= want then
		error(name .. ": got " .. tostring(got) .. ", want " .. tostring(want), 2)
	end
end

-- Provide the WoW `bit` subset when running on stock Lua interpreters.
if type(bit) ~= "table" then
	local and4, or4, xor4 = {}, {}, {}
	for a = 0, 15 do
		for b = 0, 15 do
			local av, bv = a, b
			local ra, ro, rx, p = 0, 0, 0, 1
			for i = 1, 4 do
				local x = av % 2
				local y = bv % 2
				av = (av - x) / 2
				bv = (bv - y) / 2
				if x == 1 and y == 1 then ra = ra + p end
				if x == 1 or y == 1 then ro = ro + p end
				if x ~= y then rx = rx + p end
				p = p * 2
			end
			and4[a * 16 + b] = ra
			or4[a * 16 + b] = ro
			xor4[a * 16 + b] = rx
		end
	end
	local function u32(x)
		return math.floor(x) % 4294967296
	end
	local function bop(a, b, tab)
		a = u32(a)
		b = u32(b)
		local r, p = 0, 1
		for i = 1, 8 do
			local x = a % 16
			local y = b % 16
			r = r + tab[x * 16 + y] * p
			p = p * 16
			a = (a - x) / 16
			b = (b - y) / 16
		end
		return r
	end
	bit = {
		band = function(a, b) return bop(a, b, and4) end,
		bor = function(a, b) return bop(a, b, or4) end,
		bxor = function(a, b) return bop(a, b, xor4) end,
		bnot = function(a) return 4294967295 - u32(a) end,
		lshift = function(a, n)
			a = u32(a)
			n = u32(n) % 32
			if n == 0 then return a end
			return (a % (2 ^ (32 - n))) * (2 ^ n)
		end,
		rshift = function(a, n)
			a = u32(a)
			n = u32(n) % 32
			if n == 0 then return a end
			return math.floor(a / (2 ^ n))
		end,
	}
end

local M = 4294967296
local function i64_lo(x)
	return x % M
end
local function i64_hi(x)
	return math.floor(x / M) % M
end
local function i64_unsigned(lo, hi)
	return hi * M + lo
end
local function i64_signed(lo, hi)
	if hi >= 2147483648 then
		if lo == 0 then
			return -((M - hi) * M)
		end
		return -((M - hi - 1) * M + (M - lo))
	end
	return hi * M + lo
end

local prefix = os.getenv("WOWCC_LUA_PREFIX") or ""
local function load(name)
	return assert(dofile(prefix .. name), "failed to load " .. prefix .. name)
end

-- Simple arithmetic.
do
	local e = load("add.lua").instantiate({}).exports
	assert_eq("add", e.add(2, 3), 5)
	assert_eq("add wrap", e.add(2147483648, 4294967295), 2147483647)
	assert_eq("add wrap high", e.add(4294967295, 1), 0)
	assert_eq("add wrap low", e.add(2147483648, 2147483648), 0)
end

-- Control flow.
do
	local e = load("ctrl.lua").instantiate({}).exports
	assert_eq("f(5)", e.f(5), 6)
	assert_eq("f(0)", e.f(0), 7)
	assert_eq("f(-3)", e.f(4294967293), 7)
	assert_eq("test", e.test(), 6)
end

-- Loops, switch/br_table, bit counts, select, branches.
do
	local e = load("loops.lua").instantiate({}).exports
	assert_eq("fib 0", e.fib(0), 0)
	assert_eq("fib 10", e.fib(10), 55)
	assert_eq("sw 0", e.sw(0), 10)
	assert_eq("sw 4", e.sw(4), 50)
	assert_eq("sw def", e.sw(99), 4294967295)
	assert_eq("bits 0", e.bits(0), 64)
	assert_eq("bits 0x80000000", e.bits(2147483648), 32)
	local b64l, b64h = e.bits64(i64_lo(1), i64_hi(1))
	assert_eq("bits64 1", i64_unsigned(b64l, b64h), 64)
	assert_eq("sel", e.sel(4294967295, 5, 9), 5)
	assert_eq("brif", e.brif(11), 1)
	assert_eq("brif 5", e.brif(5), 2)
	assert_eq("loop_br", e.loop_br(20), 18)
end

-- i64 and floating point conversions/operations.
do
	local e = load("fp.lua").instantiate({}).exports
	local lo, hi
	lo, hi = e.div64s(i64_lo(-100), i64_hi(-100), i64_lo(7), i64_hi(7))
	assert_eq("div64s", i64_signed(lo, hi), -14)
	lo, hi = e.rem64s(i64_lo(-100), i64_hi(-100), i64_lo(7), i64_hi(7))
	assert_eq("rem64s", i64_signed(lo, hi), -2)
	lo, hi = e.shl64(i64_lo(1), i64_hi(1), i64_lo(40), i64_hi(40))
	assert_eq("shl64", i64_signed(lo, hi), 1099511627776)
	lo, hi = e.shr64s(i64_lo(-16), i64_hi(-16), i64_lo(2), i64_hi(2))
	assert_eq("shr64s", i64_signed(lo, hi), -4)
	lo, hi = e.and64(i64_lo(-1), i64_hi(-1), i64_lo(0x123456789), i64_hi(0x123456789))
	assert_eq("and64", i64_signed(lo, hi), 4886718345)
	lo, hi = e.xor64(i64_lo(-1), i64_hi(-1), i64_lo(0), i64_hi(0))
	assert_eq("xor64", i64_signed(lo, hi), -1)
	assert_eq("cmp64s", e.cmp64s(i64_lo(-1), i64_hi(-1), i64_lo(1), i64_hi(1)), 1)
	assert_eq("cmp64u", e.cmp64u(i64_lo(-1), i64_hi(-1), i64_lo(1), i64_hi(1)), 0)
	lo, hi = e.neg64(i64_lo(5), i64_hi(5))
	assert_eq("neg64", i64_signed(lo, hi), -5)
	lo, hi = e.ext64(-5)
	assert_eq("ext64", i64_signed(lo, hi), -5)
	lo, hi = e.zext64(-1)
	assert_eq("zext64", i64_signed(lo, hi), 4294967295)
	assert_eq("wrap64", e.wrap64(i64_lo(0x100000002), i64_hi(0x100000002)), 2)
	assert_eq("fops", e.f32ops(1.5, 2.0), 6.25)
	assert_eq("f64ops", e.f64ops(1.5, 2.0), 6.25)
	assert_eq("dtof bits", e.bitsi(e.dtof(0.1)), 0x3dcccccd)
	assert_eq("ftoi", e.ftoi(-3.7), 4294967293)
	assert_eq("ftou", e.ftou(3.7), 3)
	assert_eq("itof", e.itof(4294967291), -5)
	assert_eq("ltof", e.ltof(i64_lo(-123), i64_hi(-123)), -123)
	lo, hi = e.ftol(-3.7)
	assert_eq("ftol", i64_signed(lo, hi), -3)
	assert_eq("bitsi", e.bitsi(e.bitsf(0x3f800000)), 0x3f800000)
	lo, hi = e.bitsd(i64_lo(0x3ff0000000000000), i64_hi(0x3ff0000000000000))
	lo, hi = e.bitsl(lo, hi)
	assert_eq("bitsl", i64_unsigned(lo, hi), 0x3ff0000000000000)
	assert_eq("fnearest", e.fnearest(2.5), 2)
	assert_eq("fnearest2", e.fnearest(3.5), 4)
	assert_eq("fsqrt", e.fsqrt(9), 3)
	assert_eq("fcopysign", e.fcopysign2(3, -1), -3)
end

-- Wide arithmetic.
do
	local e = load("wide.lua").instantiate({}).exports
	local lol, loh, hil, hih = e.add128(i64_lo(-1), i64_hi(-1), i64_lo(0), i64_hi(0), i64_lo(1), i64_hi(1), i64_lo(0), i64_hi(0))
	assert_eq("add128 lo", i64_unsigned(lol, loh), 0)
	assert_eq("add128 hi", i64_unsigned(hil, hih), 1)
	lol, loh, hil, hih = e.sub128(i64_lo(0), i64_hi(0), i64_lo(1), i64_hi(1), i64_lo(1), i64_hi(1), i64_lo(0), i64_hi(0))
	assert_eq("sub128 lo", i64_signed(lol, loh), -1)
	assert_eq("sub128 hi", i64_signed(hil, hih), 0)
	lol, loh, hil, hih = e.mw_u(i64_lo(-1), i64_hi(-1), i64_lo(-1), i64_hi(-1))
	assert_eq("mw_u lo", i64_unsigned(lol, loh), 1)
	assert_eq("mw_u hi0", hil, 4294967294)
	assert_eq("mw_u hi1", hih, 4294967295)
	lol, loh, hil, hih = e.mw_s(i64_lo(-1), i64_hi(-1), i64_lo(2), i64_hi(2))
	assert_eq("mw_s lo", i64_signed(lol, loh), -2)
	assert_eq("mw_s hi", i64_signed(hil, hih), -1)
end

-- Memory, bounds traps, grow.
do
	local e = load("memtest.lua").instantiate({}).exports
	e.store(100, 0x12345678)
	e.store(101, 0x01020304)
	local n = e.load(100)
	if n < 0 then n = n + M end
	assert_eq("unaligned load", n, 0x02030478)
	assert_eq("load16", e.load16(102), 0x0203)
	e.store8(103, 0xAA)
	assert_eq("load8 signed", e.load8(103), 4294967210)
	e.storef(200, 3.5)
	assert_eq("loadf", e.loadf(200), 3.5)
	e.store(210, 7)
	local l64, h64 = e.load64(210)
	assert_eq("load64 lo", l64, 7)
	assert_eq("load64 hi", h64, 0)
	local pages = e.size()
	assert_eq("grow old", e.grow(1), pages)
	assert_eq("grow new", e.size(), pages + 1)
end

-- Bulk memory and passive data segments.
do
	local e = load("bulk.lua").instantiate({}).exports
	e.run()
	local mem = e.memory
	assert_eq("mem.init", mem.read8(10) * 65536 + mem.read8(11) * 256 + mem.read8(12), 0x424344)
	assert_eq("mem.copy", mem.read8(20) * 65536 + mem.read8(21) * 256 + mem.read8(22), 0x424344)
	assert_eq("mem.fill", mem.read8(30) * 256 + mem.read8(31), 0x4141)
	local ok = pcall(function() load("bulkdrop.lua").instantiate({}).exports.trap() end)
	assert_eq("dropped data trap", ok, false)
end

-- Imports, tables, call_indirect.
do
	local m = load("imp.lua")
	local ok = pcall(function() m.instantiate({}) end)
	assert_eq("missing import", ok, false)
	local e = m.instantiate({
		env = {
			foo = function(x) return x + 10 end,
			bar = function(al, ah) return al + 1, ah end,
		},
	}).exports
	assert_eq("callfoo", e.callfoo(5), 16)
	local cl, ch = e.callbar(i64_lo(41), i64_hi(41))
	assert_eq("callbar lo", cl, 42)
	assert_eq("callbar hi", ch, 0)
end
do
	local e = load("tbl.lua").instantiate({}).exports
	assert_eq("apply sq", e.apply(0, 7), 49)
	assert_eq("apply cube", e.apply(1, 3), 27)
	assert_eq("apply oob", e.apply(2, 1), 4294967295)
end
do
	local m = load("tblimp.lua")
	local tab = m.new_table(3, 3)
	local e = m.instantiate({ env = { __indirect_function_table = tab } }).exports
	assert_eq("tblimp sq", e.apply(0, 7), 49)
	assert_eq("tblimp cube", e.apply(1, 3), 27)
end

-- Globals, start functions, data segments, constructors.
do
	local e = load("gmisc.lua").instantiate({}).exports
	assert_eq("global initial", e.getg(), 7)
	e.__wasm_call_ctors()
	assert_eq("ctors", e.getg(), 42)
	e.setg(99)
	assert_eq("setg", e.getg(), 99)
end
do
	local e = load("start.lua").instantiate({}).exports
	assert_eq("start ran", e.x.value, 123)
end
do
	local e = load("impglobal.lua").instantiate({ env = { gi = { value = 55 } } }).exports
	assert_eq("import global proxy", e.getg(), 55)
	local e2 = load("impglobal.lua").instantiate({ env = { gi = 77 } }).exports
	assert_eq("import global raw", e2.getg(), 77)
end
do
	local e = load("multival.lua").instantiate({}).exports
	local a, b = e.pair()
	assert_eq("multi a", a, 7)
	assert_eq("multi b", b, 9)
	assert_eq("multi use", e.use(), 16)
	local e2 = load("blockmv.lua").instantiate({}).exports
	assert_eq("multi block", e2.blk(), 16)
end
do
	local m = load("memimp.lua")
	local mem = m.new_memory(2)
	local e = m.instantiate({ env = { memory = mem } }).exports
	e.store(12, 99)
	assert_eq("import memory load", e.load(12), 99)
	assert_eq("import memory host", mem.read32(65548), 99)
end

-- Memory tagging opcodes without -fsanitize=memtag behave as no-ops.
do
	local m = load("memtag_ops.lua")
	local e = m.instantiate({}).exports
	assert_eq("memtag disabled status", e.test_status(), 0)
	assert_eq("memtag disabled tagbits", e.test_tagbits(), 0)
	assert_eq("memtag disabled load", e.test_load(0x12345), 0x12345)
end

-- SIMD scalarized lowering (v128 locals/stack, vector memory ops, lane ops).
do
	local e = load("simd.lua").instantiate({}).exports
	assert_eq("simd fill", e.simd_fill(16384, 37), 37)
	assert_eq("simd sum", e.simd_sum(16384, 37), 15833)
	assert_eq("simd fill tail", e.simd_fill(24576, 5), 5)
	assert_eq("simd sum tail", e.simd_sum(24576, 5), 11 + 48 + 85 + 122 + 159)
	local addr = 1024
	assert_eq("simd vec ops", e.simd_vec_ops(addr, 5), 16)
	assert_eq("simd vec store0", e.memory.read32(addr), 196)
	assert_eq("simd vec store1", e.memory.read32(addr + 4), 233)
	assert_eq("simd vec store2", e.memory.read32(addr + 8), 270)
	assert_eq("simd vec store3", e.memory.read32(addr + 12), 307)
	local ce = load("simd_cmp.lua").instantiate({}).exports
	assert_eq("simd i8x16 ops 0", ce.simd_i8x16_ops(0, 1), 308805219)
	assert_eq("simd i8x16 ops 1", ce.simd_i8x16_ops(2139160320, 2155872257), 2318283127)
	assert_eq("simd i8x16 ops 2", ce.simd_i8x16_ops(4294967295, 0), 2967388223)
	local se = load("simd_splat.lua").instantiate({}).exports
	assert_eq("simd i8x16 splat 0x00", se.splat_mask(0), 0)
	assert_eq("simd i8x16 splat 0x7f", se.splat_mask(0x7f), 0)
	assert_eq("simd i8x16 splat 0x80", se.splat_mask(0x80), 65535)
	assert_eq("simd i8x16 splat 0xff", se.splat_mask(0xff), 65535)
	assert_eq("simd i8x16 splat 0x81", se.splat_mask(0x81), 65535)
end

print("wowcc wasm2lua runtime checks passed")
