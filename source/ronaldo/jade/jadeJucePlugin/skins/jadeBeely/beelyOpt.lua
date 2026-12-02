-- jadeBeely editor: knobs next to buttons for a parameter's named values.
--
-- Some JD-990 parameters run a number range and then a few named values: tone
-- pan L50..R50 then RND, ALT-L, ALT-R, LFO delay 0..100 then REL. In
-- jadeBeelyEditor.rml such a knob carries
--   parammax   the last numeric value, so the knob covers only the numbers
--   numinit    the value a click on the knob starts from when nothing better is known
-- and sits in a .kOpt group with one radio button (valueOn) per named value.
--
-- While a named value is set the group gets .optOn, which dims the knob. A press
-- on the dimmed knob goes back to the numbers: to the last numeric value the knob
-- showed in this session, else numinit, and the drag goes on from there. The
-- press is caught on the group in the capture phase, before the knob takes the
-- value its drag starts from. A click on the named value's button that is already
-- selected goes back to the numbers too, at numinit (the parameter's default).

local g_last = {}   -- param -> last numeric value its knob showed

local function groupOf(el)
	local p = el.parent_node
	while p do
		if p:IsClassSet("kOpt") then return p end
		p = p.parent_node
	end
	return nil
end

local function setup(knob)
	local param = knob:GetAttribute("param")
	local max = tonumber(knob:GetAttribute("parammax"))
	local group = groupOf(knob)
	if not param or not max or not group then return end
	local init = tonumber(knob:GetAttribute("numinit")) or 0

	local function update()
		group:SetClass("optOn", (params.get(param) or 0) > max)
	end

	-- the knob also changes when the parameter does; a named value shows clamped
	-- to parammax, which is no value to come back to
	knob:AddEventListener("change", function(ev)
		local v = math.floor((tonumber(ev.parameters.value) or -1) + 0.5)
		if v >= 0 and v <= max and v == params.get(param) then g_last[param] = v end
	end)

	group:AddEventListener("mousedown", function(ev)
		local t = ev.target_element
		if ev.parameters.button ~= 0 or not t or t.tag_name ~= "knob" or t:GetAttribute("param") ~= param then return end
		if (params.get(param) or 0) <= max then return end
		-- the knob first, it reads its drag start right after this; the parameter
		-- follows the knob later
		local v = g_last[param] or init
		knob:SetAttribute("value", v)
		params.set(param, v)
	end, true)

	-- the button's own click keeps a selected radio button selected; whether it
	-- was selected has to be read at the press, before a click selects it
	local buttons = group:QuerySelectorAll("button")
	for i = 1, #buttons do
		local b = buttons[i]
		local on = tonumber(b:GetAttribute("valueOn"))
		if b:GetAttribute("param") == param and on and on > max then
			local wasOn = false
			b:AddEventListener("mousedown", function(ev)
				wasOn = ev.parameters.button == 0 and (params.get(param) or 0) == on
			end)
			b:AddEventListener("click", function()
				if wasOn then params.set(param, init) end
				wasOn = false
			end)
		end
	end

	params.onChange(param, update)
	update()
end

document:AddEventListener("load", function()
	local knobs = document:QuerySelectorAll("knob")
	for i = 1, #knobs do
		if knobs[i]:GetAttribute("parammax") then setup(knobs[i]) end
	end
end)
