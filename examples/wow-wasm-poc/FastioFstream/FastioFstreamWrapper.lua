local addon_name, ns = ...

-- Pseudo filesystem database persisted by WoW through SavedVariables
-- (see `## SavedVariables: WowccFstreamDB` in FastioFstream.toc).
local db = WowccFstreamDB
if type(db) ~= "table" then
	db = {}
	WowccFstreamDB = db
end
if type(db.files) ~= "table" then
	db.files = {}
end

local WASI_ESUCCESS = 0
local WASI_EBADF = 8
local WASI_EEXIST = 20
local WASI_EINVAL = 28
local WASI_ENOENT = 44
local WASI_ENOTSUP = 58

local WASI_FILETYPE_CHARACTER_DEVICE = 2
local WASI_FILETYPE_DIRECTORY = 3
local WASI_FILETYPE_REGULAR_FILE = 4

local WASI_OFLAGS_CREAT = 1
local WASI_OFLAGS_DIRECTORY = 2
local WASI_OFLAGS_EXCL = 4
local WASI_OFLAGS_TRUNC = 8

local WASI_FDFLAGS_APPEND = 1

local function flag_set(value, bit)
	return math.floor(value / bit) % 2 == 1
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

local function unix_seconds()
	if type(time) == "function" then
		return time()
	end
	if type(os) == "table" and type(os.time) == "function" then
		return os.time()
	end
	return 0
end

local function monotonic_ms()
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

local function write_i64_split(mem, ptr, lo, hi)
	mem.write32(ptr, u32(lo))
	mem.write32(ptr + 4, u32(hi))
end

local function read_mem_string(mem, ptr, len)
	if len <= 0 then
		return ""
	end
	local bytes = mem.read_bytes(ptr, len)
	local chars = {}
	for i = 1, len do
		chars[i] = string.char(bytes[i])
	end
	return table.concat(chars)
end

