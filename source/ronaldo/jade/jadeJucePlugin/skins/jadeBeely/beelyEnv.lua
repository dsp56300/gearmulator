-- jadeBeely editor graphs, drawn on <canvas> via the Lua 2D context. Every graph
-- repaints when one of its parameters changes; the editable ones drag.
--
--   env<Kind><Tone>       PITCH / TVF / TVA envelopes of the TONE view: drag a
--                         point (shift locks the axis), hover reads it out
--   envThumb<Kind><Tone>  the same envelopes, small, in the PALETTE
--   eqCurve               PATCH EQ response, drag the low / mid / high nodes;
--                         hover reads the band out and lights its column title
--   tvfResp<Tone>         TVF response: mode, cutoff, resonance
--   tvaBias<Tone>         TVA bias: level over the keyboard
--   lfoWave<Tone><1|2>    LFO over time: waveform, rate, delay, fade, offset
--
-- The graphs mean what the JD-990's own LCD graphs mean (time scales, marker
-- positions, how each parameter moves them), drawn in the skin's style.
--   krCanvas              keyboard + key ranges of the four tones, drag the ends
--   vrLane<Tone>          velocity range response, 0..127
--   dlyTaps               delay taps (L orange, C green, R blue) and the
--                         feedback echoes of the centre tap
--
-- Canvas coordinates are px. mouse_x/mouse_y are context px, absPos() maps them
-- to a canvas.

local COL_GRID  = "#00000030"
local COL_GREEN = "#7ccf4f"
local COL_GFILL = "#7ccf4f1a"
local COL_ORNG  = "#e3923a"
local COL_OFILL = "#e3923a1a"
local COL_NODE  = "#d6efc6"
local COL_NODEO = "#f2d2ae"
local COL_BLUE  = "#5fb3e6"		-- WG / pitch
local COL_BFILL = "#5fb3e61a"
local COL_NODEB = "#c8e4f6"
local COL_DARK  = "#0a0b0a"
local COL_SUS   = "#ffffff09"

local function pget(name) return params.get(name) end
local function clamp(v, lo, hi) if v < lo then return lo elseif v > hi then return hi else return v end end

-- a time or frequency parameter's real value, read from its display text (the
-- value lists hold the JD-990's own tables): "440 ms", "1.02 s", "380 Hz", "1.1 kHz";
-- a note length ("1/8T", "1/4.") counts at 120 BPM
local function realValue(name)
	local t = params.getText(name) or ""
	local num, den, mod = t:match("^(%d+)/(%d+)([T%.]?)$")
	if num then
		local v = 2.0 * tonumber(num) / tonumber(den)
		if mod == "T" then v = v * 2 / 3 elseif mod == "." then v = v * 1.5 end
		return v
	end
	local n, unit = t:match("^([%d%.]+)%s*(%a+)$")
	n = tonumber(n) or 0
	if unit == "ms" then return n / 1000 elseif unit == "kHz" then return n * 1000 end
	return n
end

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

-- the pointer over the parts of a graph that react, the default elsewhere
local function pointerIf(el, on)
	local want = on and "pointer" or "default"
	if el:GetAttribute("data-cursor") ~= want then
		el:SetAttribute("data-cursor", want)
		el.style.cursor = want
	end
end

local function circle(ctx, x, y, r, fill, stroke)
	ctx:beginPath()
	ctx:arc(x, y, r, 0, math.pi * 2)
	ctx.fillStyle = fill
	ctx:fill()
	if stroke then
		ctx.strokeStyle = stroke
		ctx.lineWidth = 1.5
		ctx:stroke()
	end
end

local function grid(ctx, x0, y0, x1, y1, cols, rows)
	ctx.strokeStyle = COL_GRID
	ctx.lineWidth = 1
	for i = 1, cols - 1 do
		local x = x0 + (x1 - x0) * i / cols
		ctx:beginPath(); ctx:moveTo(x, y0); ctx:lineTo(x, y1); ctx:stroke()
	end
	for i = 1, rows - 1 do
		local y = y0 + (y1 - y0) * i / rows
		ctx:beginPath(); ctx:moveTo(x0, y); ctx:lineTo(x1, y); ctx:stroke()
	end
end

-- a canvas element with a paint function and repaints on parameter changes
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
	for _, n in ipairs(names) do
		params.onChange(n, function() canvas:repaint() end)
	end
	canvas:repaint()
	return el, canvas
end

-- ---- envelopes ------------------------------------------------------------------

-- "TvfEnvTime2" -> T2, "PEnvLevel0" -> L0, ...Sustain -> LS
local function shortLabel(pname)
	if pname:find("Sustain") then return "LS" end
	local n = pname:match("Time(%d)$")
	if n then return "T" .. n end
	n = pname:match("Level(%d)$")
	if n then return "L" .. n end
	return pname
end

-- one entry per plotted point: its TIME (x) and LEVEL (y) parameter, nil = fixed
local function envBreakpoints(kind, tone)
	local p = "Tone" .. tone
	if kind == "Pitch" then
		return true, {
			{l = p.."PEnvLevel0"},
			{t = p.."PEnvTime1", l = p.."PEnvLevel1"},
			{t = p.."PEnvTime2", l = p.."PEnvSustain"},
			{t = p.."PEnvTime3", l = p.."PEnvLevel3", rel = true},
		}
	elseif kind == "Tvf" then
		return false, {
			{},
			{t = p.."TvfEnvTime1", l = p.."TvfEnvLevel1"},
			{t = p.."TvfEnvTime2", l = p.."TvfEnvLevel2"},
			{t = p.."TvfEnvTime3", l = p.."TvfEnvSustain"},
			{t = p.."TvfEnvTime4", l = p.."TvfEnvLevel4", rel = true},
		}
	else
		return false, {
			{},
			{t = p.."TvaEnvTime1", l = p.."TvaEnvLevel1"},
			{t = p.."TvaEnvTime2", l = p.."TvaEnvLevel2"},
			{t = p.."TvaEnvTime3", l = p.."TvaEnvSustain"},
			{t = p.."TvaEnvTime4", rel = true},
		}
	end
end

