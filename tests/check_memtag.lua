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

local function loader()
	local m = assert(dofile("memtag_ops.lua"))
	local ok = pcall(function() m.instantiate({}) end)
	assert_eq("memtag requires rng import", ok, false)
	local seq = {5, 6, 7}
	local i = 0
	local inst = m.instantiate({
		wowcc = {
			memtag_random = function()
				i = i + 1
				return seq[(i - 1) % #seq + 1]
			end,
		},
	})
	return inst.exports
end

do
	local e = loader()
	assert_eq("memtag status", e.test_status(), 1)
	assert_eq("memtag tagbits", e.test_tagbits(), 4)
	local tagged = 0x50012345
	e.test_store(tagged, 16)
	assert_eq("memtag store/load tag", e.test_load(0x12345), tagged)
	assert_eq("memtag hint", e.test_hint(0x12345, 0x60012000, 1), 0x70012345)
end

do
	local m = assert(dofile("memtag.lua"))
	local tag = 9
	local inst = m.instantiate({
		wowcc = {
			memtag_random = function()
				local t = tag
				tag = tag + 1
				return t
			end,
		},
	})
	local e = inst.exports
	e.set_tag(0x50000100, 16)
	e.store32(0x50000100, 42)
	assert_eq("tagged load", e.load32(0x50000100), 42)
	local ok, err = pcall(function() e.load32(0x100) end)
	assert_eq("tag mismatch traps", ok, false)
	assert_eq("tag trap message", tostring(err):find("invalid memory tag access") ~= nil, true)
	assert_eq("random tag pointer high bits", math.floor((e.random_tag() % 4294967296) / 268435456), 9)
end

do
	local m = assert(dofile("memtag_globals.lua"))
	local i = 0
	local inst = m.instantiate({
		wowcc = {
			memtag_random = function()
				i = i + 1
				return (i % 15) + 1
			end,
		},
	})
	local e = inst.exports
	assert_eq("memtag globals foo(5)", e.foo(5), 47)
	assert_eq("memtag globals foo(1)", e.foo(1), 48)
end

print("wowcc wasm2lua memory tagging checks passed")