local function read_mem_cstring(mem, ptr)
	local chars = {}
	local i = 0
	while true do
		local b = mem.read8(ptr + i)
		if b == 0 then
			break
		end
		chars[#chars + 1] = string.char(b)
		i = i + 1
	end
	return table.concat(chars)
end

local function write_mem_string(mem, ptr, text)
	for i = 1, #text do
		mem.write8(ptr + i - 1, string.byte(text, i))
	end
end

local function realtime_ns_parts(sec, nsec)
	-- Split sec * 1e9 exactly into (lo, hi) 32-bit halves without losing
	-- precision to doubles: 1e9 = 1953125 * 512.
	local x = sec * 1953125
	local lo = (x % 8388608) * 512 + nsec
	local hi = math.floor(x / 8388608)
	if lo >= 4294967296 then
		lo = lo - 4294967296
		hi = hi + 1
	end
	return u32(lo), u32(hi)
end

local function monotonic_ns_parts()
	local ns = monotonic_ms() * 1000000
	local lo = ns % 4294967296
	local hi = math.floor(ns / 4294967296)
	return u32(lo), u32(hi)
end

local function make_wasi_imports(get_memory, on_output, on_event)
	local fds = {}
	local next_fd = 4
	fds[0] = { kind = "stdin", flags = 0, pos = 0 }
	fds[1] = { kind = "stdout", flags = 0, pos = 0 }
	fds[2] = { kind = "stderr", flags = 0, pos = 0 }
	fds[3] = { kind = "preopen", path = ".", flags = 0, pos = 0 }
	local counts = {}
	local env = { "TZ=UTC", "LANG=C" }
	local env_buf_size = 0
	for i = 1, #env do
		env_buf_size = env_buf_size + #env[i] + 1
	end

	local function trace(name, result)
		if on_event then
			counts[name] = (counts[name] or 0) + 1
			if result ~= 0 then
				on_event(name, result)
			end
		end
	end

	local function fail(name, errno)
		trace(name, errno)
		return errno
	end

	local function ok(name)
		trace(name, 0)
		return WASI_ESUCCESS
	end

	local function get_fd(fd)
		return fds[u32(fd)]
	end

	local function read_iov_bytes(mem, iovs, iovs_len)
		local pieces = {}
		local total = 0
		for i = 0, iovs_len - 1 do
			local entry = iovs + i * 8
			local buf = u32(mem.read32(entry))
			local len = u32(mem.read32(entry + 4))
			if len > 0 then
				pieces[#pieces + 1] = read_mem_string(mem, buf, len)
				total = total + len
			end
		end
		return table.concat(pieces), total
	end

	local function environ_sizes_get(count_ptr, buf_size_ptr)
		local mem = get_memory()
		mem.write32(count_ptr, #env)
		mem.write32(buf_size_ptr, env_buf_size)
		return ok("environ_sizes_get")
	end

	local function environ_get(environ_ptr, buf_ptr)
		local mem = get_memory()
		local offset = 0
		for i = 1, #env do
			mem.write32(environ_ptr + (i - 1) * 4, buf_ptr + offset)
			write_mem_string(mem, buf_ptr + offset, env[i])
			mem.write8(buf_ptr + offset + #env[i], 0)
			offset = offset + #env[i] + 1
		end
		return ok("environ_get")
	end

	local function clock_time_get(clockid, precision_lo, precision_hi, time_ptr)
		local mem = get_memory()
		local id = u32(clockid)
		local lo, hi
		if id == 0 then
			lo, hi = realtime_ns_parts(unix_seconds(), 0)
		elseif id == 1 or id == 2 or id == 3 then
			lo, hi = monotonic_ns_parts()
		else
			return fail("clock_time_get", WASI_EINVAL)
		end
		write_i64_split(mem, time_ptr, lo, hi)
		return ok("clock_time_get")
	end

	local function fd_close(fd)
		local entry = get_fd(fd)
		if not entry then
			return fail("fd_close", WASI_EBADF)
		end
		if u32(fd) <= 3 then
			return ok("fd_close")
		end
		fds[u32(fd)] = nil
		return ok("fd_close")
	end

	local function fd_fdstat_get(fd, stat_ptr)
		local mem = get_memory()
		local nfd = u32(fd)
		local entry = get_fd(nfd)
		if not entry then
			return fail("fd_fdstat_get", WASI_EBADF)
		end
		local filetype
		if entry.kind == "preopen" then
			filetype = WASI_FILETYPE_DIRECTORY
		elseif entry.kind == "file" then
			filetype = WASI_FILETYPE_REGULAR_FILE
		else
			filetype = WASI_FILETYPE_CHARACTER_DEVICE
		end
		mem.write32(stat_ptr, 0)
		mem.write32(stat_ptr + 4, 0)
		mem.write32(stat_ptr + 8, 1073741823)
		mem.write32(stat_ptr + 12, 0)
		mem.write32(stat_ptr + 16, 1073741823)
		mem.write32(stat_ptr + 20, 0)
		mem.write8(stat_ptr, filetype)
		mem.write16(stat_ptr + 2, entry.flags or 0)
		return ok("fd_fdstat_get")
	end

	local function fd_fdstat_set_flags(fd, flags)
		local entry = get_fd(fd)
		if not entry then
			return fail("fd_fdstat_set_flags", WASI_EBADF)
		end
		entry.flags = u32(flags)
		return ok("fd_fdstat_set_flags")
	end

	local function fd_prestat_get(fd, prestat_ptr)
		local mem = get_memory()
		if u32(fd) ~= 3 then
			return fail("fd_prestat_get", WASI_EBADF)
		end
		mem.write32(prestat_ptr, 0)
		mem.write32(prestat_ptr + 4, 1)
		return ok("fd_prestat_get")
	end

	local function fd_prestat_dir_name(fd, path_ptr, path_len)
		local mem = get_memory()
		if u32(fd) ~= 3 then
			return fail("fd_prestat_dir_name", WASI_EBADF)
		end
		if u32(path_len) < 1 then
			return fail("fd_prestat_dir_name", WASI_EINVAL)
		end
		mem.write8(path_ptr, string.byte("."))
		return ok("fd_prestat_dir_name")
	end

	local function fd_read(fd, iovs, iovs_len, nread_ptr)
		local mem = get_memory()
		local nfd = u32(fd)
		local entry = get_fd(nfd)
		if not entry then
			return fail("fd_read", WASI_EBADF)
		end
		local total = 0
		if entry.kind == "file" then
			local data = db.files[entry.path] or ""
			local pos = entry.pos or 0
			for i = 0, u32(iovs_len) - 1 do
				local iov = u32(iovs) + i * 8
				local buf = u32(mem.read32(iov))
				local len = u32(mem.read32(iov + 4))
				if len > 0 and pos < #data then
					local avail = #data - pos
					local take = len < avail and len or avail
					for j = 1, take do
						mem.write8(buf + j - 1, string.byte(data, pos + j))
					end
					pos = pos + take
					total = total + take
				end
			end
			entry.pos = pos
		end
		mem.write32(nread_ptr, total)
		return ok("fd_read")
	end

	local function fd_seek(fd, offset_lo, offset_hi, whence, newoffset_ptr)
		local mem = get_memory()
		local entry = get_fd(fd)
		if not entry or entry.kind ~= "file" then
			return fail("fd_seek", WASI_EBADF)
		end
		local hi = u32(offset_hi)
		if hi >= 2147483648 then
			hi = hi - 4294967296
		end
		local offset = u32(offset_lo) + hi * 4294967296
		local base
		local w = u32(whence)
		if w == 0 then
			base = 0
		elseif w == 1 then
			base = entry.pos or 0
		elseif w == 2 then
			base = #(db.files[entry.path] or "")
		else
			return fail("fd_seek", WASI_EINVAL)
		end
		local newpos = base + offset
		if newpos < 0 then
			return fail("fd_seek", WASI_EINVAL)
		end
		entry.pos = newpos
		local lo = newpos % 4294967296
		local nhi = math.floor(newpos / 4294967296) % 4294967296
		write_i64_split(mem, newoffset_ptr, lo, nhi)
		return ok("fd_seek")
	end

	local function fd_write(fd, iovs, iovs_len, nwritten_ptr)
		local mem = get_memory()
		local nfd = u32(fd)
		local entry = get_fd(nfd)
		if not entry then
			return fail("fd_write", WASI_EBADF)
		end
		local text, total = read_iov_bytes(mem, u32(iovs), u32(iovs_len))
		if entry.kind == "stdout" or entry.kind == "stderr" then
			if total > 0 and on_output then
				on_output(text, nfd)
			end
		elseif entry.kind == "file" then
			local data = db.files[entry.path] or ""
			local pos = entry.pos or 0
			if flag_set(entry.flags or 0, WASI_FDFLAGS_APPEND) then
				pos = #data
			end
			if total > 0 then
				if pos <= #data then
					data = data:sub(1, pos) .. text .. data:sub(pos + #text + 1)
				else
					data = data .. string.rep("\0", pos - #data) .. text
				end
				db.files[entry.path] = data
				pos = pos + total
				entry.pos = pos
			end
		elseif entry.kind == "stdin" then
			return fail("fd_write", WASI_EBADF)
		elseif entry.kind == "preopen" then
			return fail("fd_write", WASI_EBADF)
		else
			return fail("fd_write", WASI_EBADF)
		end
		mem.write32(nwritten_ptr, total)
		return ok("fd_write")
	end

	local function path_open(dirfd, dirflags, path_ptr, path_len, oflags,
			rights_base_lo, rights_base_hi, rights_inheriting_lo, rights_inheriting_hi,
			fdflags, opened_fd_ptr)
		local mem = get_memory()
		local nfd = u32(dirfd)
		local dentry = get_fd(nfd)
		if not dentry or dentry.kind ~= "preopen" then
			return fail("path_open", WASI_EBADF)
		end
		if u32(dirflags) ~= 0 then
			-- No symlinks in the pseudo filesystem.
		end
		local path = read_mem_string(mem, u32(path_ptr), u32(path_len))
		if path == "" or path == "/" or path == "." then
			return fail("path_open", WASI_ENOENT)
		end
		local flags = u32(oflags)
		local exists = db.files[path] ~= nil
		if flag_set(flags, WASI_OFLAGS_CREAT) and flag_set(flags, WASI_OFLAGS_EXCL) and exists then
			return fail("path_open", WASI_EEXIST)
		end
		if not exists and not flag_set(flags, WASI_OFLAGS_CREAT) then
			return fail("path_open", WASI_ENOENT)
		end
		if flag_set(flags, WASI_OFLAGS_DIRECTORY) then
			return fail("path_open", WASI_ENOTSUP)
		end
		if not exists then
			db.files[path] = ""
		elseif flag_set(flags, WASI_OFLAGS_TRUNC) then
			db.files[path] = ""
		end
		local ffd = next_fd
		next_fd = next_fd + 1
		local pflags = u32(fdflags)
		local entry = { kind = "file", path = path, flags = pflags, pos = 0 }
		if flag_set(pflags, WASI_FDFLAGS_APPEND) then
			entry.pos = #db.files[path]
		end
		fds[ffd] = entry
		mem.write32(opened_fd_ptr, ffd)
		return ok("path_open")
	end

	local function proc_exit(code)
		trace("proc_exit", 0)
		error({ __wasi_proc_exit = u32(code) }, 0)
	end

	return {
		wasi_snapshot_preview1 = {
			environ_get = environ_get,
			environ_sizes_get = environ_sizes_get,
			clock_time_get = clock_time_get,
			fd_close = fd_close,
			fd_fdstat_get = fd_fdstat_get,
			fd_fdstat_set_flags = fd_fdstat_set_flags,
			fd_prestat_get = fd_prestat_get,
			fd_prestat_dir_name = fd_prestat_dir_name,
			fd_read = fd_read,
			fd_seek = fd_seek,
			fd_write = fd_write,
			path_open = path_open,
			proc_exit = proc_exit,
		},
	}, counts
end

local function run_program()
	local results = {}
	local stdout_parts = {}
	local stderr_parts = {}
	local events = {}
	local module = ns.wasm2lua and ns.wasm2lua.FastioFstream
	assert(module, "FastioFstreamModule.lua did not register ns.wasm2lua.FastioFstream")

	local instance
	local mem
	local imports, counts = make_wasi_imports(
		function()
			return mem
		end,
		function(text, fd)
			if fd == 2 then
				stderr_parts[#stderr_parts + 1] = text
			else
				stdout_parts[#stdout_parts + 1] = text
			end
		end,
		function(name, result)
			events[#events + 1] = string.format("%s -> %d", name, result)
		end)
	instance = module.instantiate(imports)
	mem = instance.exports.memory

	local exit_code = 0
	local error_text
	local ok, err = pcall(function()
		instance.exports._start()
	end)
	if not ok then
		if type(err) == "table" and err.__wasi_proc_exit ~= nil then
			exit_code = err.__wasi_proc_exit
		else
			error_text = tostring(err)
		end
	end

	results[#results + 1] = "WASI program: construct_fstream_from_syscall.cc"
	results[#results + 1] = "exit: " .. tostring(exit_code)
	if error_text then
		results[#results + 1] = "trap/error: " .. error_text
	end
	results[#results + 1] = "memory: " .. tostring(mem.len) .. " bytes"
	results[#results + 1] = "--- stdout ---"
	local stdout_text = table.concat(stdout_parts)
	for line in (stdout_text .. "\n"):gmatch("(.-)\n") do
		results[#results + 1] = line
	end
	if #stderr_parts > 0 then
		results[#results + 1] = "--- stderr ---"
		local stderr_text = table.concat(stderr_parts)
		for line in (stderr_text .. "\n"):gmatch("(.-)\n") do
			results[#results + 1] = line
		end
	end
	results[#results + 1] = "--- pseudo filesystem (WowccFstreamDB.files) ---"
	local names = {}
	for name in pairs(db.files) do
		names[#names + 1] = name
	end
	table.sort(names)
	if #names == 0 then
		results[#results + 1] = "(empty)"
	end
	for _, name in ipairs(names) do
		results[#results + 1] = string.format("[%s] (%d bytes)", name, #db.files[name])
		for line in (db.files[name] .. "\n"):gmatch("(.-)\n") do
			results[#results + 1] = "  " .. line
		end
	end
	if #events > 0 then
		results[#results + 1] = "--- nonzero syscall results ---"
		for _, event in ipairs(events) do
			results[#results + 1] = event
		end
	end
	local count_names = {}
	for name in pairs(counts) do
		count_names[#count_names + 1] = name
	end
	table.sort(count_names)
	local summary = {}
	for _, name in ipairs(count_names) do
		summary[#summary + 1] = name .. "=" .. tostring(counts[name])
	end
	if #summary > 0 then
		results[#results + 1] = "--- syscall counts ---"
		results[#results + 1] = table.concat(summary, " ")
	end
	return table.concat(results, "\n")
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
	local frame = FastioFstreamFrame
	if frame then
		frame.edit:SetText(text)
		frame:Show()
		return
	end
	frame = CreateFrame("Frame", "FastioFstreamFrame", UIParent, "BasicFrameTemplateWithInset")
	frame:SetSize(760, 480)
	frame:SetPoint("CENTER")
	make_movable(frame)
	if frame.TitleText then
		frame.TitleText:SetText("FastioFstream — /fastiofstream | drag | click text + Ctrl+A/Ctrl+C")
	end
	local edit = CreateFrame("EditBox", nil, frame)
	edit:SetMultiLine(true)
	edit:SetFontObject(ChatFontNormal)
	edit:SetPoint("TOPLEFT", 16, -36)
	edit:SetPoint("BOTTOMRIGHT", -16, 48)
	edit:SetAutoFocus(false)
	edit:SetText(text)
	edit:SetScript("OnEscapePressed", function(self)
		self:ClearFocus()
	end)
	frame.edit = edit
	local button = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
	button:SetSize(120, 24)
	button:SetPoint("BOTTOMRIGHT", -16, 14)
	button:SetText("Relaunch")
	button:SetScript("OnClick", function()
		show_frame(run_program())
	end)
	frame.button = button
	frame:Show()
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

SLASH_FASTIOFSTREAM1 = "/fastiofstream"
SlashCmdList["FASTIOFSTREAM"] = function()
	local ok, text = pcall(run_program)
	if not ok then
		text = "FastioFstream error: " .. tostring(text)
	end
	print_to_chat(text)
	show_frame(text)
end
