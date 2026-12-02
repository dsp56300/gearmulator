-- jadeBeely editor: where a tone's modulation goes, shown on the knobs it moves.
--
-- The JD-990 adds envelope, LFO 1, LFO 2 and the two control-matrix sources onto
-- pitch, cutoff, resonance and level every control tick, and the matrix can also
-- move the LFO depths and rates. Each knob such a source reaches is wrapped in
-- .kw (jadeBeelyEditor.rml) with
--   modRing<param>          a canvas: the reach of every source, stacked outward
--                           from the knob's value on the dark track inside the
--                           value arc, one colour per source
--   modTags<param>          the strip under the knob where the ring canvas draws a
--                           dot per active source; hovering it shows #modTip and
--                           tints the hovered source's own controls, clicking a
--                           dot goes to the source
--
-- Cost: one parameter listener per input, shared by every knob that reads it, and
-- it only marks those knobs dirty. A knob works its sources out again in its
-- paint, and only knobs on screen paint. Paints run on the render thread, inside
-- the render pass, so they draw and never touch the DOM.
--
-- The reach is drawn to the scale of the depth parameters, not measured on the
-- device: a one-sided source at full depth spans the knob's whole range, an LFO
-- at full depth half of it each way, and pitch is in semitones with a full depth
-- of an octave.

local SRC = { "L1", "L2", "E", "C1", "C2" }   -- stacking order, innermost first
local COLOR = { E = "#e4e4e4", L1 = "#45c3df", L2 = "#5b86f2", C1 = "#db6fd2", C2 = "#ad8cf7" }
local NAME = { E = "ENV", L1 = "LFO 1", L2 = "LFO 2", C1 = "CTRL 1", C2 = "CTRL 2" }
local TONES = { "A", "B", "C", "D" }

-- control-matrix destinations (the ctrlDest value list)
local DEST = { PitchCoarse = 0, TvfCutoff = 1, TvfResonance = 2, TvaLevel = 3,
	Lfo1DepthPitch = 4, Lfo2DepthPitch = 5, Lfo1DepthTvf = 6, Lfo2DepthTvf = 7,
	Lfo1DepthTva = 8, Lfo2DepthTva = 9, Lfo1Rate = 10, Lfo2Rate = 11 }

local LABEL = { PitchCoarse = "PITCH", TvfCutoff = "CUTOFF", TvfResonance = "RESONANCE", TvaLevel = "LEVEL",
	Lfo1DepthPitch = "LFO 1 PITCH DEPTH", Lfo2DepthPitch = "LFO 2 PITCH DEPTH",
	Lfo1DepthTvf = "LFO 1 TVF DEPTH", Lfo2DepthTvf = "LFO 2 TVF DEPTH",
	Lfo1DepthTva = "LFO 1 TVA DEPTH", Lfo2DepthTva = "LFO 2 TVA DEPTH",
	Lfo1Rate = "LFO 1 RATE", Lfo2Rate = "LFO 2 RATE" }

local P_BEND = 4   -- toneCtrlSource index of the bender, the one bipolar controller

local function pget(name) return params.get(name) or 0 end
local function signed(name) return (pget(name) - 50) / 50 end   -- signed50 -> -1..1

-- the knob's range in its own units, and the extent of a full one-sided depth
local function range(t, target)
	local info = params.getInfo("Tone" .. t .. target) or {}
	local lo, hi = info.min or 0, info.max or 100
	local full = hi - lo
	if target == "PitchCoarse" then full = 12 end   -- semitones
	return lo, hi, full
end

