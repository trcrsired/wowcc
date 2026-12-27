local addon_name, ns = ...

local function bytes_to_string(mem, addr, len)
	local bytes = mem.read_bytes(addr, len)
	local chars = {}
	for i = 1, len do
		chars[i] = string.char(bytes[i])
	end
	return table.concat(chars)
end

local function run_self_test()
	local results = {}
	local ok, err = pcall(function()
		local module = ns.wasm2lua and ns.wasm2lua.HelloCpp
		assert(module, "HelloCppModule.lua did not register ns.wasm2lua.HelloCpp")
		local instance = module.instantiate({})
		local e = instance.exports
		local mem = e.memory

		local hello = e.hello(5)
		assert(hello == 22, "hello(5) returned " .. tostring(hello))
		results[#results + 1] = "hello(5) = " .. tostring(hello)

		local csum = e.checksum(12345)
		results[#results + 1] = "checksum(12345) = " .. tostring(csum)

		local msg = bytes_to_string(mem, e.message_ptr(), e.message_len())
		assert(msg == "Hello from C++ via wasm -> wowcc -> WoW Lua!", "message mismatch: " .. msg)
		results[#results + 1] = "message = " .. msg

		local old_pages = mem.grow(1)
		assert(old_pages == 2, "grow returned " .. tostring(old_pages))
		local base = old_pages * 65536
		mem.write32(base, 10)
		mem.write32(base + 4, 20)
		mem.write32(base + 8, 30)
		mem.write32(base + 12, 40)
		local sum = e.sum_i32(base, 4)
		assert(sum == 100, "sum_i32 returned " .. tostring(sum))
		results[#results + 1] = "linear memory sum_i32 = " .. tostring(sum)
		results[#results + 1] = "C++ -> wasm -> Lua pipeline OK"
	end)

	if not ok then
		results[#results + 1] = "ERROR: " .. tostring(err)
	end

	local text = table.concat(results, "\n")
	if DEFAULT_CHAT_FRAME then
		for _, line in ipairs(results) do
			DEFAULT_CHAT_FRAME:AddMessage("|cff00ff00[HelloCpp]|r " .. line)
		end
	end
	print("[HelloCpp] " .. table.concat(results, " | "))
	return ok, text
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
	local frame = HelloCppFrame
	if frame then
		frame.text:SetText(text)
		frame:Show()
		return
	end
	frame = CreateFrame("Frame", "HelloCppFrame", UIParent, "BasicFrameTemplateWithInset")
	frame:SetSize(640, 220)
	frame:SetPoint("CENTER")
	make_movable(frame)
	if frame.TitleText then
		frame.TitleText:SetText("HelloCpp (C++ -> wasm -> Lua) — drag to move")
	end
	local fs = frame:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
	fs:SetPoint("TOPLEFT", 16, -36)
	fs:SetPoint("BOTTOMRIGHT", -16, 46)
	fs:SetJustifyH("LEFT")
	fs:SetText(text)
	local button = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
	button:SetSize(120, 24)
	button:SetPoint("BOTTOMRIGHT", -16, 14)
	button:SetText("Relaunch")
	button:SetScript("OnClick", function()
		local _, new_text = run_self_test()
		show_frame(new_text)
	end)
	frame.text = fs
	frame.button = button
	frame:Show()
end

SLASH_HELLOCPP1 = "/hellocpp"
SlashCmdList["HELLOCPP"] = function()
	local _, text = run_self_test()
	show_frame(text)
end
