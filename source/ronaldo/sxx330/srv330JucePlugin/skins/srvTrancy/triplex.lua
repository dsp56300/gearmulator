-- The Triplex skins (srvTrancy, sdeTrancy, sdxTrancy) share this file.
--
--   folding     BUG-10434: the editor folds to the rack strip and its two page tabs. A click on
--               the tab that is open folds it, a click on any tab opens it again. Every instance
--               remembers it, as part of the host project, and starts folded
--   eqCurve     the EQ response of the three bands: drag a band's node for its frequency and
--               gain, its two side handles for its Q (the wheel over the node does that too).
--               The readout follows the band under the pointer
--   LFOs        the modulation of the chorus, flanger and delay LFOs (.lfoCanvas) over time: a
--               drag sideways changes the rate, up and down the depth
--   damping     the LF and HF damping of a reverb or a feedback as shelves (.dampCanvas), the
--               left and right filters each in their own colour: drag a corner for its frequency
--               and gain
--   gate        the R-330 gate (.gateCanvas): how it opens and closes after it is triggered, its
--               threshold on the input level scale beside it; drag the attack, hold and release
--               points sideways, the threshold up and down
--   pitch       the D-330 pitch shifters (.pitchCanvas), each voice at its pitch on a semitone
--               scale: drag up and down for the semitones, with shift a cent per pixel
--   bands       the X-330 band choruses (.bandCanvas): each band between its crossovers, as high
--               as its depth; drag a crossover sideways, a band's top up and down
--   phases      the X-330 8 Phase Chorus (.phaseCanvas): each voice's LFO phase as an angle, its
--               depth as the distance from the centre, an inverted right channel opposite. Drag a
--               voice; shift keeps its depth
--   inspector   one tap's or voice's controls at a time (.inspector), picked in the timeline or
--               the phase wheel above it, or with the numbered buttons on the graph
--   feedback    the D-330 stereo delays' feedback (.fbxCanvas): each delay feeding itself and the
--               other side, as thick as its level, dashed when negative; drag a path up or down
--   room        the R-330 room (.roomCanvas): the early reflections at their times and level, the
--               tail from its pre delay down 60 dB over the reverb time, on a log time axis; drag
--               the reflections, the tail's start or its end
--   ducking     the D-330 Duck Delay (.duckCanvas): the delay and feedback level over a burst of
--               input, the Sense threshold beside it; drag the depth, attack, release, threshold
--   rotor       the X-330 Rotary (.rotorCanvas): horn and rotor speed over a switch to fast and
--               back; drag the speeds up and down, the end of a ramp sideways
--   delays      the delay taps on a time line (.dlyCanvas), their repeats fading after them: drag a
--               tap sideways for its time (a note value while a tempo source is on), up and down for
--               its level, below the line its phase turned over
--   space       the 3D positions (.spaceCanvas), the listener seen from above: a source's angle is
--               its azimuth, its distance from the centre its elevation (up towards the centre).
--               Drag a source; shift keeps its elevation
--   envelopes   the envelope of the non-linear algorithms (.envCanvas): from silence, after the
--               pre delay, to L1 over T1, L2 over T2, L3 over T3, back to silence over T4, as the
--               units play it. Drag a point; shift keeps it on one axis
--
-- Canvas coordinates are px. mouse_x/mouse_y are context px, absPos() maps them to a canvas.

-- ---- folding ----------------------------------------------------------------------------------

local g_foldOnClick = false

local function setFolded(folded)
	document:SetClass("folded", folded)
	skinvars.set("folded", folded and 1 or 0)
end

local function isOpen(pageId)
	local page = document:GetElementById(pageId)
	return page ~= nil and page:IsClassSet("tabpage-active")
end

-- the tab group opens the page on the click, so whether it was open already is read on the press
function pageTabDown(pageId)
	g_foldOnClick = not document:IsClassSet("folded") and isOpen(pageId)
end

function pageTabClick()
	setFolded(g_foldOnClick)
	g_foldOnClick = false
end

local function initFold()
	-- an instance that never unfolded opens folded
	document:SetClass("folded", skinvars.get("folded") ~= 0)
	-- a project loaded while the editor is open reports its variables as changes
	skinvars.onChange("folded", function(value)
		document:SetClass("folded", value == 1)
	end)
end

-- ---- EQ ---------------------------------------------------------------------------------------

