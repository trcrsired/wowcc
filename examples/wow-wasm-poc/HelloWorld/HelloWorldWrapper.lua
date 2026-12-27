local addon_name, ns = ...

local function u32(x)
	if x < 0 then
		return x + 4294967296
	end
	return x % 4294967296
end

-- Host implementation of the WASI snapshot_preview1 `fd_write` syscall.
-- The module's linear memory is only available after instantiate() returns,
-- so the caller supplies a getter for it.
local function make_wasi_imports(get_memory, on_output)
	local function fd_write(fd, iovs, iovs_len, nwritten)
		local mem = get_memory()
		if not mem then
			return 8 -- WASI EBADF (no memory available yet)
		end
		fd = u32(fd)
		iovs = u32(iovs)
		iovs_len = u32(iovs_len)
		nwritten = u32(nwritten)
		if fd ~= 1 and fd ~= 2 then
			if nwritten ~= 0 then
				mem.write32(nwritten, 0)
			end
			return 8 -- WASI EBADF
		end
		local total = 0
		local pieces = {}
		for i = 0, iovs_len - 1 do
			local entry = iovs + i * 8
			local buf = u32(mem.read32(entry))
			local len = u32(mem.read32(entry + 4))
			if len > 0 then
				local bytes = mem.read_bytes(buf, len)
				for j = 1, len do
					pieces[#pieces + 1] = string.char(bytes[j])
				end
				total = total + len
			end
		end
		if nwritten ~= 0 then
			mem.write32(nwritten, total)
		end
		if total > 0 and on_output then
			on_output(table.concat(pieces), fd)
		end
		return 0 -- WASI success
	end

	return {
		wasi_snapshot_preview1 = {
			fd_write = fd_write,
		},
	}
end

local function print_to_chat(text)
	if DEFAULT_CHAT_FRAME then
		for line in (text .. "\n"):gmatch("(.-)\n") do
			if line ~= "" then
				DEFAULT_CHAT_FRAME:AddMessage(line)
			end
		end
	else
		print(text)
	end
end

local function run_helloworld()
	local module = ns.wasm2lua and ns.wasm2lua.HelloWorld
	assert(module, "HelloWorldModule.lua did not register ns.wasm2lua.HelloWorld")

	local instance
	local mem
	local imports = make_wasi_imports(function()
		return mem
	end, function(text)
		print_to_chat(text)
	end)
	instance = module.instantiate(imports)
	mem = instance.exports.memory
	instance.exports._start()
end

SLASH_HELLOWORLD1 = "/helloworld"
SlashCmdList["HELLOWORLD"] = function()
	local ok, err = pcall(run_helloworld)
	if not ok then
		print_to_chat("HelloWorld error: " .. tostring(err))
	end
end
