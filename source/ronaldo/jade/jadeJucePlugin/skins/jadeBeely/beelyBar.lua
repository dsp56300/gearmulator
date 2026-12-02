-- jadeBeely editor: bars and faders follow the pointer.
--
-- The tone mod depth bars (.dbar) are knob elements drawn as bars. A knob drag moves the value by the
-- distance dragged, at the knob's speed, so the fill runs ahead of or behind the
-- pointer. Here a press sets the value under the pointer and the drag keeps it
-- there; the knob's own drag is off (drag: none in the RCSS), it still takes the
-- wheel, a double click and the context menu. Escape puts the value back.
--
-- The value goes in through the element's "value" attribute, so a bar sets its
-- parameter through its binding.

local BARS = { { sel = ".dbar", vertical = false } }

local g_drag = nil

local function absPos(e)
	local x, y, n, d = 0, 0, e, 0
	while n and d < 40 do
		x = x + (n.offset_left or 0); y = y + (n.offset_top or 0)
		n = n.offset_parent; d = d + 1
	end
	return x, y
end

-- the value at the pointer: the fill spans the bar inside its border
local function valueAt(d, mx, my)
	local x, y = absPos(d.el)
	local frac
	if d.vertical then
		local h = math.max(1, d.el.client_height or 1)
		frac = 1 - (my - y - (d.el.client_top or 0)) / h
	else
		local w = math.max(1, d.el.client_width or 1)
		frac = (mx - x - (d.el.client_left or 0)) / w
	end
	frac = math.max(0, math.min(1, frac))
	local lo = tonumber(d.el:GetAttribute("min")) or 0
	local hi = tonumber(d.el:GetAttribute("max")) or 127
	return math.floor(lo + frac * (hi - lo) + 0.5)
end

local function setValue(el, v)
	if tonumber(el:GetAttribute("value")) ~= v then el:SetAttribute("value", tostring(v)) end
end

local function setup(el, vertical)
	el:AddEventListener("mousedown", function(ev)
		if ev.parameters.button ~= 0 then return end
		g_drag = { el = el, vertical = vertical, start = tonumber(el:GetAttribute("value")) or 0 }
		setValue(el, valueAt(g_drag, ev.parameters.mouse_x, ev.parameters.mouse_y))
	end)
end

document:AddEventListener("load", function()
	for _, b in ipairs(BARS) do
		local all = document:QuerySelectorAll(b.sel)
		for i = 1, #all do setup(all[i], b.vertical) end
	end
	document:AddEventListener("mousemove", function(ev)
		local d = g_drag
		if not d then return end
		setValue(d.el, valueAt(d, ev.parameters.mouse_x, ev.parameters.mouse_y))
	end)
	document:AddEventListener("mouseup", function() g_drag = nil end)
	document:AddEventListener("keydown", function(ev)
		local d = g_drag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		setValue(d.el, d.start)
		g_drag = nil
		ev:StopPropagation()
	end)
end)