-- one entry per source that reaches the knob: { src, lo, hi, text, params = {...} }
-- lo/hi are offsets from the knob's value, in knob units
local function contributions(t, target, withText)
	local getText = withText and params.getText or function() return "" end
	local p = "Tone" .. t
	local _, _, full = range(t, target)
	local out = {}

	-- the envelope: depth times the levels it passes through
	local envDepth, levels
	if target == "TvfCutoff" then
		envDepth = signed(p .. "TvfEnvDepth")
		levels = { 0, pget(p .. "TvfEnvLevel1") / 100, pget(p .. "TvfEnvLevel2") / 100,
			pget(p .. "TvfEnvSustain") / 100, pget(p .. "TvfEnvLevel4") / 100 }
		if envDepth ~= 0 then
			local a, b = math.huge, -math.huge
			for _, l in ipairs(levels) do a = math.min(a, l); b = math.max(b, l) end
			local x, y = envDepth * a * full, envDepth * b * full
			out[#out + 1] = { src = "E", lo = math.min(x, y), hi = math.max(x, y),
				text = getText(p .. "TvfEnvDepth"), params = { p .. "TvfEnvDepth" } }
		end
	elseif target == "PitchCoarse" then
		envDepth = (pget(p .. "PitchEnvDepth") - 12) / 12
		levels = { signed(p .. "PEnvLevel0"), signed(p .. "PEnvLevel1"), signed(p .. "PEnvSustain"), signed(p .. "PEnvLevel3") }
		if envDepth ~= 0 then
			local a, b = 0, 0   -- the envelope ends at zero
			for _, l in ipairs(levels) do a = math.min(a, l); b = math.max(b, l) end
			local x, y = envDepth * a * full, envDepth * b * full
			out[#out + 1] = { src = "E", lo = math.min(x, y), hi = math.max(x, y),
				text = getText(p .. "PitchEnvDepth"), params = { p .. "PitchEnvDepth" } }
		end
	end

	-- the LFOs: depth either side of the value; offset + / - keeps the upper / lower half
	local lfoDepth = { PitchCoarse = "DepthPitch", TvfCutoff = "DepthTvf", TvaLevel = "DepthTva" }
	if lfoDepth[target] then
		for k = 1, 2 do
			local dn = p .. "Lfo" .. k .. lfoDepth[target]
			local d = signed(dn)
			if d ~= 0 then
				local amp = math.abs(d) * (target == "PitchCoarse" and full or full / 2)
				local off = pget(p .. "Lfo" .. k .. "Offset")   -- 0 "+", 1 "0", 2 "-"
				local lo, hi = -amp, amp
				if off == 0 then lo = 0 elseif off == 2 then hi = 0 end
				if d < 0 then lo, hi = -hi, -lo end
				out[#out + 1] = { src = "L" .. k, lo = lo, hi = hi,
					text = getText(dn) .. "  " .. getText(p .. "Lfo" .. k .. "Waveform"),
					params = { dn } }
			end
		end
	end

	-- the control matrix: every slot of a source that has this destination
	local dest = DEST[target]
	for c = 1, 2 do
		local sum, texts, names = 0, {}, {}
		for s = 1, 4 do
			if pget(p .. "Cs" .. c .. "Dest" .. s) == dest then
				local dn = p .. "Cs" .. c .. "Depth" .. s
				local d = signed(dn)
				if d ~= 0 then
					sum = sum + d
					texts[#texts + 1] = getText(dn)
					names[#names + 1] = dn
				end
			end
		end
		if sum ~= 0 then
			local ext = sum * full
			if target ~= "PitchCoarse" and DEST[target] >= 4 and DEST[target] <= 9 then ext = sum * full / 2 end
			local lo, hi = math.min(0, ext), math.max(0, ext)
			local srcIdx = pget("PatchToneCtrlSrc" .. c)
			if srcIdx == P_BEND then lo, hi = -math.abs(ext), math.abs(ext) end
			out[#out + 1] = { src = "C" .. c, lo = lo, hi = hi,
				text = getText("PatchToneCtrlSrc" .. c) .. "  " .. table.concat(texts, " "), params = names }
		end
	end

	-- in stacking order
	table.sort(out, function(a, b)
		local ia, ib = 0, 0
		for i, s in ipairs(SRC) do if s == a.src then ia = i end; if s == b.src then ib = i end end
		return ia < ib
	end)
	return out
end

-- every parameter a knob's display depends on
local function inputs(t, target)
	local p = "Tone" .. t
	local n = { p .. target, "PatchToneCtrlSrc1", "PatchToneCtrlSrc2" }
	for c = 1, 2 do
		for s = 1, 4 do
			n[#n + 1] = p .. "Cs" .. c .. "Dest" .. s
			n[#n + 1] = p .. "Cs" .. c .. "Depth" .. s
		end
	end
	if target == "TvfCutoff" then
		for _, x in ipairs({ "TvfEnvDepth", "TvfEnvLevel1", "TvfEnvLevel2", "TvfEnvSustain", "TvfEnvLevel4" }) do n[#n + 1] = p .. x end
	elseif target == "PitchCoarse" then
		for _, x in ipairs({ "PitchEnvDepth", "PEnvLevel0", "PEnvLevel1", "PEnvSustain", "PEnvLevel3" }) do n[#n + 1] = p .. x end
	end
	local lfoDepth = { PitchCoarse = "DepthPitch", TvfCutoff = "DepthTvf", TvaLevel = "DepthTva" }
	if lfoDepth[target] then
		for k = 1, 2 do
			n[#n + 1] = p .. "Lfo" .. k .. lfoDepth[target]
			n[#n + 1] = p .. "Lfo" .. k .. "Offset"
			n[#n + 1] = p .. "Lfo" .. k .. "Waveform"
		end
	end
	return n
end

-- ---- the ring ------------------------------------------------------------------

local SWEEP = 150   -- degrees either side of the top, as the knob art

local function angle(v01)
	return math.rad(-SWEEP + 2 * SWEEP * v01 - 90)
end

-- the dots under the knob, centred in the gap of its sweep: { src, x } in order
local function dotLayout(w, h, contribs)
	local out, n, sp = {}, #contribs, h * 0.13
	for i, c in ipairs(contribs) do
		out[i] = { src = c.src, x = w / 2 + (i - (n + 1) / 2) * sp }
	end
	return out, h * 0.93, h * 0.048
end

local function paintRing(ctx, w, h, t, target, contribs, hoverSrc)
	local lo, hi = range(t, target)
	local span = hi - lo
	if span <= 0 then return end
	local v = pget("Tone" .. t .. target)
	local half = math.min(w, h) / 2
	local cx, cy = w / 2, h / 2
	local r = half * 0.59
	ctx.lineWidth = half * 0.085
	ctx.lineCap = "butt"

	local function seg(a, b, col)
		a = math.max(lo, math.min(hi, a))
		b = math.max(lo, math.min(hi, b))
		if b - a < span * 0.004 then return end
		ctx.strokeStyle = col
		ctx:beginPath()
		ctx:arc(cx, cy, r, angle((a - lo) / span), angle((b - lo) / span))
		ctx:stroke()
	end

	local up, down = v, v
	for _, c in ipairs(contribs) do
		if c.hi > 0 then seg(up, up + c.hi, COLOR[c.src]); up = up + c.hi end
		if c.lo < 0 then seg(down + c.lo, down, COLOR[c.src]); down = down + c.lo end
	end

	local dots, dy, dr = dotLayout(w, h, contribs)
	for _, d in ipairs(dots) do
		ctx.fillStyle = COLOR[d.src] .. (d.src == hoverSrc and "ff" or "cc")
		ctx:beginPath()
		ctx:arc(d.x, dy, d.src == hoverSrc and dr * 1.35 or dr, 0, math.pi * 2)
		ctx:fill()
	end
end

-- ---- source dots, breakdown, links ----------------------------------------------

local function absPos(el)
	local x, y, n, depth = 0, 0, el, 0
	while n and depth < 40 do
		x = x + (n.offset_left or 0)
		y = y + (n.offset_top or 0)
		n = n.offset_parent
		depth = depth + 1
	end
	return x, y
end

-- the knob or matrix row of each parameter a source uses: tinted while its dot is hovered
local g_tinted = {}

local function tint(c)
	for _, el in ipairs(g_tinted) do
		for _, s in ipairs(SRC) do el:SetClass("modSrc" .. s, false) end
	end
	g_tinted = {}
	if not c then return end
	for _, name in ipairs(c.params) do
		local knobs = document:QuerySelectorAll('[param="' .. name .. '"]')
		for i = 1, #knobs do
			local holder = knobs[i].parent_node
			if holder and holder:IsClassSet("kw") then holder = holder.parent_node end
			if holder then
				holder:SetClass("modSrc" .. c.src, true)
				g_tinted[#g_tinted + 1] = holder
			end
		end
	end
end

local function showTip(t, target, tagsEl, contribs)
	local tip = document:GetElementById("modTip")
	if not tip then return end
	local rows = { '<span class="mtHead">' .. LABEL[target] .. "  ·  TONE " .. t .. "</span>" }
	for _, c in ipairs(contribs) do
		rows[#rows + 1] = '<div class="mtRow"><span class="mdot md' .. c.src .. '"/><span class="mtSrc">' ..
			NAME[c.src] .. '</span><span class="mtVal">' .. c.text .. "</span></div>"
	end
	tip.inner_rml = table.concat(rows)
	tip:SetClass("on", true)

	-- under the knob's label and value (its .k block), inside the editor
	local anchor = tagsEl.parent_node and tagsEl.parent_node.parent_node or tagsEl
	local root = tip.parent_node   -- edRoot; a hidden tip has no offset_parent yet
	local rx, ry = 0, 0
	if root then rx, ry = absPos(root) end
	local x, y = absPos(anchor)
	-- .modTip centres itself on left (translateX -50%): the width of what was just
	-- written is not laid out yet
	local halfW = (tip.offset_width or 0) / 2
	local left = x - rx + (anchor.offset_width or 0) / 2
	left = math.max(halfW, math.min(left, (root and root.offset_width or 0) - halfW))
	local top = y - ry + (anchor.offset_height or 0) + 2
	local maxTop = (root and root.offset_height or 0) - (tip.offset_height or 0)
	if top > maxTop then
		local ty
		_, ty = absPos(tagsEl)
		top = ty - ry - (tip.offset_height or 0) - 2
	end
	tip.style.left = string.format("%dpx", math.floor(left))
	tip.style.top = string.format("%dpx", math.floor(top))
end

local function hideTip()
	local tip = document:GetElementById("modTip")
	if tip then tip:SetClass("on", false) end
end

-- go to a source: the LFO graph, the envelope graph, the matrix page
local function goTo(t, src)
	local id
	if src == "E" then id = nil
	elseif src == "L1" or src == "L2" then id = "lfoWave" .. t .. string.sub(src, 2)
	else
		local tab = document:GetElementById("ctab" .. t .. (tonumber(string.sub(src, 2)) - 1))
		if tab then tab:Click(); tab:ScrollIntoView(false) end
		return
	end
	local e = id and document:GetElementById(id)
	if e then e:ScrollIntoView(false) end
end

-- per knob: { t, target, el, tagsEl, canvas, dirty, current, hoverSrc }
local g_knobs = {}       -- by modTags id
local g_dependents = {}  -- parameter name -> knobs that read it
local g_hovered = nil    -- knob under the pointer

local function ensure(k)
	if k.dirty then
		k.current = contributions(k.t, k.target, false)
		k.dirty = false
	end
	return k.current
end

-- the source whose dot is under the pointer, nil between dots
local function dotAt(k, ev)
	local contribs = ensure(k)
	local w, h = k.el.client_width or 0, k.el.client_height or 0
	if w < 3 or #contribs == 0 then return nil end
	local tx = absPos(k.tagsEl)
	local x = (ev.parameters.mouse_x - tx) / math.max(1, k.tagsEl.offset_width or 1) * w
	local dots = dotLayout(w, h, contribs)
	local best, bestD = nil, h * 0.08
	for _, d in ipairs(dots) do
		if math.abs(d.x - x) < bestD then best, bestD = d.src, math.abs(d.x - x) end
	end
	return best
end

local function knobAt(ev)
	local e = ev.target_element
	for _ = 1, 2 do
		if not e then return nil end
		local k = g_knobs[e.id or ""]
		if k then return k end
		e = e.parent_node
	end
	return nil
end

-- one document-wide mousemove decides what is hovered
local function pointerMoved(ev)
	local k = knobAt(ev)
	local src = k and dotAt(k, ev) or nil
	if k ~= g_hovered and g_hovered then
		g_hovered.hoverSrc = nil
		g_hovered.canvas:repaint()
	end
	if not k or #ensure(k) == 0 then
		g_hovered = nil
		hideTip()
		tint(nil)
		return
	end
	if k ~= g_hovered then
		-- the texts are read now, on the message thread, not in the paint
		showTip(k.t, k.target, k.tagsEl, contributions(k.t, k.target, true))
	end
	if src ~= k.hoverSrc or k ~= g_hovered then
		k.hoverSrc = src
		local found = nil
		if src then
			for _, c in ipairs(ensure(k)) do if c.src == src then found = c end end
		end
		tint(found)
		k.canvas:repaint()
	end
	g_hovered = k
end

local function setupKnob(t, target)
	local pname = "Tone" .. t .. target
	local ringEl = document:GetElementById("modRing" .. pname)
	local tagsEl = document:GetElementById("modTags" .. pname)
	if not ringEl or not tagsEl then return end
	local k = { t = t, target = target, el = ringEl, tagsEl = tagsEl, canvas = Element.As.Canvas(ringEl),
		dirty = true, current = {} }
	g_knobs["modTags" .. pname] = k

	k.canvas:setPaintFunction(function(ctx)
		local w, h = ringEl.client_width, ringEl.client_height
		if not w or not h or w < 3 or h < 3 then return end
		ctx:clearRect(0, 0, w, h)
		paintRing(ctx, w, h, t, target, ensure(k), k.hoverSrc)
	end)

	tagsEl:AddEventListener("click", function(ev)
		local src = dotAt(k, ev)
		if src then goTo(t, src) end
	end)

	for _, n in ipairs(inputs(t, target)) do
		local list = g_dependents[n]
		if not list then
			list = {}
			g_dependents[n] = list
			params.onChange(n, function()
				for _, d in ipairs(list) do
					d.dirty = true
					d.canvas:repaint()
					if d == g_hovered then showTip(d.t, d.target, d.tagsEl, contributions(d.t, d.target, true)) end
				end
			end)
		end
		list[#list + 1] = k
	end
	k.canvas:repaint()
end

document:AddEventListener("load", function()
	for _, t in ipairs(TONES) do
		for target in pairs(DEST) do setupKnob(t, target) end
	end
	document:AddEventListener("mousemove", pointerMoved)
end)
