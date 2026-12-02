-- jadeBeely editor: the EFFECTS routing chains.
--
-- Group A runs Distortion, Phaser, Spectrum and Enhancer in one of 24 orders,
-- group B Chorus, Delay and Reverb in one of 6; the order is a single enum
-- parameter each (PatchGroupASequence / PatchGroupBSequence). The blocks rtA0-3 /
-- rtB0-2 are placed in the slots that order gives them, and dragging a block to
-- another slot writes the order that results back to the parameter. While a block
-- is dragged the others slide to where the drop would put them, rtGhost<group>
-- outlines the slot it would land in, and the header hint shows the order.
--
-- The on/off switches belong to the slots, not to the effects: PatchGroupABlock1Sw
-- is whichever effect runs first. An effect's switches (fxsw), its dimmed panel and
-- block (fxblk) and its slot label (fxslot) follow its slot in the current order,
-- and a reorder made here moves the switch values along with the effects.

-- the parameters' value lists, as block orders (block = index in the group);
-- each order keeps its text as .text
local function parse(list, letters)
	local out = {}
	for i, s in ipairs(list) do
		local order = {}
		for c in s:gmatch("%a") do order[#order + 1] = letters[c] end
		order.text = s
		out[i] = order
	end
	return out
end

local GROUPS = {
	A = {
		param = "PatchGroupASequence",
		blocks = 4,
		orders = parse({
			"D > P > S > E", "D > P > E > S", "D > S > E > P", "D > S > P > E", "D > E > P > S", "D > E > S > P",
			"P > D > S > E", "P > D > E > S", "P > S > E > D", "P > S > D > E", "P > E > D > S", "P > E > S > D",
			"S > P > D > E", "S > P > E > D", "S > D > E > P", "S > D > P > E", "S > E > P > D", "S > E > D > P",
			"E > P > S > D", "E > P > D > S", "E > S > D > P", "E > S > P > D", "E > D > P > S", "E > D > S > P",
		}, { D = 0, P = 1, S = 2, E = 3 }),
	},
	B = {
		param = "PatchGroupBSequence",
		blocks = 3,
		orders = parse({ "C > D > R", "C > R > D", "D > C > R", "D > R > C", "R > C > D", "R > D > C" }, { C = 0, D = 1, R = 2 }),
	},
}

local BLOCK_W, PITCH = 470, 560   -- dp, keep in step with .rtBlock / .rtArrowN

local function swParam(name, slot) return "PatchGroup" .. name .. "Block" .. slot .. "Sw" end

local function currentOrder(g)
	local v = params.get(g.param) or 0
	return g.orders[v + 1] or g.orders[1]
end

-- put the blocks in their slots for an order, all but the one being dragged
local function placeOrder(name, order, except)
	for slot, block in ipairs(order) do
		if block ~= except then
			local el = document:GetElementById("rt" .. name .. block)
			if el then el.style.left = string.format("%ddp", (slot - 1) * PITCH) end
		end
	end
end

local function place(name)
	placeOrder(name, currentOrder(GROUPS[name]))
end

local function slotOf(order, block)
	for slot, b in ipairs(order) do if b == block then return slot end end
	return 1
end

-- every effect's switches, panel and slot label after its slot's switch
local function updateSwitches(name)
	local g = GROUPS[name]
	local order = currentOrder(g)
	for block = 0, g.blocks - 1 do
		local slot = slotOf(order, block)
		local on = (params.get(swParam(name, slot)) or 0) ~= 0
		for _, e in ipairs(g.sws[block] or {}) do e:SetClass("on", on) end
		for _, e in ipairs(g.blks[block] or {}) do e:SetClass("off", not on) end
		for _, e in ipairs(g.slots[block] or {}) do e.inner_rml = name .. slot end
	end
end

-- the elements tagged fxsw / fxblk / fxslot = "<group><effect>"
local function collect(selector, attr)
	local out = { A = {}, B = {} }
	local all = document:QuerySelectorAll(selector)
	for i = 1, #all do
		local tag = all[i]:GetAttribute(attr)
		if tag then
			local name, block = string.sub(tag, 1, 1), tonumber(string.sub(tag, 2))
			if out[name] and block then
				out[name][block] = out[name][block] or {}
				table.insert(out[name][block], all[i])
			end
		end
	end
	return out
end

-- the order a drop at slot would give
local function orderWith(g, block, slot)
	local order = {}
	for _, b in ipairs(currentOrder(g)) do
		if b ~= block then order[#order + 1] = b end
	end
	table.insert(order, math.max(1, math.min(slot, g.blocks)), block)
	return order
end

local function orderIndex(g, order)
	for i, o in ipairs(g.orders) do
		local same = true
		for k = 1, #o do
			if o[k] ~= order[k] then same = false; break end
		end
		if same then return i - 1 end
	end
	return nil
end

-- during a drag: the drop slot outlined and the resulting order in the header;
-- without a slot both go away
local HINT = ""
local function showPreview(name, slot, order)
	local ghost = document:GetElementById("rtGhost" .. name)
	if ghost then
		ghost:SetClass("on", slot ~= nil)
		if slot then ghost.style.left = string.format("%ddp", (slot - 1) * PITCH) end
	end
	local hint = document:GetElementById("rtHint")
	if hint then
		local idx = order and orderIndex(GROUPS[name], order)
		local text = idx and GROUPS[name].orders[idx + 1].text
		hint.inner_rml = text and ("ORDER  " .. text) or HINT
	end
end

local g_drag = nil

local function setupGroup(name)
	local g = GROUPS[name]
	for block = 0, g.blocks - 1 do
		local el = document:GetElementById("rt" .. name .. block)
		if el then
			el:AddEventListener("mousedown", function(ev)
				if ev.parameters.button ~= 0 then return end
				-- the on/off switch inside the block is a click, not a drag
				local t = ev.target_element
				if t and t:IsClassSet("sw") then return end
				local px = el.offset_width or 0
				if px < 4 then return end
				local order = currentOrder(g)
				local slot = 1
				for i, b in ipairs(order) do if b == block then slot = i end end
				g_drag = { name = name, block = block, el = el, x0 = ev.parameters.mouse_x,
				           left = (slot - 1) * PITCH, ratio = px / BLOCK_W }
				el:SetClass("dragging", true)
				ev:StopPropagation()
			end)
		end
	end
	-- a switch toggles the slot its effect is in
	for block = 0, g.blocks - 1 do
		for _, e in ipairs(g.sws[block] or {}) do
			e:AddEventListener("click", function(ev)
				local p = swParam(name, slotOf(currentOrder(g), block))
				params.set(p, (params.get(p) or 0) ~= 0 and 0 or 1)
				ev:StopPropagation()
			end)
		end
	end
	params.onChange(g.param, function() place(name); updateSwitches(name) end)
	for slot = 1, g.blocks do
		params.onChange(swParam(name, slot), function() updateSwitches(name) end)
	end
	place(name)
	updateSwitches(name)
end

local function dragMove(ev)
	local d = g_drag
	if not d then return end
	local dx = (ev.parameters.mouse_x - d.x0) / d.ratio
	local g = GROUPS[d.name]
	local left = math.max(0, math.min((g.blocks - 1) * PITCH, d.left + dx))
	d.el.style.left = string.format("%ddp", math.floor(left))
	d.cur = left
	-- the others make room where the drop would put the block
	local slot = math.floor(left / PITCH + 0.5) + 1
	if slot ~= d.slot then
		d.slot = slot
		local order = orderWith(g, d.block, slot)
		placeOrder(d.name, order, d.block)
		showPreview(d.name, slot, order)
	end
end

local function dragEnd()
	local d = g_drag
	if not d then return end
	g_drag = nil
	d.el:SetClass("dragging", false)
	local g = GROUPS[d.name]
	if not d.cur then place(d.name); showPreview(d.name, nil, nil); return end

	showPreview(d.name, nil, nil)
	local slot = math.floor(d.cur / PITCH + 0.5) + 1
	local order = orderWith(g, d.block, slot)
	local idx = orderIndex(g, order)
	if idx and idx ~= params.get(g.param) then
		-- each effect keeps its on/off state: its slot's switch moves with it
		local before = currentOrder(g)
		local state = {}
		for block = 0, g.blocks - 1 do
			state[block] = params.get(swParam(d.name, slotOf(before, block))) or 0
		end
		params.set(g.param, idx)
		for block = 0, g.blocks - 1 do
			local p = swParam(d.name, slotOf(order, block))
			if params.get(p) ~= state[block] then params.set(p, state[block]) end
		end
	end
	place(d.name)
end

document:AddEventListener("load", function()
	local sws, blks, slots = collect(".sw", "fxsw"), collect("div", "fxblk"), collect(".slot", "fxslot")
	for name, g in pairs(GROUPS) do
		g.sws, g.blks, g.slots = sws[name], blks[name], slots[name]
	end
	setupGroup("A")
	setupGroup("B")
	document:AddEventListener("mousemove", function(ev) dragMove(ev) end)
	document:AddEventListener("mouseup", function() dragEnd() end)
	-- Escape cancels a reorder: the blocks go back, the order stays
	document:AddEventListener("keydown", function(ev)
		local d = g_drag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		g_drag = nil
		d.el:SetClass("dragging", false)
		showPreview(d.name, nil, nil)
		place(d.name)
		ev:StopPropagation()
	end)
end)
