local addon_name, ns = ...

local POINTS = 100000
local ARITH_N = 100000
local REPEATS = 5
local VEC_N = 4096
local VEC_REPS = 5
local SIMPLE_N = 4096
local CHURN_N = 100000
local CHURN_REPS = 5
local MAP_N = 1024
local MAP_REPS = 5
local map_bench_enabled = false
local list_bench_enabled = false

local function now_ms()
	if type(debugprofilestop) == "function" then
		return debugprofilestop()
	end
	if type(GetTime) == "function" then
		return GetTime() * 1000
	end
	if type(os) == "table" and type(os.clock) == "function" then
		return os.clock() * 1000
	end
	return 0
end

local function measure(fn)
	fn()
	local times = {}
	for r = 1, REPEATS do
		local t0 = now_ms()
		fn()
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[math.floor(#times / 2) + 1]
end

local function make_hand_points(n)
	local pts = {}
	local x = 11
	for i = 1, n do
		pts[i] = x
		x = (x + 37) % 1024
	end
	return pts
end

local function hand_inner_product(pts, n)
	local s = 0
	for i = 1, n do
		s = s + pts[i]
	end
	return s
end

local function u32(x)
	if x < 0 then
		if x > -4294967296 then
			return x + 4294967296
		end
	elseif x < 4294967296 then
		return x
	end
	return x % 4294967296
end

local function hand_arith(n, seed)
	local x = u32(seed)
	for i = 1, n do
		x = (x * 1664525 + 1013904223) % 4294967296
		x = u32(bit.bxor(x, math.floor(x / 128)))
	end
	return x
end

local function format_result(name, gen_ms, hand_ms, count)
	local gen_ns = gen_ms * 1000000 / count
	local hand_ns = hand_ms * 1000000 / count
	local ratio = hand_ms > 0 and (gen_ms / hand_ms) or 0
	return string.format("%s: gen %.3f ms (%.1f ns), hand %.3f ms (%.1f ns), %.2fx",
		name, gen_ms, gen_ns, hand_ms, hand_ns, ratio)
end

local function count_wasm_cells(mem)
	local cells = 0
	for k in pairs(mem) do
		if type(k) == "number" then
			cells = cells + 1
		end
	end
	return cells
end

local function measure_index_op(fn)
	local times = {}
	for r = 1, 3 do
		local t0 = now_ms()
		fn()
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[2] * 1000000 / 50000
end

local function run_index_microbench()
	local N = 50000
	local function bench_div4()
		local a = 4096
		local s = 0
		for i = 1, N do
			a = a + 4096
			s = s + a / 4
		end
		return s
	end
	local function bench_mul4()
		local a = 4096
		local s = 0
		for i = 1, N do
			a = a + 4096
			s = s + a * 0.25
		end
		return s
	end
	local function bench_mod4()
		local a = 4096
		local s = 0
		for i = 1, N do
			a = a + 4096
			s = s + a % 4
		end
		return s
	end
	local rshift = bit.rshift
	local function bench_rshift()
		local a = 4096
		local s = 0
		for i = 1, N do
			a = a + 4096
			s = s + rshift(a, 2)
		end
		return s
	end
	local band = bit.band
	local function bench_band()
		local a = 4096
		local s = 0
		for i = 1, N do
			a = a + 4096
			s = s + band(a, 3)
		end
		return s
	end
	return measure_index_op(bench_div4), measure_index_op(bench_mul4), measure_index_op(bench_mod4),
		measure_index_op(bench_rshift), measure_index_op(bench_band)
end

local function sorted_copy(times)
	local copy = {}
	for i = 1, #times do
		copy[i] = times[i]
	end
	table.sort(copy)
	return copy
end

local function format_trials(name, times)
	local sorted = sorted_copy(times)
	local minv = sorted[1]
	local medv = sorted[math.floor(#sorted / 2) + 1]
	local maxv = sorted[#sorted]
	local spike = medv > 0 and (maxv / medv) or 0
	return string.format("%s: median=%.3f ms, min=%.3f ms, max=%.3f ms, max/median=%.2fx, trials=[%s]",
		name, medv, minv, maxv, spike, table.concat(times, ", "))
end

local function measure_trials(fn, reps)
	fn()
	local times = {}
	for r = 1, reps do
		local t0 = now_ms()
		fn()
		times[r] = now_ms() - t0
	end
	return times
end

local function run_benchmark()
	local results = {}
	local ok, err = pcall(function()
		local module = ns.wasm2lua and ns.wasm2lua.WowccBench
		assert(module, "WowccBenchModule.lua did not register ns.wasm2lua.WowccBench")
		local instance = module.instantiate({})
		local e = instance.exports
		local mem = e.memory

		local old_pages = mem.grow(7)
		local base = old_pages * 65536
		local filled = e.fill_points(base, POINTS)
		assert(filled == POINTS, "fill_points returned " .. tostring(filled))

		local gen_sum = e.inner_product(base, POINTS)
		local pts = make_hand_points(POINTS)
		local hand_sum = hand_inner_product(pts, POINTS)
		assert(gen_sum == hand_sum, "inner product mismatch: " .. tostring(gen_sum) .. " vs " .. tostring(hand_sum))

		local gen_arith_value = e.arith_loop(ARITH_N, 12345)
		local hand_arith_value = hand_arith(ARITH_N, 12345)
		assert(gen_arith_value == hand_arith_value,
			"arith mismatch: " .. tostring(gen_arith_value) .. " vs " .. tostring(hand_arith_value))

		local gen_inner = measure(function()
			e.inner_product(base, POINTS)
		end)
		local hand_inner = measure(function()
			hand_inner_product(pts, POINTS)
		end)
		results[#results + 1] = format_result("inner_product", gen_inner, hand_inner, POINTS)

		local gen_arith_ms = measure(function()
			e.arith_loop(ARITH_N, 12345)
		end)
		local hand_arith_ms = measure(function()
			hand_arith(ARITH_N, 12345)
		end)
		results[#results + 1] = format_result("arith_loop", gen_arith_ms, hand_arith_ms, ARITH_N)

		local wasm_cells = count_wasm_cells(mem)
		results[#results + 1] = string.format("memory: wasm=%.0f bytes (%.0f pages), cells=%.0f",
			mem.len, math.floor(mem.len / 65536), wasm_cells)

		results[#results + 1] = string.format("results: sum=%.0f arith=%.0f", gen_sum, gen_arith_value)
		local div4_ns, mul4_ns, mod4_ns, rshift_ns, band_ns = run_index_microbench()
		results[#results + 1] = string.format("index_ops: div4=%.1f ns, mul4=%.1f ns, mod4=%.1f ns, bit.rshift=%.1f ns, bit.band=%.1f ns",
			div4_ns, mul4_ns, mod4_ns, rshift_ns, band_ns)

		-- map benchmark disabled; vector push_back benchmark active
		local vec_instance = module.instantiate({})
		local ve = vec_instance.exports
		local vmem = ve.memory
		vmem.grow(8)

		local function lua_push_into(tbl, n)
			local s = 0
			for i = 1, n do
				local v = (i - 1) * 3 + 1
				tbl[#tbl + 1] = v
				s = s + v
			end
			return s
		end

		local function lua_push_back(n)
			local tbl = {}
			return lua_push_into(tbl, n)
		end

		local function lua_table_churn()
			local s = 0
			for i = 0, CHURN_N - 1 do
				local t = { a = i, b = i + i, c = (i * 3) % 1024 }
				s = s + t.a + t.b + t.c
			end
			return s
		end

		ve.vec_reset()
		local vec_sum = ve.vec_push(VEC_N)
		local lua_push_sum = lua_push_back(VEC_N)
		assert(vec_sum == lua_push_sum, "vector push_back checksum mismatch")

		ve.vec_reset()
		ve.vec_push(VEC_N)
		local vec_unreserved_times = {}
		for r = 1, VEC_REPS do
			ve.vec_reset()
			local t0 = now_ms()
			ve.vec_push(VEC_N)
			vec_unreserved_times[r] = now_ms() - t0
		end

		ve.vec_reset()
		ve.vec_reserve(VEC_N)
		assert(ve.vec_push(VEC_N) == vec_sum, "reserved vec_push checksum mismatch")
		ve.vec_reset()
		ve.vec_reserve(VEC_N)
		assert(ve.vec_push_unchecked(VEC_N) == vec_sum, "reserved vec_push_unchecked checksum mismatch")
		local vec_reserve_times = {}
		local vec_reserved_push_times = {}
		local vec_reserved_push_unchecked_times = {}
		local reserve_cap = 0
		for r = 1, VEC_REPS do
			ve.vec_reset()
			local t0 = now_ms()
			reserve_cap = ve.vec_reserve(VEC_N)
			local t1 = now_ms()
			ve.vec_push(VEC_N)
			local t2 = now_ms()
			vec_reserve_times[r] = t1 - t0
			vec_reserved_push_times[r] = t2 - t1
		end
		for r = 1, VEC_REPS do
			ve.vec_reset()
			ve.vec_reserve(VEC_N)
			local t0 = now_ms()
			ve.vec_push_unchecked(VEC_N)
			vec_reserved_push_unchecked_times[r] = now_ms() - t0
		end

		lua_push_back(VEC_N)
		local lua_push_times = {}
		for r = 1, VEC_REPS do
			local t0 = now_ms()
			lua_push_back(VEC_N)
			lua_push_times[r] = now_ms() - t0
		end
		local lua_append_only_times = {}
		for r = 1, VEC_REPS do
			local tbl = {}
			local t0 = now_ms()
			lua_push_into(tbl, VEC_N)
			lua_append_only_times[r] = now_ms() - t0
		end

		ve.vec_reset()
		ve.vec_reserve(VEC_N)
		ve.vec_push_unchecked(VEC_N)
		assert(ve.vec_sum() == vec_sum, "vec_sum checksum mismatch")
		local vec_sum_times = measure_trials(function()
			ve.vec_sum()
		end, VEC_REPS)
		local lua_vec = {}
		for i = 1, VEC_N do
			lua_vec[i] = (i - 1) * 3 + 1
		end
		local function lua_vec_sum()
			local s = 0
			for i = 1, #lua_vec do
				s = s + lua_vec[i]
			end
			return s
		end
		assert(lua_vec_sum() == vec_sum, "lua_vec_sum checksum mismatch")
		local lua_vec_sum_times = measure_trials(function()
			lua_vec_sum()
		end, VEC_REPS)

		assert(ve.vec_scope_build(VEC_N) == vec_sum, "vec_scope_build checksum mismatch")
		assert(ve.vec_scope_reserved(VEC_N) == vec_sum, "vec_scope_reserved checksum mismatch")
		local scope_build_first = {}
		local scope_build_second = {}
		local scope_reserved_first = {}
		local scope_reserved_second = {}
		for r = 1, VEC_REPS do
			local t0 = now_ms()
			ve.vec_scope_build(VEC_N)
			local t1 = now_ms()
			ve.vec_scope_build(VEC_N)
			local t2 = now_ms()
			scope_build_first[r] = t1 - t0
			scope_build_second[r] = t2 - t1
		end
		for r = 1, VEC_REPS do
			local t0 = now_ms()
			ve.vec_scope_reserved(VEC_N)
			local t1 = now_ms()
			ve.vec_scope_reserved(VEC_N)
			local t2 = now_ms()
			scope_reserved_first[r] = t1 - t0
			scope_reserved_second[r] = t2 - t1
		end

		assert(ve.deque_scope(VEC_N) == vec_sum, "deque_scope checksum mismatch")
		local deque_first = {}
		local deque_second = {}
		for r = 1, VEC_REPS do
			local t0 = now_ms()
			ve.deque_scope(VEC_N)
			local t1 = now_ms()
			ve.deque_scope(VEC_N)
			local t2 = now_ms()
			deque_first[r] = t1 - t0
			deque_second[r] = t2 - t1
		end

		local function lua_push_zero_to_n(n)
			local t = {}
			for i = 0, n - 1 do
				t[#t + 1] = i
			end
			return t
		end
		local function lua_sum_table(t)
			local s = 0
			for i = 1, #t do
				s = s + t[i]
			end
			return s
		end
		ve.deque_reset()
		ve.deque_push_values(SIMPLE_N)
		local simple_expected = SIMPLE_N * (SIMPLE_N - 1) / 2
		assert(ve.deque_sum_values() == simple_expected, "deque sum mismatch")
		local lua_simple = lua_push_zero_to_n(SIMPLE_N)
		assert(lua_sum_table(lua_simple) == simple_expected, "lua simple sum mismatch")
		assert(ve.deque_sum_values() == lua_sum_table(lua_simple), "simple checksum mismatch")
		local deque_push_times = {}
		local deque_sum_times = {}
		local deque_segment_sum_times = {}
		assert(ve.deque_segment_sum_values() == simple_expected, "deque segment sum mismatch")
		for r = 1, VEC_REPS do
			ve.deque_reset()
			local t0 = now_ms()
			ve.deque_push_values(SIMPLE_N)
			local t1 = now_ms()
			ve.deque_sum_values()
			local t2 = now_ms()
			ve.deque_segment_sum_values()
			local t3 = now_ms()
			deque_push_times[r] = t1 - t0
			deque_sum_times[r] = t2 - t1
			deque_segment_sum_times[r] = t3 - t2
		end
		local lua_push_times_simple = {}
		local lua_sum_times_simple = {}
		for r = 1, VEC_REPS do
			local t0 = now_ms()
			local tbl = lua_push_zero_to_n(SIMPLE_N)
			local t1 = now_ms()
			lua_sum_table(tbl)
			local t2 = now_ms()
			lua_push_times_simple[r] = t1 - t0
			lua_sum_times_simple[r] = t2 - t1
		end
		local list_results = {}
		if list_bench_enabled then
			ve.list_reset()
			ve.list_push_values(SIMPLE_N)
			assert(ve.list_sum_values() == simple_expected, "list sum mismatch")
			local list_push_times = {}
			local list_sum_times = {}
			for r = 1, VEC_REPS do
				ve.list_reset()
				local t0 = now_ms()
				ve.list_push_values(SIMPLE_N)
				local t1 = now_ms()
				ve.list_sum_values()
				local t2 = now_ms()
				list_push_times[r] = t1 - t0
				list_sum_times[r] = t2 - t1
			end
			list_results[#list_results + 1] = format_trials("list_push_back_0_to_n", list_push_times)
			list_results[#list_results + 1] = format_trials("list_sum_loop", list_sum_times)
		else
			list_results[#list_results + 1] = "list_bench: disabled (enable with /wowccbench list or UI checkbox)"
		end

		local map_results = {}
		if map_bench_enabled then
			local expected_map_mapped = MAP_N * (MAP_N - 1) / 2
			local expected_map_sum = expected_map_mapped + MAP_N * 17
			assert(ve.swiss_fill_keys() == MAP_N, "swiss_fill_keys mismatch")
			local map_insert_times = {}
			local map_contains_times = {}
			local map_iter_times = {}
			local map_reverse_times = {}
			local map_inserted = 0
			local map_contains = 0
			local map_iter_sum = 0
			local map_reverse_sum = 0
			for r = 1, MAP_REPS do
				ve.swiss_reset()
				local t0 = now_ms()
				map_inserted = ve.swiss_insert()
				local t1 = now_ms()
				map_contains = ve.swiss_contains()
				local t2 = now_ms()
				map_iter_sum = ve.swiss_iter_sum()
				local t3 = now_ms()
				map_reverse_sum = ve.swiss_reverse_sum()
				local t4 = now_ms()
				assert(map_inserted == MAP_N, "swiss_insert mismatch: " .. tostring(map_inserted))
				assert(map_contains == MAP_N, "swiss_contains mismatch: " .. tostring(map_contains))
				assert(map_iter_sum == expected_map_sum, "swiss_iter_sum mismatch: " .. tostring(map_iter_sum))
				assert(map_reverse_sum == expected_map_sum, "swiss_reverse_sum mismatch: " .. tostring(map_reverse_sum))
				map_insert_times[r] = t1 - t0
				map_contains_times[r] = t2 - t1
				map_iter_times[r] = t3 - t2
				map_reverse_times[r] = t4 - t3
			end

			local btree_expected_sum = expected_map_sum
			assert(ve.btree_fill_keys() == MAP_N, "btree_fill_keys mismatch")
			local btree_insert_times = {}
			local btree_contains_times = {}
			local btree_iter_times = {}
			local btree_reverse_times = {}
			local btree_inserted = 0
			local btree_contains = 0
			local btree_iter_sum = 0
			local btree_reverse_sum = 0
			for r = 1, MAP_REPS do
				ve.btree_reset()
				local t0 = now_ms()
				btree_inserted = ve.btree_insert()
				local t1 = now_ms()
				btree_contains = ve.btree_contains()
				local t2 = now_ms()
				btree_iter_sum = ve.btree_iter_sum()
				local t3 = now_ms()
				btree_reverse_sum = ve.btree_reverse_sum()
				local t4 = now_ms()
				assert(btree_inserted == MAP_N, "btree_insert mismatch: " .. tostring(btree_inserted))
				assert(btree_contains == MAP_N, "btree_contains mismatch: " .. tostring(btree_contains))
				assert(btree_iter_sum == btree_expected_sum, "btree_iter_sum mismatch: " .. tostring(btree_iter_sum))
				assert(btree_reverse_sum == btree_expected_sum, "btree_reverse_sum mismatch: " .. tostring(btree_reverse_sum))
				btree_insert_times[r] = t1 - t0
				btree_contains_times[r] = t2 - t1
				btree_iter_times[r] = t3 - t2
				btree_reverse_times[r] = t4 - t3
			end

			map_results[#map_results + 1] = string.format("str_swiss_map: keys=%d reps=%d", MAP_N, MAP_REPS)
			map_results[#map_results + 1] = format_trials("str_swiss_map_insert", map_insert_times)
			map_results[#map_results + 1] = format_trials("str_swiss_map_contains", map_contains_times)
			map_results[#map_results + 1] = format_trials("str_swiss_map_iteration", map_iter_times)
			map_results[#map_results + 1] = format_trials("str_swiss_map_reverse_iteration", map_reverse_times)
			map_results[#map_results + 1] = string.format("results_map: inserted=%.0f contains=%.0f iter_sum=%.0f reverse_sum=%.0f",
				map_inserted, map_contains, map_iter_sum, map_reverse_sum)
			map_results[#map_results + 1] = string.format("str_btree_map: keys=%d reps=%d", MAP_N, MAP_REPS)
			map_results[#map_results + 1] = format_trials("str_btree_map_insert", btree_insert_times)
			map_results[#map_results + 1] = format_trials("str_btree_map_contains", btree_contains_times)
			map_results[#map_results + 1] = format_trials("str_btree_map_iteration", btree_iter_times)
			map_results[#map_results + 1] = format_trials("str_btree_map_reverse_iteration", btree_reverse_times)
			map_results[#map_results + 1] = string.format("results_btree_map: inserted=%.0f contains=%.0f iter_sum=%.0f reverse_sum=%.0f",
				btree_inserted, btree_contains, btree_iter_sum, btree_reverse_sum)
		else
			map_results[#map_results + 1] = "map_bench: disabled (enable with /wowccbench maps or UI checkbox)"
		end

		local wasm_churn_sum = ve.wasm_churn(CHURN_N)
		local lua_churn_sum = lua_table_churn()
		assert(u32(lua_churn_sum) == wasm_churn_sum, "churn checksum mismatch")
		local lua_churn_times = measure_trials(function()
			lua_table_churn()
		end, CHURN_REPS)
		local wasm_churn_times = measure_trials(function()
			ve.wasm_churn(CHURN_N)
		end, CHURN_REPS)

		results[#results + 1] = string.format("vector_push_back: n=%d reps=%d", VEC_N, VEC_REPS)
		results[#results + 1] = format_trials("vec_unreserved_push", vec_unreserved_times)
		results[#results + 1] = format_trials("vec_reserve", vec_reserve_times)
		results[#results + 1] = format_trials("vec_reserved_push", vec_reserved_push_times)
		results[#results + 1] = format_trials("vec_reserved_push_unchecked", vec_reserved_push_unchecked_times)
		results[#results + 1] = format_trials("vec_sum", vec_sum_times)
		results[#results + 1] = format_trials("lua_vec_sum_loop", lua_vec_sum_times)
		results[#results + 1] = format_trials("vec_scope_build_1", scope_build_first)
		results[#results + 1] = format_trials("vec_scope_build_2", scope_build_second)
		results[#results + 1] = format_trials("vec_scope_reserved_1", scope_reserved_first)
		results[#results + 1] = format_trials("vec_scope_reserved_2", scope_reserved_second)
		results[#results + 1] = format_trials("deque_scope_1", deque_first)
		results[#results + 1] = format_trials("deque_scope_2", deque_second)
		results[#results + 1] = string.format("simple_container: n=%d reps=%d", SIMPLE_N, VEC_REPS)
		results[#results + 1] = format_trials("deque_push_back_0_to_n", deque_push_times)
		results[#results + 1] = format_trials("deque_sum_loop", deque_sum_times)
		results[#results + 1] = format_trials("deque_segment_sum_loop", deque_segment_sum_times)
		for i = 1, #list_results do
			results[#results + 1] = list_results[i]
		end
		results[#results + 1] = format_trials("lua_table_push_back_0_to_n", lua_push_times_simple)
		results[#results + 1] = format_trials("lua_table_sum_loop", lua_sum_times_simple)
		results[#results + 1] = string.format("results_simple: sum=%.0f", simple_expected)
		results[#results + 1] = format_trials("lua_table_push_back", lua_push_times)
		results[#results + 1] = format_trials("lua_table_append_only", lua_append_only_times)
		for i = 1, #map_results do
			results[#results + 1] = map_results[i]
		end
		results[#results + 1] = string.format("table_churn: tables=%d reps=%d", CHURN_N, CHURN_REPS)
		results[#results + 1] = format_trials("lua_table_churn", lua_churn_times)
		results[#results + 1] = format_trials("wasm_churn_no_tables", wasm_churn_times)
		local vec_cells = count_wasm_cells(vmem)
		results[#results + 1] = string.format("memory_vec: wasm=%.0f bytes (%.0f pages), cells=%.0f",
			vmem.len, math.floor(vmem.len / 65536), vec_cells)
		results[#results + 1] = string.format("results_vec: push_sum=%.0f reserve_cap=%.0f churn=%.0f",
			vec_sum, reserve_cap, wasm_churn_sum)
	end)

	if not ok then
		results[#results + 1] = "ERROR: " .. tostring(err)
	end

	local text = table.concat(results, "\n")
	if DEFAULT_CHAT_FRAME then
		for _, line in ipairs(results) do
			DEFAULT_CHAT_FRAME:AddMessage("|cff00ffff[WowccBench]|r " .. line)
		end
	end
	print("[WowccBench] " .. table.concat(results, " | "))
	return ok, text
end

local PROBE_N = 50000
local PROBE_REPEATS = 3

local function sorted_keys(t)
	local keys = {}
	if type(t) == "table" then
		for k in pairs(t) do
			keys[#keys + 1] = tostring(k)
		end
	end
	table.sort(keys)
	return keys
end

local function show_value(v)
	if type(v) == "string" then
		return string.format("%q", v)
	end
	if type(v) == "number" then
		if v ~= v then
			return "nan"
		end
		if v == math.huge then
			return "+inf"
		end
		if v == -math.huge then
			return "-inf"
		end
		if v == math.floor(v) and math.abs(v) < 1e17 then
			return string.format("%.0f", v)
		end
	end
	return tostring(v)
end

local function probe_call(fn)
	local ok, a, b = pcall(fn)
	if not ok then
		return "ERR(" .. tostring(a) .. ")"
	end
	if b ~= nil then
		return show_value(a) .. ", " .. show_value(b)
	end
	return show_value(a)
end

local function measure_call1(f, a)
	for i = 1, 1000 do
		f(a)
	end
	local times = {}
	for r = 1, PROBE_REPEATS do
		local t0 = now_ms()
		for i = 1, PROBE_N do
			f(a)
		end
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[math.floor(#times / 2) + 1]
end

local function measure_call2(f, a, b)
	for i = 1, 1000 do
		f(a, b)
	end
	local times = {}
	for r = 1, PROBE_REPEATS do
		local t0 = now_ms()
		for i = 1, PROBE_N do
			f(a, b)
		end
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[math.floor(#times / 2) + 1]
end

local function measure_call3(f, a, b, c)
	for i = 1, 1000 do
		f(a, b, c)
	end
	local times = {}
	for r = 1, PROBE_REPEATS do
		local t0 = now_ms()
		for i = 1, PROBE_N do
			f(a, b, c)
		end
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[math.floor(#times / 2) + 1]
end

local function measure_call5(f, a, b, c, d, e)
	for i = 1, 1000 do
		f(a, b, c, d, e)
	end
	local times = {}
	for r = 1, PROBE_REPEATS do
		local t0 = now_ms()
		for i = 1, PROBE_N do
			f(a, b, c, d, e)
		end
		times[r] = now_ms() - t0
	end
	table.sort(times)
	return times[math.floor(#times / 2) + 1]
end

local function measure_call_args(f, args)
	local n = #args
	if n == 1 then
		return measure_call1(f, args[1])
	elseif n == 2 then
		return measure_call2(f, args[1], args[2])
	elseif n == 3 then
		return measure_call3(f, args[1], args[2], args[3])
	elseif n == 5 then
		return measure_call5(f, args[1], args[2], args[3], args[4], args[5])
	end
	return nil
end

local function ns_per_call(ms)
	return ms * 1000000 / PROBE_N
end

local function noop0()
end

local function noop1(x)
	return x
end

local function noop2(x, y)
	return x
end

local function noop3(x, y, z)
	return x
end

local function noop5(x, y, z, w, v)
	return x
end

local function inline_add_ms()
	local x = 1.5
	local t0 = now_ms()
	for i = 1, PROBE_N do
		x = x + 1.25
	end
	return now_ms() - t0
end

local function inline_mod_ms()
	local x = 1234567
	local t0 = now_ms()
	for i = 1, PROBE_N do
		x = (x + 37) % 1024
	end
	return now_ms() - t0
end

local function build_capability_dump()
	local lines = {}
	local function add(line)
		lines[#lines + 1] = line
	end
	local bit_tbl = type(bit) == "table" and bit or nil
	local math_tbl = type(math) == "table" and math or nil
	local string_tbl = type(string) == "table" and string or nil
	local table_tbl = type(table) == "table" and table or nil

	add("== WowccBench: WoW Lua bit/math capability dump ==")
	add("lua_version=" .. tostring(_VERSION))
	add("globals: bit=" .. type(bit) .. " bit32=" .. type(bit32) .. " jit=" .. type(jit) .. " ffi=" .. type(ffi) .. " math=" .. type(math) .. " string=" .. type(string) .. " table=" .. type(table) .. " os=" .. type(os) .. " debug=" .. type(debug))
	add("timers: debugprofilestop=" .. type(debugprofilestop) .. " GetTime=" .. type(GetTime))

	local bit_keys = sorted_keys(bit_tbl)
	add("bit keys (" .. tostring(#bit_keys) .. "): " .. table.concat(bit_keys, ", "))
	local math_keys = sorted_keys(math_tbl)
	add("math keys (" .. tostring(#math_keys) .. "): " .. table.concat(math_keys, ", "))
	local string_keys = sorted_keys(string_tbl)
	add("string keys (" .. tostring(#string_keys) .. "): " .. table.concat(string_keys, ", "))
	local table_keys = sorted_keys(table_tbl)
	add("table keys (" .. tostring(#table_keys) .. "): " .. table.concat(table_keys, ", "))

	add("-- wowcc runtime dependencies --")
	local dep_globals = {
		"error", "pcall", "type", "tostring", "tonumber", "rawget", "setmetatable",
		"getmetatable", "next", "pairs", "ipairs", "select", "unpack",
	}
	local dep_parts = {}
	for _, name in ipairs(dep_globals) do
		dep_parts[#dep_parts + 1] = name .. "=" .. type(_G and _G[name] or nil)
	end
	add("globals_used: " .. table.concat(dep_parts, " "))
	local bit_deps = { "band", "bor", "bxor", "bnot", "lshift", "rshift" }
	dep_parts = {}
	for _, name in ipairs(bit_deps) do
		dep_parts[#dep_parts + 1] = "bit." .. name .. "=" .. type(bit_tbl and bit_tbl[name] or nil)
	end
	add("bit_used: " .. table.concat(dep_parts, " "))
	local math_deps = { "abs", "ceil", "floor", "frexp", "ldexp", "sqrt", "huge" }
	dep_parts = {}
	for _, name in ipairs(math_deps) do
		dep_parts[#dep_parts + 1] = "math." .. name .. "=" .. type(math_tbl and math_tbl[name] or nil)
	end
	add("math_used: " .. table.concat(dep_parts, " "))
	add("other_used: string.byte=" .. type(string_tbl and string_tbl.byte or nil) .. " string.char=" .. type(string_tbl and string_tbl.char or nil) .. " table.concat=" .. type(table_tbl and table_tbl.concat or nil) .. " table.sort=" .. type(table_tbl and table_tbl.sort or nil))

	local function bit_probe(name, label, fn)
		if type(bit_tbl == nil and nil or bit_tbl[name]) ~= "function" then
			add("bit." .. label .. ": " .. type(bit_tbl == nil and nil or bit_tbl[name]))
			return
		end
		add("bit." .. label .. ": " .. probe_call(fn))
	end

	add("-- bit basic properties --")
	if bit_tbl then
		local A = 4042322160
		local B = 267390960
		local HI = 2147483648
		local ALL = 4294967295
		bit_probe("band", "band(0xF0F0F0F0,0x0FF00FF0)", function() return bit_tbl.band(A, B) end)
		bit_probe("bor", "bor(0xF0F0F0F0,0x0FF00FF0)", function() return bit_tbl.bor(A, B) end)
		bit_probe("bxor", "bxor(0xF0F0F0F0,0x0FF00FF0)", function() return bit_tbl.bxor(A, B) end)
		bit_probe("bxor", "bxor(0x80000000,0)", function() return bit_tbl.bxor(HI, 0) end)
		bit_probe("band", "band(0x80000000,0x80000000)", function() return bit_tbl.band(HI, HI) end)
		bit_probe("bnot", "bnot(0)", function() return bit_tbl.bnot(0) end)
		bit_probe("bnot", "bnot(0x80000000)", function() return bit_tbl.bnot(HI) end)
		bit_probe("lshift", "lshift(1,31)", function() return bit_tbl.lshift(1, 31) end)
		bit_probe("lshift", "lshift(1,32)", function() return bit_tbl.lshift(1, 32) end)
		bit_probe("lshift", "lshift(1,33)", function() return bit_tbl.lshift(1, 33) end)
		bit_probe("lshift", "lshift(-1,1)", function() return bit_tbl.lshift(-1, 1) end)
		bit_probe("lshift", "lshift(1,-1)", function() return bit_tbl.lshift(1, -1) end)
		bit_probe("rshift", "rshift(0x80000000,1)", function() return bit_tbl.rshift(HI, 1) end)
		bit_probe("rshift", "rshift(0xFFFFFFFF,1)", function() return bit_tbl.rshift(ALL, 1) end)
		bit_probe("rshift", "rshift(-1,1)", function() return bit_tbl.rshift(-1, 1) end)
		bit_probe("band", "band(-1,0xFF)", function() return bit_tbl.band(-1, 255) end)
		bit_probe("arshift", "arshift(0x80000000,1)", function() return bit_tbl.arshift(HI, 1) end)
		bit_probe("arshift", "arshift(-1,1)", function() return bit_tbl.arshift(-1, 1) end)
		bit_probe("arshift", "arshift(0x80000000,31)", function() return bit_tbl.arshift(HI, 31) end)
		bit_probe("arshift", "arshift(0xFFFFFFFF,1)", function() return bit_tbl.arshift(ALL, 1) end)
		bit_probe("mod", "mod(7,3)", function() return bit_tbl.mod(7, 3) end)
		bit_probe("mod", "mod(-7,3)", function() return bit_tbl.mod(-7, 3) end)
		bit_probe("mod", "mod(0xFFFFFFFF,3)", function() return bit_tbl.mod(ALL, 3) end)
		bit_probe("mod", "mod(0x80000000,3)", function() return bit_tbl.mod(HI, 3) end)
		bit_probe("mod", "mod(7,0)", function() return bit_tbl.mod(7, 0) end)
		bit_probe("mod", "mod(7.5,2)", function() return bit_tbl.mod(7.5, 2) end)
		for _, name in ipairs(bit_keys) do
			if name ~= "band" and name ~= "bor" and name ~= "bxor" and name ~= "bnot" and name ~= "lshift" and name ~= "rshift" then
				local f = bit_tbl[name]
				add("bit." .. name .. ": " .. type(f) .. (type(f) == "function" and (" sample=" .. probe_call(function() return f(7, 3) end)) or ""))
			end
		end
	else
		add("bit: " .. type(bit))
	end

	add("-- math basic properties --")
	local math_probes = {
		{ "abs(-3.5)", function(m) return m.abs(-3.5) end },
		{ "acos(1)", function(m) return m.acos(1) end },
		{ "asin(0)", function(m) return m.asin(0) end },
		{ "atan(1)", function(m) return m.atan(1) end },
		{ "atan2(1,1)", function(m) return m.atan2(1, 1) end },
		{ "ceil(-1.5)", function(m) return m.ceil(-1.5) end },
		{ "cos(0)", function(m) return m.cos(0) end },
		{ "cosh(0)", function(m) return m.cosh(0) end },
		{ "deg(pi)", function(m) return m.deg(m.pi) end },
		{ "exp(1)", function(m) return m.exp(1) end },
		{ "floor(-1.5)", function(m) return m.floor(-1.5) end },
		{ "fmod(-7,3)", function(m) return m.fmod(-7, 3) end },
		{ "frexp(8)", function(m) return m.frexp(8) end },
		{ "ldexp(0.5,4)", function(m) return m.ldexp(0.5, 4) end },
		{ "log(8)", function(m) return m.log(8) end },
		{ "log(8,2)", function(m) return m.log(8, 2) end },
		{ "log10(1000)", function(m) return m.log10(1000) end },
		{ "max(3,2)", function(m) return m.max(3, 2) end },
		{ "min(3,2)", function(m) return m.min(3, 2) end },
		{ "modf(3.5)", function(m) return m.modf(3.5) end },
		{ "pow(2,10)", function(m) return m.pow(2, 10) end },
		{ "rad(180)", function(m) return m.rad(180) end },
		{ "random(1,1)", function(m) return m.random(1, 1) end },
		{ "sin(0)", function(m) return m.sin(0) end },
		{ "sinh(0)", function(m) return m.sinh(0) end },
		{ "sqrt(2)", function(m) return m.sqrt(2) end },
		{ "tan(0)", function(m) return m.tan(0) end },
		{ "tanh(0)", function(m) return m.tanh(0) end },
		{ "clamp(5,1,3)", function(m) return m.clamp(5, 1, 3) end },
		{ "clamp(-1,1,3)", function(m) return m.clamp(-1, 1, 3) end },
		{ "round(2.5)", function(m) return m.round(2.5) end },
		{ "round(3.5)", function(m) return m.round(3.5) end },
		{ "round(-2.5)", function(m) return m.round(-2.5) end },
		{ "round(-3.5)", function(m) return m.round(-3.5) end },
		{ "round(2.4)", function(m) return m.round(2.4) end },
		{ "round(2.6)", function(m) return m.round(2.6) end },
		{ "sign(-3)", function(m) return m.sign(-3) end },
		{ "sign(0)", function(m) return m.sign(0) end },
		{ "sign(3)", function(m) return m.sign(3) end },
		{ "saturate(-1)", function(m) return m.saturate(-1) end },
		{ "saturate(0.5)", function(m) return m.saturate(0.5) end },
		{ "saturate(2)", function(m) return m.saturate(2) end },
		{ "lerp(0,10,0.25)", function(m) return m.lerp(0, 10, 0.25) end },
		{ "normalize(5,0,10)", function(m) return m.normalize(5, 0, 10) end },
		{ "remap(5,0,10,0,100)", function(m) return m.remap(5, 0, 10, 0, 100) end },
		{ "wrap(11,0,10)", function(m) return m.wrap(11, 0, 10) end },
		{ "wrap(-1,0,10)", function(m) return m.wrap(-1, 0, 10) end },
		{ "isfinite(1)", function(m) return m.isfinite(1) end },
		{ "isfinite(inf)", function(m) return m.isfinite(m.huge) end },
		{ "isfinite(nan)", function(m) return m.isfinite(0 / 0) end },
		{ "isinf(inf)", function(m) return m.isinf(m.huge) end },
		{ "isinf(1)", function(m) return m.isinf(1) end },
		{ "isnan(nan)", function(m) return m.isnan(0 / 0) end },
		{ "isnan(1)", function(m) return m.isnan(1) end },
	}
	if math_tbl then
		for _, p in ipairs(math_probes) do
			local fn = p[2]
			local ok = type(math_tbl[p[1]:match("^[^%(]+")]) == "function"
			if ok then
				add("math." .. p[1] .. ": " .. probe_call(function() return fn(math_tbl) end))
			end
		end
		for _, name in ipairs(math_keys) do
			if name == "pi" or name == "huge" then
				add("math." .. name .. "=" .. show_value(math_tbl[name]))
			elseif type(math_tbl[name]) ~= "function" then
				add("math." .. name .. ": " .. type(math_tbl[name]) .. "=" .. show_value(math_tbl[name]))
			end
		end
		add("math.randomseed type=" .. type(math_tbl.randomseed))
		add("math.trunc type=" .. type(math_tbl.trunc))
		add("math.atan2 type=" .. type(math_tbl.atan2))
		add("math.log10 type=" .. type(math_tbl.log10))
		add("math.modf type=" .. type(math_tbl.modf))
	else
		add("math: " .. type(math))
	end

	add("-- performance: N=" .. tostring(PROBE_N) .. ", median of " .. tostring(PROBE_REPEATS) .. " --")
	local noop0_ms = 0
	do
		for i = 1, 1000 do noop0() end
		local times = {}
		for r = 1, PROBE_REPEATS do
			local t0 = now_ms()
			for i = 1, PROBE_N do noop0() end
			times[r] = now_ms() - t0
		end
		table.sort(times)
		noop0_ms = times[math.floor(#times / 2) + 1]
	end
	local noop1_ms = measure_call1(noop1, 1)
	local noop2_ms = measure_call2(noop2, 1, 2)
	local noop3_ms = measure_call3(noop3, 1, 2, 3)
	local noop5_ms = measure_call5(noop5, 1, 2, 3, 4, 5)
	local baselines = { [1] = noop1_ms, [2] = noop2_ms, [3] = noop3_ms, [5] = noop5_ms }
	local add_ms = inline_add_ms()
	local mod_ms = inline_mod_ms()
	add(string.format("baseline noop0: raw=%.1f ns/iter", ns_per_call(noop0_ms)))
	add(string.format("baseline noop(a): raw=%.1f ns/iter", ns_per_call(noop1_ms)))
	add(string.format("baseline noop(a,b): raw=%.1f ns/iter", ns_per_call(noop2_ms)))
	add(string.format("baseline noop(a,b,c): raw=%.1f ns/iter", ns_per_call(noop3_ms)))
	add(string.format("baseline noop(a..e): raw=%.1f ns/iter", ns_per_call(noop5_ms)))
	add(string.format("inline x=x+1.25: %.1f ns/iter", ns_per_call(add_ms)))
	add(string.format("inline x=(x+37)%%1024: %.1f ns/iter", ns_per_call(mod_ms)))

	local bit_args = {
		band = { 4042322160, 267390960 },
		bor = { 4042322160, 267390960 },
		bxor = { 4042322160, 267390960 },
		bnot = { 2147483648 },
		lshift = { 1, 31 },
		rshift = { 2147483648, 1 },
		rol = { 1, 4 },
		ror = { 1, 4 },
		bswap = { 305419896 },
		tobit = { 4294967295 },
		tohex = { 255 },
		arshift = { 2147483648, 1 },
		mod = { 4294967295, 3 },
	}
	if bit_tbl then
		for _, name in ipairs(bit_keys) do
			local f = bit_tbl[name]
			local args = bit_args[name]
			if type(f) == "function" and args then
				local ok = pcall(f, unpack(args))
				if ok then
					local ms = measure_call_args(f, args)
					local baseline = baselines[#args] or noop2_ms
					add(string.format("bit.%s: args=%d raw=%.1f ns/call, net=%.1f ns/call", name, #args, ns_per_call(ms), ns_per_call(ms - baseline)))
				else
					add(string.format("bit.%s: timing skipped (sample args failed)", name))
				end
			end
		end
	end

	local math_call_args = {
		abs = { -3.5 }, acos = { 1 }, asin = { 0 }, atan = { 1 }, atan2 = { 1, 1 },
		ceil = { -1.5 }, cos = { 0 }, cosh = { 0 }, deg = { 180 }, exp = { 1 },
		floor = { -1.5 }, fmod = { -7, 3 }, frexp = { 8 }, ldexp = { 0.5, 4 },
		log = { 8 }, log10 = { 1000 }, max = { 3, 2 }, min = { 3, 2 }, modf = { 3.5 },
		pow = { 2, 10 }, rad = { 180 }, random = { 1, 1 }, sin = { 0 }, sinh = { 0 },
		sqrt = { 2 }, tan = { 0 }, tanh = { 0 },
		clamp = { 5, 1, 3 }, isfinite = { 1 }, isinf = { 1 }, isnan = { 1 },
		lerp = { 0, 10, 0.25 }, normalize = { 5, 0, 10 },
		remap = { 5, 0, 10, 0, 100 }, round = { 2.5 }, saturate = { 0.5 },
		sign = { -3 }, wrap = { 11, 0, 10 },
	}
	if math_tbl then
		for _, name in ipairs(math_keys) do
			local f = math_tbl[name]
			local args = math_call_args[name]
			if type(f) == "function" and args then
				local ok = pcall(f, unpack(args))
				if ok then
					local ms = measure_call_args(f, args)
					local baseline = baselines[#args] or noop2_ms
					add(string.format("math.%s: args=%d raw=%.1f ns/call, net=%.1f ns/call", name, #args, ns_per_call(ms), ns_per_call(ms - baseline)))
				else
					add(string.format("math.%s: timing skipped (sample args failed)", name))
				end
			end
		end
	end

	return table.concat(lines, "\n")
end

local function make_movable(frame)
	frame:SetMovable(true)
	frame:EnableMouse(true)
	frame:RegisterForDrag("LeftButton")
	frame:SetClampedToScreen(true)
	frame:SetScript("OnDragStart", function(self)
		self:StartMoving()
	end)
	frame:SetScript("OnDragStop", function(self)
		self:StopMovingOrSizing()
	end)
end

local function show_frame(text)
	if not CreateFrame then
		return
	end
	local frame = WowccBenchFrame
	if frame then
		frame.edit:SetText(text)
		frame.edit:SetCursorPosition(0)
		frame:Show()
		return
	end
	frame = CreateFrame("Frame", "WowccBenchFrame", UIParent, "BasicFrameTemplateWithInset")
	frame:SetSize(980, 380)
	frame:SetPoint("CENTER")
	make_movable(frame)
	if frame.TitleText then
		frame.TitleText:SetText("WowccBench — /wowccbench [dump|maps|lists] | drag | click text + Ctrl+A/Ctrl+C")
	end
	local edit = CreateFrame("EditBox", nil, frame)
	edit:SetMultiLine(true)
	edit:SetAutoFocus(false)
	edit:SetFontObject(ChatFontNormal)
	edit:SetSize(940, 288)
	edit:SetPoint("TOPLEFT", 20, -38)
	edit:SetPoint("BOTTOMRIGHT", -20, 50)
	edit:SetTextColor(1, 1, 1)
	edit:SetText(text)
	edit:SetCursorPosition(0)
	edit:EnableMouse(true)
	edit:SetScript("OnEscapePressed", function(self)
		self:ClearFocus()
	end)
	frame.edit = edit
	local button = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
	button:SetSize(170, 24)
	button:SetPoint("BOTTOMRIGHT", -20, 14)
	button:SetText("Relaunch Benchmark")
	button:SetScript("OnClick", function()
		local _, new_text = run_benchmark()
		show_frame(new_text)
	end)
	frame.button = button
	local map_toggle = CreateFrame("CheckButton", "WowccBenchMapToggle", frame, "ChatConfigCheckButtonTemplate")
	map_toggle:SetSize(26, 26)
	map_toggle:SetPoint("BOTTOMLEFT", 20, 12)
	map_toggle:SetChecked(map_bench_enabled)
	local map_toggle_text = map_toggle.Text or (type(getglobal) == "function" and getglobal("WowccBenchMapToggleText"))
	if map_toggle_text then
		map_toggle_text:SetText("Map benchmarks (slow)")
	end
	map_toggle:SetScript("OnClick", function(self)
		map_bench_enabled = self:GetChecked() and true or false
		print("[WowccBench] map benchmarks " .. (map_bench_enabled and "enabled" or "disabled"))
	end)
	frame.map_toggle = map_toggle
	local list_toggle = CreateFrame("CheckButton", "WowccBenchListToggle", frame, "ChatConfigCheckButtonTemplate")
	list_toggle:SetSize(26, 26)
	list_toggle:SetPoint("BOTTOMLEFT", 230, 12)
	list_toggle:SetChecked(list_bench_enabled)
	local list_toggle_text = list_toggle.Text or (type(getglobal) == "function" and getglobal("WowccBenchListToggleText"))
	if list_toggle_text then
		list_toggle_text:SetText("List benchmark (slow)")
	end
	list_toggle:SetScript("OnClick", function(self)
		list_bench_enabled = self:GetChecked() and true or false
		print("[WowccBench] list benchmark " .. (list_bench_enabled and "enabled" or "disabled"))
	end)
	frame.list_toggle = list_toggle
	frame:Show()
end

SLASH_WOWCCBENCH1 = "/wowccbench"
SlashCmdList["WOWCCBENCH"] = function(msg)
	local cmd = string.lower(msg or "")
	if string.find(cmd, "dump", 1, true) == 1 or string.find(cmd, "probe", 1, true) == 1 or string.find(cmd, "caps", 1, true) == 1 then
		local text = build_capability_dump()
		show_frame(text)
		if DEFAULT_CHAT_FRAME then
			DEFAULT_CHAT_FRAME:AddMessage("|cff00ffff[WowccBench]|r bit/math capability dump ready; copy text from window")
		end
		print("[WowccBench] bit/math capability dump ready")
		return
	end
	if cmd == "map" or cmd == "maps" or cmd == "map on" or cmd == "maps on" or cmd == "map off" or cmd == "maps off" then
		if string.find(cmd, "on", 1, true) then
			map_bench_enabled = true
		elseif string.find(cmd, "off", 1, true) then
			map_bench_enabled = false
		else
			map_bench_enabled = not map_bench_enabled
		end
		if WowccBenchFrame and WowccBenchFrame.map_toggle then
			WowccBenchFrame.map_toggle:SetChecked(map_bench_enabled)
		end
		print("[WowccBench] map benchmarks " .. (map_bench_enabled and "enabled" or "disabled"))
	elseif cmd == "list" or cmd == "lists" or cmd == "list on" or cmd == "lists on" or cmd == "list off" or cmd == "lists off" then
		if string.find(cmd, "on", 1, true) then
			list_bench_enabled = true
		elseif string.find(cmd, "off", 1, true) then
			list_bench_enabled = false
		else
			list_bench_enabled = not list_bench_enabled
		end
		if WowccBenchFrame and WowccBenchFrame.list_toggle then
			WowccBenchFrame.list_toggle:SetChecked(list_bench_enabled)
		end
		print("[WowccBench] list benchmark " .. (list_bench_enabled and "enabled" or "disabled"))
	end
	local _, text = run_benchmark()
	show_frame(text)
end
