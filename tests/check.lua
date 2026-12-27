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
local function i64(x)
	return { x % M, math.floor(x / M) % M }
end
local function i64_unsigned(t)
	return t[2] * M + t[1]
end
local function i64_signed(t)
	local lo, hi = t[1], t[2]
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
	assert_eq("add wrap", e.add(-2147483648, -1), 2147483647)
	assert_eq("add wrap high", e.add(2147483647, 1), -2147483648)
	assert_eq("add wrap low", e.add(-2147483648, -2147483648), 0)
end

-- Control flow.
do
	local e = load("ctrl.lua").instantiate({}).exports
	assert_eq("f(5)", e.f(5), 6)
	assert_eq("f(0)", e.f(0), 7)
	assert_eq("f(-3)", e.f(-3), 7)
	assert_eq("test", e.test(), 6)
end

-- Loops, switch/br_table, bit counts, select, branches.
do
	local e = load("loops.lua").instantiate({}).exports
	assert_eq("fib 0", e.fib(0), 0)
	assert_eq("fib 10", e.fib(10), 55)
	assert_eq("sw 0", e.sw(0), 10)
	assert_eq("sw 4", e.sw(4), 50)
	assert_eq("sw def", e.sw(99), -1)
	assert_eq("bits 0", e.bits(0), 64)
	assert_eq("bits 0x80000000", e.bits(-2147483648), 32)
	assert_eq("bits64 1", i64_unsigned(e.bits64(i64(1))), 64)
	assert_eq("sel", e.sel(-1, 5, 9), 5)
	assert_eq("brif", e.brif(11), 1)
	assert_eq("brif 5", e.brif(5), 2)
	assert_eq("loop_br", e.loop_br(20), 18)
end

-- i64 and floating point conversions/operations.
do
	local e = load("fp.lua").instantiate({}).exports
	assert_eq("div64s", i64_signed(e.div64s(i64(-100), i64(7))), -14)
	assert_eq("rem64s", i64_signed(e.rem64s(i64(-100), i64(7))), -2)
	assert_eq("shl64", i64_signed(e.shl64(i64(1), i64(40))), 1099511627776)
	assert_eq("shr64s", i64_signed(e.shr64s(i64(-16), i64(2))), -4)
	assert_eq("and64", i64_signed(e.and64(i64(-1), i64(0x123456789))), 4886718345)
	assert_eq("xor64", i64_signed(e.xor64(i64(-1), i64(0))), -1)
	assert_eq("cmp64s", e.cmp64s(i64(-1), i64(1)), 1)
	assert_eq("cmp64u", e.cmp64u(i64(-1), i64(1)), 0)
	assert_eq("neg64", i64_signed(e.neg64(i64(5))), -5)
	assert_eq("ext64", i64_signed(e.ext64(-5)), -5)
	assert_eq("zext64", i64_signed(e.zext64(-1)), 4294967295)
	assert_eq("wrap64", e.wrap64(i64(0x100000002)), 2)
	assert_eq("fops", e.f32ops(1.5, 2.0), 6.25)
	assert_eq("f64ops", e.f64ops(1.5, 2.0), 6.25)
	assert_eq("dtof bits", e.bitsi(e.dtof(0.1)), 0x3dcccccd)
	assert_eq("ftoi", e.ftoi(-3.7), -3)
	assert_eq("ftou", e.ftou(3.7), 3)
	assert_eq("itof", e.itof(-5), -5)
	assert_eq("ltof", e.ltof(i64(-123)), -123)
	assert_eq("ftol", i64_signed(e.ftol(-3.7)), -3)
	assert_eq("bitsi", e.bitsi(e.bitsf(0x3f800000)), 0x3f800000)
	assert_eq("bitsl", i64_unsigned(e.bitsl(e.bitsd(i64(0x3ff0000000000000)))), 0x3ff0000000000000)
	assert_eq("fnearest", e.fnearest(2.5), 2)
	assert_eq("fnearest2", e.fnearest(3.5), 4)
	assert_eq("fsqrt", e.fsqrt(9), 3)
	assert_eq("fcopysign", e.fcopysign2(3, -1), -3)
end

-- Wide arithmetic.
do
	local e = load("wide.lua").instantiate({}).exports
	local lo, hi = e.add128(i64(-1), i64(0), i64(1), i64(0))
	assert_eq("add128 lo", i64_unsigned(lo), 0)
	assert_eq("add128 hi", i64_unsigned(hi), 1)
	lo, hi = e.sub128(i64(0), i64(1), i64(1), i64(0))
	assert_eq("sub128 lo", i64_signed(lo), -1)
	assert_eq("sub128 hi", i64_signed(hi), 0)
	lo, hi = e.mw_u(i64(-1), i64(-1))
	assert_eq("mw_u lo", i64_unsigned(lo), 1)
	assert_eq("mw_u hi0", hi[1], 4294967294)
	assert_eq("mw_u hi1", hi[2], 4294967295)
	lo, hi = e.mw_s(i64(-1), i64(2))
	assert_eq("mw_s lo", i64_signed(lo), -2)
	assert_eq("mw_s hi", i64_signed(hi), -1)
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
	assert_eq("load8 signed", e.load8(103), -86)
	e.storef(200, 3.5)
	assert_eq("loadf", e.loadf(200), 3.5)
	e.store(210, 7)
	local r = e.load64(210)
	assert_eq("load64 lo", r[1], 7)
	assert_eq("load64 hi", r[2], 0)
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
			bar = function(x) return { x[1] + 1, x[2] } end,
		},
	}).exports
	assert_eq("callfoo", e.callfoo(5), 16)
	local r = e.callbar(i64(41))
	assert_eq("callbar lo", r[1], 42)
end
do
	local e = load("tbl.lua").instantiate({}).exports
	assert_eq("apply sq", e.apply(0, 7), 49)
	assert_eq("apply cube", e.apply(1, 3), 27)
	assert_eq("apply oob", e.apply(2, 1), -1)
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
end

print("wowcc wasm2lua runtime checks passed")
