-- Voice numbers and mask bits follow the controller's zero-based part numbers.
local count, primary, linked = 6, 0, 0
local solo, restore, before, swallow
local tabs, power, tip = {}, {}, nil
local source, target, pending, actions
local function el(id) return document:GetElementById(id) end
local function status(v) return "Voice" .. (v + 1) .. "Status" end
local function available(v) return v and v >= 0 and v < count end
local function mask()
	local m = 0
	for v = 0, count - 1 do
		if params.get(status(v), 0) > 0 then m = m | (1 << v) end
	end
	return m
end

local function style()
	for v = 0, 5 do
		tabs[v]:SetClass("voiceSecondary", (linked & (1 << v)) ~= 0)
		power[v]:SetClass("soloed", solo == v)
	end
end

local function link(bits)
	linked = bits & ((1 << count) - 1) & ~(1 << primary)
	soniq.linkVoices(linked)
	style()
end

local function selectTab(v, e)
	if not available(v) then e:StopPropagation(); return end
	if (e.parameters.shift_key or 0) ~= 0 then
		e:StopPropagation()
		link(linked ~ (1 << v))
	else
		primary = v
		link(0)
		soniq.selectVoice(v)
	end
end

-- Capture the switch state before its normal toggle. A double-click replaces
-- both clicks, and switching solo voices preserves the first restore mask.
local function powerClick(v, e)
	if not available(v) or swallow == v then
		swallow = nil
		e:StopPropagation()
		return
	end
	before = {voice=v, solo=solo, restore=restore, mask=mask()}
	solo = nil
	style()
end

local function doubleClick(v, e)
	if (e.parameters.button or 0) ~= 0 then return end
	e:StopPropagation()
	if not available(v) then return end
	local current = mask()
	if before and before.voice == v then
		solo, restore, current = before.solo, before.restore, before.mask
	end
	before, swallow = nil, v
	if solo == v then
		solo = nil
	else
		if not solo then restore = current end
		solo = v
	end
	local desired = solo and (1 << solo) or restore
	for i = 0, count - 1 do
		local value = (desired >> i) & 1
		if params.get(status(i), 0) ~= value then params.set(status(i), value, 0) end
	end
	style()
end

local function contextMenu(v, e)
	local p = e.parameters
	if not available(v) or not (p.button == 1 or (soniq.ctrlClickMenu and (p.ctrl_key or 0) ~= 0)) then return end
	e:StopPropagation()
	local n = v + 1
	actions = {
		function() soniq.initVoice(v) end, false,
		function() soniq.copyVoice(v) end,
		function() soniq.pasteVoice(v) end
	}
	soniq.menu(p.mouse_x, p.mouse_y, {"Init Voice "..n, "", "Copy Voice "..n, "Paste to Voice "..n},
		soniq.hasClipboard() and 0 or 4)
end

-- Contiguous voice sections, by parameter page.
local sections = {
	{"Wave",7,10}, {"Mod Mixer",6,6}, {"Pitch",11,12}, {"Filters",13,14},
	{"Output",15,17}, {"LFO",18,19}, {"Env 1",20,22}, {"Env 2",23,25}, {"Env 3",26,28}
}

local function copyMenu(drop)
	local a, b = drop.source, drop.target
	if not available(a) or not available(b) then return end
	local labels = {"Copy Entire Voice", ""}
	actions = {function() soniq.copyVoice(a, b) end, false}
	for i, section in ipairs(sections) do
		labels[i+2] = "Copy " .. section[1]
		actions[i+2] = function() soniq.copyVoice(a, b, section[2], section[3]) end
	end
	soniq.menu(drop.x, drop.y, labels)
end

local function hideTip()
	if target then tabs[target]:SetClass("copyTarget", false) end
	target = nil
	tip.style.display = "none"
end

local function endDrag()
	source = nil
	hideTip()
end

local function bindDrag(tab, v)
	tab:AddEventListener("dragstart", function()
		if available(v) then source = v end
	end)
	tab:AddEventListener("dragover", function()
		if not available(source) or not available(v) or source == v then return end
		hideTip()
		target = v
		tab:SetClass("copyTarget", true)
		tip.inner_rml = "Copy Voice " .. (source+1) .. " into Voice " .. (v+1)
		local x, y = 0, 0
		local node = tab
		while node do
			x, y = x + node.offset_left, y + node.offset_top
			node = node.offset_parent
		end
		tip.style.left = (x + tab.offset_width / 2) .. "px"
		tip.style.top = (y + tab.offset_height) .. "px"
		tip.style.display = "block"
	end)
	tab:AddEventListener("dragout", hideTip)
	tab:AddEventListener("dragdrop", function(e)
		if available(source) and available(v) and source ~= v then
			-- Open the menu after RML has removed the drag clone.
			pending = {source=source, target=v, x=e.parameters.mouse_x, y=e.parameters.mouse_y}
			controls.requestFrame()
		end
		endDrag()
	end)
	tab:AddEventListener("dragend", endDrag)