-- Frequencies are Hz, gains 1/10 dB (+-12 dB), Q 1/10 (0.3 .. 10). Q 2 is SHELV, the low and high
-- bands shelve then.
local FS = 44100.0
local F_LO, F_HI, DB_RANGE = 20, 20000, 15
local PAD_Y = 0.06
local BANDS = {
	{ id = "Low",  name = "LOW",  f = "LowFq", g = "LowGn", q = "Low_Q", col = "#e8913f", shelf = "low",  qmin = 2 },
	{ id = "Mid",  name = "MID",  f = "MidFq", g = "MidGn", q = "Mid_Q", col = "#f4c63a",                 qmin = 3 },
	{ id = "High", name = "HIGH", f = "HigFq", g = "HigGn", q = "Hig_Q", col = "#6fb6dd", shelf = "high", qmin = 2 },
}
local EQ_PARAMS = {}
for _, b in ipairs(BANDS) do
	EQ_PARAMS[#EQ_PARAMS + 1] = b.f
	EQ_PARAMS[#EQ_PARAMS + 1] = b.g
	EQ_PARAMS[#EQ_PARAMS + 1] = b.q
end

local function clamp(v, lo, hi) if v < lo then return lo elseif v > hi then return hi else return v end end
local function pget(name) return params.get(name) or 0 end

local function biquadDb(b0, b1, b2, a0, a1, a2, f)
	local w = 2 * math.pi * f / FS
	local c1, s1, c2, s2 = math.cos(w), math.sin(w), math.cos(2 * w), math.sin(2 * w)
	local nr, ni = b0 + b1 * c1 + b2 * c2, -(b1 * s1 + b2 * s2)
	local dr, di = a0 + a1 * c1 + a2 * c2, -(a1 * s1 + a2 * s2)
	return 10 * math.log((nr * nr + ni * ni) / (dr * dr + di * di), 10)
end

local function shelfDb(f, f0, gain, high)
	local A = 10 ^ (gain / 40)
	local w0 = 2 * math.pi * math.min(f0, FS * 0.45) / FS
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
	local w0 = 2 * math.pi * math.min(f0, FS * 0.45) / FS
	local cw, alpha = math.cos(w0), math.sin(w0) / (2 * q)
	return biquadDb(1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A, f)
end

-- a band's response for a frequency, gain (dB) and Q parameter
local function bandResp(b, f0, gain, q)
	if b.shelf and q <= 2 then
		return function(f) return shelfDb(f, f0, gain, b.shelf == "high") end
	end
	q = math.max(q, 3) / 10
	return function(f) return peakDb(f, f0, gain, q) end
end

-- one band's response: what its parameters are now
local function bandFn(b)
	local f0 = pget(b.f)
	return bandResp(b, f0, pget(b.g) / 10, pget(b.q)), f0
end

-- The Q handles sit either side of a node, half the band's width (in octaves) away, plus a little
-- so that a narrow band's handles do not hide under its node. A shelf has no width: its handles
-- sit just outside the widest Q, dragging them in makes the band a peak
local HANDLE_GAP = 16
local SHELF_HALF_OCT = math.log(1 / (2 * 0.25) + math.sqrt(1 / (4 * 0.25 * 0.25) + 1)) / math.log(2)

local function halfOctaves(b, q)
	if b.shelf and q <= 2 then return SHELF_HALF_OCT end
	local Q = math.max(q, 3) / 10
	local x = 1 / (2 * Q)
	return math.log(x + math.sqrt(x * x + 1)) / math.log(2)      -- asinh(1 / 2Q) / ln 2
end

-- the Q parameter for handles that far from the node
local function qForOffset(b, px, pxPerOct)
	local half = math.max(0, px - HANDLE_GAP) / pxPerOct
	if half <= 0 then return 100 end
	local Q = 1 / (2 ^ half - 2 ^ -half)                               -- 1 / (2 sinh(half ln 2))
	local q = math.floor(Q * 10 + 0.5)
	if b.shelf and q < 3 then return 2 end
	return clamp(q, b.qmin, 100)
end

local function roundRect(ctx, x, y, w, h, r)
	ctx:beginPath()
	ctx:moveTo(x + r, y)
	ctx:lineTo(x + w - r, y); ctx:arc(x + w - r, y + r, r, -math.pi / 2, 0)
	ctx:lineTo(x + w, y + h - r); ctx:arc(x + w - r, y + h - r, r, 0, math.pi / 2)
	ctx:lineTo(x + r, y + h); ctx:arc(x + r, y + h - r, r, math.pi / 2, math.pi)
	ctx:lineTo(x, y + r); ctx:arc(x + r, y + r, r, math.pi, math.pi * 1.5)
	ctx:closePath()
end

local function circle(ctx, x, y, r, fill, stroke)
	ctx:beginPath()
	ctx:arc(x, y, r, 0, math.pi * 2)
	ctx.fillStyle = fill
	ctx:fill()
	if stroke then
		ctx.strokeStyle = stroke
		ctx.lineWidth = 2
		ctx:stroke()
	end
end

local g_eq = nil          -- the geometry of the last paint
local g_hover = nil       -- band id under the pointer or being dragged
local g_drag = nil

-- The plot's geometry and the node positions for a w x h canvas. The paint uses it, and so does
-- the readout on the message thread: a paint function runs on the render thread inside the render
-- pass and must not touch the DOM.
local function eqLayout(w, h)
	local L = { w = w, h = h, fns = {}, nodes = {} }
	L.y0, L.y1 = h * PAD_Y, h * (1 - PAD_Y)
	L.yMid = (L.y0 + L.y1) * 0.5
	L.lfLo, L.lfHi = math.log(F_LO), math.log(F_HI)
	L.fx = function(f) return w * (math.log(f) - L.lfLo) / (L.lfHi - L.lfLo) end
	L.xf = function(x) return math.exp(L.lfLo + (L.lfHi - L.lfLo) * clamp(x / w, 0, 1)) end
	L.dy = function(db) return L.yMid - clamp(db / DB_RANGE, -1, 1) * (L.y1 - L.y0) * 0.5 end
	local f0s = {}
	for i, b in ipairs(BANDS) do L.fns[i], f0s[i] = bandFn(b) end
	L.response = function(f)
		local s = 0
		for _, fn in ipairs(L.fns) do s = s + fn(f) end
		return s
	end
	-- a node sits on the summed curve at its band's frequency: the bands overlap, so the band's own
	-- gain would leave it floating off the line. Dragging is therefore relative
	L.pxPerOct = w / (math.log(F_HI / F_LO) / math.log(2))
	for i, b in ipairs(BANDS) do
		local nd = { x = clamp(L.fx(f0s[i]), 8, w - 8), y = L.dy(L.response(f0s[i])), b = b }
		local off = HANDLE_GAP + halfOctaves(b, pget(b.q)) * L.pxPerOct
		nd.h1, nd.h2 = nd.x - off, nd.x + off
		L.nodes[i] = nd
	end
	return L
end

local function drawEq(ctx, w, h)
	local L = eqLayout(w, h)
	g_eq = L

	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()

	-- grid: 2..9 of every decade faint, the decades a little stronger, 0 dB clearest
	ctx.lineWidth = 1
	for dec = 1, 4 do
		for m = 1, 9 do
			local f = m * 10 ^ dec
			if f >= F_LO and f <= F_HI then
				ctx.strokeStyle = m == 1 and "#ffffff18" or "#ffffff09"
				ctx:beginPath(); ctx:moveTo(L.fx(f), 0); ctx:lineTo(L.fx(f), h); ctx:stroke()
			end
		end
	end
	for _, db in ipairs({ -12, -6, 6, 12 }) do
		ctx.strokeStyle = "#ffffff0e"
		ctx:beginPath(); ctx:moveTo(0, L.dy(db)); ctx:lineTo(w, L.dy(db)); ctx:stroke()
	end
	ctx.strokeStyle = "#ffffff34"
	ctx:beginPath(); ctx:moveTo(0, L.yMid); ctx:lineTo(w, L.yMid); ctx:stroke()

	local n = math.max(64, math.floor(w / 2))
	local function trace(fn)
		local xs, ys = {}, {}
		for i = 0, n do
			local f = math.exp(L.lfLo + (L.lfHi - L.lfLo) * i / n)
			xs[#xs + 1] = w * i / n
			ys[#ys + 1] = L.dy(fn(f))
		end
		return xs, ys
	end
	local function area(xs, ys)
		ctx:beginPath()
		ctx:moveTo(xs[1], L.yMid)
		for i = 1, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:lineTo(xs[#xs], L.yMid)
		ctx:closePath()
	end
	local function line(xs, ys)
		ctx:beginPath()
		ctx:moveTo(xs[1], ys[1])
		for i = 2, #xs do ctx:lineTo(xs[i], ys[i]) end
	end

	-- each band on its own, faint; the one under the pointer filled
	for i, b in ipairs(BANDS) do
		local xs, ys = trace(L.fns[i])
		if b.id == g_hover then
			ctx.fillStyle = b.col .. "30"
			area(xs, ys); ctx:fill()
			ctx.strokeStyle = b.col .. "d0"
		else
			ctx.strokeStyle = b.col .. "60"
		end
		ctx.lineWidth = 1.5
		line(xs, ys); ctx:stroke()
	end

	-- the sum: a soft fill that grows away from 0 dB, then the curve
	local xs, ys = trace(L.response)
	local fill = ctx:createLinearGradient(0, L.y0, 0, L.y1)
	fill:addColorStop(0, "#f4c63a38")
	fill:addColorStop(0.5, "#f4c63a06")
	fill:addColorStop(1, "#f4c63a38")
	ctx.fillStyle = fill
	area(xs, ys); ctx:fill()
	ctx.strokeStyle = "#f6e3b4"
	ctx.lineWidth = 2.5
	line(xs, ys); ctx:stroke()

	for _, nd in ipairs(L.nodes) do
		if nd.b.id == g_hover then
			-- the band's width: a bar between its Q handles
			ctx.strokeStyle = nd.b.col .. "90"
			ctx.lineWidth = 2
			ctx:beginPath(); ctx:moveTo(nd.h1, nd.y); ctx:lineTo(nd.h2, nd.y); ctx:stroke()
			for _, hx in ipairs({ nd.h1, nd.h2 }) do
				local hot = g_drag and g_drag.kind == "q"
				ctx.fillStyle = hot and nd.b.col or "#0c0a07"
				roundRect(ctx, hx - 4, nd.y - 13, 8, 26, 3)
				ctx:fill()
				ctx.strokeStyle = nd.b.col
				ctx.lineWidth = 2
				ctx:stroke()
			end
			circle(ctx, nd.x, nd.y, 11, nd.b.col, "#ffffff")
		else
			circle(ctx, nd.x, nd.y, 8, "#0c0a07", nd.b.col)
		end
	end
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

local function nodeAt(lx, ly, radius)
	local best, bestD
	for _, nd in ipairs(g_eq and g_eq.nodes or {}) do
		local d = (lx - nd.x) ^ 2 + (ly - nd.y) ^ 2
		if not bestD or d < bestD then bestD, best = d, nd end
	end
	if best and bestD < radius * radius then return best end
	return nil
end

-- What is under the pointer: a Q handle of the band that shows them ("q"), a node ("node"), or the
-- bar between the handles, which only keeps the band shown ("bar")
local function hitAt(lx, ly)
	for _, nd in ipairs(g_eq and g_eq.nodes or {}) do
		if nd.b.id == g_hover and math.abs(ly - nd.y) < 20 then
			for _, hx in ipairs({ nd.h1, nd.h2 }) do
				if math.abs(lx - hx) < 12 and math.abs(lx - nd.x) > 12 then return nd, "q" end
			end
		end
	end
	local nd = nodeAt(lx, ly, 26)
	if nd then return nd, "node" end
	for _, x in ipairs(g_eq and g_eq.nodes or {}) do
		if x.b.id == g_hover and math.abs(ly - x.y) < 20 and lx > x.h1 - 12 and lx < x.h2 + 12 then
			return x, "bar"
		end
	end
	return nil, nil
end

-- the gain that puts the summed response at the band's frequency on db: the node follows the
-- pointer whatever the other bands add there, and a shelf, which is at half its gain there
local function gainFor(b, f0, db)
	local others = 0
	for _, o in ipairs(BANDS) do
		if o ~= b then others = others + bandFn(o)(f0) end
	end
	local q = pget(b.q)
	local lo, hi = -120, 120
	for _ = 1, 24 do
		local mid = (lo + hi) * 0.5
		if others + bandResp(b, f0, mid / 10, q)(f0) < db then lo = mid else hi = mid end
	end
	return math.floor((lo + hi) * 0.5 + 0.5)
end

-- the readout floats above the node under the pointer, the band's column title lights up
local function showHover(canvas)
	if g_eq and g_eq.w then g_eq = eqLayout(g_eq.w, g_eq.h) end
	for _, b in ipairs(BANDS) do
		local t = document:GetElementById("eqBand" .. b.id)
		if t then t:SetClass("hl", b.id == g_hover) end
	end
	local tip = document:GetElementById("eqTip")
	if tip then
		local nd = nil
		for _, x in ipairs(g_eq and g_eq.nodes or {}) do if x.b.id == g_hover then nd = x end end
		if nd then
			local b = nd.b
			tip.inner_rml = '<span style="color: ' .. b.col .. ';">' .. b.name .. '</span>   ' ..
				params.getText(b.f) .. "   " .. params.getText(b.g) .. "   " .. params.getText(b.q)
			local cv = document:GetElementById("eqCurve")
			local ox, oy = cv and cv.offset_left or 0, cv and cv.offset_top or 0
			local below = nd.y < 60
			tip:SetClass("below", below)
			tip.style.left = string.format("%.1fpx", ox + clamp(nd.x, 140, (g_eq.w or 0) - 140))
			tip.style.top = string.format("%.1fpx", oy + nd.y + (below and 18 or -18))
			tip.style.display = "block"
		else
			tip.style.display = "none"
		end
	end
	if canvas then canvas:repaint() end
end

local function setupEq()
	local el = document:GetElementById("eqCurve")
	if not el then return end
	local canvas = Element.As.Canvas(el)
	canvas:setPaintFunction(function(ctx)
		local w, h = el.client_width, el.client_height
		if not w or not h or w < 3 or h < 3 then return end
		ctx:clearRect(0, 0, w, h)
		drawEq(ctx, w, h)
	end)
	for _, n in ipairs(EQ_PARAMS) do
		params.onChange(n, function()
			canvas:repaint()
			if g_hover then showHover(nil) end
		end)
	end

	el:AddEventListener("mousedown", function(ev)
		if not g_eq then return end
		local ax, ay = absPos(el)
		local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
		local nd, what = hitAt(lx, ly)
		if what == "node" then
			-- where in the node it was grabbed stays under the pointer
			g_drag = { kind = "node", b = nd.b, ax = ax, ay = ay, dx = nd.x - lx, dy = nd.y - ly,
			           restore = { [nd.b.f] = pget(nd.b.f), [nd.b.g] = pget(nd.b.g) } }
		elseif what == "q" then
			g_drag = { kind = "q", b = nd.b, ax = ax, ay = ay, restore = { [nd.b.q] = pget(nd.b.q) } }
		else
			return
		end
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		g_hover = nd.b.id
		showHover(canvas)
	end)
	el:AddEventListener("mousemove", function(ev)
		if g_drag or not g_eq then return end
		local ax, ay = absPos(el)
		local nd, what = hitAt(ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
		local cursor = what == "q" and "ew-resize" or (what == "node" and "pointer" or "default")
		if el:GetAttribute("data-cursor") ~= cursor then
			el:SetAttribute("data-cursor", cursor)
			el.style.cursor = cursor
		end
		local id = nd and nd.b.id or nil
		if id ~= g_hover then g_hover = id; showHover(canvas) end
	end)
	el:AddEventListener("mouseout", function()
		if g_drag then return end
		if g_hover then g_hover = nil; showHover(canvas) end
	end)
	-- the wheel over a node: its Q, one step a notch; the low and high bands go down to SHELV
	el:AddEventListener("mousescroll", function(ev)
		if not g_eq then return end
		local ax, ay = absPos(el)
		local nd = hitAt(ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
		if not nd then return end
		local delta = ev.parameters.wheel_delta_y or 0
		if delta == 0 then return end
		local b = nd.b
		params.set(b.q, clamp(pget(b.q) + (delta < 0 and 1 or -1), b.qmin, 100))
		ev:StopPropagation()
	end)

	-- Drag events, not mouse moves: RmlUi sends a move to the element under the pointer only, and off the window
	-- there is none. A drag keeps going to the canvas it started on (drag: drag in triplex.rcss)
	el:AddEventListener("drag", function(ev)
		local d = g_drag
		if not d or not g_eq then return end
		local L = g_eq
		local lx, ly = ev.parameters.mouse_x - d.ax, ev.parameters.mouse_y - d.ay
		if d.kind == "q" then
			-- either handle: how far from the node is the band's width
			local x = clamp(L.fx(pget(d.b.f)), 8, L.w - 8)
			params.set(d.b.q, qForOffset(d.b, math.abs(lx - x), L.pxPerOct))
			return
		end
		-- x: the frequency under the node, in the band's range
		local info = params.getInfo(d.b.f)
		local f0 = math.floor(clamp(L.xf(lx + d.dx), info.min, info.max) + 0.5)
		params.set(d.b.f, f0)
		-- y: the gain that puts the node there
		local db = (L.yMid - (ly + d.dy)) / ((L.y1 - L.y0) * 0.5) * DB_RANGE
		params.set(d.b.g, gainFor(d.b, f0, db))
	end)
	local function endDrag()
		if not g_drag then return end
		g_drag = nil
		g_hover = nil
		showHover(canvas)
	end
	el:AddEventListener("dragend", endDrag)
	document:AddEventListener("mouseup", endDrag)
	-- Escape cancels a drag: what it changed goes back
	document:AddEventListener("keydown", function(ev)
		if not g_drag or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(g_drag.restore) do params.set(n, v) end
		endDrag()
		ev:StopPropagation()
	end)
	canvas:repaint()
end

-- ---- controller range -------------------------------------------------------------------------

-- One control for a controller's Min and Max: a bar over the range of the parameter it targets, a
-- handle for each. Drag a handle, or turn the wheel over it. Min above Max turns the controller
-- round, the bar shows that in blue. A target the plugin does not know spans 0..127, and as much
-- more as the values need.

local g_ranges = {}       -- canvas id -> { lo, hi, target, min, max, canvas }
local g_rangeDrag = nil

local function rangeSpan(r)
	local lo, hi = 0, 127
	local ok, info = pcall(function() return params.getInfo(params.getText(r.target)) end)
	if ok and info and info.max > info.min then lo, hi = info.min, info.max end
	local a, b = pget(r.lo), pget(r.hi)
	r.min, r.max = math.min(lo, a, b), math.max(hi, a, b)
end

local function rangeX(r, w, v)
	local span = r.max - r.min
	if span <= 0 then span = 1 end
	return 12 + (w - 24) * (v - r.min) / span
end

local function drawRange(r, ctx, w, h)
	local y = h * 0.5
	ctx.fillStyle = "#1c170d"
	roundRect(ctx, 0, 0, w, h, 4)
	ctx:fill()
	ctx.strokeStyle = "#ffffff20"
	ctx.lineWidth = 4
	ctx:beginPath(); ctx:moveTo(12, y); ctx:lineTo(w - 12, y); ctx:stroke()
	local a, b = pget(r.lo), pget(r.hi)
	local xa, xb = rangeX(r, w, a), rangeX(r, w, b)
	ctx.strokeStyle = a <= b and "#c97a42" or "#6fb6dd"
	ctx.lineWidth = 6
	ctx:beginPath(); ctx:moveTo(xa, y); ctx:lineTo(xb, y); ctx:stroke()
	circle(ctx, xa, y, 8, "#0c0a07", "#e8913f")
	circle(ctx, xb, y, 8, "#f4c63a", "#f4c63a")
end

local function rangeHandleAt(r, el, mx)
	local ax = absPos(el)
	local w = el.client_width
	local x = mx - ax
	local da, db = math.abs(x - rangeX(r, w, pget(r.lo))), math.abs(x - rangeX(r, w, pget(r.hi)))
	-- on top of each other: the one that can move that way
	if math.abs(da - db) < 1 then return x < rangeX(r, w, pget(r.lo)) and r.lo or r.hi end
	return da < db and r.lo or r.hi
end

local function rangeDragMove(ev)
	local d = g_rangeDrag
	if not d then return end
	local w = d.el.client_width
	local t = clamp((ev.parameters.mouse_x - absPos(d.el) - 12) / math.max(1, w - 24), 0, 1)
	params.set(d.p, math.floor(d.r.min + t * (d.r.max - d.r.min) + 0.5))
end

local function setupRanges()
	local list = document:QuerySelectorAll(".rangeCtl")
	for i = 1, #list do
		local ctl = list[i]
		local el = ctl:QuerySelector("canvas")
		if el then
			local r = { lo = ctl:GetAttribute("data-min"), hi = ctl:GetAttribute("data-max"),
			            target = ctl:GetAttribute("data-target") }
			r.canvas = Element.As.Canvas(el)
			rangeSpan(r)
			g_ranges[el.id] = r
			r.canvas:setPaintFunction(function(ctx)
				local w, h = el.client_width, el.client_height
				if not w or not h or w < 3 or h < 3 then return end
				ctx:clearRect(0, 0, w, h)
				drawRange(r, ctx, w, h)
			end)
			for _, n in ipairs({ r.lo, r.hi, r.target }) do
				params.onChange(n, function() rangeSpan(r); r.canvas:repaint() end)
			end
			el:AddEventListener("mousedown", function(ev)
				g_rangeDrag = { r = r, el = el, p = rangeHandleAt(r, el, ev.parameters.mouse_x) }
			end)
			-- as the EQ: a drag, which keeps coming off the window
			el:AddEventListener("drag", rangeDragMove)
			el:AddEventListener("dragend", function() g_rangeDrag = nil end)
			el:AddEventListener("mousescroll", function(ev)
				local delta = ev.parameters.wheel_delta_y or 0
				if delta == 0 then return end
				local p = rangeHandleAt(r, el, ev.parameters.mouse_x)
				params.set(p, pget(p) + (delta < 0 and 1 or -1))
				ev:StopPropagation()
			end)
			r.canvas:repaint()
		end
	end
	document:AddEventListener("mouseup", function() g_rangeDrag = nil end)
end

-- ---- envelopes --------------------------------------------------------------------------------

-- A canvas names its parameters: data-times (T1..T4), data-levels (L1..L3), data-delay (the pre
-- delay, optional) and data-color. data-limit is the delay memory the envelope plays from (ms):
-- what runs past it is cut, the graph shades it. Its time axis fits the envelope, but holds still during a drag,
-- so the point stays under the pointer; the span is worked out on the message thread, the paint
-- only reads it.

local SPANS = { 200, 300, 500, 800, 1000, 1500, 2000, 3000, 4000, 5000, 6000 }
local g_envs = {}
local g_envDrag = nil

local function split(s, sep)
	local out = {}
	for v in string.gmatch(s or "", "[^" .. (sep or ",") .. "]+") do out[#out + 1] = v end
	return out
end

-- the time scale of a graph: the smallest span of spans that holds want. A scale the content
-- still fits stays (need inside, want not four times smaller), so a drag's result does not jump
-- when it is let go
local function fitSpan(current, need, want, spans)
	if current and need <= current * 0.98 and want * 4 > current then return current end
	for _, v in ipairs(spans) do
		if v >= want then return v end
	end
	return spans[#spans]
end

-- ---- inspector ---------------------------------------------------------------------------------

-- A section with a graph of taps or voices (a delay timeline, the phase wheel) and an .inspector
-- row shows one tap's controls at a time. The graph picks the tap; the numbered buttons on the
-- graph (.inspPills) do too.
local function inspectorFor(el, labels, repaint)
	local box = el.parent_node
	local body = box and box.parent_node
	local ins = body and body:QuerySelector(".inspector")
	if not ins then return nil end
	local I = { taps = ins:QuerySelectorAll(".inspTap"), sel = 1, pills = {} }
	local holder = box:QuerySelector(".inspPills")
	if holder then
		box:SetClass("withPills", true)
		local rml = ""
		for i = 1, #I.taps do
			rml = rml .. '<div class="inspPill" data-tap="' .. i .. '">' .. (labels[i] or tostring(i)) .. '</div>'
		end
		holder.inner_rml = rml
		local list = holder:QuerySelectorAll(".inspPill")
		for i = 1, #list do
			I.pills[i] = list[i]
			list[i]:AddEventListener("click", function() I.select(i) end)
		end
	end
	I.select = function(i)
		if i < 1 or i > #I.taps then return end
		I.sel = i
		for k = 1, #I.taps do I.taps[k]:SetClass("inspHidden", k ~= i) end
		for k, p in ipairs(I.pills) do p:SetClass("selected", k == i) end
		repaint()
	end
	I.select(1)
	return I
end

local function envTotal(e)
	local t = e.delay and pget(e.delay) or 0
	for _, n in ipairs(e.times) do t = t + pget(n) end
	return t
end

local function envFit(e)
	if g_envDrag and g_envDrag.e == e then return end
	local need = envTotal(e)
	e.span = fitSpan(e.span, need, need * 1.08, SPANS)
	if e.scale then e.scale.inner_rml = (e.span >= 1000 and string.format("%g s", e.span / 1000) or e.span .. " ms") end
end

local function levelOf(name)
	local info = params.getInfo(name)
	local span = info.max - info.min
	if span == 0 then span = 1 end
	return (pget(name) - info.min) / span
end

-- the points: the pre delay (time only), the three levels, the end (time only)
local function envPoints(e, w, h)
	local x0, x1, y0, y1 = 12, w - 12, 16, h - 14
	local span = e.span or 1000
	local function X(t) return x0 + (x1 - x0) * t / span end
	local function Y(l) return y1 - (y1 - y0) * l end
	local pts, t = {}, 0
	if e.delay then
		t = pget(e.delay)
		pts[#pts + 1] = { x = X(t), y = Y(0), t = e.delay }
	end
	for i, n in ipairs(e.times) do
		t = t + pget(n)
		local l = e.levels[i]
		pts[#pts + 1] = { x = X(t), y = Y(l and levelOf(l) or 0), t = n, l = l }
	end
	return pts, { x0 = x0, x1 = x1, y0 = y0, y1 = y1, X = X, Y = Y, span = span }
end

local function drawEnv(e, ctx, w, h)
	local pts, G = envPoints(e, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()

	ctx.lineWidth = 1
	local tick = G.span / 10
	for k = 1, 9 do
		ctx.strokeStyle = k % 5 == 0 and "#ffffff16" or "#ffffff09"
		local x = G.X(k * tick)
		ctx:beginPath(); ctx:moveTo(x, G.y0); ctx:lineTo(x, G.y1); ctx:stroke()
	end
	for _, l in ipairs({ 0.25, 0.5, 0.75, 1 }) do
		ctx.strokeStyle = "#ffffff0e"
		ctx:beginPath(); ctx:moveTo(G.x0, G.Y(l)); ctx:lineTo(G.x1, G.Y(l)); ctx:stroke()
	end
	ctx.strokeStyle = "#ffffff30"
	ctx:beginPath(); ctx:moveTo(G.x0, G.y1); ctx:lineTo(G.x1, G.y1); ctx:stroke()

	local function trace()
		ctx:beginPath()
		ctx:moveTo(G.x0, G.y1)
		for _, p in ipairs(pts) do ctx:lineTo(p.x, p.y) end
	end
	trace()
	ctx:lineTo(pts[#pts].x, G.y1)
	ctx:closePath()
	ctx.fillStyle = e.color .. "2c"
	ctx:fill()
	trace()
	ctx.strokeStyle = e.color
	ctx.lineWidth = 2.5
	ctx:stroke()

	-- past the delay memory, the unit cuts the sound
	if e.limit then
		local xl = G.X((e.delay and pget(e.delay) or 0) + e.limit)
		if xl < G.x1 then
			ctx.fillStyle = "#000000a0"
			ctx:fillRect(xl, G.y0 - 6, G.x1 + 12 - xl, G.y1 - G.y0 + 6)
			ctx.strokeStyle = "#e8913f"
			ctx.lineWidth = 2
			for y = G.y0 - 6, G.y1, 10 do
				ctx:beginPath(); ctx:moveTo(xl, y); ctx:lineTo(xl, math.min(y + 5, G.y1)); ctx:stroke()
			end
		end
	end

	local hot = g_envDrag and g_envDrag.e == e and g_envDrag.idx or e.hover
	for i, p in ipairs(pts) do
		if i == hot then
			circle(ctx, p.x, p.y, 10, e.color, "#ffffff")
		else
			circle(ctx, p.x, p.y, p.l and 7 or 6, "#0c0a07", e.color)
		end
	end
end

local function envLabel(name)
	return (name:match("T(%d)") and "T" .. name:match("T(%d)")) or (name:match("L(%d)") and "L" .. name:match("L(%d)")) or name
end

local function envTip(e, idx)
	local tip = e.tip
	if not tip then return end
	if not idx then tip.style.display = "none"; return end
	local w, h = e.el.client_width, e.el.client_height
	local pts = envPoints(e, w, h)
	local p = pts[idx]
	if not p then tip.style.display = "none"; return end
	local txt
	if p.t == e.delay then
		txt = "Pre Delay " .. params.getText(p.t)
	else
		txt = envLabel(p.t) .. " " .. params.getText(p.t)
		if p.l then txt = txt .. "   " .. envLabel(p.l) .. " " .. params.getText(p.l) end
	end
	tip.inner_rml = txt
	tip.style.left = string.format("%.1fpx", clamp(p.x, 90, w - 90))
	tip.style.top = string.format("%.1fpx", math.max(p.y - 16, 30))
	tip.style.display = "block"
end

local function envHit(e, lx, ly)
	local pts = envPoints(e, e.el.client_width, e.el.client_height)
	local best, bestD
	-- points on top of each other (1 ms stages): the later one, so a drag to the right pulls its stage out
	for i, p in ipairs(pts) do
		local d = (lx - p.x) ^ 2 + (ly - p.y) ^ 2
		if not bestD or d <= bestD + 1 then best, bestD = i, math.min(d, bestD or d) end
	end
	if bestD and bestD <= 18 * 18 then return best end
	return nil
end

local function envDragMove(ev)
	local d = g_envDrag
	if not d then return end
	local e = d.e
	local w, h = e.el.client_width, e.el.client_height
	local pts, G = envPoints(e, w, h)
	local mx, my = ev.parameters.mouse_x - d.ax, ev.parameters.mouse_y - d.ay
	local doT, doL = true, true
	if (ev.parameters.shift_key or 0) ~= 0 then
		if math.abs(mx - d.lx) >= math.abs(my - d.ly) then doL = false else doT = false end
	end
	-- the point keeps where it was grabbed under the pointer
	local x, y = mx + d.ox, my + d.oy
	local p = pts[d.idx]
	if doT then
		-- a time counts from the point before it, the pre delay from the start
		local before = 0
		for k = 1, d.idx - 1 do before = before + pget(pts[k].t) end
		local t =(x - G.x0) / (G.x1 - G.x0) * G.span - before
		local info = params.getInfo(p.t)
		params.set(p.t, math.floor(clamp(t, info.min, info.max) + 0.5))
	end
	if p.l and doL then
		local info = params.getInfo(p.l)
		local l = clamp((G.y1 - y) / (G.y1 - G.y0), 0, 1)
		params.set(p.l, math.floor(info.min + l * (info.max - info.min) + 0.5))
	end
end

local function endEnvDrag()
	local d = g_envDrag
	if not d then return end
	g_envDrag = nil
	envFit(d.e)
	envTip(d.e, d.e.hover)
	d.e.canvas:repaint()
end

local function setupEnvelopes()
	local list = document:QuerySelectorAll(".envCanvas")
	for i = 1, #list do
		local el = list[i]
		local e = { el = el, canvas = Element.As.Canvas(el), times = split(el:GetAttribute("data-times")),
		            levels = split(el:GetAttribute("data-levels")), color = el:GetAttribute("data-color") or "#f4c63a" }
		local delay = el:GetAttribute("data-delay")
		if delay and delay ~= "" then e.delay = delay end
		e.limit = tonumber(el:GetAttribute("data-limit") or "")
		local box = el.parent_node
		e.tip = box and box:QuerySelector(".envTip")
		e.scale = box and box:QuerySelector(".envScale")
		g_envs[#g_envs + 1] = e
		envFit(e)
		e.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawEnv(e, ctx, w, h)
		end)
		local names = { e.delay }
		for _, n in ipairs(e.times) do names[#names + 1] = n end
		for _, n in ipairs(e.levels) do names[#names + 1] = n end
		for _, n in ipairs(names) do
			params.onChange(n, function()
				envFit(e)
				local idx = g_envDrag and g_envDrag.e == e and g_envDrag.idx or e.hover
				envTip(e, idx)
				e.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_envDrag then return end
			local ax, ay = absPos(el)
			local idx = envHit(e, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx and "pointer" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then
				el:SetAttribute("data-cursor", cursor)
				el.style.cursor = cursor
			end
			if idx ~= e.hover then
				e.hover = idx
				envTip(e, idx)
				e.canvas:repaint()
			end
		end)
		el:AddEventListener("mouseout", function()
			if g_envDrag then return end
			if e.hover then e.hover = nil; envTip(e, nil); e.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = envHit(e, lx, ly)
			if not idx then return end
			local pts = envPoints(e, el.client_width, el.client_height)
			local p = pts[idx]
			g_envDrag = { e = e, idx = idx, ax = ax, ay = ay, lx = lx, ly = ly, ox = p.x - lx, oy = p.y - ly,
			              restore = { [p.t] = pget(p.t) } }
			if p.l then g_envDrag.restore[p.l] = pget(p.l) end
			envTip(e, idx)
			e.canvas:repaint()
		end)
		el:AddEventListener("drag", envDragMove)
		el:AddEventListener("dragend", endEnvDrag)
		e.canvas:repaint()
	end
	document:AddEventListener("mouseup", endEnvDrag)
	document:AddEventListener("keydown", function(ev)
		if not g_envDrag or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(g_envDrag.restore) do params.set(n, v) end
		endEnvDrag()
		ev:StopPropagation()
	end)
end

-- ---- LFOs -------------------------------------------------------------------------------------

-- A canvas names its parameters: data-rate (1/100 Hz), data-depth (0..100), data-wave (a value list
-- of the waveform names below, optional) and data-phase (degrees between the left and right
-- channel, optional), or a second channel of its own: data-rate2, data-depth2, data-wave2. A
-- channel set to SYNC or INV follows the other one, in phase or turned over (D-330 Algorithm Guide).
-- The window holds about two and a half cycles of the slower channel; it holds still during a drag.

-- the waveforms as the X-330 manual draws them; u is the position in the cycle, 0..1
local WAVES = {
	TRI = function(u) return u < 0.25 and 4 * u or (u < 0.75 and 2 - 4 * u or 4 * u - 4) end,
	SIN = function(u) return math.sin(u * 2 * math.pi) end,
	EXP = function(u) return 1 - 2 * math.sin(u * math.pi) end,
	OCW1 = function(u) if u < 0.5 then return 1 - 2 * math.sqrt(2 * u) end return -1 + 2 * math.sqrt(2 * u - 1) end,
	OCW2 = function(u) return 1 - 2 * math.sin(u * math.pi) + 0.5 * math.max(0, 1 - math.abs(u - 0.5) / 0.08) end,
	OCW3 = function(u)
		local up = (1 - math.min(1, math.min(u, 1 - u) / 0.1)) ^ 2
		local down = (1 - math.min(1, math.abs(u - 0.5) / 0.1)) ^ 2
		return 0.2 + 0.8 * up - 1.2 * down
	end,
}
WAVES.OFW1 = WAVES.OCW1
WAVES.OFW2 = WAVES.TRI

local LFO_SPANS = { 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200 }
local g_lfos = {}
local g_lfoDrag = nil

local function lfoChannel(l, k)
	local c = l.ch[k]
	return { rate = math.max(pget(c.rate), 1) / 100, depth = pget(c.depth) / 100,
	         wave = c.wave and params.getText(c.wave) or "SIN" }
end

-- each channel's rate, depth, wave and start phase (0..1), SYNC and INV resolved
local function lfoState(l)
	local s = {}
	for k = 1, #l.ch do s[k] = lfoChannel(l, k) end
	if #s == 2 then
		for k = 1, 2 do
			local o = s[3 - k]
			if s[k].wave == "SYNC" or s[k].wave == "INV" then
				-- the other channel's oscillator, at this channel's own depth
				s[k] = { rate = o.rate, depth = s[k].depth, wave = o.wave, phase = s[k].wave == "INV" and 0.5 or 0 }
			end
		end
	end
	for k = 1, #s do s[k].phase = s[k].phase or 0 end
	if #s == 1 and l.phase then
		s[2] = { rate = s[1].rate, depth = s[1].depth, wave = s[1].wave, phase = pget(l.phase) / 360 }
	end
	return s
end

local function lfoFit(l)
	if g_lfoDrag and g_lfoDrag.l == l then return end
	local slow = math.huge
	for _, c in ipairs(lfoState(l)) do slow = math.min(slow, c.rate) end
	local want = 2.5 / slow
	l.span = LFO_SPANS[#LFO_SPANS]
	for _, v in ipairs(LFO_SPANS) do
		if v >= want then l.span = v; break end
	end
	if l.scale then l.scale.inner_rml = l.span >= 1 and string.format("%g s", l.span) or string.format("%g ms", l.span * 1000) end
end

local function lfoY(c, t)
	local f = WAVES[c.wave] or WAVES.SIN
	local u = (t * c.rate + c.phase) % 1
	return f(u) * c.depth
end

local LFO_COLORS = { "#f4c63a", "#6fb6dd" }

local function drawLfo(l, ctx, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	local x0, x1, mid, amp = 10, w - 10, h * 0.5, h * 0.5 - 16
	ctx.lineWidth = 1
	for k = 1, 9 do
		ctx.strokeStyle = "#ffffff09"
		local x = x0 + (x1 - x0) * k / 10
		ctx:beginPath(); ctx:moveTo(x, 8); ctx:lineTo(x, h - 8); ctx:stroke()
	end
	for _, f in ipairs({ -1, 1 }) do
		ctx.strokeStyle = "#ffffff12"
		ctx:beginPath(); ctx:moveTo(x0, mid - f * amp); ctx:lineTo(x1, mid - f * amp); ctx:stroke()
	end
	ctx.strokeStyle = "#ffffff30"
	ctx:beginPath(); ctx:moveTo(x0, mid); ctx:lineTo(x1, mid); ctx:stroke()

	local st = lfoState(l)
	local n = math.max(64, math.floor((x1 - x0) / 2))
	for k = #st, 1, -1 do
		local c = st[k]
		ctx:beginPath()
		for i = 0, n do
			local x = x0 + (x1 - x0) * i / n
			local y = mid - lfoY(c, l.span * i / n) * amp
			if i == 0 then ctx:moveTo(x, y) else ctx:lineTo(x, y) end
		end
		local hot = (g_lfoDrag and g_lfoDrag.l == l and g_lfoDrag.k == k) or l.hover == k
		ctx.strokeStyle = LFO_COLORS[k] .. (hot and "ff" or "c0")
		ctx.lineWidth = hot and 3 or 2
		ctx:stroke()
	end
end

-- the channel whose trace runs nearest to the pointer
local function lfoNearest(l, lx, ly)
	local w, h = l.el.client_width, l.el.client_height
	local x0, x1, mid, amp = 10, w - 10, h * 0.5, h * 0.5 - 16
	local t = clamp((lx - x0) / (x1 - x0), 0, 1) * (l.span or 1)
	local best, bestD
	for k, c in ipairs(lfoState(l)) do
		local d = math.abs(ly - (mid - lfoY(c, t) * amp))
		if not bestD or d < bestD then best, bestD = k, d end
	end
	-- the second trace of a single LFO (data-phase) is not a channel of its own
	if best and best > #l.ch then best = 1 end
	return best
end

local function lfoTip(l, k)
	if not l.tip then return end
	if not k then l.tip.style.display = "none"; return end
	local c = l.ch[k]
	local txt = (#l.ch > 1 and (k == 1 and "L   " or "R   ") or "") .. "Rate " .. params.getText(c.rate) .. "   Depth " .. params.getText(c.depth)
	l.tip.inner_rml = txt
	l.tip.style.display = "block"
end

local function setupLfos()
	local list = document:QuerySelectorAll(".lfoCanvas")
	for i = 1, #list do
		local el = list[i]
		local function attr(n) local v = el:GetAttribute(n); if v and v ~= "" then return v end return nil end
		local l = { el = el, canvas = Element.As.Canvas(el), phase = attr("data-phase"),
		            ch = { { rate = attr("data-rate"), depth = attr("data-depth"), wave = attr("data-wave") } } }
		if attr("data-rate2") then
			l.ch[2] = { rate = attr("data-rate2"), depth = attr("data-depth2"), wave = attr("data-wave2") }
		end
		local box = el.parent_node
		l.tip = box and box:QuerySelector(".lfoTip")
		l.scale = box and box:QuerySelector(".lfoScale")
		g_lfos[#g_lfos + 1] = l
		lfoFit(l)
		l.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawLfo(l, ctx, w, h)
		end)
		local names = { l.phase }
		for _, c in ipairs(l.ch) do
			names[#names + 1] = c.rate; names[#names + 1] = c.depth; names[#names + 1] = c.wave
		end
		for _, n in pairs(names) do
			params.onChange(n, function()
				lfoFit(l)
				lfoTip(l, g_lfoDrag and g_lfoDrag.l == l and g_lfoDrag.k or l.hover)
				l.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_lfoDrag then return end
			local ax, ay = absPos(el)
			local k = lfoNearest(l, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			if k ~= l.hover then l.hover = k; lfoTip(l, k); l.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_lfoDrag then return end
			if l.hover then l.hover = nil; lfoTip(l, nil); l.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local k = lfoNearest(l, lx, ly) or 1
			local c = l.ch[k]
			g_lfoDrag = { l = l, k = k, lx = lx, ly = ly, ax = ax, ay = ay, rate = pget(c.rate), depth = pget(c.depth),
			              restore = { [c.rate] = pget(c.rate), [c.depth] = pget(c.depth) } }
			lfoTip(l, k)
			l.canvas:repaint()
		end)
		-- sideways: the rate, an octave every 120 px; up and down: the depth, the half height for its range
		el:AddEventListener("drag", function(ev)
			local d = g_lfoDrag
			if not d or d.l ~= l then return end
			local c = l.ch[d.k]
			local dx = ev.parameters.mouse_x - d.ax - d.lx
			local dy = ev.parameters.mouse_y - d.ay - d.ly
			local doR, doD = true, true
			if (ev.parameters.shift_key or 0) ~= 0 then
				if math.abs(dx) >= math.abs(dy) then doD = false else doR = false end
			end
			if doR then
				local info = params.getInfo(c.rate)
				params.set(c.rate, math.floor(clamp(d.rate * 2 ^ (dx / 120), info.min, info.max) + 0.5))
			end
			if doD then
				local info = params.getInfo(c.depth)
				local half = el.client_height * 0.5 - 16
				params.set(c.depth, math.floor(clamp(d.depth - dy / half * (info.max - info.min), info.min, info.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g_lfoDrag or g_lfoDrag.l ~= l then return end
			g_lfoDrag = nil
			lfoFit(l)
			lfoTip(l, l.hover)
			l.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		l.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_lfoDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_lfoDrag = nil
		lfoFit(d.l)
		d.l.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- damping ----------------------------------------------------------------------------------

-- data-curves: the filters, comma separated, each its shelves joined by "+", a shelf
-- "frequency:gain:lo|hi"; data-labels: a name per filter (L, R); data-gainscale: dB per step of a
-- gain (0.1 on the R-330). The gains only cut; 0 dB is at the top.

local g_damps, g_dampDrag = {}, nil

local function dampGeom(dp, w, h)
	-- 0 dB under the tip
	local x0, x1, y0, y1 = 12, w - 12, 40, h - 12
	local yTop = y0
	local lfLo, lfHi = math.log(F_LO), math.log(F_HI)
	local G = { x0 = x0, x1 = x1, y0 = y0, y1 = y1, yTop = yTop }
	G.fx = function(f) return x0 + (x1 - x0) * (math.log(f) - lfLo) / (lfHi - lfLo) end
	G.xf = function(x) return math.exp(lfLo + (lfHi - lfLo) * clamp((x - x0) / (x1 - x0), 0, 1)) end
	G.Y = function(db) return yTop + (y1 - yTop) * clamp(db / dp.floor, 0, 1.1) end
	G.dbAt = function(y) return (y - yTop) / (y1 - yTop) * dp.floor end
	return G
end

local DAMP_COLORS = { "#f4c63a", "#6fb6dd" }

local function dampResponse(dp, c, f)
	local db = 0
	for _, b in ipairs(dp.bands) do
		if b.curve == c then db = db + shelfDb(f, pget(b.f), pget(b.g) * dp.scale, b.high) end
	end
	return db
end

local function dampColor(dp, c)
	return dp.ncurves > 1 and DAMP_COLORS[(c - 1) % #DAMP_COLORS + 1] or "#6fb6dd"
end

local function dampNodes(dp, G)
	local out = {}
	for i, b in ipairs(dp.bands) do
		local f0 = pget(b.f)
		out[i] = { x = G.fx(f0), y = G.Y(pget(b.g) * dp.scale * 0.5), b = b }
	end
	return out
end

local function drawDamp(dp, ctx, w, h)
	local G = dampGeom(dp, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	ctx.lineWidth = 1
	for dec = 1, 4 do
		for m = 1, 9 do
			local f = m * 10 ^ dec
			if f >= F_LO and f <= F_HI then
				ctx.strokeStyle = m == 1 and "#ffffff18" or "#ffffff09"
				ctx:beginPath(); ctx:moveTo(G.fx(f), G.y0); ctx:lineTo(G.fx(f), G.y1); ctx:stroke()
			end
		end
	end
	for db = 0, dp.floor, -dp.grid do
		local y = G.Y(db)
		ctx.strokeStyle = db == 0 and "#ffffff34" or "#ffffff14"
		ctx:beginPath(); ctx:moveTo(G.x0, y); ctx:lineTo(G.x1, y); ctx:stroke()
	end

	local n = math.max(64, math.floor((G.x1 - G.x0) / 2))
	for c = 1, dp.ncurves do
		local col = dampColor(dp, c)
		ctx:beginPath()
		ctx:moveTo(G.x0, G.yTop)
		for i = 0, n do
			local x = G.x0 + (G.x1 - G.x0) * i / n
			ctx:lineTo(x, G.Y(dampResponse(dp, c, G.xf(x))))
		end
		ctx:lineTo(G.x1, G.yTop)
		ctx:closePath()
		ctx.fillStyle = col .. (dp.ncurves > 1 and "18" or "26")
		ctx:fill()
		ctx:beginPath()
		for i = 0, n do
			local x = G.x0 + (G.x1 - G.x0) * i / n
			local y = G.Y(dampResponse(dp, c, G.xf(x)))
			if i == 0 then ctx:moveTo(x, y) else ctx:lineTo(x, y) end
		end
		ctx.strokeStyle = dp.ncurves > 1 and col or "#f6e3b4"
		ctx.lineWidth = 2.5
		ctx:stroke()
	end

	local hot = g_dampDrag and g_dampDrag.dp == dp and g_dampDrag.i or dp.hover
	for i, nd in ipairs(dampNodes(dp, G)) do
		local col = dampColor(dp, nd.b.curve)
		if i == hot then circle(ctx, nd.x, nd.y, 11, col, "#ffffff") else circle(ctx, nd.x, nd.y, 8, "#0c0a07", col) end
	end
end

local function dampTip(dp, i)
	if not dp.tip then return end
	if not i then dp.tip.style.display = "none"; return end
	local b = dp.bands[i]
	local name = dp.labels[b.curve] and dp.labels[b.curve] .. " " or ""
	dp.tip.inner_rml = name .. (b.high and "HF   " or "LF   ") .. params.getText(b.f) .. "   " .. params.getText(b.g)
	dp.tip.style.display = "block"
end

local function dampHit(dp, lx, ly)
	local G = dampGeom(dp, dp.el.client_width, dp.el.client_height)
	local best, bestD
	for i, nd in ipairs(dampNodes(dp, G)) do
		local d = (lx - nd.x) ^ 2 + (ly - nd.y) ^ 2
		if not bestD or d < bestD then best, bestD = i, d end
	end
	if bestD and bestD <= 20 * 20 then return best end
	return nil
end

local function setupDamping()
	local list = document:QuerySelectorAll(".dampCanvas")
	for i = 1, #list do
		local el = list[i]
		local function attr(n) local v = el:GetAttribute(n); if v and v ~= "" then return v end return nil end
		local dp = { el = el, canvas = Element.As.Canvas(el), bands = {}, scale = tonumber(attr("data-gainscale") or "1") }
		dp.labels = split(attr("data-labels") or "", ",")
		dp.ncurves = 0
		for _, curve in ipairs(split(attr("data-curves") or "", ",")) do
			dp.ncurves = dp.ncurves + 1
			for _, shelf in ipairs(split(curve, "+")) do
				local f, g, kind = shelf:match("^([^:]+):([^:]+):(%a+)$")
				dp.bands[#dp.bands + 1] = { f = f, g = g, high = kind == "hi", curve = dp.ncurves }
			end
		end
		dp.floor = 0
		for _, b in ipairs(dp.bands) do dp.floor = math.min(dp.floor, params.getInfo(b.g).min * dp.scale) end
		if dp.floor == 0 then dp.floor = -20 end
		dp.grid = dp.floor <= -24 and 12 or 6
		local box = el.parent_node
		dp.tip = box and box:QuerySelector(".graphTip")
		local scale = box and box:QuerySelector(".graphScale")
		if scale then scale.inner_rml = dp.grid .. " dB / line" end
		g_damps[#g_damps + 1] = dp
		dp.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawDamp(dp, ctx, w, h)
		end)
		for _, b in ipairs(dp.bands) do
			for _, n in ipairs({ b.f, b.g }) do
				params.onChange(n, function()
					dampTip(dp, g_dampDrag and g_dampDrag.dp == dp and g_dampDrag.i or dp.hover)
					dp.canvas:repaint()
				end)
			end
		end
		el:AddEventListener("mousemove", function(ev)
			if g_dampDrag then return end
			local ax, ay = absPos(el)
			local idx = dampHit(dp, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx and "pointer" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if idx ~= dp.hover then dp.hover = idx; dampTip(dp, idx); dp.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_dampDrag then return end
			if dp.hover then dp.hover = nil; dampTip(dp, nil); dp.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = dampHit(dp, lx, ly)
			if not idx then return end
			local G = dampGeom(dp, el.client_width, el.client_height)
			local nd = dampNodes(dp, G)[idx]
			local b = dp.bands[idx]
			g_dampDrag = { dp = dp, i = idx, ax = ax, ay = ay, ox = nd.x - lx, oy = nd.y - ly,
			               restore = { [b.f] = pget(b.f), [b.g] = pget(b.g) } }
			dampTip(dp, idx)
			dp.canvas:repaint()
		end)
		-- the corner follows the pointer: the shelf is at half its gain there
		el:AddEventListener("drag", function(ev)
			local d = g_dampDrag
			if not d or d.dp ~= dp then return end
			local b = dp.bands[d.i]
			local G = dampGeom(dp, el.client_width, el.client_height)
			local x = ev.parameters.mouse_x - d.ax + d.ox
			local y = ev.parameters.mouse_y - d.ay + d.oy
			local fi, gi = params.getInfo(b.f), params.getInfo(b.g)
			params.set(b.f, math.floor(clamp(G.xf(x), fi.min, fi.max) + 0.5))
			params.set(b.g, math.floor(clamp(G.dbAt(y) * 2 / dp.scale, gi.min, gi.max) + 0.5))
		end)
		local function endDrag()
			if not g_dampDrag or g_dampDrag.dp ~= dp then return end
			g_dampDrag = nil
			dampTip(dp, dp.hover)
			dp.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		dp.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_dampDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_dampDrag = nil
		d.dp.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- gate -------------------------------------------------------------------------------------

-- data-mode (THRU / GATE / DUCK), data-thr (1/10 dB, -30 .. +10), data-attack, data-hold,
-- data-release (ms). GATE opens over the attack once the input passes the threshold, stays open for
-- the hold and closes over the release; DUCK does the opposite; THRU leaves the sound alone.

local GATE_SPANS = { 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 30000 }
local g_gates, g_gateDrag = {}, nil
local GATE_METER = 52

local function gateFit(gt)
	if g_gateDrag and g_gateDrag.gt == gt then return end
	local total = pget(gt.attack) + pget(gt.hold) + pget(gt.release)
	gt.span = fitSpan(gt.span, total, total * 1.25 + 1, GATE_SPANS)
	if gt.scale then gt.scale.inner_rml = gt.span >= 1000 and string.format("%g s", gt.span / 1000) or gt.span .. " ms" end
end

local function gateGeom(gt, w, h)
	local G = { mx0 = 10, mx1 = GATE_METER - 6, x0 = GATE_METER + 10, x1 = w - 12, y0 = 40, y1 = h - 16 }	-- open under the tip
	G.lead = (G.x1 - G.x0) * 0.08
	G.X = function(ms) return G.x0 + G.lead + (G.x1 - G.x0 - G.lead) * ms / gt.span end
	G.ms = function(x) return (x - G.x0 - G.lead) / (G.x1 - G.x0 - G.lead) * gt.span end
	local thInfo = params.getInfo(gt.thr)
	G.tmin, G.tmax = thInfo.min, thInfo.max
	G.TY = function(v) return G.y1 - (G.y1 - G.y0) * (v - G.tmin) / (G.tmax - G.tmin) end
	G.TV = function(y) return G.tmin + (G.y1 - y) / (G.y1 - G.y0) * (G.tmax - G.tmin) end
	return G
end

-- the attack, hold and release ends, then the threshold handle
local function gatePoints(gt, G)
	local a, hd, r = pget(gt.attack), pget(gt.hold), pget(gt.release)
	local duck = params.getText(gt.mode) == "DUCK"
	local open, closed = G.y0, G.y1
	local yA, yR = duck and closed or open, duck and open or closed
	return {
		{ x = G.X(a), y = yA, p = gt.attack },
		{ x = G.X(a + hd), y = yA, p = gt.hold },
		{ x = G.X(a + hd + r), y = yR, p = gt.release },
		{ x = (G.mx0 + G.mx1) * 0.5, y = G.TY(pget(gt.thr)), p = gt.thr, thr = true },
	}, duck
end

local function drawGate(gt, ctx, w, h)
	local G = gateGeom(gt, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()

	-- the input level scale, the threshold on it
	ctx.fillStyle = "#ffffff0c"
	ctx:fillRect(G.mx0, G.y0, G.mx1 - G.mx0, G.y1 - G.y0)
	local pts, duck = gatePoints(gt, G)
	local thr = pts[4]
	ctx.fillStyle = "#8fc27a40"
	ctx:fillRect(G.mx0, G.y0, G.mx1 - G.mx0, thr.y - G.y0)

	local thru = params.getText(gt.mode) == "THRU"
	local col = thru and "#a99d89" or "#8fc27a"
	ctx.strokeStyle = "#ffffff30"
	ctx.lineWidth = 1
	ctx:beginPath(); ctx:moveTo(G.x0, G.y1); ctx:lineTo(G.x1, G.y1); ctx:stroke()
	-- the trigger
	ctx.strokeStyle = "#e8913f80"
	for y = G.y0, G.y1, 8 do
		ctx:beginPath(); ctx:moveTo(G.X(0), y); ctx:lineTo(G.X(0), math.min(y + 4, G.y1)); ctx:stroke()
	end

	ctx:beginPath()
	if thru then
		ctx:moveTo(G.x0, G.y0); ctx:lineTo(G.x1, G.y0)
	else
		local start = duck and G.y0 or G.y1
		ctx:moveTo(G.x0, start); ctx:lineTo(G.X(0), start)
		for k = 1, 3 do ctx:lineTo(pts[k].x, pts[k].y) end
		ctx:lineTo(G.x1, pts[3].y)
	end
	ctx.strokeStyle = col
	ctx.lineWidth = 2.5
	ctx:stroke()

	local hot = g_gateDrag and g_gateDrag.gt == gt and g_gateDrag.i or gt.hover
	for k, p in ipairs(pts) do
		if not (thru and not p.thr) then
			if p.thr then
				ctx.strokeStyle = k == hot and "#ffffff" or "#e8913f"
				ctx.lineWidth = k == hot and 3 or 2
				ctx:beginPath(); ctx:moveTo(G.mx0 - 4, p.y); ctx:lineTo(G.mx1 + 4, p.y); ctx:stroke()
			elseif k == hot then
				circle(ctx, p.x, p.y, 10, col, "#ffffff")
			else
				circle(ctx, p.x, p.y, 7, "#0c0a07", col)
			end
		end
	end
end

local GATE_NAMES = { "Attack", "Hold", "Release", "Threshold" }

local function gateTip(gt, i)
	if not gt.tip then return end
	if not i then gt.tip.style.display = "none"; return end
	local G = gateGeom(gt, gt.el.client_width, gt.el.client_height)
	local p = gatePoints(gt, G)[i]
	gt.tip.inner_rml = GATE_NAMES[i] .. "   " .. params.getText(p.p)
	gt.tip.style.display = "block"
end

local function gateHit(gt, lx, ly)
	local G = gateGeom(gt, gt.el.client_width, gt.el.client_height)
	local pts = gatePoints(gt, G)
	if lx < G.mx1 + 8 and math.abs(ly - pts[4].y) < 16 then return 4 end
	if params.getText(gt.mode) == "THRU" then return nil end
	local best, bestD
	for k = 1, 3 do
		local d = (lx - pts[k].x) ^ 2 + (ly - pts[k].y) ^ 2
		if not bestD or d <= bestD + 1 then best, bestD = k, math.min(d, bestD or d) end
	end
	if bestD and bestD <= 18 * 18 then return best end
	return nil
end

local function setupGates()
	local list = document:QuerySelectorAll(".gateCanvas")
	for i = 1, #list do
		local el = list[i]
		local function attr(n) return el:GetAttribute(n) end
		local gt = { el = el, canvas = Element.As.Canvas(el), mode = attr("data-mode"), thr = attr("data-thr"),
		             attack = attr("data-attack"), hold = attr("data-hold"), release = attr("data-release") }
		local box = el.parent_node
		gt.tip = box and box:QuerySelector(".graphTip")
		gt.scale = box and box:QuerySelector(".graphScale")
		g_gates[#g_gates + 1] = gt
		gateFit(gt)
		gt.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawGate(gt, ctx, w, h)
		end)
		for _, n in ipairs({ gt.mode, gt.thr, gt.attack, gt.hold, gt.release }) do
			params.onChange(n, function()
				gateFit(gt)
				gateTip(gt, g_gateDrag and g_gateDrag.gt == gt and g_gateDrag.i or gt.hover)
				gt.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_gateDrag then return end
			local ax, ay = absPos(el)
			local idx = gateHit(gt, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx == 4 and "ns-resize" or (idx and "ew-resize" or "default")
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if idx ~= gt.hover then gt.hover = idx; gateTip(gt, idx); gt.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_gateDrag then return end
			if gt.hover then gt.hover = nil; gateTip(gt, nil); gt.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = gateHit(gt, lx, ly)
			if not idx then return end
			local G = gateGeom(gt, el.client_width, el.client_height)
			local p = gatePoints(gt, G)[idx]
			g_gateDrag = { gt = gt, i = idx, ax = ax, ay = ay, ox = p.x - lx, oy = p.y - ly, restore = { [p.p] = pget(p.p) } }
			gateTip(gt, idx)
			gt.canvas:repaint()
		end)
		-- a time counts from the point before it; the threshold follows the pointer up and down
		el:AddEventListener("drag", function(ev)
			local d = g_gateDrag
			if not d or d.gt ~= gt then return end
			local G = gateGeom(gt, el.client_width, el.client_height)
			local x = ev.parameters.mouse_x - d.ax + d.ox
			local y = ev.parameters.mouse_y - d.ay + d.oy
			local names = { gt.attack, gt.hold, gt.release }
			if d.i == 4 then
				params.set(gt.thr, math.floor(clamp(G.TV(y), G.tmin, G.tmax) + 0.5))
				return
			end
			local before = 0
			for k = 1, d.i - 1 do before = before + pget(names[k]) end
			local info = params.getInfo(names[d.i])
			params.set(names[d.i], math.floor(clamp(G.ms(x) - before, info.min, info.max) + 0.5))
		end)
		local function endDrag()
			if not g_gateDrag or g_gateDrag.gt ~= gt then return end
			g_gateDrag = nil
			gateFit(gt)
			gateTip(gt, gt.hover)
			gt.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		gt.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_gateDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_gateDrag = nil
		gateFit(d.gt)
		d.gt.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- pitch shifters ----------------------------------------------------------------------------

-- data-voices: "chromatic:fine:mode" per voice, comma separated, chromatic in semitones (-12 ..
-- +12), fine in cents (-50 .. +50); or a single detune parameter per voice, drawn over its own
-- range. data-levels: a level per voice (optional), data-labels, data-colors (optional).

local PITCH_COLORS = { "#f4c63a", "#6fb6dd", "#8fc27a", "#e8913f" }
local PITCH_RANGE = 12.5
local g_pitches, g_pitchDrag = {}, nil

local function pitchGeom(ps, w, h)
	local G = { x0 = 12, x1 = w - 12, y0 = 40, y1 = h - 12 }	-- the top under the tip
	local lo, hi = ps.lo, ps.hi
	G.Y = function(p) return G.y0 + (G.y1 - G.y0) * (hi - p) / (hi - lo) end
	G.P = function(y) return hi - (y - G.y0) / (G.y1 - G.y0) * (hi - lo) end
	G.colW = (G.x1 - G.x0) / #ps.voices
	G.cx = function(i) return G.x0 + (i - 0.5) * G.colW end
	return G
end

local function pitchOf(v)
	if not v.fin then return pget(v.crm) end
	return pget(v.crm) + pget(v.fin) / 100
end

local function drawPitch(ps, ctx, w, h)
	local G = pitchGeom(ps, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	ctx.lineWidth = 1
	if ps.chromatic then
		-- semitones; the octaves, fifths and fourths stronger
		for st = -12, 12 do
			local a = st % 12 == 0 and (st == 0 and "40" or "26") or ((math.abs(st) == 7 or math.abs(st) == 5) and "16" or "08")
			ctx.strokeStyle = "#ffffff" .. a
			ctx:beginPath(); ctx:moveTo(G.x0, G.Y(st)); ctx:lineTo(G.x1, G.Y(st)); ctx:stroke()
		end
	else
		for v = math.ceil(ps.lo / ps.grid) * ps.grid, ps.hi, ps.grid do
			ctx.strokeStyle = v == 0 and "#ffffff40" or (v % (ps.grid * 5) == 0 and "#ffffff1c" or "#ffffff0a")
			ctx:beginPath(); ctx:moveTo(G.x0, G.Y(v)); ctx:lineTo(G.x1, G.Y(v)); ctx:stroke()
		end
	end
	local hot = g_pitchDrag and g_pitchDrag.ps == ps and g_pitchDrag.i or ps.hover
	local y0 = G.Y(0)
	for i, v in ipairs(ps.voices) do
		local col = ps.colors[i] or PITCH_COLORS[(i - 1) % #PITCH_COLORS + 1]
		local cx, y = G.cx(i), G.Y(pitchOf(v))
		local bw = math.min(G.colW * 0.32, 40)
		-- a voice at level 0 is faint
		local lv = v.level and pget(v.level) / params.getInfo(v.level).max or 1
		ctx.fillStyle = col .. string.format("%02x", math.floor(0x10 + 0x30 * lv))
		ctx:fillRect(cx - bw, math.min(y, y0), 2 * bw, math.max(math.abs(y - y0), 1))
		ctx.strokeStyle = col
		ctx.lineWidth = i == hot and 4 or 3
		ctx:beginPath(); ctx:moveTo(cx - bw, y); ctx:lineTo(cx + bw, y); ctx:stroke()
		if i == hot then circle(ctx, cx, y, 10, col, "#ffffff") else circle(ctx, cx, y, 7, "#0c0a07", col) end
	end
end

local function pitchTip(ps, i)
	if not ps.tip then return end
	if not i then ps.tip.style.display = "none"; return end
	local v = ps.voices[i]
	if v.fin then
		ps.tip.inner_rml = (ps.labels[i] or tostring(i)) .. "   " .. params.getText(v.crm) .. " st   " ..
			params.getText(v.fin) .. " ct   " .. params.getText(v.mode)
	else
		ps.tip.inner_rml = (ps.labels[i] or tostring(i)) .. "   " .. params.getText(v.crm) ..
			(v.level and "   Level " .. params.getText(v.level) or "")
	end
	ps.tip.style.display = "block"
end

local function pitchHit(ps, lx, ly)
	local G = pitchGeom(ps, ps.el.client_width, ps.el.client_height)
	local i = math.floor((lx - G.x0) / G.colW) + 1
	if i < 1 or i > #ps.voices then return nil end
	if math.abs(ly - G.Y(pitchOf(ps.voices[i]))) > 22 then return nil end
	return i
end

local function setupPitches()
	local list = document:QuerySelectorAll(".pitchCanvas")
	for i = 1, #list do
		local el = list[i]
		local ps = { el = el, canvas = Element.As.Canvas(el), voices = {}, labels = split(el:GetAttribute("data-labels") or "", ",") }
		local levels = split(el:GetAttribute("data-levels") or "", ",")
		ps.colors = split(el:GetAttribute("data-colors") or "", ",")
		for k, v in ipairs(split(el:GetAttribute("data-voices") or "", ",")) do
			local crm, fin, mode = v:match("^([^:]+):([^:]+):(.+)$")
			ps.voices[#ps.voices + 1] = { crm = crm or v, fin = fin, mode = mode, level = levels[k] }
		end
		ps.chromatic = ps.voices[1] and ps.voices[1].fin ~= nil
		if ps.chromatic then
			ps.lo, ps.hi = -PITCH_RANGE, PITCH_RANGE
		else
			local info = params.getInfo(ps.voices[1].crm)
			local pad = (info.max - info.min) / 40
			ps.lo, ps.hi, ps.grid = info.min - pad, info.max + pad, 10
		end
		local box = el.parent_node
		ps.tip = box and box:QuerySelector(".graphTip")
		local scale = box and box:QuerySelector(".graphScale")
		local cents = tonumber(el:GetAttribute("data-cents") or "")
		if scale then
			scale.inner_rml = ps.chromatic and "1 line / semitone" or
				(cents and string.format("1 line / %g cents", 10 * cents) or "1 line / 10")
		end
		g_pitches[#g_pitches + 1] = ps
		ps.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawPitch(ps, ctx, w, h)
		end)
		for _, v in ipairs(ps.voices) do
			for _, n in ipairs({ v.crm, v.fin, v.mode, v.level }) do
				params.onChange(n, function()
					pitchTip(ps, g_pitchDrag and g_pitchDrag.ps == ps and g_pitchDrag.i or ps.hover)
					ps.canvas:repaint()
				end)
			end
		end
		el:AddEventListener("mousemove", function(ev)
			if g_pitchDrag then return end
			local ax, ay = absPos(el)
			local idx = pitchHit(ps, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx and "ns-resize" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if idx ~= ps.hover then ps.hover = idx; pitchTip(ps, idx); ps.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_pitchDrag then return end
			if ps.hover then ps.hover = nil; pitchTip(ps, nil); ps.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = pitchHit(ps, lx, ly)
			if not idx then return end
			local v = ps.voices[idx]
			local G = pitchGeom(ps, el.client_width, el.client_height)
			local restore = { [v.crm] = pget(v.crm) }
			if v.fin then restore[v.fin] = pget(v.fin) end
			g_pitchDrag = { ps = ps, i = idx, ay = ay, oy = G.Y(pitchOf(v)) - ly, shift = (ev.parameters.shift_key or 0) ~= 0,
			                y0 = ev.parameters.mouse_y, fin0 = v.fin and pget(v.fin), restore = restore }
			pitchTip(ps, idx)
			ps.canvas:repaint()
		end)
		-- the semitones under the pointer, the fine tuning kept; with shift the fine tuning, a cent
		-- per pixel from where shift went down
		el:AddEventListener("drag", function(ev)
			local d = g_pitchDrag
			if not d or d.ps ~= ps then return end
			local v = ps.voices[d.i]
			local G = pitchGeom(ps, el.client_width, el.client_height)
			local my = ev.parameters.mouse_y
			if not v.fin then
				local ci = params.getInfo(v.crm)
				params.set(v.crm, math.floor(clamp(G.P(my - d.ay + d.oy), ci.min, ci.max) + 0.5))
				return
			end
			local shift = (ev.parameters.shift_key or 0) ~= 0
			if shift ~= d.shift then
				d.shift, d.y0, d.fin0 = shift, my, pget(v.fin)
				d.oy = G.Y(pitchOf(v)) - (my - d.ay)
			end
			if shift then
				local fi = params.getInfo(v.fin)
				params.set(v.fin, math.floor(clamp(d.fin0 - (my - d.y0), fi.min, fi.max) + 0.5))
			else
				local ci = params.getInfo(v.crm)
				params.set(v.crm, math.floor(clamp(G.P(my - d.ay + d.oy) - pget(v.fin) / 100, ci.min, ci.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g_pitchDrag or g_pitchDrag.ps ~= ps then return end
			g_pitchDrag = nil
			pitchTip(ps, ps.hover)
			ps.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		ps.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_pitchDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_pitchDrag = nil
		d.ps.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- band choruses -----------------------------------------------------------------------------

-- data-xovers: the crossovers, low to high, as indices of 1/16 octave from 100 Hz; data-bands:
-- "depth:mix" per band, low to high; data-labels.

local BAND_COLORS = { "#e8913f", "#f4c63a", "#8fc27a", "#6fb6dd" }
local BAND_F_LO, BAND_F_HI = 50, 16000
local g_bands, g_bandDrag = {}, nil

local function xoverHz(i) return 100 * 2 ^ (i / 16) end

local function bandGeom(bd, w, h)
	local G = { x0 = 12, x1 = w - 12, y0 = 40, y1 = h - 12 }	-- full depth under the tip
	local lLo, lHi = math.log(BAND_F_LO), math.log(BAND_F_HI)
	G.fx = function(f) return G.x0 + (G.x1 - G.x0) * (math.log(f) - lLo) / (lHi - lLo) end
	G.xf = function(x) return math.exp(lLo + (lHi - lLo) * clamp((x - G.x0) / (G.x1 - G.x0), 0, 1)) end
	G.Y = function(d) return G.y1 - (G.y1 - G.y0) * d / 100 end
	return G
end

-- the x of each band's edges: x0, the crossovers, x1
local function bandEdges(bd, G)
	local e = { G.x0 }
	for _, xo in ipairs(bd.xovers) do e[#e + 1] = G.fx(xoverHz(pget(xo))) end
	e[#e + 1] = G.x1
	return e
end

local function drawBands(bd, ctx, w, h)
	local G = bandGeom(bd, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	ctx.lineWidth = 1
	for dec = 1, 4 do
		for m = 1, 9 do
			local f = m * 10 ^ dec
			if f >= BAND_F_LO and f <= BAND_F_HI then
				ctx.strokeStyle = m == 1 and "#ffffff18" or "#ffffff09"
				ctx:beginPath(); ctx:moveTo(G.fx(f), G.y0); ctx:lineTo(G.fx(f), G.y1); ctx:stroke()
			end
		end
	end
	local e = bandEdges(bd, G)
	local hot = g_bandDrag and g_bandDrag.bd == bd and g_bandDrag.hit or bd.hover
	for i, b in ipairs(bd.bands) do
		local col = BAND_COLORS[(i - 1) % #BAND_COLORS + 1]
		local xa, xb = e[i], e[i + 1]
		if xb > xa then
			local y = G.Y(pget(b.depth))
			ctx.fillStyle = col .. "38"
			ctx:fillRect(xa, y, xb - xa, G.y1 - y)
			local isHot = hot and hot.band == i
			ctx.strokeStyle = col
			ctx.lineWidth = isHot and 4 or 3
			ctx:beginPath(); ctx:moveTo(xa + 1, y); ctx:lineTo(xb - 1, y); ctx:stroke()
		end
	end
	for k = 2, #e - 1 do
		local isHot = hot and hot.xover == k - 1
		ctx.strokeStyle = isHot and "#ffffff" or "#ffffffa0"
		ctx.lineWidth = isHot and 3 or 2
		ctx:beginPath(); ctx:moveTo(e[k], G.y0); ctx:lineTo(e[k], G.y1); ctx:stroke()
		local ym = (G.y0 + G.y1) * 0.5
		if isHot then circle(ctx, e[k], ym, 9, "#ffffff", "#ffffff") else circle(ctx, e[k], ym, 6, "#0c0a07", "#ffffffa0") end
	end
end

local function bandTip(bd, hit)
	if not bd.tip then return end
	if not hit then bd.tip.style.display = "none"; return end
	if hit.xover then
		bd.tip.inner_rml = "Crossover   " .. params.getText(bd.xovers[hit.xover])
	else
		local b = bd.bands[hit.band]
		bd.tip.inner_rml = (bd.labels[hit.band] or "") .. "   Depth " .. params.getText(b.depth) .. "   Mix " .. params.getText(b.mix)
	end
	bd.tip.style.display = "block"
end

local function bandHit(bd, lx, ly)
	local G = bandGeom(bd, bd.el.client_width, bd.el.client_height)
	local e = bandEdges(bd, G)
	local best, bestD
	for k = 2, #e - 1 do
		local d = math.abs(lx - e[k])
		if d <= 10 and (not bestD or d < bestD) then best, bestD = k - 1, d end
	end
	if best then return { xover = best } end
	for i, b in ipairs(bd.bands) do
		if lx >= e[i] and lx <= e[i + 1] and math.abs(ly - G.Y(pget(b.depth))) <= 16 then return { band = i } end
	end
	return nil
end

local function sameHit(a, b)
	if not a or not b then return a == b end
	return a.xover == b.xover and a.band == b.band
end

local function setupBands()
	local list = document:QuerySelectorAll(".bandCanvas")
	for i = 1, #list do
		local el = list[i]
		local bd = { el = el, canvas = Element.As.Canvas(el), bands = {}, xovers = split(el:GetAttribute("data-xovers") or "", ","),
		             labels = split(el:GetAttribute("data-labels") or "", ",") }
		for _, v in ipairs(split(el:GetAttribute("data-bands") or "", ",")) do
			local depth, mix = v:match("^([^:]+):(.+)$")
			bd.bands[#bd.bands + 1] = { depth = depth, mix = mix }
		end
		local box = el.parent_node
		bd.tip = box and box:QuerySelector(".graphTip")
		g_bands[#g_bands + 1] = bd
		bd.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawBands(bd, ctx, w, h)
		end)
		local names = {}
		for _, xo in ipairs(bd.xovers) do names[#names + 1] = xo end
		for _, b in ipairs(bd.bands) do names[#names + 1] = b.depth; names[#names + 1] = b.mix end
		for _, n in ipairs(names) do
			params.onChange(n, function()
				bandTip(bd, g_bandDrag and g_bandDrag.bd == bd and g_bandDrag.hit or bd.hover)
				bd.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_bandDrag then return end
			local ax, ay = absPos(el)
			local hit = bandHit(bd, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = hit and (hit.xover and "ew-resize" or "ns-resize") or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if not sameHit(hit, bd.hover) then bd.hover = hit; bandTip(bd, hit); bd.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_bandDrag then return end
			if bd.hover then bd.hover = nil; bandTip(bd, nil); bd.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local hit = bandHit(bd, lx, ly)
			if not hit then return end
			local G = bandGeom(bd, el.client_width, el.client_height)
			local d = { bd = bd, hit = hit, ax = ax, ay = ay, restore = {} }
			if hit.xover then
				local n = bd.xovers[hit.xover]
				d.ox, d.restore[n] = bandEdges(bd, G)[hit.xover + 1] - lx, pget(n)
			else
				local n = bd.bands[hit.band].depth
				d.oy, d.restore[n] = G.Y(pget(n)) - ly, pget(n)
			end
			g_bandDrag = d
			bandTip(bd, hit)
			bd.canvas:repaint()
		end)
		-- a crossover stays between its neighbours
		el:AddEventListener("drag", function(ev)
			local d = g_bandDrag
			if not d or d.bd ~= bd then return end
			local G = bandGeom(bd, el.client_width, el.client_height)
			if d.hit.xover then
				local k = d.hit.xover
				local n = bd.xovers[k]
				local info = params.getInfo(n)
				local lo, hi = info.min, info.max
				if k > 1 then lo = math.max(lo, pget(bd.xovers[k - 1])) end
				if k < #bd.xovers then hi = math.min(hi, pget(bd.xovers[k + 1])) end
				local f = G.xf(ev.parameters.mouse_x - d.ax + d.ox)
				params.set(n, math.floor(clamp(16 * math.log(f / 100, 2), lo, hi) + 0.5))
			else
				local n = bd.bands[d.hit.band].depth
				local info = params.getInfo(n)
				local y = ev.parameters.mouse_y - d.ay + d.oy
				params.set(n, math.floor(clamp((G.y1 - y) / (G.y1 - G.y0) * 100, info.min, info.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g_bandDrag or g_bandDrag.bd ~= bd then return end
			g_bandDrag = nil
			bandTip(bd, bd.hover)
			bd.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		bd.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_bandDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_bandDrag = nil
		d.bd.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- phase wheel ------------------------------------------------------------------------------

-- data-voices: "depth:phase:polarity" per voice; data-labels. Phase 0 is at the top, clockwise;
-- an inverted voice's right channel runs opposite.

local PHASE_COLORS = { "#f4c63a", "#6fb6dd", "#8fc27a", "#e8913f", "#d98ad9", "#6fd6c8", "#e86a5a", "#a99bf0" }
local g_wheels, g_wheelDrag = {}, nil

local function wheelGeom(wh, w, h)
	local G = { cy = (40 + h - 10) * 0.5 }	-- under the tip
	G.R = math.min(w * 0.5 - 14, (h - 50) * 0.5)
	G.cx = w * 0.5
	G.at = function(deg, depth)
		local a = math.rad(deg)
		local r = G.R * depth / 100
		return G.cx + r * math.sin(a), G.cy - r * math.cos(a)
	end
	return G
end

local function drawWheel(wh, ctx, w, h)
	local G = wheelGeom(wh, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	ctx.lineWidth = 1
	for k = 1, 4 do
		ctx.strokeStyle = k == 4 and "#ffffff34" or "#ffffff12"
		ctx:beginPath(); ctx:arc(G.cx, G.cy, G.R * k / 4, 0, 2 * math.pi); ctx:stroke()
	end
	for deg = 0, 315, 45 do
		local x, y = G.at(deg, 100)
		ctx.strokeStyle = deg % 90 == 0 and "#ffffff26" or "#ffffff10"
		ctx:beginPath(); ctx:moveTo(G.cx, G.cy); ctx:lineTo(x, y); ctx:stroke()
	end
	local hot = g_wheelDrag and g_wheelDrag.wh == wh and g_wheelDrag.i or wh.hover
	for i, v in ipairs(wh.voices) do
		local col = PHASE_COLORS[(i - 1) % #PHASE_COLORS + 1]
		local ph, dp = pget(v.phase), pget(v.depth)
		local x, y = G.at(ph, dp)
		if params.getText(v.pol) == "INV" then
			local xr, yr = G.at(ph + 180, dp)
			ctx.strokeStyle = col .. "50"
			ctx.lineWidth = 1
			ctx:beginPath(); ctx:moveTo(x, y); ctx:lineTo(xr, yr); ctx:stroke()
			circle(ctx, xr, yr, 5, "#0c0a07", col .. "a0")
		end
		if i == hot then circle(ctx, x, y, 10, col, "#ffffff") else circle(ctx, x, y, 7, col, "#0c0a07") end
		if wh.insp and i == wh.insp.sel then
			ctx.strokeStyle = "#ffffff"
			ctx.lineWidth = 2
			ctx:beginPath(); ctx:arc(x, y, 13, 0, 2 * math.pi); ctx:stroke()
		end
	end
end

local function wheelTip(wh, i)
	if not wh.tip then return end
	if not i then wh.tip.style.display = "none"; return end
	local v = wh.voices[i]
	wh.tip.inner_rml = (wh.labels[i] or tostring(i)) .. "   " .. params.getText(v.phase) .. "   Depth " ..
		params.getText(v.depth) .. "   " .. params.getText(v.pol)
	wh.tip.style.display = "block"
end

local function wheelHit(wh, lx, ly)
	local G = wheelGeom(wh, wh.el.client_width, wh.el.client_height)
	local best, bestD
	for i, v in ipairs(wh.voices) do
		local x, y = G.at(pget(v.phase), pget(v.depth))
		local d = (lx - x) ^ 2 + (ly - y) ^ 2
		if d <= 16 * 16 and (not bestD or d < bestD) then best, bestD = i, d end
	end
	return best
end

local function setupWheels()
	local list = document:QuerySelectorAll(".phaseCanvas")
	for i = 1, #list do
		local el = list[i]
		local wh = { el = el, canvas = Element.As.Canvas(el), voices = {}, labels = split(el:GetAttribute("data-labels") or "", ",") }
		for _, v in ipairs(split(el:GetAttribute("data-voices") or "", ",")) do
			local depth, phase, pol = v:match("^([^:]+):([^:]+):(.+)$")
			wh.voices[#wh.voices + 1] = { depth = depth, phase = phase, pol = pol }
		end
		local box = el.parent_node
		wh.tip = box and box:QuerySelector(".graphTip")
		wh.insp = inspectorFor(el, wh.labels, function() wh.canvas:repaint() end)
		g_wheels[#g_wheels + 1] = wh
		wh.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawWheel(wh, ctx, w, h)
		end)
		for _, v in ipairs(wh.voices) do
			for _, n in ipairs({ v.depth, v.phase, v.pol }) do
				params.onChange(n, function()
					wheelTip(wh, g_wheelDrag and g_wheelDrag.wh == wh and g_wheelDrag.i or wh.hover)
					wh.canvas:repaint()
				end)
			end
		end
		el:AddEventListener("mousemove", function(ev)
			if g_wheelDrag then return end
			local ax, ay = absPos(el)
			local idx = wheelHit(wh, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx and "move" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if idx ~= wh.hover then wh.hover = idx; wheelTip(wh, idx); wh.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_wheelDrag then return end
			if wh.hover then wh.hover = nil; wheelTip(wh, nil); wh.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local idx = wheelHit(wh, lx, ly)
			if not idx then return end
			local v = wh.voices[idx]
			if wh.insp then wh.insp.select(idx) end
			local G = wheelGeom(wh, el.client_width, el.client_height)
			local x, y = G.at(pget(v.phase), pget(v.depth))
			g_wheelDrag = { wh = wh, i = idx, ax = ax, ay = ay, ox = x - lx, oy = y - ly,
			                restore = { [v.phase] = pget(v.phase), [v.depth] = pget(v.depth) } }
			wheelTip(wh, idx)
			wh.canvas:repaint()
		end)
		el:AddEventListener("drag", function(ev)
			local d = g_wheelDrag
			if not d or d.wh ~= wh then return end
			local v = wh.voices[d.i]
			local G = wheelGeom(wh, el.client_width, el.client_height)
			local dx = ev.parameters.mouse_x - d.ax + d.ox - G.cx
			local dy = ev.parameters.mouse_y - d.ay + d.oy - G.cy
			local deg = math.deg(math.atan(dx, -dy)) % 360
			params.set(v.phase, math.floor(deg + 0.5) % 360)
			if (ev.parameters.shift_key or 0) == 0 then
				local info = params.getInfo(v.depth)
				params.set(v.depth, math.floor(clamp(math.sqrt(dx * dx + dy * dy) / G.R * 100, info.min, info.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g_wheelDrag or g_wheelDrag.wh ~= wh then return end
			g_wheelDrag = nil
			wheelTip(wh, wh.hover)
			wh.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		wh.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_wheelDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_wheelDrag = nil
		d.wh.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- stereo feedback ---------------------------------------------------------------------------

-- data-left, data-right: each delay's feedback into itself; data-lr, data-rl: the cross feedback
-- from the left delay into the right one and back (-100 .. +100). The delays' outputs are on the
-- right, their inputs on the left, as in the Algorithm Guide.

local FBX_COLORS = { L = "#f4c63a", R = "#6fb6dd" }
local g_fbxs, g_fbxDrag = {}, nil

local function fbxGeom(fx, w, h)
	local G = { x0 = w * 0.32, x1 = w * 0.68, yL = 62, yR = h - 26, bh = 26 }
	G.ym = (G.yL + G.yR) * 0.5
	return G
end

-- the paths as cubic Beziers, from a delay's output to an input
local function fbxPaths(fx, G)
	local x0, x1, yL, yR, d = G.x0, G.x1, G.yL, G.yR, 46
	-- t: where its handle sits; the two cross paths meet in the middle, their handles do not
	return {
		{ p = fx.left, from = "L", t = 0.5, pts = { x1, yL, x1 + d, yL + 30, x0 - d, yL + 30, x0, yL } },
		{ p = fx.lr, from = "L", t = 0.22, pts = { x1, yL, x1 + 110, yL, x0 - 110, yR, x0, yR } },
		{ p = fx.rl, from = "R", t = 0.22, pts = { x1, yR, x1 + 110, yR, x0 - 110, yL, x0, yL } },
		{ p = fx.right, from = "R", t = 0.5, pts = { x1, yR, x1 + d, yR - 30, x0 - d, yR - 30, x0, yR } },
	}
end

local function bez(P, t)
	local u = 1 - t
	local a, b, c, d = u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t
	return a * P[1] + b * P[3] + c * P[5] + d * P[7], a * P[2] + b * P[4] + c * P[6] + d * P[8]
end

local function drawFbx(fx, ctx, w, h)
	local G = fbxGeom(fx, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
	local hot = g_fbxDrag and g_fbxDrag.fx == fx and g_fbxDrag.i or fx.hover
	for i, path in ipairs(fbxPaths(fx, G)) do
		local v = pget(path.p)
		local col = FBX_COLORS[path.from]
		local lw = 1 + 5 * math.abs(v) / 100
		ctx.strokeStyle = v == 0 and "#ffffff20" or col
		ctx.lineWidth = i == hot and lw + 1 or lw
		-- a negative level turns the phase over: dashed
		local n = 48
		local px, py = bez(path.pts, 0)
		for k = 1, n do
			local x, y = bez(path.pts, k / n)
			if v >= 0 or k % 2 == 1 then
				ctx:beginPath(); ctx:moveTo(px, py); ctx:lineTo(x, y); ctx:stroke()
			end
			px, py = x, y
		end
		-- the arrow into the input
		local ex, ey = bez(path.pts, 1)
		local bx, by = bez(path.pts, 0.94)
		local dx, dy = ex - bx, ey - by
		local len = math.sqrt(dx * dx + dy * dy)
		if len > 0 and v ~= 0 then
			dx, dy = dx / len, dy / len
			ctx.fillStyle = col
			ctx:beginPath()
			ctx:moveTo(ex, ey)
			ctx:lineTo(ex - dx * 12 - dy * 6, ey - dy * 12 + dx * 6)
			ctx:lineTo(ex - dx * 12 + dy * 6, ey - dy * 12 - dx * 6)
			ctx:closePath()
			ctx:fill()
		end
		local hx, hy = bez(path.pts, path.t)
		if i == hot then circle(ctx, hx, hy, 10, col, "#ffffff") else circle(ctx, hx, hy, 7, "#0c0a07", col) end
	end
	for _, side in ipairs({ "L", "R" }) do
		local y = side == "L" and G.yL or G.yR
		ctx.fillStyle = "#29231a"
		roundRect(ctx, G.x0, y - G.bh / 2, G.x1 - G.x0, G.bh, 5)
		ctx:fill()
		ctx.strokeStyle = FBX_COLORS[side]
		ctx.lineWidth = 2
		roundRect(ctx, G.x0, y - G.bh / 2, G.x1 - G.x0, G.bh, 5)
		ctx:stroke()
	end
end

local FBX_NAMES = { "Feedback L", "Cross L to R", "Cross R to L", "Feedback R" }

local function fbxTip(fx, i)
	if not fx.tip then return end
	if not i then fx.tip.style.display = "none"; return end
	local G = fbxGeom(fx, fx.el.client_width, fx.el.client_height)
	fx.tip.inner_rml = FBX_NAMES[i] .. "   " .. params.getText(fbxPaths(fx, G)[i].p)
	fx.tip.style.display = "block"
end

local function fbxHit(fx, lx, ly)
	local G = fbxGeom(fx, fx.el.client_width, fx.el.client_height)
	local best, bestD
	for i, path in ipairs(fbxPaths(fx, G)) do
		local hx, hy = bez(path.pts, path.t)
		local d = (lx - hx) ^ 2 + (ly - hy) ^ 2
		if d <= 16 * 16 and (not bestD or d < bestD) then best, bestD = i, d end
	end
	return best
end

local function setupFeedbacks()
	local list = document:QuerySelectorAll(".fbxCanvas")
	for i = 1, #list do
		local el = list[i]
		local fx = { el = el, canvas = Element.As.Canvas(el), left = el:GetAttribute("data-left"), right = el:GetAttribute("data-right"),
		             lr = el:GetAttribute("data-lr"), rl = el:GetAttribute("data-rl") }
		local box = el.parent_node
		fx.tip = box and box:QuerySelector(".graphTip")
		g_fbxs[#g_fbxs + 1] = fx
		fx.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawFbx(fx, ctx, w, h)
		end)
		for _, n in ipairs({ fx.left, fx.right, fx.lr, fx.rl }) do
			params.onChange(n, function()
				fbxTip(fx, g_fbxDrag and g_fbxDrag.fx == fx and g_fbxDrag.i or fx.hover)
				fx.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_fbxDrag then return end
			local ax, ay = absPos(el)
			local idx = fbxHit(fx, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = idx and "ns-resize" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if idx ~= fx.hover then fx.hover = idx; fbxTip(fx, idx); fx.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_fbxDrag then return end
			if fx.hover then fx.hover = nil; fbxTip(fx, nil); fx.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local idx = fbxHit(fx, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			if not idx then return end
			local G = fbxGeom(fx, el.client_width, el.client_height)
			local n = fbxPaths(fx, G)[idx].p
			g_fbxDrag = { fx = fx, i = idx, p = n, y0 = ev.parameters.mouse_y, v0 = pget(n), restore = { [n] = pget(n) } }
			fbxTip(fx, idx)
			fx.canvas:repaint()
		end)
		-- a level per pixel, up for more
		el:AddEventListener("drag", function(ev)
			local d = g_fbxDrag
			if not d or d.fx ~= fx then return end
			local info = params.getInfo(d.p)
			params.set(d.p, math.floor(clamp(d.v0 + (d.y0 - ev.parameters.mouse_y), info.min, info.max) + 0.5))
		end)
		local function endDrag()
			if not g_fbxDrag or g_fbxDrag.fx ~= fx then return end
			g_fbxDrag = nil
			fbxTip(fx, fx.hover)
			fx.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		fx.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_fbxDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_fbxDrag = nil
		d.fx.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- measured curves ----------------------------------------------------------------------------

-- y at x in a table of {x, y} points, linear between them
local function interp(tbl, x)
	if x <= tbl[1][1] then return tbl[1][2] end
	for i = 2, #tbl do
		if x <= tbl[i][1] then
			local a, b = tbl[i - 1], tbl[i]
			return a[2] + (b[2] - a[2]) * (x - a[1]) / (b[1] - a[1])
		end
	end
	return tbl[#tbl][2]
end

local function graphBg(ctx, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()
end

local function spanText(ms)
	return ms >= 1000 and string.format("%g s", ms / 1000) or string.format("%g ms", ms)
end

-- The common part of the dragged graphs below: points from points(g, G), each {x, y, name, p}; a
-- press picks the nearest, drag(g, G, d, ev) sets its parameters; Escape undoes the drag.
local function setupPointGraph(cls, kind)
	local list = document:QuerySelectorAll("." .. cls)
	for i = 1, #list do
		local el = list[i]
		local g = { el = el, canvas = Element.As.Canvas(el), attr = {} }
		for _, n in ipairs(kind.attrs) do
			local v = el:GetAttribute("data-" .. n)
			if v and v ~= "" then g.attr[n] = v end
		end
		local box = el.parent_node
		g.tip = box and box:QuerySelector(".graphTip")
		g.scale = box and box:QuerySelector(".graphScale")
		local function geom() return kind.geom(g, el.client_width, el.client_height) end
		local function tip(i2)
			if not g.tip then return end
			if not i2 then g.tip.style.display = "none"; return end
			local pt = kind.points(g, geom())[i2]
			g.tip.inner_rml = pt.name .. "   " .. pt.text(g)
			g.tip.style.display = "block"
		end
		local function hit(lx, ly)
			local best, bestD
			for k, pt in ipairs(kind.points(g, geom())) do
				local d = (lx - pt.x) ^ 2 + (ly - pt.y) ^ 2
				if d <= 18 * 18 and (not bestD or d < bestD) then best, bestD = k, d end
			end
			return best
		end
		kind.fit(g)
		g.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			graphBg(ctx, w, h)
			local hot = g.drag and g.drag.i or g.hover
			kind.draw(g, ctx, kind.geom(g, w, h), hot)
			for k, pt in ipairs(kind.points(g, kind.geom(g, w, h))) do
				if pt.line then
					ctx.strokeStyle = k == hot and "#ffffff" or pt.col
					ctx.lineWidth = k == hot and 3 or 2
					ctx:beginPath(); ctx:moveTo(pt.line[1], pt.y); ctx:lineTo(pt.line[2], pt.y); ctx:stroke()
				elseif k == hot then circle(ctx, pt.x, pt.y, 10, pt.col, "#ffffff")
				else circle(ctx, pt.x, pt.y, 7, "#0c0a07", pt.col) end
			end
		end)
		for key, n in pairs(g.attr) do
			if not (kind.consts and kind.consts[key]) then
				params.onChange(n, function()
					if not g.drag then kind.fit(g) end
					tip(g.drag and g.drag.i or g.hover)
					g.canvas:repaint()
				end)
			end
		end
		el:AddEventListener("mousemove", function(ev)
			if g.drag then return end
			local ax, ay = absPos(el)
			local k = hit(ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = k and (kind.points(g, geom())[k].cursor or "move") or "default"
			if el:GetAttribute("data-cursor") ~= cursor then el:SetAttribute("data-cursor", cursor); el.style.cursor = cursor end
			if k ~= g.hover then g.hover = k; tip(k); g.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g.drag then return end
			if g.hover then g.hover = nil; tip(nil); g.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local k = hit(lx, ly)
			if not k then return end
			local pt = kind.points(g, geom())[k]
			local d = { i = k, ax = ax, ay = ay, ox = pt.x - lx, oy = pt.y - ly, mx = ev.parameters.mouse_x,
			            my = ev.parameters.mouse_y, restore = {}, v0 = {} }
			for _, n in ipairs(pt.p) do d.restore[n] = pget(n); d.v0[n] = pget(n) end
			g.drag = d
			tip(k)
			g.canvas:repaint()
		end)
		el:AddEventListener("drag", function(ev)
			local d = g.drag
			if not d then return end
			local pt = kind.points(g, geom())[d.i]
			d.x = ev.parameters.mouse_x - d.ax + d.ox
			d.y = ev.parameters.mouse_y - d.ay + d.oy
			d.dx, d.dy = ev.parameters.mouse_x - d.mx, ev.parameters.mouse_y - d.my
			for n, v in pairs(pt.set(g, geom(), d)) do
				local info = params.getInfo(n)
				params.set(n, math.floor(clamp(v, info.min, info.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g.drag then return end
			g.drag = nil
			kind.fit(g)
			tip(g.hover)
			g.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		document:AddEventListener("keydown", function(ev)
			if not g.drag or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
			for n, v in pairs(g.drag.restore) do params.set(n, v) end
			g.drag = nil
			kind.fit(g)
			g.canvas:repaint()
			ev:StopPropagation()
		end)
		g.canvas:repaint()
	end
end

-- ---- room (R-330) ---------------------------------------------------------------------------------

-- Measured on the emulated R-330 (Reverb 1): a reflection lands at 5 ms + k * ERTim, at the level
-- below (dB, the strongest 0), times ERLvl / 100. PrDly counts from the input: the tail starts at
-- PrDly + data-onset ms and falls 60 dB over RevTm (an RT60, 0.52 s at the least). data-erk: the
-- first and last k of the algorithm's pattern. The plate's pre delay has a floor of 15.5 ms and
-- stops at 315.5 ms (PrDly 335).
local ER_K = { 0.30, 0.36, 0.60, 0.72, 1.00, 1.36, 1.44, 1.94, 2.22, 2.56, 3.12 }
local ER_DB = { -18, -15, -6, -5, 0, -5, -4, -7, -7, -10, -19 }
local ROOM_SPANS = { 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000 }
local ROOM_T0 = 2

local function roomK(g, k)
	local a, b = 0.30, 3.12
	if g.attr.erk then a, b = g.attr.erk:match("^([^,]+),(.+)$"); a, b = tonumber(a), tonumber(b) end
	return a + (k - 0.30) / (3.12 - 0.30) * (b - a)
end

local function roomOnset(g)
	local pre = pget(g.attr.pre)
	if g.attr.plate then
		if pre <= 35 then return pre == 0 and 15.5 or 16.3 end
		return math.min(pre - 18.75, 315.5)
	end
	return pre + tonumber(g.attr.onset or "23.4")
end

local function roomRt(g) return math.max(pget(g.attr.rt) * 10, 520) end	-- ms

local ROOM = { attrs = { "erlvl", "ertim", "pre", "rt", "onset", "erk", "plate" }, consts = { onset = true, erk = true, plate = true } }
ROOM.fit = function(g)
	local need = roomOnset(g) + 80 + roomRt(g)
	g.span = fitSpan(g.span, need, need * 1.15, ROOM_SPANS)
	if g.scale then g.scale.inner_rml = spanText(g.span) end
end
ROOM.geom = function(g, w, h)
	local G = { x0 = 12, x1 = w - 12, y0 = 40, y1 = h - 14 }
	local l0, l1 = math.log(ROOM_T0), math.log(g.span)
	G.X = function(t) return G.x0 + (G.x1 - G.x0) * (math.log(math.max(t, ROOM_T0)) - l0) / (l1 - l0) end
	G.T = function(x) return math.exp(l0 + (l1 - l0) * (x - G.x0) / (G.x1 - G.x0)) end
	G.Y = function(db) return G.y0 + (G.y1 - G.y0) * clamp(-db / 60, 0, 1) end
	G.DB = function(y) return -60 * (y - G.y0) / (G.y1 - G.y0) end
	return G
end
ROOM.draw = function(g, ctx, G)
	ctx.lineWidth = 1
	for _, t in ipairs({ 10, 100, 1000, 10000 }) do
		if t < g.span then
			ctx.strokeStyle = "#ffffff18"
			ctx:beginPath(); ctx:moveTo(G.X(t), G.y0); ctx:lineTo(G.X(t), G.y1); ctx:stroke()
		end
	end
	for db = 0, -60, -20 do
		ctx.strokeStyle = db == 0 and "#ffffff26" or "#ffffff0e"
		ctx:beginPath(); ctx:moveTo(G.x0, G.Y(db)); ctx:lineTo(G.x1, G.Y(db)); ctx:stroke()
	end
	-- the tail: up to its peak 80 ms after it starts, then 60 dB down over the RT60
	local on, rt = roomOnset(g), roomRt(g)
	local function tailDb(t)
		if t < on then return nil end
		if t < on + 80 then return -30 + 30 * (t - on) / 80 end
		return -60 * (t - on - 80) / rt
	end
	ctx:beginPath()
	local first = true
	for k = 0, 160 do
		local x = G.x0 + (G.x1 - G.x0) * k / 160
		local db = tailDb(G.T(x))
		if db and db > -60 then
			if first then ctx:moveTo(x, G.y1); first = false end
			ctx:lineTo(x, G.Y(db))
		end
	end
	ctx:lineTo(G.X(on + 80 + rt), G.y1)
	ctx:closePath()
	ctx.fillStyle = "#d0834a30"
	ctx:fill()
	ctx.strokeStyle = "#d0834a"
	ctx.lineWidth = 2.5
	ctx:stroke()
	-- the reflections
	if g.attr.ertim then
		local lv = pget(g.attr.erlvl) / 100
		local et = pget(g.attr.ertim)
		for k, kk in ipairs(ER_K) do
			local t = 5 + roomK(g, kk) * et
			local db = ER_DB[k] + (lv > 0 and 20 * math.log(lv, 10) or -99)
			if db > -60 then
				ctx.strokeStyle = "#f4c63a"
				ctx.lineWidth = 2
				ctx:beginPath(); ctx:moveTo(G.X(t), G.y1); ctx:lineTo(G.X(t), G.Y(db)); ctx:stroke()
			end
		end
	end
end
ROOM.points = function(g, G)
	local pts = {}
	if g.attr.ertim then
		local lv = pget(g.attr.erlvl)
		local t = 5 + roomK(g, 1.00) * pget(g.attr.ertim)
		pts[#pts + 1] = { x = G.X(t), y = G.Y(lv > 0 and 20 * math.log(lv / 100, 10) or -60), col = "#f4c63a",
			name = "Early reflections", p = { g.attr.ertim, g.attr.erlvl },
			text = function() return params.getText(g.attr.ertim) .. "   " .. params.getText(g.attr.erlvl) end,
			set = function(g2, G2, d)
				return { [g.attr.ertim] = (G2.T(d.x) - 5) / roomK(g2, 1.00), [g.attr.erlvl] = 100 * 10 ^ (G2.DB(d.y) / 20) }
			end }
	end
	local on, rt = roomOnset(g), roomRt(g)
	pts[#pts + 1] = { x = G.X(on), y = G.Y(-30), col = "#d0834a", name = "Pre delay", p = { g.attr.pre }, cursor = "ew-resize",
		text = function() return params.getText(g.attr.pre) end,
		set = function(g2, G2, d)
			local t = G2.T(d.x)
			if g.attr.plate then return { [g.attr.pre] = t + 18.75 } end
			return { [g.attr.pre] = t - tonumber(g.attr.onset or "23.4") }
		end }
	pts[#pts + 1] = { x = G.X(on + 80 + rt), y = G.y1, col = "#d0834a", name = "Reverb time", p = { g.attr.rt }, cursor = "ew-resize",
		text = function() return params.getText(g.attr.rt) end,
		set = function(g2, G2, d) return { [g.attr.rt] = (G2.T(d.x) - on - 80) / 10 } end }
	return pts
end

-- ---- ducking (D-330) ------------------------------------------------------------------------------

-- Measured on the emulated D-330 Duck Delay: NORML lowers the delay by 20 log10(1 - D-DCA / 100)
-- while the input is over the threshold, INV lowers it while the input is under it; FbDCA does the
-- same to the feedback. Sense sets the input level of half the reaction (-51 dBFS at 100, -28 at
-- 25, none under ~18). Time to 63 % of the attack and to 37 % of the release, in ms:
local DUCK_ATTACK = { { 0, 76 }, { 10, 52 }, { 25, 19 }, { 50, 9.2 }, { 75, 6.1 }, { 100, 4.5 } }
local DUCK_RELEASE = { { 0, 22 }, { 10, 40 }, { 25, 66 }, { 50, 160 }, { 75, 530 }, { 100, 1500 } }
local DUCK_SENSE = { { 18, -18 }, { 25, -28 }, { 50, -40 }, { 75, -47 }, { 100, -51 } }
local DUCK_SPANS = { 500, 1000, 2000, 3000, 5000 }
local DUCK_METER = 52
local DUCK_BURST0 = 40

local function duckBurst(g)
	return math.max(250, 4 * interp(DUCK_ATTACK, pget(g.attr.atack)))
end

local DUCK = { attrs = { "sense", "atack", "reles", "depth", "mode", "fbdepth", "fbmode" } }
DUCK.fit = function(g)
	local need = DUCK_BURST0 + duckBurst(g) + 3 * interp(DUCK_RELEASE, pget(g.attr.reles))
	g.span = fitSpan(g.span, need, need * 1.1, DUCK_SPANS)
	if g.scale then g.scale.inner_rml = spanText(g.span) end
end
DUCK.geom = function(g, w, h)
	local G = { mx0 = 10, mx1 = DUCK_METER - 6, x0 = DUCK_METER + 10, x1 = w - 12, y0 = 40, y1 = h - 14 }
	G.X = function(t) return G.x0 + (G.x1 - G.x0) * t / g.span end
	G.Y = function(db) return G.y0 + (G.y1 - G.y0) * clamp(-db / 30, 0, 1) end	-- 0 .. -30 dB
	G.DB = function(y) return -30 * (y - G.y0) / (G.y1 - G.y0) end
	G.MY = function(dbfs) return G.y0 + (G.y1 - G.y0) * clamp(-dbfs / 60, 0, 1) end	-- the input, 0 .. -60 dBFS
	return G
end
-- the envelope over the burst: up with the attack, down with the release
local function duckEnv(g, t)
	local b1 = DUCK_BURST0 + duckBurst(g)
	local ta, tr = interp(DUCK_ATTACK, pget(g.attr.atack)), interp(DUCK_RELEASE, pget(g.attr.reles))
	if t < DUCK_BURST0 then return 0 end
	local up = 1 - math.exp(-(t - DUCK_BURST0) / ta)
	if t < b1 then return up end
	local atEnd = 1 - math.exp(-(b1 - DUCK_BURST0) / ta)
	return atEnd * math.exp(-(t - b1) / tr)
end
local function duckDb(g, depthP, modeP, t)
	local dd = pget(depthP) / 100
	local env = duckEnv(g, t)
	local inv = params.getText(modeP) == "INV"
	local out = inv and (1 - dd * (1 - env)) or (1 - dd * env)
	return out > 0 and 20 * math.log(out, 10) or -99
end
DUCK.draw = function(g, ctx, G)
	local b1 = DUCK_BURST0 + duckBurst(g)
	-- the input burst
	ctx.fillStyle = "#ffffff0c"
	ctx:fillRect(G.X(DUCK_BURST0), G.y0, G.X(b1) - G.X(DUCK_BURST0), G.y1 - G.y0)
	ctx.lineWidth = 1
	for db = 0, -30, -6 do
		ctx.strokeStyle = db == 0 and "#ffffff26" or "#ffffff0c"
		ctx:beginPath(); ctx:moveTo(G.x0, G.Y(db)); ctx:lineTo(G.x1, G.Y(db)); ctx:stroke()
	end
	-- the input level scale and the threshold
	ctx.fillStyle = "#ffffff0c"
	ctx:fillRect(G.mx0, G.y0, G.mx1 - G.mx0, G.y1 - G.y0)
	local sense = pget(g.attr.sense)
	if sense >= 18 then
		local ty = G.MY(interp(DUCK_SENSE, sense))
		ctx.fillStyle = "#8fc27a40"
		ctx:fillRect(G.mx0, G.y0, G.mx1 - G.mx0, ty - G.y0)
	end
	local function trace(depthP, modeP, col, dashed)
		ctx.strokeStyle = col
		ctx.lineWidth = 2.5
		local n = 120
		local px, py
		for k = 0, n do
			local t = g.span * k / n
			local x, y = G.X(t), G.Y(duckDb(g, depthP, modeP, t))
			if px and (not dashed or k % 2 == 0) then ctx:beginPath(); ctx:moveTo(px, py); ctx:lineTo(x, y); ctx:stroke() end
			px, py = x, y
		end
	end
	if g.attr.fbdepth then trace(g.attr.fbdepth, g.attr.fbmode, "#6fb6dd", true) end
	trace(g.attr.depth, g.attr.mode, "#f4c63a", false)
end
DUCK.points = function(g, G)
	local b1 = DUCK_BURST0 + duckBurst(g)
	local ta, tr = interp(DUCK_ATTACK, pget(g.attr.atack)), interp(DUCK_RELEASE, pget(g.attr.reles))
	local inv = params.getText(g.attr.mode) == "INV"
	local tDepth = inv and DUCK_BURST0 * 0.5 or (DUCK_BURST0 + b1) * 0.5
	local sense = pget(g.attr.sense)
	return {
		{ x = G.X(tDepth), y = G.Y(duckDb(g, g.attr.depth, g.attr.mode, tDepth)), col = "#f4c63a", name = "Depth",
		  p = { g.attr.depth }, cursor = "ns-resize", text = function() return params.getText(g.attr.depth) end,
		  set = function(g2, G2, d) return { [g.attr.depth] = 100 * (1 - 10 ^ (G2.DB(d.y) / 20)) } end },
		{ x = G.X(DUCK_BURST0 + ta), y = G.Y(duckDb(g, g.attr.depth, g.attr.mode, DUCK_BURST0 + ta)), col = "#f4c63a",
		  name = "Attack", p = { g.attr.atack }, cursor = "ew-resize", text = function() return params.getText(g.attr.atack) end,
		  -- a faster attack to the left
		  set = function(g2, G2, d) return { [g.attr.atack] = d.v0[g.attr.atack] - d.dx * 0.5 } end },
		{ x = G.X(b1 + tr), y = G.Y(duckDb(g, g.attr.depth, g.attr.mode, b1 + tr)), col = "#f4c63a", name = "Release",
		  p = { g.attr.reles }, cursor = "ew-resize", text = function() return params.getText(g.attr.reles) end,
		  set = function(g2, G2, d) return { [g.attr.reles] = d.v0[g.attr.reles] + d.dx * 0.5 } end },
		{ x = (G.mx0 + G.mx1) * 0.5, y = sense >= 18 and G.MY(interp(DUCK_SENSE, sense)) or G.y0, line = { G.mx0 - 4, G.mx1 + 4 },
		  col = "#e8913f", name = "Sense", p = { g.attr.sense }, cursor = "ns-resize",
		  text = function() return params.getText(g.attr.sense) end,
		  -- more Sense reacts to a quieter input: lower on the scale
		  set = function(g2, G2, d) return { [g.attr.sense] = d.v0[g.attr.sense] + d.dy * 0.7 } end },
	}
end

-- ---- rotor (X-330) --------------------------------------------------------------------------------

-- Measured on the emulated X-330 Rotary: the speed changes exponentially in Hz (a line on this
-- log scale) and stops at the target, over tau * ln(fast / slow); tau in s per Ris / Fal value:
local ROTOR_TAU = {
	horn = { { 1, 0.39 }, { 25, 0.61 }, { 50, 0.84 }, { 75, 0.94 }, { 100, 0.97 } },
	rotor = { { 1, 0.42 }, { 25, 1.26 }, { 50, 2.95 }, { 75, 4.53 }, { 100, 5.33 } },
}
local ROTOR_SPANS = { 5000, 10000, 15000, 20000, 30000, 40000 }
local ROTOR_HZ0, ROTOR_HZ1 = 0.04, 12
local ROTOR_T0 = 600

local function rotorRamp(g, which, up)
	local f, s = pget(g.attr[which .. "fast"]) / 100, pget(g.attr[which .. "slow"]) / 100
	local v = pget(g.attr[which .. (up and "ris" or "fal")])
	return interp(ROTOR_TAU[which == "h" and "horn" or "rotor"], v) * math.log(math.max(f, 0.01) / math.max(s, 0.01)) * 1000
end

local function rotorT1(g)
	return ROTOR_T0 + math.max(rotorRamp(g, "h", true), rotorRamp(g, "r", true)) + 1000
end

local ROTOR = { attrs = { "hfast", "hslow", "hris", "hfal", "rfast", "rslow", "rris", "rfal" } }
ROTOR.fit = function(g)
	local need = rotorT1(g) + math.max(rotorRamp(g, "h", false), rotorRamp(g, "r", false)) + 600
	g.span = fitSpan(g.span, need, need * 1.05, ROTOR_SPANS)
	if g.scale then g.scale.inner_rml = spanText(g.span) end
end
ROTOR.geom = function(g, w, h)
	local G = { x0 = 12, x1 = w - 12, y0 = 40, y1 = h - 14 }
	local l0, l1 = math.log(ROTOR_HZ0), math.log(ROTOR_HZ1)
	G.X = function(t) return G.x0 + (G.x1 - G.x0) * t / g.span end
	G.Y = function(hz) return G.y1 - (G.y1 - G.y0) * (math.log(math.max(hz, ROTOR_HZ0)) - l0) / (l1 - l0) end
	G.HZ = function(y) return math.exp(l0 + (l1 - l0) * (G.y1 - y) / (G.y1 - G.y0)) end
	return G
end
local function rotorPath(g, G, which)
	local f, s = pget(g.attr[which .. "fast"]) / 100, pget(g.attr[which .. "slow"]) / 100
	local t1 = rotorT1(g)
	return { { 0, s }, { ROTOR_T0, s }, { ROTOR_T0 + rotorRamp(g, which, true), f }, { t1, f },
	         { t1 + rotorRamp(g, which, false), s }, { g.span, s } }
end
ROTOR.draw = function(g, ctx, G)
	ctx.lineWidth = 1
	for _, hz in ipairs({ 0.1, 1, 10 }) do
		ctx.strokeStyle = "#ffffff20"
		ctx:beginPath(); ctx:moveTo(G.x0, G.Y(hz)); ctx:lineTo(G.x1, G.Y(hz)); ctx:stroke()
	end
	-- the switch to fast and back
	ctx.strokeStyle = "#e8913f80"
	for _, t in ipairs({ ROTOR_T0, rotorT1(g) }) do
		for y = G.y0, G.y1, 8 do
			ctx:beginPath(); ctx:moveTo(G.X(t), y); ctx:lineTo(G.X(t), math.min(y + 4, G.y1)); ctx:stroke()
		end
	end
	for _, which in ipairs({ "r", "h" }) do
		local path = rotorPath(g, G, which)
		ctx.strokeStyle = which == "h" and "#f4c63a" or "#6fb6dd"
		ctx.lineWidth = 2.5
		ctx:beginPath()
		for k, pt in ipairs(path) do
			if k == 1 then ctx:moveTo(G.X(pt[1]), G.Y(pt[2])) else ctx:lineTo(G.X(pt[1]), G.Y(pt[2])) end
		end
		ctx:stroke()
	end
end
ROTOR.points = function(g, G)
	local pts = {}
	for _, which in ipairs({ "h", "r" }) do
		local name = which == "h" and "Horn" or "Rotor"
		local col = which == "h" and "#f4c63a" or "#6fb6dd"
		local path = rotorPath(g, G, which)
		local fastP, slowP = g.attr[which .. "fast"], g.attr[which .. "slow"]
		local risP, falP = g.attr[which .. "ris"], g.attr[which .. "fal"]
		local hzText = function(p) return function() return params.getText(p) end end
		pts[#pts + 1] = { x = G.X(ROTOR_T0 * 0.5), y = G.Y(path[1][2]), col = col, name = name .. " slow", p = { slowP },
			cursor = "ns-resize", text = hzText(slowP), set = function(g2, G2, d) return { [slowP] = G2.HZ(d.y) * 100 } end }
		pts[#pts + 1] = { x = G.X((path[3][1] + path[4][1]) * 0.5), y = G.Y(path[3][2]), col = col, name = name .. " fast",
			p = { fastP }, cursor = "ns-resize", text = hzText(fastP), set = function(g2, G2, d) return { [fastP] = G2.HZ(d.y) * 100 } end }
		-- the end of a ramp: further right is slower, a step per two pixels
		pts[#pts + 1] = { x = G.X(path[3][1]), y = G.Y(path[3][2]), col = col, name = name .. " rise", p = { risP },
			cursor = "ew-resize", text = hzText(risP), set = function(g2, G2, d) return { [risP] = d.v0[risP] + d.dx * 0.5 } end }
		pts[#pts + 1] = { x = G.X(path[5][1]), y = G.Y(path[5][2]), col = col, name = name .. " fall", p = { falP },
			cursor = "ew-resize", text = hzText(falP), set = function(g2, G2, d) return { [falP] = d.v0[falP] + d.dx * 0.5 } end }
	end
	return pts
end

-- ---- delay taps ---------------------------------------------------------------------------------

-- A canvas names its taps in data-taps, "time:level:note:feedback" each, comma separated, the last
-- two optional: the note is the tap's time while a tempo source is on (data-tempo, data-tpsrc), the
-- feedback a level the tap repeats with at its own time. data-fbdelay ("time:note") and data-fblevel
-- name a feedback that repeats the whole pattern. data-unit: ms per step of a time (0.1 on the
-- D-330, 1 on the R-330).

local DLY_SPANS = { 50, 100, 200, 300, 500, 800, 1000, 1500, 2000, 3000, 4000, 6000, 8000, 12000 }
-- a Delay as Note value in quarter notes: 1/16, Tri 1/8, Dot 1/16, 1/8, Tri 1/4, Dot 1/8, 1/4 (noteValue)
local NOTE_BEATS = { 0.25, 1 / 3, 0.375, 0.5, 2 / 3, 0.75, 1 }
local TAP_COLORS = { "#f4c63a", "#e8913f", "#6fb6dd", "#8fc27a" }
local g_dlys = {}
local g_dlyDrag = nil

-- The tempo the taps follow, nil while Tempo Source is off. It is Tempo on every source: on MIDI the unit writes the
-- MIDI clock's tempo into it, which the plugin reads back
-- (one table: the main chunk is near Lua's limit of 200 locals)
local Tempo = { MIN = 25, MAX = 250 }

function Tempo.of(tempoParam, tpsrcParam)
	if not tempoParam or not tpsrcParam then return nil end
	if params.getText(tpsrcParam) == "No Tempo" then return nil end
	return clamp(pget(tempoParam), Tempo.MIN, Tempo.MAX)
end

local function dlyTempo(d)
	return Tempo.of(d.tempo, d.tpsrc)
end

-- a time in ms: the note at the tempo while one is on, the time parameter otherwise
local function dlyMs(d, timeParam, noteParam)
	local tempo = dlyTempo(d)
	if tempo and noteParam then
		local beats = NOTE_BEATS[pget(noteParam)]
		if beats then return beats * 60000 / tempo end
	end
	return pget(timeParam) * d.unit
end

local function dlyLevel(name)
	local info = params.getInfo(name)
	return pget(name) / math.max(math.abs(info.max), math.abs(info.min), 1)
end

-- every tap and every repeat: x in ms, a = -1..1, k = 0 for the tap itself
local function dlyEvents(d)
	local ev = {}
	local fbT = d.fbdelay and dlyMs(d, d.fbdelay, d.fbnote)
	local fbL = d.fblevel and dlyLevel(d.fblevel)
	for i, t in ipairs(d.taps) do
		local ms, a = dlyMs(d, t.time, t.note), dlyLevel(t.level)
		ev[#ev + 1] = { t = ms, a = a, k = 0, tap = i }
		if t.fb then
			local f, amp = dlyLevel(t.fb), a
			for k = 1, 30 do
				amp = amp * f
				if math.abs(amp) < 0.03 then break end
				ev[#ev + 1] = { t = ms * (k + 1), a = amp, k = k, tap = i }
			end
		end
		if fbT and fbL then
			local amp = a
			for k = 1, 30 do
				amp = amp * fbL
				if math.abs(amp) < 0.03 then break end
				ev[#ev + 1] = { t = ms + fbT * k, a = amp, k = k, tap = i }
			end
		end
	end
	return ev
end

local function dlyFit(d)
	if g_dlyDrag and g_dlyDrag.d == d then return end
	local m = 0
	for i, t in ipairs(d.taps) do m = math.max(m, dlyMs(d, t.time, t.note)) end
	if d.fbdelay then m = m + dlyMs(d, d.fbdelay, d.fbnote) * 1.5 end
	local own = false
	for _, t in ipairs(d.taps) do if t.fb then own = true end end
	if own then m = m * 2.5 end
	d.span = fitSpan(d.span, m, m * 1.15, DLY_SPANS)
	if d.scale then d.scale.inner_rml = d.span >= 1000 and string.format("%g s", d.span / 1000) or d.span .. " ms" end
end

local function dlyGeom(d, w, h)
	local x0, x1, mid, half = 12, w - 12, h * 0.5, h * 0.5 - 14
	return { x0 = x0, x1 = x1, mid = mid, half = half, X = function(ms) return x0 + (x1 - x0) * ms / d.span end }
end

local function drawDly(d, ctx, w, h)
	local G = dlyGeom(d, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()

	-- a beat grid while a tempo source is on, tenths of the span otherwise
	local tempo = dlyTempo(d)
	ctx.lineWidth = 1
	if tempo then
		local beat = 60000 / tempo
		local k = 1
		while beat / 4 * k < d.span and k < 400 do
			ctx.strokeStyle = (k % 4 == 0) and "#ffffff20" or "#ffffff0a"
			local x = G.X(beat / 4 * k)
			ctx:beginPath(); ctx:moveTo(x, 6); ctx:lineTo(x, h - 6); ctx:stroke()
			k = k + 1
		end
	else
		for k = 1, 9 do
			ctx.strokeStyle = "#ffffff09"
			local x = G.x0 + (G.x1 - G.x0) * k / 10
			ctx:beginPath(); ctx:moveTo(x, 6); ctx:lineTo(x, h - 6); ctx:stroke()
		end
	end
	ctx.strokeStyle = "#ffffff30"
	ctx:beginPath(); ctx:moveTo(G.x0, G.mid); ctx:lineTo(G.x1, G.mid); ctx:stroke()
	-- the input
	ctx.strokeStyle = "#a99d89"
	ctx.lineWidth = 3
	ctx:beginPath(); ctx:moveTo(G.x0, G.mid); ctx:lineTo(G.x0, G.mid - G.half); ctx:stroke()

	local hot = g_dlyDrag and g_dlyDrag.d == d and g_dlyDrag.tap or d.hover
	local ev = dlyEvents(d)
	-- the repeats under the taps
	for pass = 1, 0, -1 do
		for _, e in ipairs(ev) do
			if (pass == 1) == (e.k > 0) and e.t <= d.span then
				local col = #d.taps > 1 and TAP_COLORS[(e.tap - 1) % #TAP_COLORS + 1] or d.color
				local x, y = G.X(e.t), G.mid - e.a * G.half
				if e.k > 0 then
					ctx.strokeStyle = col .. "60"
					ctx.lineWidth = 2
					ctx:beginPath(); ctx:moveTo(x, G.mid); ctx:lineTo(x, y); ctx:stroke()
				else
					ctx.strokeStyle = col
					ctx.lineWidth = e.tap == hot and 5 or 3.5
					ctx:beginPath(); ctx:moveTo(x, G.mid); ctx:lineTo(x, y); ctx:stroke()
					if e.tap == hot then circle(ctx, x, y, 9, col, "#ffffff") else circle(ctx, x, y, 7, "#0c0a07", col) end
					if d.insp and e.tap == d.insp.sel then
						ctx.strokeStyle = "#ffffff"
						ctx.lineWidth = 2
						ctx:beginPath(); ctx:arc(x, y, 13, 0, 2 * math.pi); ctx:stroke()
					end
				end
			end
		end
	end
end

local function dlyTapAt(d, lx, ly)
	local G = dlyGeom(d, d.el.client_width, d.el.client_height)
	local best, bestD
	for i, t in ipairs(d.taps) do
		local x, y = G.X(dlyMs(d, t.time, t.note)), G.mid - dlyLevel(t.level) * G.half
		local dd = (lx - x) ^ 2 + (ly - y) ^ 2
		if not bestD or dd <= bestD + 1 then best, bestD = i, math.min(dd, bestD or dd) end
	end
	if bestD and bestD <= 18 * 18 then return best end
	return nil
end

local function dlyTip(d, i)
	if not d.tip then return end
	if not i then d.tip.style.display = "none"; return end
	local t = d.taps[i]
	local time = (dlyTempo(d) and t.note) and params.getText(t.note) or params.getText(t.time)
	d.tip.inner_rml = (#d.taps > 1 and (d.labels[i] or tostring(i)) .. "   " or "") .. time .. "   " .. params.getText(t.level)
	d.tip.style.display = "block"
end

local function setupDelays()
	local list = document:QuerySelectorAll(".dlyCanvas")
	for i = 1, #list do
		local el = list[i]
		local function attr(n) local v = el:GetAttribute(n); if v and v ~= "" then return v end return nil end
		local d = { el = el, canvas = Element.As.Canvas(el), taps = {}, labels = split(attr("data-labels")),
		            unit = tonumber(attr("data-unit") or "1"), color = attr("data-color") or "#f4c63a",
		            tempo = attr("data-tempo"), tpsrc = attr("data-tpsrc"), fblevel = attr("data-fblevel") }
		for _, spec in ipairs(split(attr("data-taps"))) do
			local f = {}
			for v in string.gmatch(spec .. ":", "([^:]*):") do f[#f + 1] = v end
			d.taps[#d.taps + 1] = { time = f[1], level = f[2], note = f[3] ~= "" and f[3] or nil, fb = f[4] ~= "" and f[4] or nil }
		end
		if attr("data-fbdelay") then
			local f = {}
			for v in string.gmatch(attr("data-fbdelay") .. ":", "([^:]*):") do f[#f + 1] = v end
			d.fbdelay, d.fbnote = f[1], f[2] ~= "" and f[2] or nil
		end
		local box = el.parent_node
		d.tip = box and box:QuerySelector(".dlyTip")
		d.scale = box and box:QuerySelector(".dlyScale")
		d.insp = inspectorFor(el, d.labels, function() d.canvas:repaint() end)
		g_dlys[#g_dlys + 1] = d
		dlyFit(d)
		d.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawDly(d, ctx, w, h)
		end)
		local names = { d.tempo, d.tpsrc, d.fblevel, d.fbdelay, d.fbnote }
		for _, t in ipairs(d.taps) do
			names[#names + 1] = t.time; names[#names + 1] = t.level; names[#names + 1] = t.note; names[#names + 1] = t.fb
		end
		for _, n in pairs(names) do
			params.onChange(n, function()
				dlyFit(d)
				dlyTip(d, g_dlyDrag and g_dlyDrag.d == d and g_dlyDrag.tap or d.hover)
				d.canvas:repaint()
			end)
		end
		el:AddEventListener("mousemove", function(ev)
			if g_dlyDrag then return end
			local ax, ay = absPos(el)
			local tap = dlyTapAt(d, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
			local cursor = tap and "pointer" or "default"
			if el:GetAttribute("data-cursor") ~= cursor then
				el:SetAttribute("data-cursor", cursor)
				el.style.cursor = cursor
			end
			if tap ~= d.hover then d.hover = tap; dlyTip(d, tap); d.canvas:repaint() end
		end)
		el:AddEventListener("mouseout", function()
			if g_dlyDrag then return end
			if d.hover then d.hover = nil; dlyTip(d, nil); d.canvas:repaint() end
		end)
		-- no StopPropagation: RmlUi starts the drag only for a press that propagated
		el:AddEventListener("mousedown", function(ev)
			local ax, ay = absPos(el)
			local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
			local tap = dlyTapAt(d, lx, ly)
			if not tap then return end
			local t = d.taps[tap]
			if d.insp then d.insp.select(tap) end
			local G = dlyGeom(d, el.client_width, el.client_height)
			g_dlyDrag = { d = d, tap = tap, ax = ax, ay = ay, lx = lx, ly = ly,
			              ox = G.X(dlyMs(d, t.time, t.note)) - lx, oy = (G.mid - dlyLevel(t.level) * G.half) - ly,
			              restore = { [t.time] = pget(t.time), [t.level] = pget(t.level) } }
			if t.note then g_dlyDrag.restore[t.note] = pget(t.note) end
			dlyTip(d, tap)
			d.canvas:repaint()
		end)
		el:AddEventListener("drag", function(ev)
			local g = g_dlyDrag
			if not g or g.d ~= d then return end
			local t = d.taps[g.tap]
			local G = dlyGeom(d, el.client_width, el.client_height)
			local mx, my = ev.parameters.mouse_x - g.ax, ev.parameters.mouse_y - g.ay
			local doT, doL = true, true
			if (ev.parameters.shift_key or 0) ~= 0 then
				if math.abs(mx - g.lx) >= math.abs(my - g.ly) then doL = false else doT = false end
			end
			if doT then
				local ms = math.max(0, (mx + g.ox - G.x0) / (G.x1 - G.x0) * d.span)
				local tempo = dlyTempo(d)
				-- a note in force follows the tempo, so the pointer picks a note; "—" leaves the time free
				if tempo and t.note and pget(t.note) ~= 0 then
					-- the note value nearest the pointer
					local best, bestD
					for v, beats in ipairs(NOTE_BEATS) do
						local dd = math.abs(beats * 60000 / tempo - ms)
						if not bestD or dd < bestD then best, bestD = v, dd end
					end
					if best ~= pget(t.note) then params.set(t.note, best) end
				else
					local info = params.getInfo(t.time)
					params.set(t.time, math.floor(clamp(ms / d.unit, info.min, info.max) + 0.5))
				end
			end
			if doL then
				local info = params.getInfo(t.level)
				local scale = math.max(math.abs(info.max), math.abs(info.min), 1)
				local a = clamp((G.mid - (my + g.oy)) / G.half, -1, 1)
				params.set(t.level, math.floor(clamp(a * scale, info.min, info.max) + 0.5))
			end
		end)
		local function endDrag()
			if not g_dlyDrag or g_dlyDrag.d ~= d then return end
			g_dlyDrag = nil
			dlyFit(d)
			dlyTip(d, d.hover)
			d.canvas:repaint()
		end
		el:AddEventListener("dragend", endDrag)
		document:AddEventListener("mouseup", endDrag)
		d.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local g = g_dlyDrag
		if not g or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(g.restore) do params.set(n, v) end
		g_dlyDrag = nil
		dlyFit(g.d)
		g.d.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- tempo readouts ---------------------------------------------------------------------------

-- Under a note (.noteTempo, data-note, data-tempo, data-tpsrc): the tempo the tap follows, "No Tempo" while the source
-- is off, where picking a note sets the time once, or "free" while the note is not in force ("—"): the time was turned
-- by hand
function Tempo.text(el)
	local function attr(n) local v = el:GetAttribute(n); if v and v ~= "" then return v end return nil end
	if pget(attr("data-note")) == 0 then return "free" end
	local tempo = Tempo.of(attr("data-tempo"), attr("data-tpsrc"))
	if not tempo then return "No Tempo" end
	return string.format("%d BPM", math.floor(tempo + 0.5))
end

function Tempo.setupReadouts()
	local list = document:QuerySelectorAll(".noteTempo")
	if #list == 0 then return end
	local function refresh()
		for i = 1, #list do
			local text = Tempo.text(list[i])
			if list[i].inner_rml ~= text then list[i].inner_rml = text end
		end
	end
	local names = {}
	for i = 1, #list do
		for _, a in ipairs({ "data-note", "data-tempo", "data-tpsrc" }) do
			local n = list[i]:GetAttribute(a)
			if n and n ~= "" then names[n] = true end
		end
	end
	for n in pairs(names) do params.onChange(n, refresh) end
	refresh()
end

-- ---- space ------------------------------------------------------------------------------------

-- A canvas names its sources: data-points, "azimuth:elevation" per source, comma separated, the
-- elevation optional (azimuth only on the 8 tap delay); data-labels, one per source; data-type, a
-- Non-linear Type (1->2 / NORML / 1<-2), drawn as the arrow the sound image moves along; data-panner,
-- "start,direction": the X-330 3D Panner's start position (12 degree steps) and its turn.

local g_spaces = {}
local g_spaceDrag = nil
local SPACE_COLORS = { "#f4c63a", "#e8913f", "#6fb6dd", "#8fc27a" }

-- elevation +60 (up) near the centre, 0 on the middle ring, -60 (down) on the outer one
local function spaceGeom(w, h)
	local R = math.min(w, h) * 0.5 - 14
	return w * 0.5, h * 0.5, R
end

local function spaceR(R, elev) return R * (90 - clamp(elev, -60, 60)) / 150 end

local function spacePoints(sp, w, h)
	local cx, cy, R = spaceGeom(w, h)
	local pts = {}
	for i, src in ipairs(sp.points) do
		local az = pget(src.az) * src.azDeg
		local el = src.el and pget(src.el) * src.elDeg or 0
		local r = spaceR(R, el)
		local a = math.rad(az)
		pts[i] = { x = cx + math.sin(a) * r, y = cy - math.cos(a) * r, az = src.az, el = src.el, label = sp.labels[i] }
	end
	return pts, cx, cy, R
end

local function arrow(ctx, x0, y0, x1, y1, col)
	local dx, dy = x1 - x0, y1 - y0
	local len = math.sqrt(dx * dx + dy * dy)
	if len < 24 then return end
	local ux, uy = dx / len, dy / len
	local sx, sy, ex, ey = x0 + ux * 13, y0 + uy * 13, x1 - ux * 15, y1 - uy * 15
	ctx.strokeStyle = col
	ctx.lineWidth = 2
	ctx:beginPath(); ctx:moveTo(sx, sy); ctx:lineTo(ex, ey); ctx:stroke()
	ctx.fillStyle = col
	ctx:beginPath()
	ctx:moveTo(ex + ux * 8, ey + uy * 8)
	ctx:lineTo(ex - uy * 6, ey + ux * 6)
	ctx:lineTo(ex + uy * 6, ey - ux * 6)
	ctx:closePath()
	ctx:fill()
end

local function drawSpace(sp, ctx, w, h)
	local pts, cx, cy, R = spacePoints(sp, w, h)
	local bg = ctx:createLinearGradient(0, 0, 0, h)
	bg:addColorStop(0, "#1a150d")
	bg:addColorStop(1, "#0c0a07")
	ctx.fillStyle = bg
	roundRect(ctx, 0, 0, w, h, 6)
	ctx:fill()

	local function ring(r, col, width)
		ctx.strokeStyle = col
		ctx.lineWidth = width
		ctx:beginPath(); ctx:arc(cx, cy, r, 0, math.pi * 2); ctx:stroke()
	end
	ctx.fillStyle = "#ffffff06"
	ctx:beginPath(); ctx:arc(cx, cy, R, 0, math.pi * 2); ctx:fill()
	ring(R, "#ffffff28", 1.5)
	ring(spaceR(R, 0), "#ffffff22", 1.5)
	ring(spaceR(R, 60), "#ffffff14", 1)
	ctx.strokeStyle = "#ffffff10"
	ctx.lineWidth = 1
	for k = 0, 11 do
		local a = k * math.pi / 6
		ctx:beginPath(); ctx:moveTo(cx + math.sin(a) * R * 0.2, cy - math.cos(a) * R * 0.2)
		ctx:lineTo(cx + math.sin(a) * R, cy - math.cos(a) * R); ctx:stroke()
	end
	-- the listener, facing up
	ctx.fillStyle = "#a99d89"
	ctx:beginPath(); ctx:arc(cx, cy, 7, 0, math.pi * 2); ctx:fill()
	ctx:beginPath(); ctx:moveTo(cx - 4, cy - 5); ctx:lineTo(cx, cy - 12); ctx:lineTo(cx + 4, cy - 5); ctx:closePath(); ctx:fill()

	if sp.panner then
		local start = pget(sp.panner.start) * 12
		local cw = params.getText(sp.panner.dir) ~= "CCW"
		local r, a0 = spaceR(R, 0), math.rad(start)
		ctx.strokeStyle = sp.color
		ctx.lineWidth = 2.5
		ctx:beginPath()
		local n = 40
		for i = 0, n do
			local a = a0 + (cw and 1 or -1) * (math.pi * 1.5) * i / n
			local x, y = cx + math.sin(a) * r, cy - math.cos(a) * r
			if i == 0 then ctx:moveTo(x, y) else ctx:lineTo(x, y) end
		end
		ctx:stroke()
		local a1 = a0 + (cw and 1 or -1) * math.pi * 1.5
		local tx, ty = math.cos(a1) * (cw and 1 or -1), math.sin(a1) * (cw and 1 or -1)
		local ex, ey = cx + math.sin(a1) * r, cy - math.cos(a1) * r
		ctx.fillStyle = sp.color
		ctx:beginPath(); ctx:moveTo(ex + tx * 10, ey + ty * 10); ctx:lineTo(ex - ty * 6, ey + tx * 6); ctx:lineTo(ex + ty * 6, ey - tx * 6)
		ctx:closePath(); ctx:fill()
		circle(ctx, cx + math.sin(a0) * r, cy - math.cos(a0) * r, 9, sp.color, "#ffffff")
		return
	end

	if sp.typeParam and #pts >= 2 then
		local t = params.getText(sp.typeParam)
		if t == "1->2" then arrow(ctx, pts[1].x, pts[1].y, pts[2].x, pts[2].y, sp.color .. "c0")
		elseif t == "1<-2" then arrow(ctx, pts[2].x, pts[2].y, pts[1].x, pts[1].y, sp.color .. "c0") end
	end

	local hot = g_spaceDrag and g_spaceDrag.sp == sp and g_spaceDrag.idx or sp.hover
	for i, p in ipairs(pts) do
		local col = sp.multi and SPACE_COLORS[(i - 1) % #SPACE_COLORS + 1] or sp.color
		if i == hot then
			circle(ctx, p.x, p.y, 12, col, "#ffffff")
		else
			circle(ctx, p.x, p.y, 9, col, "#00000080")
		end
	end
end

local function spaceTip(sp, idx)
	if not sp.tip then return end
	if not idx then sp.tip.style.display = "none"; return end
	local src = sp.points[idx]
	local txt = (sp.labels[idx] and sp.labels[idx] ~= "" and sp.labels[idx] .. "   " or "") .. params.getText(src.az)
	if src.el then txt = txt .. "   " .. params.getText(src.el) end
	sp.tip.inner_rml = txt
	sp.tip.style.display = "block"
end

local function spaceHit(sp, lx, ly)
	local pts = spacePoints(sp, sp.el.client_width, sp.el.client_height)
	local best, bestD
	for i, p in ipairs(pts) do
		local d = (lx - p.x) ^ 2 + (ly - p.y) ^ 2
		if not bestD or d <= bestD + 1 then best, bestD = i, math.min(d, bestD or d) end
	end
	if bestD and bestD <= 18 * 18 then return best end
	return nil
end

local function setupSpaces()
	local list = document:QuerySelectorAll(".spaceCanvas")
	for i = 1, #list do
		local el = list[i]
		local function attr(n) local v = el:GetAttribute(n); if v and v ~= "" then return v end return nil end
		local sp = { el = el, canvas = Element.As.Canvas(el), color = attr("data-color") or "#f4c63a", points = {},
		             labels = split(attr("data-labels")), typeParam = attr("data-type") }
		-- degrees per step: 1 on the R-330 and D-330, 6 on the X-330 (azimuth -30 .. +30 for L180 ..
		-- R180, elevation -10 .. +10 for -60 .. +60)
		local function degPerStep(n, full)
			local info = params.getInfo(n)
			return full / math.max(math.abs(info.min), math.abs(info.max), 1)
		end
		for _, p in ipairs(split(attr("data-points"))) do
			local az, elv = p:match("^([^:]+):?(.*)$")
			elv = elv ~= "" and elv or nil
			sp.points[#sp.points + 1] = { az = az, el = elv, azDeg = degPerStep(az, 180), elDeg = elv and degPerStep(elv, 60) }
		end
		sp.multi = #sp.points > 2
		if attr("data-panner") then
			local pn = split(attr("data-panner"))
			sp.panner = { start = pn[1], dir = pn[2] }
		end
		local box = el.parent_node
		sp.tip = box and box:QuerySelector(".spaceTip")
		g_spaces[#g_spaces + 1] = sp
		sp.canvas:setPaintFunction(function(ctx)
			local w, h = el.client_width, el.client_height
			if not w or not h or w < 3 or h < 3 then return end
			ctx:clearRect(0, 0, w, h)
			drawSpace(sp, ctx, w, h)
		end)
		local names = { sp.typeParam }
		for _, src in ipairs(sp.points) do names[#names + 1] = src.az; names[#names + 1] = src.el end
		if sp.panner then names[#names + 1] = sp.panner.start; names[#names + 1] = sp.panner.dir end
		for _, n in pairs(names) do
			params.onChange(n, function()
				spaceTip(sp, g_spaceDrag and g_spaceDrag.sp == sp and g_spaceDrag.idx or sp.hover)
				sp.canvas:repaint()
			end)
		end
		if not sp.panner then
			el:AddEventListener("mousemove", function(ev)
				if g_spaceDrag then return end
				local ax, ay = absPos(el)
				local idx = spaceHit(sp, ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay)
				local cursor = idx and "pointer" or "default"
				if el:GetAttribute("data-cursor") ~= cursor then
					el:SetAttribute("data-cursor", cursor)
					el.style.cursor = cursor
				end
				if idx ~= sp.hover then sp.hover = idx; spaceTip(sp, idx); sp.canvas:repaint() end
			end)
			el:AddEventListener("mouseout", function()
				if g_spaceDrag then return end
				if sp.hover then sp.hover = nil; spaceTip(sp, nil); sp.canvas:repaint() end
			end)
			-- no StopPropagation: RmlUi starts the drag only for a press that propagated
			el:AddEventListener("mousedown", function(ev)
				local ax, ay = absPos(el)
				local lx, ly = ev.parameters.mouse_x - ax, ev.parameters.mouse_y - ay
				local idx = spaceHit(sp, lx, ly)
				if not idx then return end
				local pts = spacePoints(sp, el.client_width, el.client_height)
				local src = sp.points[idx]
				g_spaceDrag = { sp = sp, idx = idx, ax = ax, ay = ay, ox = pts[idx].x - lx, oy = pts[idx].y - ly,
				                restore = { [src.az] = pget(src.az) } }
				if src.el then g_spaceDrag.restore[src.el] = pget(src.el) end
				spaceTip(sp, idx)
				sp.canvas:repaint()
			end)
			el:AddEventListener("drag", function(ev)
				local d = g_spaceDrag
				if not d or d.sp ~= sp then return end
				local src = sp.points[d.idx]
				local cx, cy, R = spaceGeom(el.client_width, el.client_height)
				local x = ev.parameters.mouse_x - d.ax + d.ox - cx
				local y = ev.parameters.mouse_y - d.ay + d.oy - cy
				local info = params.getInfo(src.az)
				local az = math.deg(math.atan(x, -y)) / src.azDeg
				params.set(src.az, math.floor(clamp(az, info.min, info.max) + 0.5))
				if src.el and (ev.parameters.shift_key or 0) == 0 then
					local r = math.sqrt(x * x + y * y)
					local ei = params.getInfo(src.el)
					params.set(src.el, math.floor(clamp((90 - r / R * 150) / src.elDeg, ei.min, ei.max) + 0.5))
				end
			end)
			local function endDrag()
				if not g_spaceDrag or g_spaceDrag.sp ~= sp then return end
				g_spaceDrag = nil
				spaceTip(sp, sp.hover)
				sp.canvas:repaint()
			end
			el:AddEventListener("dragend", endDrag)
			document:AddEventListener("mouseup", endDrag)
		end
		sp.canvas:repaint()
	end
	document:AddEventListener("keydown", function(ev)
		local d = g_spaceDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		for n, v in pairs(d.restore) do params.set(n, v) end
		g_spaceDrag = nil
		d.sp.canvas:repaint()
		ev:StopPropagation()
	end)
end

-- ---- setup ------------------------------------------------------------------------------------

function triplexInit()
	initFold()
	setupEq()
	setupRanges()
	setupEnvelopes()
	setupLfos()
	setupSpaces()
	setupDelays()
	Tempo.setupReadouts()
	setupDamping()
	setupGates()
	setupPitches()
	setupBands()
	setupWheels()
	setupFeedbacks()
	setupPointGraph("roomCanvas", ROOM)
	setupPointGraph("duckCanvas", DUCK)
	setupPointGraph("rotorCanvas", ROTOR)
end
