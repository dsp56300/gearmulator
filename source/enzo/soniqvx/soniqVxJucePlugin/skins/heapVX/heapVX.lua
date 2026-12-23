-- heapVX controls and ROM-dependent panel finish.
--
-- Its jobs:
--   1) keep each voice tab's window showing that voice's wave name.
--   2) highlight the tab of the currently selected voice. The 6 voice tabs all
--      open the same editor page (bound to partCurrent); voices.lua sets the
--      current part on click, and we mirror that here as the .voiceSel class.
--   3) show only the current effect type's parameters.
--   4) draw the three envelopes of the current voice and let their points drag, and draw its LFO.

local NUM_VOICES = 6

local function updateVoiceLabel(voice)
	-- WaveName now has a "waveName" valuelist, so getText returns the firmware
	-- wave name (e.g. "GRAND-PNO") instead of the raw index.
	local name = params.getText("WaveName", voice)
	if params.get("PitchTableEnable", 0) == 2 then name = "D" .. (voice + 1) .. " DRUM" end
	local label = document:GetElementById("voiceTabLabel" .. voice)
	if label then
		label.inner_rml = name
	end
end

local function highlightVoice(part)
	for v = 0, NUM_VOICES - 1 do
		local btn = document:GetElementById("voiceSel" .. v)
		if btn then
			btn:SetClass("voiceSel", v == part)
		end
	end
end

-- Effect panel: show only the parameter set for the currently selected effect
-- algorithm. Each of the 27 effect types maps to one parameter set (the panel
-- groups), per the effect tables in sd1_sysex.txt.
local FX_GROUPS = {
	"hallreverb", "dynreverb", "mvchorus", "chorusrev", "chorusrevdist",
	"flangerrev", "delayrev", "flangerdelayrev", "rotary", "hallroomreverb",
	"gatedroomreverb", "rotarydist", "phaserrev", "filterdistchorusrev",
	"detunedhall", "platereverb",
}
local FX_SET = {
	[0]="hallreverb",  [1]="hallreverb",  [2]="dynreverb",   [3]="mvchorus",
	[4]="chorusrev",   [5]="flangerrev",  [6]="hallreverb",  [7]="hallreverb",
	[8]="chorusrev",   [9]="flangerrev",  [10]="delayrev",   [11]="delayrev",
	[12]="flangerdelayrev", [13]="flangerdelayrev", [14]="rotary",
	[15]="hallroomreverb",  [16]="hallroomreverb",  [17]="gatedroomreverb",
	[18]="rotarydist", [19]="dynreverb",  [20]="mvchorus",   [21]="flangerdelayrev",
	[22]="chorusrevdist", [23]="phaserrev", [24]="filterdistchorusrev",
	[25]="detunedhall", [26]="platereverb",
}

local function updateFxPanel()
	local set = FX_SET[params.get("EffectType")] or "hallreverb"
	for _, g in ipairs(FX_GROUPS) do
		local el = document:GetElementById("fxGroup_" .. g)
		if el then
			el:SetClass("fxHidden", g ~= set)
		end
	end
end

-- ---- graphs ---------------------------------------------------------------------------------------------------------
-- Painted on <canvas> with the Lua 2D context, in the display windows' fluorescent blue-green. A paint function runs on
-- the render thread: it reads parameters and leaves what the mouse needs in a table, but never touches the DOM.
-- Canvas and mouse coordinates are px.

local COL_GRID  = "#3cb6a946"
local COL_MARK  = "#59d8c650"
local COL_LINE  = "#92ffec"
local COL_FILL  = "#59d8c61a"
local COL_GHOST = "#59d8c64a"
local COL_NODE  = "#d8f4ee"
local COL_FIELD = "#030909"

local function clamp(v, lo, hi) if v < lo then return lo elseif v > hi then return hi else return v end end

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