end

-- Left, Right and Both as the soniq.patchSelect() mask.
local patchMask = {2, 1, 3}

-- A left click holds a key while the button is down. A right click (Ctrl-click
-- on macOS) latches it, so the voice power buttons edit that state's voices.
-- A latched key is released by a right or left click on it, or by latching another.
-- Keys that arrive as MIDI CC 70 show as latched until the CC releases them.
local function patchKeys()
	local held, keys, latched, sent = {}, {}, nil, 0
	local function update()
		local m = held[3] and 3 or (held[1] and 2 or 0) + (held[2] and 1 or 0)
		if m == 0 and latched then m = patchMask[latched] end
		if m ~= sent then
			sent = m
			soniq.patchSelect(m)
		end
	end
	local function show(i)
		latched = i
		for k = 1, 3 do keys[k]:SetClass("latched", k == latched) end
	end
	local function latch(i)
		show(i)
		update()
	end
	-- The held keys as a mask. One that was not sent from here came in as MIDI.
	function patchKeysChanged(m)
		if m == sent then return end
		sent = m
		local key
		for i = 1, 3 do if patchMask[i] == m then key = i end end
		show(key)
	end
	local function hold(i, down)
		if held[i] == down then return end
		held[i] = down
		update()
	end
	for i, name in ipairs({"Left","Right","Both"}) do
		local key = el("hwBtnPatchSelect"..name)
		keys[i], held[i] = key, false
		key:AddEventListener("mousedown", function(e)
			local p = e.parameters
			local menu = p.button == 1 or (soniq.ctrlClickMenu and (p.ctrl_key or 0) ~= 0)
			if menu or latched == i then
				e:StopPropagation()
				latch(latched ~= i and i or nil)
			elseif (p.button or 0) == 0 then
				hold(i, true)
			end
		end)
		key:AddEventListener("mouseup", function() hold(i, false) end)
		key:AddEventListener("mouseout", function() hold(i, false) end)
	end
end

function setupVoices()
	patchKeys()
	primary = params.getCurrentPart()
	tip = el("voiceDragTip")
	for v = 0, 5 do
		local tab, button = el("voiceSel"..v), el("voicePower"..v)
		tabs[v], power[v] = tab, button
		tab:AddEventListener("mousedown", function(e) contextMenu(v, e) end)
		bindDrag(tab, v)
		params.onChange(status(v), function()
			if solo and mask() ~= (1 << solo) then solo = nil; style() end
		end, 0)
	end
	-- Run before the tab group and parameter-bound switches handle the click.
	-- Capture at the document so the skin can place each switch independently.
	for _, eventName in ipairs({"click", "dblclick"}) do
		document:AddEventListener(eventName, function(e)
			local node = e.target_element
			while node do
				local id = node.id or ""
				local v = tonumber(id:match("^voicePower(%d+)$"))
				if v then
					if eventName == "click" then powerClick(v, e) else doubleClick(v, e) end
					return
				end
				v = tonumber(id:match("^voiceSel(%d+)$"))
				if v and eventName == "click" then selectTab(v, e); return end
				node = node.parent_node
			end
		end, true)
	end
	document:AddEventListener("keydown", function(e)
		if source and e.parameters.key_identifier == rmlui.key_identifier.ESCAPE then
			e:StopPropagation()
			endDrag()
		end
	end, true)
end

function voiceChanged(part)
	if primary ~= part then
		primary = part
		link(0)
	end
end

function voicesLoaded(n)
	count = n
	solo, before, swallow, actions, pending = nil, nil, nil, nil, nil
	endDrag()
	voiceChanged(params.getCurrentPart())
	link(linked)
end

function voiceFrame()
	local i = soniq.menuChoice()
	if actions and actions[i] then
		local action = actions[i]
		actions = nil
		action()
	end
	if pending then copyMenu(pending); pending = nil end
end