-- points = {t = raw stage time, l = 0..100}, levels normalised over each
-- parameter's own range (bipolar levels sit at 50 when centred)
local function envSpec(kind, tone)
	local bipolar, bpmap = envBreakpoints(kind, tone)
	local pts, names, seen = {}, {}, {}
	for i, b in ipairs(bpmap) do
		local l = 0
		if b.l then
			local info = params.getInfo(b.l)
			local span = (info and (info.max - info.min)) or 100
			if span == 0 then span = 1 end
			l = (pget(b.l) - (info and info.min or 0)) / span * 100.0
		end
		pts[i] = { t = b.t and pget(b.t) or 0, l = l }
		if b.t and not seen[b.t] then seen[b.t] = true; names[#names + 1] = b.t end
		if b.l and not seen[b.l] then seen[b.l] = true; names[#names + 1] = b.l end
	end
	return pts, bipolar, names, bpmap
end

-- Time axis as the JD-990 draws it on its Env Form pages: one time unit is
-- 0.24% of the width, so the stages before the sustain (at most 3 x 100) end
-- before a key-off marker at 75%; the sustain level holds up to the marker and
-- the release stage runs after it, at the same scale.
local ENV_UNIT, ENV_KEYOFF = 0.0024, 0.75

local function drawEnv(ctx, w, h, kind, tone, thumb)
	local pts, bipolar, _, bpmap = envSpec(kind, tone)
	local pad = thumb and 3 or 10
	local x0, x1, y0, y1 = pad, w - pad, pad, h - pad
	local unit = (x1 - x0) * ENV_UNIT
	local xk = x0 + (x1 - x0) * ENV_KEYOFF
	local line, fill, node = COL_GREEN, COL_GFILL, COL_NODE
	if kind == "Tvf" then line, fill, node = COL_ORNG, COL_OFILL, COL_NODEO end
	if kind == "Pitch" then line, fill, node = COL_BLUE, COL_BFILL, COL_NODEB end

	if not thumb then grid(ctx, x0, y0, x1, y1, 10, 4) end

	local baseline = y1
	if bipolar then
		baseline = (y0 + y1) * 0.5
		ctx.strokeStyle = "#00000060"
		ctx.lineWidth = 1
		ctx:beginPath(); ctx:moveTo(x0, baseline); ctx:lineTo(x1, baseline); ctx:stroke()
	end

	-- breakpoints (sx, sy) and the polyline through them, which also holds the
	-- sustain to the key-off marker and the last level to the end
	local sx, sy = {}, {}
	local lx, ly = {}, {}
	local acc = 0
	local susY
	for i = 1, #pts do
		local b = bpmap[i]
		local y = y1 - (y1 - y0) * (pts[i].l / 100.0)
		if b.rel then
			-- hold the sustain to key off, then the release
			lx[#lx + 1], ly[#ly + 1] = xk, susY or ly[#ly]
			sx[i] = xk + pts[i].t * unit
		else
			acc = acc + pts[i].t
			sx[i] = x0 + acc * unit
		end
		sy[i] = y
		lx[#lx + 1], ly[#ly + 1] = sx[i], sy[i]
		if b.l and b.l:find("Sustain") then susY = y end
	end
	lx[#lx + 1], ly[#ly + 1] = x1, ly[#ly]

	-- the stretch the envelope holds while the key is down
	if susY and not thumb then
		local susX
		for i, b in ipairs(bpmap) do
			if b.l and b.l:find("Sustain") then susX = sx[i] end
		end
		ctx.fillStyle = COL_SUS
		ctx:fillRect(susX, y0, math.max(xk - susX, 2), y1 - y0)
	end

	-- key off
	if not thumb then
		ctx.strokeStyle = "#ffffff30"
		ctx.lineWidth = 1
		for y = y0, y1, 6 do
			ctx:beginPath(); ctx:moveTo(xk, y); ctx:lineTo(xk, math.min(y + 3, y1)); ctx:stroke()
		end
	end

	ctx.fillStyle = fill
	ctx:beginPath()
	ctx:moveTo(lx[1], baseline)
	for i = 1, #lx do ctx:lineTo(lx[i], ly[i]) end
	ctx:lineTo(lx[#lx], baseline)
	ctx:closePath()
	ctx:fill()

	ctx.strokeStyle = line
	ctx.lineWidth = thumb and 1.2 or 2
	ctx:beginPath()
	ctx:moveTo(lx[1], ly[1])
	for i = 2, #lx do ctx:lineTo(lx[i], ly[i]) end
	ctx:stroke()

	if not thumb then
		for i = 1, #pts do circle(ctx, sx[i], sy[i], 4.5, COL_DARK, node) end
	end

	return { sx = sx, sy = sy, x0 = x0, x1 = x1, y0 = y0, y1 = y1, unit = unit, xk = xk, pts = pts, bpmap = bpmap }
end

local g_env, g_drag = {}, nil

-- what a drag may change, as it was when the drag started: Escape puts it back
local function snapshot(names)
	local r = {}
	for _, n in ipairs(names) do r[n] = pget(n) end
	return r
end

local function nearestPoint(g, lx, ly)
	local best, bestD
	for i, b in ipairs(g.bpmap) do
		if b.t or b.l then
			local dx, dy = lx - g.sx[i], ly - g.sy[i]
			local d = dx * dx + dy * dy
			if not bestD or d < bestD then bestD, best = d, i end
		end
	end
	local reach = 0.12 * (g.x1 - g.x0)
	if best and bestD <= reach * reach then return best end
	return nil
end

local function showTip(g, idx)
	if not g.tip then return end
	local b = g.bpmap[idx]
	if not b or not (b.t or b.l) then g.tip.style.display = "none"; return end
	local parts = {}
	if b.t then parts[#parts + 1] = shortLabel(b.t) .. " " .. params.getText(b.t) end
	if b.l then parts[#parts + 1] = shortLabel(b.l) .. " " .. params.getText(b.l) end
	g.tip.inner_rml = table.concat(parts, "   ")
	g.tip.style.display = "block"
end

local function hideTip(g) if g and g.tip then g.tip.style.display = "none" end end

local function envDragMove(ev)
	local d = g_drag
	if not d or d.kind ~= "env" then return end
	local g = g_env[d.id]; if not g then return end
	local b = g.bpmap[d.idx]
	local mx, my = ev.parameters.mouse_x - d.ax, ev.parameters.mouse_y - d.ay

	local doT, doL = true, true
	if (ev.parameters.shift_key or 0) ~= 0 then
		if math.abs(mx - d.lx) >= math.abs(my - d.ly) then doL = false else doT = false end
	end

	-- relative: the point moves with the pointer from where it was grabbed, it
	-- does not jump to the pointer (the grab reach is generous)
	local lx, ly = mx + d.ox, my + d.oy

	if b.l and doL then
		local info = params.getInfo(b.l)
		local span = info.max - info.min; if span == 0 then span = 1 end
		local norm = clamp((g.y1 - ly) / (g.y1 - g.y0), 0.0, 1.0)
		params.set(b.l, math.floor(info.min + norm * span + 0.5))
	end
	if b.t and doT then
		local info = params.getInfo(b.t)
		local t
		if b.rel then
			t = (lx - g.xk) / g.unit
		else
			local accBefore = 0
			for k = 1, d.idx - 1 do
				if not g.bpmap[k].rel then accBefore = accBefore + g.pts[k].t end
			end
			t = (lx - g.x0) / g.unit - accBefore
		end
		params.set(b.t, math.floor(clamp(t, info.min, info.max) + 0.5))
	end
	showTip(g, d.idx)
end

local function setupEnv(kind, tone)
	local id = "env" .. kind .. tone
	local _, _, names = envSpec(kind, tone)
	local tip = document:GetElementById("envTip" .. kind .. tone)
	local el = setupCanvas(id, names, function(ctx, w, h)
		local g = drawEnv(ctx, w, h, kind, tone, false)
		g.tip = tip
		g_env[id] = g
	end)
	if el then
		el:AddEventListener("mousedown", function(ev)
			local g = g_env[id]; if not g then return end
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = nearestPoint(g, lx, ly)
			if idx then
				local b = g.bpmap[idx]
				g_drag = { kind = "env", id = id, idx = idx, ax = ax, ay = ay, lx = lx, ly = ly,
				           ox = g.sx[idx] - lx, oy = g.sy[idx] - ly, restore = snapshot({ b.t, b.l }) }
				showTip(g, idx)
				ev:StopPropagation()
			end
		end)
		el:AddEventListener("mousemove", function(ev)
			if g_drag then return end
			local g = g_env[id]; if not g then return end
			local ax, ay = absPos(el)
			local idx = nearestPoint(g, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			if idx then showTip(g, idx) else hideTip(g) end
			pointerIf(el, idx ~= nil)
		end)
		el:AddEventListener("mouseout", function() if not g_drag then hideTip(g_env[id]) end end)
	end

	setupCanvas("envThumb" .. kind .. tone, names, function(ctx, w, h) drawEnv(ctx, w, h, kind, tone, true) end)
end

-- ---- EQ -------------------------------------------------------------------------

-- Low/high frequency and Q are the parameters' value lists; Mid Freq has 17
-- steps, 200 Hz to 8 kHz in third octaves.
local EQ_LOW_FREQ  = { 200, 400 }
local EQ_MID_FREQ  = { 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000 }
local EQ_MID_Q     = { 0.5, 1.0, 2.0, 4.0, 9.0 }
local EQ_HIGH_FREQ = { 4000, 8000 }
local EQ_PARAMS = { "PatchEqLowFreq", "PatchEqLowGain", "PatchEqMidFreq", "PatchEqMidQ", "PatchEqMidGain", "PatchEqHighFreq", "PatchEqHighGain" }
local FS = 44100.0
local F_LO, F_HI, DB_RANGE = 20, 20000, 15

local function biquadDb(b0, b1, b2, a0, a1, a2, f)
	local w = 2 * math.pi * f / FS
	local c1, s1, c2, s2 = math.cos(w), math.sin(w), math.cos(2 * w), math.sin(2 * w)
	local nr, ni = b0 + b1 * c1 + b2 * c2, -(b1 * s1 + b2 * s2)
	local dr, di = a0 + a1 * c1 + a2 * c2, -(a1 * s1 + a2 * s2)
	return 10 * math.log((nr * nr + ni * ni) / (dr * dr + di * di), 10)
end

local function shelfDb(f, f0, gain, high)
	local A = 10 ^ (gain / 40)
	local w0 = 2 * math.pi * f0 / FS
	local cw, alpha = math.cos(w0), math.sin(w0) / 2 * math.sqrt(2)
	local sA = 2 * math.sqrt(A) * alpha
	if high then
		return biquadDb(A * ((A + 1) + (A - 1) * cw + sA), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - sA),
			(A + 1) - (A - 1) * cw + sA, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - sA, f)
	end
	return biquadDb(A * ((A + 1) - (A - 1) * cw + sA), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - sA),
		(A + 1) + (A - 1) * cw + sA, -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - sA, f)
end

local function peakDb(f, f0, gain, q)
	local A = 10 ^ (gain / 40)
	local w0 = 2 * math.pi * f0 / FS
	local cw, alpha = math.cos(w0), math.sin(w0) / (2 * q)
	return biquadDb(1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A, f)
end

local function pick(list, v) return list[clamp(math.floor(v + 0.5), 0, #list - 1) + 1] end
local function gainDb(name) return pget(name) - 15 end   -- 0..30 = -15..+15 dB

local g_eq = nil
local g_eqHover = nil    -- band id ("L", "M", "H") under the pointer or being dragged
local EQ_NAME = { L = "LOW", M = "MID", H = "HIGH" }

-- at: where the band's node sits, as a ratio of its frequency. The shelves' nodes
-- go an octave outwards, onto the shelf and away from the mid band's node.
local function eqBands()
	return {
		{ id = "L", f = pick(EQ_LOW_FREQ, pget("PatchEqLowFreq")), g = gainDb("PatchEqLowGain"), fp = "PatchEqLowFreq", gp = "PatchEqLowGain", list = EQ_LOW_FREQ, at = 0.5 },
		{ id = "M", f = pick(EQ_MID_FREQ, pget("PatchEqMidFreq")), g = gainDb("PatchEqMidGain"), fp = "PatchEqMidFreq", gp = "PatchEqMidGain", list = EQ_MID_FREQ, at = 1 },
		{ id = "H", f = pick(EQ_HIGH_FREQ, pget("PatchEqHighFreq")), g = gainDb("PatchEqHighGain"), fp = "PatchEqHighFreq", gp = "PatchEqHighGain", list = EQ_HIGH_FREQ, at = 2 },
	}
end

-- One colour per band (node, own curve, readout, column title), the combined
-- curve neutral on top; a log grid with stronger decades, a 0 dB line. The
-- labels are RML spans placed with the same proportions (EQ_PAD_Y).
local EQ_COL  = { L = "#e3923a", M = "#7ccf4f", H = "#5fb3e6" }
local EQ_PAD_Y = 0.06    -- of the height, above +15 and below -15 dB

local function roundRect(ctx, x, y, w, h, r)
	ctx:beginPath()
	ctx:moveTo(x + r, y)
	ctx:lineTo(x + w - r, y); ctx:arc(x + w - r, y + r, r, -math.pi / 2, 0)
	ctx:lineTo(x + w, y + h - r); ctx:arc(x + w - r, y + h - r, r, 0, math.pi / 2)
	ctx:lineTo(x + r, y + h); ctx:arc(x + r, y + h - r, r, math.pi / 2, math.pi)
	ctx:lineTo(x, y + r); ctx:arc(x + r, y + r, r, math.pi, math.pi * 1.5)
	ctx:closePath()
end

-- the plot's backdrop, shared with the effect graphs (beelyFxGraphs.lua)
function beelyGraphBackdrop(ctx, w, h)
	local g = ctx:createLinearGradient(0, 0, 0, h)
	g:addColorStop(0, "#161916")
	g:addColorStop(1, "#0b0c0b")
	ctx.fillStyle = g
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
end

-- The plot's geometry and the node positions for a w x h canvas. The paint uses
-- it, and so does the readout, from the message thread: a paint function runs on
-- the render thread inside the render pass and must not touch the DOM.
local function eqLayout(w, h)
	local L = { w = w, h = h, bands = eqBands(), q = pick(EQ_MID_Q, pget("PatchEqMidQ")) }
	L.x0, L.x1 = 0, w
	L.y0, L.y1 = h * EQ_PAD_Y, h * (1 - EQ_PAD_Y)
	L.yMid = (L.y0 + L.y1) * 0.5
	L.lfLo, L.lfHi = math.log(F_LO), math.log(F_HI)
	L.fx = function(f) return L.x0 + (L.x1 - L.x0) * (math.log(f) - L.lfLo) / (L.lfHi - L.lfLo) end
	L.dy = function(db) return L.yMid - clamp(db / DB_RANGE, -1, 1) * (L.y1 - L.y0) * 0.5 end
	local b = L.bands
	L.own = {
		L = function(fr) return shelfDb(fr, b[1].f, b[1].g, false) end,
		M = function(fr) return peakDb(fr, b[2].f, b[2].g, L.q) end,
		H = function(fr) return shelfDb(fr, b[3].f, b[3].g, true) end,
	}
	L.response = function(fr) return L.own.L(fr) + L.own.M(fr) + L.own.H(fr) end

	-- A node sits on the curve at its band's frequency (times at): the bands
	-- overlap, so the band's own gain would leave it floating off the line.
	-- Dragging is therefore relative (eqDragMove).
	L.nodes = {}
	for _, band in ipairs(b) do
		local f = band.f * band.at
		L.nodes[#L.nodes + 1] = { x = L.fx(f), y = L.dy(L.response(f)), b = band }
	end
	-- two bands on the same frequency would hide one node under the other: move
	-- them apart a little so both can be grabbed (a drag snaps to the frequency
	-- under the pointer, so this does not change what it sets)
	local nodes = L.nodes
	for i = 1, #nodes - 1 do
		for j = i + 1, #nodes do
			if math.abs(nodes[i].x - nodes[j].x) < 14 and math.abs(nodes[i].y - nodes[j].y) < 14 then
				nodes[i].x = nodes[i].x - 8
				nodes[j].x = nodes[j].x + 8
			end
		end
	end
	for _, nd in ipairs(nodes) do nd.x = clamp(nd.x, 6, w - 6) end
	return L
end

local function drawEq(ctx, w, h)
	local L = eqLayout(w, h)
	g_eq = L
	local bands, x0, x1, y0, y1, yMid = L.bands, L.x0, L.x1, L.y0, L.y1, L.yMid
	local lfLo, lfHi, fx, dy, own, response = L.lfLo, L.lfHi, L.fx, L.dy, L.own, L.response

	beelyGraphBackdrop(ctx, w, h)

	-- grid: 2..9 of every decade faint, the decades and the dB steps a little
	-- stronger, 0 dB clearest
	ctx.lineWidth = 1
	for dec = 1, 4 do
		for m = 1, 9 do
			local f = m * 10 ^ dec
			if f >= F_LO and f <= F_HI then
				ctx.strokeStyle = m == 1 and "#ffffff16" or "#ffffff08"
				ctx:beginPath(); ctx:moveTo(fx(f), 0); ctx:lineTo(fx(f), h); ctx:stroke()
			end
		end
	end
	for _, db in ipairs({ -10, -5, 5, 10 }) do
		ctx.strokeStyle = "#ffffff0c"
		ctx:beginPath(); ctx:moveTo(0, dy(db)); ctx:lineTo(w, dy(db)); ctx:stroke()
	end
	ctx.strokeStyle = "#ffffff30"
	ctx:beginPath(); ctx:moveTo(0, yMid); ctx:lineTo(w, yMid); ctx:stroke()

	local n = math.max(48, math.floor(w / 2))
	local function trace(fn)
		local xs, ys = {}, {}
		for i = 0, n do
			local fr = math.exp(lfLo + (lfHi - lfLo) * i / n)
			xs[#xs + 1] = x0 + (x1 - x0) * i / n
			ys[#ys + 1] = dy(fn(fr))
		end
		return xs, ys
	end
	local function area(xs, ys)
		ctx:beginPath()
		ctx:moveTo(xs[1], yMid)
		for i = 1, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:lineTo(xs[#xs], yMid)
		ctx:closePath()
	end
	local function line(xs, ys)
		ctx:beginPath()
		ctx:moveTo(xs[1], ys[1])
		for i = 2, #xs do ctx:lineTo(xs[i], ys[i]) end
	end

	-- each band on its own, faint; the one under the pointer filled
	for _, b in ipairs(bands) do
		local xs, ys = trace(own[b.id])
		if b.id == g_eqHover then
			ctx.fillStyle = EQ_COL[b.id] .. "30"
			area(xs, ys); ctx:fill()
			ctx.strokeStyle = EQ_COL[b.id] .. "c0"
		else
			ctx.strokeStyle = EQ_COL[b.id] .. "50"
		end
		ctx.lineWidth = 1.2
		line(xs, ys); ctx:stroke()
	end

	-- the sum: a soft fill that grows away from 0 dB, then the curve
	local xs, ys = trace(response)
	local fill = ctx:createLinearGradient(0, y0, 0, y1)
	fill:addColorStop(0, "#e8f2e030")
	fill:addColorStop(0.5, "#e8f2e004")
	fill:addColorStop(1, "#e8f2e030")
	ctx.fillStyle = fill
	area(xs, ys); ctx:fill()
	ctx.strokeStyle = "#e8f2e0"
	ctx.lineWidth = 2
	line(xs, ys); ctx:stroke()

	for _, nd in ipairs(L.nodes) do
		local col = EQ_COL[nd.b.id]
		if nd.b.id == g_eqHover then
			circle(ctx, nd.x, nd.y, 9, col, "#ffffff")
		else
			circle(ctx, nd.x, nd.y, 6.5, COL_DARK, col)
		end
	end
end

-- the readout floats above the node under the pointer; the band's column title
-- lights up
local function eqShowHover(canvas)
	-- the nodes where the values are now, at the size of the last paint
	if g_eq and g_eq.w then g_eq = eqLayout(g_eq.w, g_eq.h) end
	local tip = document:GetElementById("eqTip")
	for id in pairs(EQ_NAME) do
		local t = document:GetElementById("eqBand" .. id)
		if t then t:SetClass("hl", id == g_eqHover) end
	end
	if tip then
		local nd = nil
		for _, x in ipairs(g_eq and g_eq.nodes or {}) do if x.b.id == g_eqHover then nd = x end end
		if nd then
			local b = nd.b
			local txt = '<span style="color: ' .. EQ_COL[b.id] .. ';">' .. EQ_NAME[b.id] .. '</span>   ' ..
				params.getText(b.fp) .. "   " .. params.getText(b.gp)
			if b.id == "M" then txt = txt .. "   Q " .. params.getText("PatchEqMidQ") end
			tip.inner_rml = txt
			-- canvas px; the tip shares the canvas' offset parent
			local cv = document:GetElementById("eqCurve")
			local ox, oy = cv and cv.offset_left or 0, cv and cv.offset_top or 0
			local below = nd.y < 46
			tip:SetClass("below", below)
			tip.style.left = string.format("%.1fpx", ox + clamp(nd.x, 90, (g_eq.w or 0) - 90))
			tip.style.top = string.format("%.1fpx", oy + nd.y + (below and 14 or -14))
			tip.style.display = "block"
		else
			tip.style.display = "none"
		end
	end
	if canvas then canvas:repaint() end
end

local function eqNodeAt(lx, ly, radius)
	local best, bestD
	for _, nd in ipairs(g_eq and g_eq.nodes or {}) do
		local d = (lx - nd.x) ^ 2 + (ly - nd.y) ^ 2
		if not bestD or d < bestD then bestD, best = d, nd end
	end
	if best and bestD < radius * radius then return best end
	return nil
end

local g_eqCanvas = nil

local function setupEq()
	local el, canvas = setupCanvas("eqCurve", EQ_PARAMS, function(ctx, w, h) drawEq(ctx, w, h) end)
	if not el then return end
	g_eqCanvas = canvas
	el:AddEventListener("mousedown", function(ev)
		if not g_eq then return end
		local ax, ay = absPos(el)
		local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
		local nd = eqNodeAt(lx, ly, 30)
		if nd then
			g_drag = { kind = "eq", band = nd.b, ax = ax, ay = ay, ly = ly, gain = pget(nd.b.gp),
			           restore = snapshot({ nd.b.fp, nd.b.gp }) }
			g_eqHover = nd.b.id
			eqShowHover(canvas)
			ev:StopPropagation()
		end
	end)
	el:AddEventListener("mousemove", function(ev)
		if g_drag or not g_eq then return end
		local ax, ay = absPos(el)
		local nd = eqNodeAt(ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay, 24)
		pointerIf(el, nd ~= nil)
		local id = nd and nd.b.id or nil
		if id ~= g_eqHover then g_eqHover = id; eqShowHover(canvas) end
	end)
	el:AddEventListener("mouseout", function()
		if g_drag and g_drag.kind == "eq" then return end
		if g_eqHover then g_eqHover = nil; eqShowHover(canvas) end
	end)
	-- the readout follows the values (a drag, the knobs, automation)
	for _, n in ipairs(EQ_PARAMS) do
		params.onChange(n, function() if g_eqHover then eqShowHover(nil) end end)
	end
end

local function eqDragMove(ev)
	local d = g_drag
	if not d or d.kind ~= "eq" or not g_eq then return end
	local g = g_eq
	local lx, ly = ev.parameters.mouse_x - d.ax, ev.parameters.mouse_y - d.ay
	-- y: gain relative to where the drag started, at the graph's dB scale
	local delta = (d.ly - ly) / ((g.y1 - g.y0) * 0.5) * DB_RANGE
	params.set(d.band.gp, math.floor(clamp(d.gain + delta, 0, 30) + 0.5))
	-- x picks the nearest of the band's frequencies, read back through the node's
	-- offset (at) so the node stays under the pointer
	local f = math.exp(g.lfLo + (g.lfHi - g.lfLo) * clamp((lx - g.x0) / (g.x1 - g.x0), 0, 1)) / d.band.at
	local bestI, bestD = 0, nil
	for i, v in ipairs(d.band.list) do
		local dd = math.abs(math.log(v) - math.log(f))
		if not bestD or dd < bestD then bestD, bestI = dd, i - 1 end
	end
	params.set(d.band.fp, bestI)
end

-- ---- LFO -----------------------------------------------------------------------

-- What the JD-990 shows on its LFO pages: the waveform over time from key on.
--   delay  the line stays flat up to delay x 0.75% of the width (100 and the
--          release setting both land on 75%)
--   fade   positive: after the delay the depth grows from zero over |fade| x
--          1.5% of the width; negative: the LFO starts at full depth, the delay
--          is the time before it fades out over the same span
--   rate   one cycle is (103 - rate) / 134 of the width, at least 3 / 134
--   offset "+" moves the wave into the upper half, "-" into the lower one
-- Dotted markers sit at the end of the delay and of the fade.

-- 0 TRI, 1 SIN, 2 SAW, 3 SQU, 4 TRP, 5 S&H, 6 RND, 7 CHS, phase 0..1 from the start
local RAND = { 0.62, -0.28, 0.91, -0.73, 0.18, -0.95, 0.47, -0.12, 0.81, -0.55, 0.33, -0.86, 0.05, 0.71, -0.4, 0.24 }
local function lfoValue(wave, ph)
	local p = ph % 1
	if wave == 0 then
		return p < 0.25 and 4 * p or (p < 0.75 and 2 - 4 * p or 4 * p - 4)
	elseif wave == 1 then
		return math.sin(p * 2 * math.pi)
	elseif wave == 2 then
		return p < 0.5 and 2 * p or 2 * p - 2              -- ramp up from the centre, drop, ramp up
	elseif wave == 3 then
		return p < 0.5 and 1 or -1
	elseif wave == 4 then
		return clamp(1 - math.abs(((p + 0.25) % 1) * 4 - 2), -0.5, 0.5) * 2
	elseif wave == 5 then
		return RAND[math.floor(ph) % #RAND + 1]
	elseif wave == 6 then
		local i = math.floor(ph * 2)
		local a, b = RAND[i % #RAND + 1], RAND[(i + 1) % #RAND + 1]
		local t = ph * 2 - i
		return a + (b - a) * t
	else
		local i = math.floor(ph * 9)
		return RAND[i % #RAND + 1] * (0.5 + 0.5 * RAND[(i * 7) % #RAND + 1])
	end
end

local function setupLfo(tone, k)
	local l = "Tone" .. tone .. "Lfo" .. k
	local names = { l .. "Waveform", l .. "Rate", l .. "Delay", l .. "Fade", l .. "Offset" }
	setupCanvas("lfoWave" .. tone .. k, names, function(ctx, w, h)
		local wave, rate = pget(l .. "Waveform"), pget(l .. "Rate")
		local delay, fade = pget(l .. "Delay"), pget(l .. "Fade") - 50
		local offset = clamp(pget(l .. "Offset"), 0, 2)     -- 0 "+", 1 "0", 2 "-"
		local pad = 5
		local x0, x1 = pad, w - pad
		local mid = h * 0.5
		local amp = (h * 0.5 - pad) * (offset == 1 and 0.85 or 0.45)
		local shift = offset == 0 and amp or (offset == 2 and -amp or 0)

		local dx = clamp(delay, 0, 100) * 0.0075
		local fx = math.abs(fade) * 0.015
		local period = math.max(103 - rate, 3) / 134
		local fadeOut = fade < 0
		local start = fadeOut and 0 or dx            -- where the wave's phase starts

		ctx.strokeStyle = "#00000060"
		ctx.lineWidth = 1
		ctx:beginPath(); ctx:moveTo(x0, mid); ctx:lineTo(x1, mid); ctx:stroke()

		-- markers at the end of the delay and of the fade
		ctx.strokeStyle = "#ffffff30"
		for _, m in ipairs({ dx, fade ~= 0 and dx + fx or -1 }) do
			if m > 0 and m <= 1 then
				local x = x0 + (x1 - x0) * m
				for y = pad, h - pad, 5 do ctx:beginPath(); ctx:moveTo(x, y); ctx:lineTo(x, y + 2); ctx:stroke() end
			end
		end

		ctx.strokeStyle = COL_GREEN
		ctx.lineWidth = 2
		ctx:beginPath()
		local n = math.max(64, math.floor((x1 - x0)))
		for i = 0, n do
			local t = i / n
			local depth
			if fadeOut then
				depth = t < dx and 1 or (fx > 0 and clamp(1 - (t - dx) / fx, 0, 1) or 0)
			elseif t < dx then
				depth = 0
			else
				depth = fx > 0 and clamp((t - dx) / fx, 0, 1) or 1
			end
			local v = 0
			if depth > 0 and t >= start then v = lfoValue(wave, (t - start) / period) * depth end
			local y = mid - (v * amp + (depth > 0 and shift * depth or 0))
			local x = x0 + (x1 - x0) * t
			if i == 0 then ctx:moveTo(x, y) else ctx:lineTo(x, y) end
		end
		ctx:stroke()
	end)
end

-- ---- TVF response ----------------------------------------------------------------

-- What the JD-990 shows on its TVF page, on a 63-step x axis: the passband at
-- 60% of the height, the cutoff knee at step 8 + cutoff / 2, a fixed 6-step
-- roll-off, and a resonance bump at the knee whose height follows Resonance.
-- HPF is the low pass mirrored around a knee two steps earlier, BPF the two
-- slopes together.
local TVF_PASS = 0.604
local TVF_SLOPE = { 0.56, 0.47, 0.385, 0.297, 0.165, 0.088, 0 }            -- 1..7 steps past the knee
local TVF_BUMP = { [-6] = 0.088, [-5] = 0.176, [-4] = 0.264, [-3] = 0.308, [-2] = 0.352, [-1] = 0.308,
                   [0] = 0.22, [1] = 0.132, [2] = 0.088, [3] = -0.044, [4] = -0.132, [5] = -0.077 }   -- at resonance 100

local function tableAt(t, d, lo, hi, def)
	if d <= lo then return t[lo] or def end
	if d >= hi then return t[hi] or def end
	local i = math.floor(d)
	local a, b = t[i] or def, t[i + 1] or def
	return a + (b - a) * (d - i)
end

local function lowPass(d)                 -- d = steps past the knee
	if d <= 0 then return TVF_PASS end
	if d >= 7 then return 0 end
	local i = math.floor(d)
	local a = i == 0 and TVF_PASS or TVF_SLOPE[i]
	return a + (TVF_SLOPE[i + 1] - a) * (d - i)
end

local function setupTvfResp(tone)
	local p = "Tone" .. tone .. "Tvf"
	setupCanvas("tvfResp" .. tone, { p .. "FilterMode", p .. "Cutoff", p .. "Resonance" }, function(ctx, w, h)
		local mode = pget(p .. "FilterMode")       -- 0 HPF, 1 BPF, 2 LPF
		local cutoff, res = pget(p .. "Cutoff"), pget(p .. "Resonance") / 100
		local pad = 6
		local x0, x1, y0, y1 = pad, w - pad, pad, h - pad
		local k = 8 + cutoff / 2
		local kh = k - 2

		local function level(u)
			if mode == 2 then
				return lowPass(u - k) + res * tableAt(TVF_BUMP, u - k, -6, 5, 0)
			elseif mode == 0 then
				return lowPass(kh - u) + res * tableAt(TVF_BUMP, kh - u, -6, 5, 0)
			end
			local c = (k + kh) / 2
			local bump = math.max(0, 0.176 - math.abs(u - c) * 0.022) * 2
			return math.min(lowPass(u - k), lowPass(kh - u)) + res * bump
		end

		grid(ctx, x0, y0, x1, y1, 4, 3)
		local n = math.max(63, math.floor((x1 - x0) / 2))
		local xs, ys = {}, {}
		for i = 0, n do
			local u = 63 * i / n
			xs[#xs + 1] = x0 + (x1 - x0) * i / n
			ys[#ys + 1] = y1 - (y1 - y0) * clamp(level(u), 0, 1)
		end
		ctx.fillStyle = COL_OFILL
		ctx:beginPath()
		ctx:moveTo(xs[1], y1)
		for i = 1, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:lineTo(xs[#xs], y1)
		ctx:closePath()
		ctx:fill()
		ctx.strokeStyle = COL_ORNG
		ctx.lineWidth = 2
		ctx:beginPath()
		ctx:moveTo(xs[1], ys[1])
		for i = 2, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:stroke()
	end)
end

-- ---- TVA bias -------------------------------------------------------------------

-- The JD-990's Bias page: level over the keyboard. Flat at 0 dB, bending at
-- the bias point on the side the direction gives (both for UP&LOW), up for a
-- positive level, down for a negative one; at level 10 the line spans half the
-- height in 19 keys, steeper or flatter with the level.
local function setupTvaBias(tone)
	local p = "Tone" .. tone .. "Tva"
	setupCanvas("tvaBias" .. tone, { p .. "BiasDir", p .. "BiasPoint", p .. "BiasLevel" }, function(ctx, w, h)
		local dir, pt, lvl = pget(p .. "BiasDir"), pget(p .. "BiasPoint"), pget(p .. "BiasLevel") - 10
		local pad = 6
		local x0, x1, y0, y1 = pad, w - pad, pad, h - pad
		local mid = (y0 + y1) * 0.5
		local function nx(n) return x0 + (x1 - x0) * n / 127 end

		ctx.strokeStyle = "#00000060"
		ctx.lineWidth = 1
		ctx:beginPath(); ctx:moveTo(x0, mid); ctx:lineTo(x1, mid); ctx:stroke()
		ctx.strokeStyle = "#ffffff30"
		for y = y0, y1, 5 do ctx:beginPath(); ctx:moveTo(nx(pt), y); ctx:lineTo(nx(pt), y + 2); ctx:stroke() end

		ctx.strokeStyle = COL_GREEN
		ctx.lineWidth = 2
		ctx:beginPath()
		for n = 0, 127 do
			local dn = 0
			if dir == 0 and n > pt then dn = n - pt
			elseif dir == 1 and n < pt then dn = pt - n
			elseif dir == 2 then dn = math.abs(n - pt) end
			local g = clamp(lvl / 10 * dn / 19, -1, 1)
			local y = mid - g * (y1 - y0) * 0.5
			if n == 0 then ctx:moveTo(nx(n), y) else ctx:lineTo(nx(n), y) end
		end
		ctx:stroke()
	end)
end

-- ---- keyboard + key ranges ----------------------------------------------------------

local WHITE = { [0] = 0, [2] = 1, [4] = 2, [5] = 3, [7] = 4, [9] = 5, [11] = 6 }
local NUM_WHITE = 75   -- C-1 .. G9

local function keyGeom(n, ww)
	local o, s = math.floor(n / 12), n % 12
	if WHITE[s] then
		local wi = o * 7 + WHITE[s]
		return wi * ww, (wi + 1) * ww, false
	end
	local wi = o * 7 + WHITE[s - 1] + 1      -- black key sits on the boundary before this white
	local bw = ww * 0.62
	return wi * ww - bw * 0.5, wi * ww + bw * 0.5, true
end

local function noteAt(x, ww)
	local best, bestD
	for n = 0, 127 do
		local l, r = keyGeom(n, ww)
		local d = math.abs((l + r) * 0.5 - x)
		if not bestD or d < bestD then bestD, best = d, n end
	end
	return best
end

-- draws a keyboard into [y0, y1)
local function drawKeyboard(ctx, w, y0, y1, ww)
	ctx.fillStyle = "#000000"
	ctx:fillRect(0, y0, NUM_WHITE * ww, y1 - y0)
	ctx.fillStyle = "#dcdcdc"
	for i = 0, NUM_WHITE - 1 do
		ctx:fillRect(i * ww, y0 + 1, math.max(ww - 1, 1), y1 - y0 - 2)
	end
	ctx.fillStyle = "#151515"
	for n = 0, 127 do
		local l, r, black = keyGeom(n, ww)
		if black then ctx:fillRect(l, y0 + 1, r - l, (y1 - y0) * 0.62) end
	end
end

-- the canvas rows line up with elements in the panel: centre y of an element in
-- canvas px
local function rowCentre(el, canvasEl)
	local _, cy = absPos(canvasEl)
	local _, ey = absPos(el)
	return ey - cy + (el.offset_height or 0) * 0.5
end

local g_kr = nil

local function setupKeyRange()
	local names = {}
	for _, t in ipairs({ "A", "B", "C", "D" }) do
		names[#names + 1] = "PatchKeyRangeLow" .. t
		names[#names + 1] = "PatchKeyRangeHigh" .. t
	end
	local el
	el = setupCanvas("krCanvas", names, function(ctx, w, h)
		local ww = w / NUM_WHITE
		local rows = document:QuerySelectorAll(".krRow")
		if #rows < 4 then return end
		local firstTop = rowCentre(rows[1], el) - (rows[1].offset_height or 0) * 0.5
		drawKeyboard(ctx, w, 0, math.max(firstTop - 14, 8), ww)
		g_kr = { ww = ww, rows = {} }
		for i, t in ipairs({ "A", "B", "C", "D" }) do
			local cy = rowCentre(rows[i], el)
			local bh = (rows[i].offset_height or 30) * 0.42
			ctx.fillStyle = "#0a0a0b"
			ctx:fillRect(0, cy - bh * 0.5, w, bh)
			local lo, hi = pget("PatchKeyRangeLow" .. t), pget("PatchKeyRangeHigh" .. t)
			local l = keyGeom(lo, ww)
			local _, r = keyGeom(hi, ww)
			if hi >= lo then
				ctx.fillStyle = "#7ccf4f47"
				ctx:fillRect(l, cy - bh * 0.5, r - l, bh)
				ctx.strokeStyle = COL_GREEN
				ctx.lineWidth = 1.5
				ctx:strokeRect(l, cy - bh * 0.5, r - l, bh)
			end
			g_kr.rows[i] = { t = t, cy = cy, bh = bh, l = l, r = r }
		end
	end)
	if not el then return end
	el:AddEventListener("mousedown", function(ev)
		if not g_kr then return end
		local ax, ay = absPos(el)
		local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
		for _, rw in ipairs(g_kr.rows) do
			if math.abs(ly - rw.cy) <= rw.bh then
				-- the nearer end of the bar
				local which = math.abs(lx - rw.l) <= math.abs(lx - rw.r) and "Low" or "High"
				g_drag = { kind = "kr", param = "PatchKeyRange" .. which .. rw.t, ax = ax }
				g_drag.restore = snapshot({ g_drag.param })
				params.set(g_drag.param, noteAt(lx, g_kr.ww))
				ev:StopPropagation()
				return
			end
		end
	end)
	el:AddEventListener("mousemove", function(ev)
		if not g_kr or g_drag then return end
		local _, ay = absPos(el)
		local ly, lane = ev.parameters.mouse_y - ay, false
		for _, rw in ipairs(g_kr.rows) do
			if math.abs(ly - rw.cy) <= rw.bh then lane = true end
		end
		pointerIf(el, lane)
	end)
	-- the fields' rows move with the layout, so repaint whenever the window does
	document:AddEventListener("resize", function() local _, c = canvasFor("krCanvas"); if c then c:repaint() end end)
end

local function krDragMove(ev)
	local d = g_drag
	if not d or d.kind ~= "kr" or not g_kr then return end
	params.set(d.param, noteAt(ev.parameters.mouse_x - d.ax, g_kr.ww))
end

-- ---- velocity lanes ------------------------------------------------------------------

local function setupVeloLane(t)
	local r, p, f = "PatchVeloRange" .. t, "PatchVeloPoint" .. t, "PatchVeloFade" .. t
	setupCanvas("vrLane" .. t, { r, p, f }, function(ctx, w, h)
		local mode, pt, fade = pget(r), pget(p), pget(f)
		local function vx(v) return clamp(v, 0, 127) / 127 * w end
		local top, bot = 4, h - 4
		local poly
		if mode == 1 then          -- LOW: full up to the point, fading out above it
			poly = { { 0, top }, { vx(pt), top }, { vx(pt + fade), bot }, { 0, bot } }
		elseif mode == 2 then      -- HIGH: fading in below the point, full above it
			poly = { { vx(pt - fade), bot }, { vx(pt), top }, { w, top }, { w, bot } }
		else                       -- ALL
			poly = { { 0, top }, { w, top }, { w, bot }, { 0, bot } }
		end
		-- velocity 64
		ctx.strokeStyle = "#ffffff30"
		ctx.lineWidth = 1
		for y = 0, h, 5 do ctx:beginPath(); ctx:moveTo(w * 0.5, y); ctx:lineTo(w * 0.5, y + 2); ctx:stroke() end
		ctx.fillStyle = "#e3923a4d"
		ctx:beginPath()
		ctx:moveTo(poly[1][1], poly[1][2])
		for i = 2, #poly do ctx:lineTo(poly[i][1], poly[i][2]) end
		ctx:closePath()
		ctx:fill()
		ctx.strokeStyle = COL_ORNG
		ctx.lineWidth = 1.5
		ctx:stroke()
	end)
end

-- ---- delay taps ---------------------------------------------------------------------

local function setupDelayTaps()
	local names = { "PatchDelayCTap", "PatchDelayCLevel", "PatchDelayLTap", "PatchDelayLLevel",
	                "PatchDelayRTap", "PatchDelayRLevel", "PatchDelayFeedback", "PatchDelayMode" }
	setupCanvas("dlyTaps", names, function(ctx, w, h)
		beelyGraphBackdrop(ctx, w, h)
		local pad = 14
		local base = h * 0.66
		local down = h * 0.95 - base     -- room below the line, for flipped echoes
		-- seconds across, on a square-root scale: 3 s (the longest tap) at the right
		local function tx(sec) return pad + (w - 2 * pad) * math.sqrt(clamp(sec / 3, 0, 1)) end
		local function th(l) return (base - h * 0.08) * clamp(l, 0, 100) / 100 end
		for i = 1, 7 do
			ctx.strokeStyle = "#ffffff08"
			ctx.lineWidth = 1
			ctx:beginPath(); ctx:moveTo(tx(3 * (i / 8) ^ 2), 0); ctx:lineTo(tx(3 * (i / 8) ^ 2), h); ctx:stroke()
		end
		ctx.strokeStyle = "#ffffff30"
		ctx:beginPath(); ctx:moveTo(0, base); ctx:lineTo(w, base); ctx:stroke()

		local function bar(x, l, col, sign)
			local hgt = th(l) * (sign or 1)
			if sign and sign < 0 then hgt = math.max(hgt, -down) end
			ctx.strokeStyle = col
			ctx.lineWidth = 3
			ctx:beginPath(); ctx:moveTo(x, base); ctx:lineTo(x, base - hgt); ctx:stroke()
			circle(ctx, x, base - hgt, 4, col)
		end

		-- feedback repeats the centre tap, each echo smaller by the feedback amount;
		-- negative feedback flips every other one
		local fbv = pget("PatchDelayFeedback") - 49
		local fb = math.abs(fbv) / 49
		local c, cl = realValue("PatchDelayCTap"), pget("PatchDelayCLevel")
		if c > 0.002 then
			local lvl, x, sign = cl, c, 1
			for _ = 1, 8 do
				x = x + c
				lvl = lvl * fb
				if fbv < 0 then sign = -sign end
				if x > 3 or lvl < 2 then break end
				bar(tx(x), lvl, "#7ccf4f70", sign)
			end
		end
		bar(tx(realValue("PatchDelayLTap")), pget("PatchDelayLLevel"), COL_ORNG)
		bar(tx(realValue("PatchDelayRTap")), pget("PatchDelayRLevel"), "#5fb3e6")
		bar(tx(c), cl, COL_GREEN)
	end)
end

-- ---- setup --------------------------------------------------------------------------

local function setup()
	-- drags keep going off the canvas: moves and releases are caught document-wide
	document:AddEventListener("mousemove", function(ev)
		if not g_drag then return end
		envDragMove(ev)
		eqDragMove(ev)
		krDragMove(ev)
	end)
	local function endDrag()
		if g_drag and g_drag.kind == "env" then hideTip(g_env[g_drag.id]) end
		if g_drag and g_drag.kind == "eq" then g_eqHover = nil; eqShowHover(g_eqCanvas) end
		g_drag = nil
	end
	document:AddEventListener("mouseup", endDrag)
	-- Escape cancels a drag: what it changed goes back, the rest of the gesture is ignored
	document:AddEventListener("keydown", function(ev)
		if not g_drag or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(g_drag.restore or {}) do
			if pget(n) ~= v then params.set(n, v) end
		end
		endDrag()
		ev:StopPropagation()
	end)

	for _, t in ipairs({ "A", "B", "C", "D" }) do
		setupEnv("Pitch", t)
		setupEnv("Tvf", t)
		setupEnv("Tva", t)
		setupTvfResp(t)
		setupTvaBias(t)
		setupLfo(t, 1)
		setupLfo(t, 2)
		setupVeloLane(t)
	end
	setupEq()
	setupKeyRange()
	setupDelayTaps()
end

document:AddEventListener("load", function() setup() end)