local function line(ctx, x0, y0, x1, y1)
	ctx:beginPath(); ctx:moveTo(x0, y0); ctx:lineTo(x1, y1); ctx:stroke()
end

local function dottedV(ctx, x, y0, y1, on, off)
	for y = y0, y1, on + off do line(ctx, x, y, x, math.min(y + on, y1)) end
end

local function dottedH(ctx, y, x0, x1, on, off)
	for x = x0, x1, on + off do line(ctx, x, y, math.min(x + on, x1), y) end
end

local function canvasFor(id)
	local el = document:GetElementById(id)
	if not el then return nil end
	return el, Element.As.Canvas(el)
end

local function setupCanvas(id, names, paint)
	local el, canvas = canvasFor(id)
	if not canvas then return nil end
	canvas:setPaintFunction(function(ctx)
		local w, h = el.client_width, el.client_height
		if not w or not h or w < 3 or h < 3 then return end
		ctx:clearRect(0, 0, w, h)
		paint(ctx, w, h)
	end)
	-- no part: the listener follows the current voice
	for _, n in ipairs(names) do params.onChange(n, function() canvas:repaint() end) end
	canvas:repaint()
	return el, canvas
end

local g_drag = nil		-- the point being dragged

-- ---- envelopes ----------------------------------------------------------------------------------------------------
-- Levels 0..127 up the screen, times 0..99 along it. The stages before the sustain follow one another, the sustain holds
-- for a fixed stretch up to key off (dashed), the release runs after it at the same scale. The scale fits the envelope
-- but is never wider than 160 time steps, and holds still while a point is dragged.

local ENV_PAD = 8
local ENV_HOLD = 0.14		-- of the width, the sustain held until key off
-- each point: the parameter it moves along (t, a stage time) and up (l, a level); nil = fixed
local ENV_POINTS = {
	{ l = "InitialLevel" },
	{ t = "AttackTime", l = "PeakLevel" },
	{ t = "Decay1Time", l = "Breakpoint1Level" },
	{ t = "Decay2Time", l = "Breakpoint2Level" },
	{ t = "Decay3Time", l = "SustainLevel" },
	{ t = "ReleaseTime", rel = true },
}
local ENV_LABELS = {
	InitialLevel = "INIT", PeakLevel = "PEAK", Breakpoint1Level = "BRK 1", Breakpoint2Level = "BRK 2", SustainLevel = "SUST",
	AttackTime = "ATTACK", Decay1Time = "DECAY 1", Decay2Time = "DECAY 2", Decay3Time = "DECAY 3", ReleaseTime = "RELEASE",
}

local g_env = {}			-- per envelope: the geometry of its last paint
local g_envFrozen = {}		-- per envelope: the time scale held during a drag
local g_envHover = {}		-- per envelope: the point under the pointer

local function envNames(n)
	local names = {}
	for _, pt in ipairs(ENV_POINTS) do
		if pt.t then names[#names + 1] = "Env" .. n .. pt.t end
		if pt.l then names[#names + 1] = "Env" .. n .. pt.l end
	end
	return names
end

local function paintEnvelope(ctx, w, h, n)
	local p = "Env" .. n
	local function get(s) return params.get(p .. s) or 0 end
	local x0, x1, y0, y1 = ENV_PAD, w - ENV_PAD, ENV_PAD, h - ENV_PAD
	local holdW = (x1 - x0) * ENV_HOLD
	local pre = get("AttackTime") + get("Decay1Time") + get("Decay2Time") + get("Decay3Time")
	local unit = g_envFrozen[n] or (x1 - x0 - holdW) / math.max(pre + get("ReleaseTime"), 160)
	local function ly(level) return y1 - clamp(level, 0, 127) / 127 * (y1 - y0) end

	local xs, ys = {}, {}
	local x = x0
	for i, pt in ipairs(ENV_POINTS) do
		if pt.rel then
			x = x + holdW
			xs[i], ys[i] = x + get(pt.t) * unit, ly(0)
		else
			if pt.t then x = x + get(pt.t) * unit end
			xs[i], ys[i] = x, ly(get(pt.l))
		end
	end
	local xk = xs[5] + holdW

	-- grid: quarters of the level range, a dotted line every 25 time steps
	ctx.strokeStyle = COL_GRID
	ctx.lineWidth = 1
	for k = 1, 3 do dottedH(ctx, y0 + (y1 - y0) * k / 4, x0, x1, 2, 4) end
	for t = 25, 1000, 25 do
		local gx = x0 + t * unit
		if gx >= x1 then break end
		dottedV(ctx, gx, y0, y1, 2, 4)
	end

	-- the sustain, held until key off
	ctx.fillStyle = "#59d8c60c"
	ctx:fillRect(xs[5], y0, holdW, y1 - y0)
	ctx.strokeStyle = COL_MARK
	dottedV(ctx, xk, y0 - 2, y1 + 2, 3, 3)

	local px = { xs[1], xs[2], xs[3], xs[4], xs[5], xk, xs[6], x1 }
	local py = { ys[1], ys[2], ys[3], ys[4], ys[5], ys[5], ys[6], ys[6] }
	ctx.fillStyle = COL_FILL
	ctx:beginPath()
	ctx:moveTo(px[1], y1)
	for i = 1, #px do ctx:lineTo(px[i], py[i]) end
	ctx:lineTo(px[#px], y1)
	ctx:closePath()
	ctx:fill()

	ctx.strokeStyle = COL_LINE
	ctx.lineWidth = 1.6
	ctx.lineJoin = "round"
	ctx:beginPath()
	ctx:moveTo(px[1], py[1])
	for i = 2, #px do ctx:lineTo(px[i], py[i]) end
	ctx:stroke()

	-- the points: open squares, the one under the pointer or being dragged filled
	local active = (g_drag and g_drag.env == n) and g_drag.idx or g_envHover[n]
	for i = 1, #xs do
		local r = (i == active) and 4 or 3
		ctx.fillStyle = (i == active) and COL_NODE or COL_FIELD
		ctx:fillRect(xs[i] - r, ys[i] - r, 2 * r, 2 * r)
		ctx.strokeStyle = COL_NODE
		ctx.lineWidth = 1.2
		ctx:strokeRect(xs[i] - r, ys[i] - r, 2 * r, 2 * r)
	end

	g_env[n] = { xs = xs, ys = ys, x0 = x0, x1 = x1, y0 = y0, y1 = y1, unit = unit, xk = xk }
end

local function envPointAt(n, lx, ly)
	local g = g_env[n]
	if not g then return nil end
	local best, bestD
	for i = 1, #g.xs do
		local dx, dy = lx - g.xs[i], ly - g.ys[i]
		local d = dx * dx + dy * dy
		if not bestD or d < bestD then best, bestD = i, d end
	end
	if bestD and bestD <= 14 * 14 then return best end
	return nil
end

local function envTip(n, idx)
	local tip = document:GetElementById("envTip" .. n)
	if not tip then return end
	local pt = idx and ENV_POINTS[idx]
	if not pt then tip.style.display = "none"; return end
	local parts = {}
	for _, k in ipairs({ pt.t, pt.l }) do
		if k then parts[#parts + 1] = ENV_LABELS[k] .. " " .. (params.getText("Env" .. n .. k) or "") end
	end
	tip.inner_rml = table.concat(parts, "  ")
	tip.style.display = "block"
end

local function envRepaint(n)
	local _, c = canvasFor("envCanvas" .. n)
	if c then c:repaint() end
end

local function envDragMove(ev)
	local d = g_drag
	if not d or not d.env then return end
	local g = g_env[d.env]
	if not g then return end
	local pt = ENV_POINTS[d.idx]
	local lx = ev.parameters.mouse_x - d.ax + d.ox
	local ly = ev.parameters.mouse_y - d.ay + d.oy
	-- shift keeps to the axis the pointer moved along most
	local doT, doL = true, true
	if (ev.parameters.shift_key or 0) ~= 0 then
		if math.abs(ev.parameters.mouse_x - d.mx) >= math.abs(ev.parameters.mouse_y - d.my) then doL = false else doT = false end
	end
	local p = "Env" .. d.env
	if pt.l and doL then
		local info = params.getInfo(p .. pt.l)
		local v = math.floor(info.min + clamp((g.y1 - ly) / (g.y1 - g.y0), 0, 1) * (info.max - info.min) + 0.5)
		if v ~= params.get(p .. pt.l) then params.set(p .. pt.l, v) end
	end
	if pt.t and doT then
		local info = params.getInfo(p .. pt.t)
		local from = pt.rel and g.xk or g.xs[d.idx - 1]
		local v = math.floor(clamp((lx - from) / g.unit, info.min, info.max) + 0.5)
		if v ~= params.get(p .. pt.t) then params.set(p .. pt.t, v) end
	end
	envTip(d.env, d.idx)
end

local function setupEnvelope(n)
	local el = setupCanvas("envCanvas" .. n, envNames(n), function(ctx, w, h) paintEnvelope(ctx, w, h, n) end)
	if not el then return end
	el:AddEventListener("mousedown", function(ev)
		local ax, ay = absPos(el)
		local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
		local idx = envPointAt(n, lx, ly)
		if not idx then return end
		local g = g_env[n]
		local names = {}
		for _, k in ipairs({ ENV_POINTS[idx].t, ENV_POINTS[idx].l }) do names[#names + 1] = "Env" .. n .. k end
		local restore = {}
		for _, k in ipairs(names) do restore[k] = params.get(k) end
		-- the point moves with the pointer from where it was grabbed, it does not jump to it
		g_drag = { env = n, idx = idx, ax = ax, ay = ay, ox = g.xs[idx] - lx, oy = g.ys[idx] - ly,
		           mx = ev.parameters.mouse_x, my = ev.parameters.mouse_y, restore = restore }
		g_envFrozen[n] = g.unit
		envTip(n, idx)
		envRepaint(n)
		ev:StopPropagation()
	end)
	el:AddEventListener("mousemove", function(ev)
		if g_drag then return end
		local ax, ay = absPos(el)
		local idx = envPointAt(n, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
		if idx ~= g_envHover[n] then
			g_envHover[n] = idx
			el.style.cursor = idx and "pointer" or "default"
			envTip(n, idx)
			envRepaint(n)
		end
	end)
	el:AddEventListener("mouseout", function()
		if g_drag or not g_envHover[n] then return end
		g_envHover[n] = nil
		envTip(n, nil)
		envRepaint(n)
	end)
end

local function endDrag()
	local d = g_drag
	if not d then return end
	g_drag = nil
	g_envFrozen[d.env] = nil
	envTip(d.env, g_envHover[d.env])
	envRepaint(d.env)
end

-- ---- envelope routing --------------------------------------------------------------------------------------------
-- Each envelope's title says where the voice uses it. Every envelope has a hardwired route: 1 to the pitch (ENV1 AMT),
-- 2 to both filters (ENV2 AMT), 3 to the amplifier at full depth. 1 and 2 are also mod sources ("ENV 1", "ENV 2" in
-- every source list; 3 is not one), so the readout adds each control that picks them with an amount other than 0.
-- The hardwired route always shows, dimmed while its amount is 0.

local ENV_SOURCE = { [1] = 1, [2] = 2 }		-- their index in the mod source list
local ENV_HARDWIRED = {
	[1] = { { amt = "PitchEnv1ModAmount", name = "PITCH" } },
	[2] = { { amt = "Filter1Env2ModAmount", name = "FILT 1" }, { amt = "Filter2Env2ModAmount", name = "FILT 2" } },
}
-- the controls that pick a mod source; without amt the source scales the destination as it is
local MOD_DESTS = {
	{ src = "PitchModSource", amt = "PitchModAmount", name = "PITCH MOD" },
	{ src = "Filter1ModSource", amt = "Filter1ModAmount", name = "FILT 1 MOD" },
	{ src = "Filter2ModSource", amt = "Filter2ModAmount", name = "FILT 2 MOD" },
	{ src = "VolumeModSource", amt = "VolumeModAmount", name = "VOL" },
	{ src = "PanModSource", amt = "PanModAmount", name = "PAN" },
	{ src = "LfoRateModSource", amt = "LfoRateModAmount", name = "LFO RATE" },
	{ src = "LfoDepthModSource", name = "LFO DEPTH" },
	{ src = "TranswaveModSource", amt = "TranswaveModAmount", name = "TRANSWAVE", class = 6 },
	{ src = "ModMixerModSource1", name = "MIXER" },
	{ src = "ModMixerModSource2", name = "MIXER" },
}
local ROUTE_MAX = 3		-- routes shown after the hardwired one(s), the rest counted

local function updateEnvRoute(n)
	local el = document:GetElementById("envRoute" .. n)
	if not el then return end
	if n == 3 then
		el.inner_rml = "AMP"
		el:SetClass("unused", false)
		return
	end
	local parts, used = {}, false
	for _, h in ipairs(ENV_HARDWIRED[n]) do
		local v = params.get(h.amt) or 0
		local text = h.name .. " " .. (params.getText(h.amt) or "")
		if v == 0 then text = '<span class="dim">' .. text .. '</span>' else used = true end
		parts[#parts + 1] = text
	end
	local extra, seen = {}, {}
	for _, d in ipairs(MOD_DESTS) do
		if params.get(d.src) == ENV_SOURCE[n] and (not d.class or params.get("WaveClass") == d.class) then
			local v = d.amt and (params.get(d.amt) or 0) or nil
			if v ~= 0 and not seen[d.name] then
				seen[d.name] = true
				extra[#extra + 1] = d.amt and (d.name .. " " .. (params.getText(d.amt) or "")) or d.name
			end
		end
	end
	for i = 1, math.min(#extra, ROUTE_MAX) do parts[#parts + 1] = extra[i] end
	if #extra > ROUTE_MAX then parts[#parts + 1] = "+" .. (#extra - ROUTE_MAX) end
	used = used or #extra > 0
	el.inner_rml = table.concat(parts, " \u{00b7} ")
	el:SetClass("unused", not used)
end

local function updateEnvRoutes()
	for n = 1, 3 do updateEnvRoute(n) end
end

local function setupEnvRoutes()
	local names = { "WaveClass" }
	for _, list in pairs(ENV_HARDWIRED) do for _, h in ipairs(list) do names[#names + 1] = h.amt end end
	for _, d in ipairs(MOD_DESTS) do
		names[#names + 1] = d.src
		if d.amt then names[#names + 1] = d.amt end
	end
	for _, name in ipairs(names) do params.onChange(name, function() updateEnvRoutes() end) end
	updateEnvRoutes()
end

-- ---- LFO ----------------------------------------------------------------------------------------------------------
-- The LFO as the firmware runs it, measured on the running OS, drawn from key on:
--   rate    0..19: one cycle every (20 - rate) seconds; 20..99: (rate - 15) / 4 Hz
--   shapes  TRIANGLE; SINE is the mean of a sine and a triangle; SINE/TRI is a pure sine; POS/SIN and POS/TRI are
--           both a sine lifted to 0..+1; SAWTOOTH rises from -1 to +1; SQUARE is +1 for the first half, 0 for the rest
--   phase   restart on: every shape starts at the start of its cycle on each key; off: the LFO runs on, a key comes in
--           wherever it is (drawn from an arbitrary point)
--   delay   a straight fade in of the depth from key on, no hold; its length grows about 1.24 times every 3 steps
--   depth   linear
-- The firmware works the LFO out every 12 ms and holds it in between; the graph leaves that out and draws the shape
-- smooth. The time span is fixed, so turning the rate packs more or fewer cycles into the same window.

local LFO_SPAN = 2000	-- ms, the window the graph shows
local LFO_TICK_GRID = 500	-- ms between the time marks
-- the fade in lengths in ms, at delays 0, 3, 6 ... 99
local LFO_FADE = { 0, 61, 172, 242, 248, 306, 370, 448, 552, 684, 835, 1028, 1264, 1546, 1908, 2355, 2911, 3572, 4415,
	5452, 6657, 8182, 10066, 12659, 15691, 19607, 24507, 30165, 35659, 49040, 56026, 78350, 97810, 130575 }

local function lfoPeriod(rate)
	if rate < 20 then return (20 - rate) * 1000 end
	return 4000 / (rate - 15)
end

local function lfoFade(delay)
	local i = clamp(math.floor(delay / 3), 0, #LFO_FADE - 2)
	local f = (delay - i * 3) / 3
	local a, b = LFO_FADE[i + 1], LFO_FADE[i + 2]
	if a <= 0 then return b * f end
	return a * (b / a) ^ f
end

local function tri(p) p = p % 1; if p < 0.25 then return 4 * p elseif p < 0.75 then return 2 - 4 * p end return 4 * p - 4 end
local function sine(p) return math.sin(2 * math.pi * p) end
local LFO_SHAPES = {
	[0] = tri,
	[1] = function(p) return (tri(p) + sine(p)) * 0.5 end,
	[2] = sine,
	[3] = function(p) return (sine(p) + 1) * 0.5 end,
	[4] = function(p) return (sine(p) + 1) * 0.5 end,
	[5] = function(p) return 2 * (p % 1) - 1 end,
	[6] = function(p) return (p % 1) < 0.5 and 1 or 0 end,
}
local LFO_UNIPOLAR = { [3] = true, [4] = true, [6] = true }
local LFO_FREE_PHASE = 0.3	-- where a key comes in with restart off
local LFO_OVERSAMPLE = 4	-- points per pixel column, so the edges of the saw and the square stay upright
local LFO_MIN_CYCLE_PX = 3	-- below this a cycle is drawn as the band it sweeps

local function paintLfo(ctx, w, h)
	local wave = params.get("LfoWaveshape") or 0
	local shape = LFO_SHAPES[wave] or tri
	local rate, delay = params.get("LfoRate") or 0, params.get("LfoDelay") or 0
	local depth = (params.get("LfoDepth") or 0) / 127
	local phase0 = (params.get("LfoRestartSwitch") or 1) ~= 0 and 0 or LFO_FREE_PHASE
	local period, fade, span = lfoPeriod(rate), lfoFade(delay), LFO_SPAN

	-- room above and below for the readouts in the corners
	local pad = 8
	local x0, x1, y0, y1 = pad, w - pad, h * 0.15, h * 0.86
	local mid = (y0 + y1) * 0.5
	local amp = (y1 - y0) * 0.5
	local cols = math.max(1, math.floor(x1 - x0))
	local function tx(t) return x0 + (x1 - x0) * t / span end
	local function fadeAt(t) return (fade > 0) and math.min(t / fade, 1) or 1 end

	-- grid: the full swing, fixed time marks, the centre
	ctx.lineWidth = 1
	ctx.strokeStyle = COL_GRID
	dottedH(ctx, y0, x0, x1, 2, 4)
	dottedH(ctx, y1, x0, x1, 2, 4)
	for t = LFO_TICK_GRID, span - 1, LFO_TICK_GRID do dottedV(ctx, tx(t), y0, y1, 2, 4) end
	ctx.strokeStyle = COL_MARK
	line(ctx, x0, mid, x1, mid)

	-- the fade in: its slope, its end
	if fade > 0 then
		local xe = tx(math.min(fade, span))
		local k = math.min(fade, span) / fade
		ctx.strokeStyle = COL_MARK
		line(ctx, x0, mid, xe, mid - amp * depth * k)
		if not LFO_UNIPOLAR[wave] then line(ctx, x0, mid, xe, mid + amp * depth * k) end
		if fade <= span then dottedV(ctx, xe, y0 - 4, y1 + 4, 3, 3) end
	end

	-- a smooth curve through the shape, scaled and faded in
	local function curve(scale, faded)
		local n = cols * LFO_OVERSAMPLE
		ctx:beginPath()
		for i = 0, n do
			local t = span * i / n
			local v = shape(phase0 + t / period) * scale * (faded and fadeAt(t) or 1)
			local x, y = x0 + (x1 - x0) * i / n, mid - v * amp
			if i == 0 then ctx:moveTo(x, y) else ctx:lineTo(x, y) end
		end
		ctx:stroke()
	end

	local cyclePx = (x1 - x0) * period / span
	if cyclePx >= LFO_MIN_CYCLE_PX then
		-- the shape at full depth, faint, then the LFO as it runs
		if depth < 1 or fade > 0 then
			ctx.strokeStyle = COL_GHOST
			ctx.lineWidth = 1
			curve(1, false)
		end
		ctx.strokeStyle = COL_LINE
		ctx.lineWidth = 1.6
		ctx.lineJoin = "round"
		curve(depth, true)
		return
	end

	-- too many cycles to tell apart: the band they sweep, filled, its edges drawn
	local bottom = LFO_UNIPOLAR[wave] and 0 or -1
	local function edge(level, back)
		local a, b, s = 0, cols, 1
		if back then a, b, s = cols, 0, -1 end
		for c = a, b, s do
			local y = mid - level * depth * fadeAt(span * c / cols) * amp
			if c == a and not back then ctx:moveTo(x0 + c, y) else ctx:lineTo(x0 + c, y) end
		end
	end
	ctx.fillStyle = "#59d8c650"
	ctx:beginPath()
	edge(1, false)
	edge(bottom, true)
	ctx:closePath()
	ctx:fill()
	ctx.strokeStyle = COL_LINE
	ctx.lineWidth = 1.6
	ctx:beginPath()
	edge(1, false)
	ctx:stroke()
	ctx:beginPath()
	edge(bottom, false)
	ctx:stroke()
end

local function formatTime(ms)
	if ms < 1000 then return string.format("%d ms", math.floor(ms + 0.5)) end
	if ms < 10000 then return string.format("%.1f s", ms / 1000) end
	return string.format("%d s", math.floor(ms / 1000 + 0.5))
end

local function setText(id, text)
	local el = document:GetElementById(id)
	if el then el.inner_rml = text end
end

local function updateLfoLabels()
	local rate, delay = params.get("LfoRate") or 0, params.get("LfoDelay") or 0
	local hz = 1000 / lfoPeriod(rate)
	local rateText = hz < 1 and string.format("%.3f HZ", hz) or string.format("%.2f HZ", hz)
	if (params.get("LfoRestartSwitch") or 1) == 0 then rateText = rateText .. "   FREE RUN" end
	setText("lfoRate", rateText)
	setText("lfoDelay", delay > 0 and ("FADE IN " .. formatTime(lfoFade(delay))) or "")
	setText("lfoSpan", formatTime(LFO_SPAN))
end

local LFO_PARAMS = { "LfoWaveshape", "LfoRate", "LfoDepth", "LfoDelay", "LfoRestartSwitch" }

local function setupLfo()
	setupCanvas("lfoCanvas", LFO_PARAMS, paintLfo)
	for _, n in ipairs(LFO_PARAMS) do params.onChange(n, function() updateLfoLabels() end) end
	updateLfoLabels()
end

local function repaintGraphs()
	updateEnvRoutes()
	for n = 1, 3 do envRepaint(n) end
	local _, c = canvasFor("lfoCanvas")
	if c then c:repaint() end
	updateLfoLabels()
end

local function setupGraphs()
	for n = 1, 3 do setupEnvelope(n) end
	setupEnvRoutes()
	setupLfo()
	-- a drag goes on off the graph: moves and releases are caught document-wide
	document:AddEventListener("mousemove", function(ev) if g_drag then envDragMove(ev) end end)
	document:AddEventListener("mouseup", function() endDrag() end)
	-- Escape puts a drag back
	document:AddEventListener("keydown", function(ev)
		if not g_drag or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for k, v in pairs(g_drag.restore) do if params.get(k) ~= v then params.set(k, v) end end
		endDrag()
		ev:StopPropagation()
	end)
	-- a graph on a page that was hidden paints when its page shows
	document:AddEventListener("click", function() repaintGraphs() end)
end

-- Firmware names start with the model. VFX-SD keeps the VFX finish.
local function updateFinish(name)
	local sd1 = (name or ""):match("^SD%-1") ~= nil
	document:SetClass("sd1", sd1)
	-- Drag clones live outside the document and need their own finish.
	for v = 0, NUM_VOICES - 1 do
		document:GetElementById("voiceSel"..v):SetClass("sd1", sd1)
	end
end

local capabilities
local function waveChoices()
	local starts = capabilities.waveStarts
	local index = params.get("WaveClass") + 1
	soniq.limitOptions("WaveSelect", starts[index], math.min(starts[index+1], capabilities.waveCount) - 1)
end

local function firmwareChanged(name)
	updateFinish(name)
	local caps = soniq.capabilities()
	capabilities = caps
	document:GetElementById("deviceModel").inner_rml = caps.model
	document:SetClass("noDrumWave", caps.waveCount <= caps.drumWave)
	local classes = 0
	while classes < caps.drumClass and caps.waveStarts[classes+1] < caps.waveCount do classes = classes + 1 end
	local classSelect = document:GetElementById("WaveClassSelect")
	if document:IsClassSet("drumMode") then
		soniq.limitOptions("WaveClassSelect", caps.drumClass, caps.drumClass)
		classSelect:SetAttribute("disabled", "true")
	else
		classSelect:RemoveAttribute("disabled")
		soniq.limitOptions("WaveClassSelect", 0, classes - 1)
	end
	soniq.limitOptions("EffectType", 0, caps.effectCount - 1)
	waveChoices()
end

local version, keyVersion
function controls.onFrame()
	local rev, mode, count, keyRev, last, patch = soniq.state()
	if rev ~= version then
		version = rev
		programTablesLoaded(rev, mode)
		voicesLoaded(count)
		firmwareChanged(rom.getSelected())
		for v = 0, NUM_VOICES - 1 do updateVoiceLabel(v) end
	end
	if keyRev ~= keyVersion then
		keyVersion = keyRev
		if last >= 0 then programTableNote(last) end
	end
	patchKeysChanged(patch)
	voiceFrame()
end

function controls.onReady()
	setupProgramTables()
	setupVoices()
	controls.onFrame()
	rom.onChange(firmwareChanged)
	params.onChange("WaveClass", waveChoices)
	for voice = 0, NUM_VOICES - 1 do
		params.onChange("WaveName", function() updateVoiceLabel(voice) end, voice)
	end
	highlightVoice(params.getCurrentPart())
	params.onPartChanged(function(part)
		voiceChanged(part)
		highlightVoice(part)
		waveChoices()
		repaintGraphs()
	end)
	updateFxPanel()
	params.onChange("EffectType", updateFxPanel)
	setupGraphs()
end
