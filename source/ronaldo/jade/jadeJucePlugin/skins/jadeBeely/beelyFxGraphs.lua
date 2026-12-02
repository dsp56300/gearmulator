-- jadeBeely editor: a small graph on each effect panel, drawn like the EQ (dark
-- backdrop, faint grid, one curve). They show what the parameters do, in the
-- way effect plugins usually do, at the parameters' own scale; they are not
-- measured from the JD-990's DSP.
--
--   fxgDist     transfer curve: input across, output up; Drive bends it, Level
--               scales it. The same family of curves for every TYPE: the seven
--               types' own shapes are not known
--   fxgPhaser   frequency response: the notch comb at Manual, Resonance sharpens
--               the notches and lifts the peaks between them, Mix sets their
--               depth; the shaded band is how far Depth sweeps the first notch
--   fxgSpec     over the six band sliders: the response of the six peaking
--               filters (250 Hz .. 8 kHz, an octave apart), Bandwidth widens them,
--               and a node on each band's gain; dragging a band sets its gain
--               where the pointer is
--   fxgEnh      the idea of an exciter, the highs it adds: Sens sets how much,
--               Mix how much is heard. Not a filter the effect applies
--   fxgChorus   delay time over time: the base Delay Time, swung by Depth at Rate
--   fxgReverb   level over time: Pre Delay, Early Ref, the tail for Time with a
--               faster high-frequency tail for HF Damp; GATE and REVERSE shapes
--
-- beelyGraphBackdrop() comes from beelyEnv.lua.

local COL_LINE  = "#e8f2e0"
local COL_GREEN = "#7ccf4f"
local COL_BLUE  = "#5fb3e6"
local COL_ORNG  = "#e3923a"

local function pget(name) return params.get(name) or 0 end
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
local function tanh(x) local e = math.exp(2 * clamp(x, -20, 20)); return (e - 1) / (e + 1) end

local function setup(id, names, paint)
	local el = document:GetElementById(id)
	if not el then return end
	local canvas = Element.As.Canvas(el)
	canvas:setPaintFunction(function(ctx)
		local w, h = el.client_width, el.client_height
		if not w or not h or w < 3 or h < 3 then return end
		ctx:clearRect(0, 0, w, h)
		paint(ctx, w, h, el)
	end)
	for _, n in ipairs(names) do params.onChange(n, function() canvas:repaint() end) end
	canvas:repaint()
	return el, canvas
end

local function hline(ctx, x0, x1, y, col)
	ctx.strokeStyle = col
	ctx.lineWidth = 1
	ctx:beginPath(); ctx:moveTo(x0, y); ctx:lineTo(x1, y); ctx:stroke()
end

local function vline(ctx, x, y0, y1, col)
	ctx.strokeStyle = col
	ctx.lineWidth = 1
	ctx:beginPath(); ctx:moveTo(x, y0); ctx:lineTo(x, y1); ctx:stroke()
end

-- a curve from n+1 samples of fn(t), t in 0..1, mapped by mx / my; filled down
-- to base when fill is given
local function curve(ctx, n, fn, mx, my, stroke, fill, base)
	local xs, ys = {}, {}
	for i = 0, n do
		local t = i / n
		xs[#xs + 1] = mx(t)
		ys[#ys + 1] = my(fn(t))
	end
	if fill then
		ctx.fillStyle = fill
		ctx:beginPath()
		ctx:moveTo(xs[1], base)
		for i = 1, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:lineTo(xs[#xs], base)
		ctx:closePath()
		ctx:fill()
	end
	ctx.strokeStyle = stroke
	ctx.lineWidth = 2
	ctx:beginPath()
	ctx:moveTo(xs[1], ys[1])
	for i = 2, #xs do ctx:lineTo(xs[i], ys[i]) end
	ctx:stroke()
end

-- a vertical fill that fades towards base
local function fade(ctx, top, base, col)
	local g = ctx:createLinearGradient(0, top, 0, base)
	g:addColorStop(0, col .. "40")
	g:addColorStop(1, col .. "04")
	return g
end

-- log frequency grid, 20 Hz .. 20 kHz
local LF_LO, LF_HI = math.log(20), math.log(20000)
local function freqGrid(ctx, w, h)
	for dec = 1, 4 do
		for m = 1, 9 do
			local f = m * 10 ^ dec
			if f >= 20 and f <= 20000 then
				local x = w * (math.log(f) - LF_LO) / (LF_HI - LF_LO)
				vline(ctx, x, 0, h, m == 1 and "#ffffff16" or "#ffffff08")
			end
		end
	end
end
local function fAt(t) return math.exp(LF_LO + (LF_HI - LF_LO) * t) end
local function tOf(f) return (math.log(f) - LF_LO) / (LF_HI - LF_LO) end

-- ---- peaking filter (RBJ biquad), the magnitude in dB at f ----------------------

local FS = 44100.0
local function peakDb(f, f0, gain, q)
	local A = 10 ^ (gain / 40)
	local w0 = 2 * math.pi * f0 / FS
	local cw, alpha = math.cos(w0), math.sin(w0) / (2 * q)
	local b0, b1, b2 = 1 + alpha * A, -2 * cw, 1 - alpha * A
	local a0, a1, a2 = 1 + alpha / A, -2 * cw, 1 - alpha / A
	local w = 2 * math.pi * f / FS
	local c1, s1, c2, s2 = math.cos(w), math.sin(w), math.cos(2 * w), math.sin(2 * w)
	local nr, ni = b0 + b1 * c1 + b2 * c2, -(b1 * s1 + b2 * s2)
	local dr, di = a0 + a1 * c1 + a2 * c2, -(a1 * s1 + a2 * s2)
	return 10 * math.log((nr * nr + ni * ni) / (dr * dr + di * di), 10)
end

-- ---- distortion -------------------------------------------------------------------

local function paintDist(ctx, w, h)
	beelyGraphBackdrop(ctx, w, h)
	local s = math.min(w, h) * 0.84
	local cx, cy = w / 2, h / 2
	local function mx(x) return cx + x * s / 2 end
	local function my(y) return cy - y * s / 2 end
	for _, v in ipairs({ -0.5, 0.5 }) do
		vline(ctx, mx(v), my(1), my(-1), "#ffffff08")
		hline(ctx, mx(-1), mx(1), my(v), "#ffffff08")
	end
	vline(ctx, cx, my(1), my(-1), "#ffffff20")
	hline(ctx, mx(-1), mx(1), cy, "#ffffff20")
	-- unity
	ctx.strokeStyle = "#ffffff18"
	ctx.lineWidth = 1
	ctx:beginPath(); ctx:moveTo(mx(-1), my(-1)); ctx:lineTo(mx(1), my(1)); ctx:stroke()

	local k = 1 + pget("PatchDistortionDrive") * 0.12
	local level = pget("PatchDistortionLevel") / 100
	local norm = tanh(k)
	local function shape(t) return level * tanh(k * (t * 2 - 1)) / norm end
	curve(ctx, 96, shape, function(t) return mx(t * 2 - 1) end, my, COL_GREEN)
end

-- ---- phaser -----------------------------------------------------------------------

local PHASER_NOTCHES = { 1, 2.6, 5.4, 9.8 }   -- ratios of the notches to the first

local function paintPhaser(ctx, w, h)
	beelyGraphBackdrop(ctx, w, h)
	freqGrid(ctx, w, h)
	local top, base = h * 0.18, h * 0.92
	hline(ctx, 0, w, top, "#ffffff30")    -- 0 dB

	local f1 = realValue("PatchPhaserManual")
	local depth = pget("PatchPhaserDepth") / 100
	local reso = pget("PatchPhaserResonance") / 100
	local mix = pget("PatchPhaserMix") / 100

	-- the sweep of the first notch
	local lo, hi = f1 * 2 ^ (-depth * 1.5), f1 * 2 ^ (depth * 1.5)
	ctx.fillStyle = "#7ccf4f14"
	ctx:fillRect(w * tOf(lo), 0, w * (tOf(hi) - tOf(lo)), h)

	local width = 0.16 - reso * 0.11              -- in octaves, narrower with resonance
	local function resp(t)
		local lf = math.log(fAt(t)) / math.log(2)
		local v = 0
		for i, r in ipairs(PHASER_NOTCHES) do
			local d = (lf - math.log(f1 * r) / math.log(2)) / width
			v = v - 1 / (1 + d * d)
			if i < #PHASER_NOTCHES then
				local mid = math.log(f1 * math.sqrt(r * PHASER_NOTCHES[i + 1])) / math.log(2)
				local dm = (lf - mid) / (width * 3)
				v = v + reso * 0.35 / (1 + dm * dm)
			end
		end
		return v * mix
	end
	curve(ctx, 200, resp, function(t) return w * t end,
		function(v) return clamp(top - v * (base - top), 2, h - 2) end, COL_LINE, fade(ctx, top, base, COL_LINE), top)
end

-- ---- spectrum ---------------------------------------------------------------------

local g_specHot = nil    -- band under the pointer or dragged, drawn larger
local g_specDrag = nil   -- { band, el } while a band is dragged

-- The sliders sit on an EQ-like plot: fxgSpecBg behind them draws the backdrop
-- and the grid, fxgSpec over them the response. Both follow the sliders' own
-- positions (absolute ones: the canvases and the sliders have different parents).
local function absPos(e)
	local x, y, n, d = 0, 0, e, 0
	while n and d < 40 do
		x = x + (n.offset_left or 0); y = y + (n.offset_top or 0)
		n = n.offset_parent; d = d + 1
	end
	return x, y
end

-- slider centres across, the slider span (+15 .. -15 dB) down, in canvas px
local function specGeom(el)
	local sliders = document:QuerySelectorAll(".fxSpectrum .vsl")
	if #sliders < 6 then return nil end
	local ex, ey = absPos(el)
	local g = { cx = {} }
	for i = 1, 6 do
		local x, y = absPos(sliders[i])
		g.cx[i] = x - ex + sliders[i].offset_width / 2
		g.y0, g.h = y - ey, sliders[i].offset_height
	end
	g.yMid = g.y0 + g.h / 2
	g.yOf = function(db) return clamp(g.yMid - db / 15 * g.h / 2, g.y0, g.y0 + g.h) end
	return g
end

local function paintSpecBg(ctx, w, h, el)
	local g = specGeom(el)
	if not g then return end
	local pad = h * 0.03
	local top, bottom = g.y0 - pad, g.y0 + g.h + pad
	local fill = ctx:createLinearGradient(0, top, 0, bottom)
	fill:addColorStop(0, "#161916")
	fill:addColorStop(1, "#0b0c0b")
	ctx.fillStyle = fill
	ctx:fillRect(0, top, w, bottom - top)
	-- a band's line where its slider runs, dB steps across, 0 dB clearest
	for i = 1, 6 do vline(ctx, g.cx[i], top, bottom, "#ffffff16") end
	for _, db in ipairs({ -10, -5, 5, 10 }) do hline(ctx, 0, w, g.yOf(db), "#ffffff0c") end
	hline(ctx, 0, w, g.yMid, "#ffffff30")
end

local function paintSpec(ctx, w, h, el)
	local geo = specGeom(el)
	if not geo then return end
	local cx, yMid, yOf = geo.cx, geo.yMid, geo.yOf
	-- six peaking filters an octave apart from 250 Hz; u is the band index, so
	-- the frequency at u is 250 * 2^u. Bandwidth widens them (a lower Q).
	local gains = {}
	for i = 1, 6 do gains[i] = pget("PatchSpectrumBand" .. i) - 15 end
	local q = 3.2 / (1 + pget("PatchSpectrumWidth") * 0.6)
	local function g(u)
		local f, v = 250 * 2 ^ u, 0
		for i = 1, 6 do v = v + peakDb(f, 250 * 2 ^ (i - 1), gains[i], q) end
		return v
	end
	-- u runs over the band index, half a band past either end
	local u0, u1 = -0.5, 5.5
	local function xOf(u)
		local i = clamp(math.floor(u), 0, 4)
		return cx[i + 1] + (cx[i + 2] - cx[i + 1]) * (u - i)
	end
	local fillG = ctx:createLinearGradient(0, geo.y0, 0, geo.y0 + geo.h)
	fillG:addColorStop(0, "#e8f2e030")
	fillG:addColorStop(0.5, "#e8f2e004")
	fillG:addColorStop(1, "#e8f2e030")
	curve(ctx, 160, function(t) return g(u0 + (u1 - u0) * t) end,
		function(t) return xOf(u0 + (u1 - u0) * t) end, yOf, COL_LINE, fillG, yMid)

	-- a node on each band's own gain, the one under the pointer or dragged larger
	for i = 1, 6 do
		local x, y = cx[i], yOf(gains[i])
		ctx:beginPath()
		if i == g_specHot then
			ctx:arc(x, y, 9, 0, math.pi * 2)
			ctx.fillStyle = COL_GREEN
			ctx:fill()
			ctx.strokeStyle = "#ffffff"
		else
			ctx:arc(x, y, 6.5, 0, math.pi * 2)
			ctx.fillStyle = "#0a0b0a"
			ctx:fill()
			ctx.strokeStyle = COL_GREEN
		end
		ctx.lineWidth = 1.5
		ctx:stroke()
	end
end

-- Dragging a band: its gain goes where the pointer is (vertical movement only),
-- like an EQ node. The sliders' own knob drag is off (drag: none in the RCSS);
-- the knob still takes the wheel, a double click and the context menu.
local function specGainAt(slider, mouseY)
	local _, y = absPos(slider)
	local h = math.max(1, slider.offset_height or 1)
	local db = (0.5 - (mouseY - y) / h) * 30
	return clamp(math.floor(15 + db + 0.5), 0, 30)
end

local function setupSpecDrag(canvas)
	local sliders = document:QuerySelectorAll(".fxSpectrum .vsl")
	if #sliders < 6 then return end
	local function hot(i)
		if i ~= g_specHot then g_specHot = i; canvas:repaint() end
	end
	for i = 1, 6 do
		local el = sliders[i]
		el:AddEventListener("mousedown", function(ev)
			if ev.parameters.button ~= 0 then return end
			g_specDrag = { band = i, el = el, start = params.get("PatchSpectrumBand" .. i) }
			hot(i)
			params.set("PatchSpectrumBand" .. i, specGainAt(el, ev.parameters.mouse_y))
		end)
		el:AddEventListener("mouseover", function() if not g_specDrag then hot(i) end end)
		el:AddEventListener("mouseout", function() if not g_specDrag then hot(nil) end end)
	end
	document:AddEventListener("mousemove", function(ev)
		local d = g_specDrag
		if not d then return end
		local v = specGainAt(d.el, ev.parameters.mouse_y)
		if v ~= params.get("PatchSpectrumBand" .. d.band) then params.set("PatchSpectrumBand" .. d.band, v) end
	end)
	document:AddEventListener("mouseup", function()
		if g_specDrag then g_specDrag = nil; hot(nil) end
	end)
	-- Escape cancels a drag and puts the band back
	document:AddEventListener("keydown", function(ev)
		local d = g_specDrag
		if not d or ev.parameters.key_identifier ~= rmlui.key_identifier.ESCAPE then return end
		params.set("PatchSpectrumBand" .. d.band, d.start)
		g_specDrag = nil
		hot(nil)
		ev:StopPropagation()
	end)
end

-- ---- enhancer ---------------------------------------------------------------------

local function paintEnh(ctx, w, h)
	beelyGraphBackdrop(ctx, w, h)
	freqGrid(ctx, w, h)
	local base, top = h * 0.82, h * 0.12
	hline(ctx, 0, w, base, "#ffffff30")
	local amount = pget("PatchEnhancerSens") / 100 * pget("PatchEnhancerMix") / 100
	local fc = 2500
	local function lift(t)
		local o = math.log(fAt(t) / fc) / math.log(2)
		return amount / (1 + math.exp(-o * 2.2))
	end
	curve(ctx, 160, lift, function(t) return w * t end,
		function(v) return base - v * (base - top) end, COL_GREEN, fade(ctx, top, base, COL_GREEN), base)
end

-- ---- chorus -----------------------------------------------------------------------

local function paintChorus(ctx, w, h)
	beelyGraphBackdrop(ctx, w, h)
	local top, bottom = h * 0.1, h * 0.9
	for i = 1, 7 do vline(ctx, w * i / 8, 0, h, "#ffffff08") end
	local delay = realValue("PatchChorusDelayTime") / 0.05   -- 0.1 .. 50 ms
	local depth = pget("PatchChorusDepth") / 100
	local cycles = 0.6 + realValue("PatchChorusRate") * 0.7   -- 0.1 .. 10 Hz
	local centre = bottom - delay * (bottom - top) * 0.8 - (bottom - top) * 0.1
	hline(ctx, 0, w, centre, "#ffffff26")
	local swing = depth * (bottom - top) * 0.4
	curve(ctx, 200, function(t) return math.sin(t * cycles * 2 * math.pi) end, function(t) return w * t end,
		function(v) return clamp(centre - v * swing, 2, h - 2) end, COL_GREEN, nil, nil)
end

-- ---- reverb -----------------------------------------------------------------------

local REV_WINDOW = 6.0   -- seconds across the graph, on a square-root scale so
                         -- short tails stay visible and long ones still fit

local function paintReverb(ctx, w, h)
	beelyGraphBackdrop(ctx, w, h)
	for i = 1, 7 do vline(ctx, w * i / 8, 0, h, "#ffffff08") end
	local base, top = h * 0.9, h * 0.12
	hline(ctx, 0, w, base, "#ffffff30")

	local typ = pget("PatchReverbType")          -- 6 GATE, 7 REVERSE
	local pre = realValue("PatchReverbPreDelay")
	local er = pget("PatchReverbEarlyRef") / 100
	local t60 = realValue("PatchReverbTime")
	local damp = pget("PatchReverbHFDamp") / 16  -- 1 = no damping
	local level = 0.25 + 0.75 * pget("PatchReverbLevel") / 100

	local function sec(t) return REV_WINDOW * t * t end           -- graph 0..1 -> seconds
	local function x(sv) return w * math.sqrt(clamp(sv / REV_WINDOW, 0, 1)) end
	local function y(v) return base - v * level * (base - top) end
	local function env(sv, tt)
		local s2 = sv - pre
		if s2 < 0 then return 0 end
		if typ == 6 then return s2 < tt * 0.35 and 0.8 or 0 end
		if typ == 7 then return s2 < tt * 0.6 and (s2 / (tt * 0.6)) ^ 2 or 0 end
		return 10 ^ (-3 * s2 / tt) * 0.85
	end
	-- one tail: filled area plus its line, drawn only while it is audible
	local function tail(tt, stroke, fill)
		local xs, ys = {}, {}
		local n = 240
		for i = 0, n do
			local sv = sec(i / n)
			local v = env(sv, tt)
			xs[#xs + 1] = x(sv); ys[#ys + 1] = y(v)
			if sv > pre and v < 0.004 and typ ~= 7 then break end
		end
		if fill then
			ctx.fillStyle = fill
			ctx:beginPath(); ctx:moveTo(xs[1], base)
			for i = 1, #xs do ctx:lineTo(xs[i], ys[i]) end
			ctx:lineTo(xs[#xs], base); ctx:closePath(); ctx:fill()
		end
		ctx.strokeStyle = stroke
		ctx.lineWidth = 2
		ctx:beginPath(); ctx:moveTo(xs[1], ys[1])
		for i = 2, #xs do ctx:lineTo(xs[i], ys[i]) end
		ctx:stroke()
	end

	tail(t60, COL_GREEN, fade(ctx, top, base, COL_GREEN))
	-- the highs die away sooner the lower HF Damp is
	if damp < 1 and typ ~= 6 and typ ~= 7 then tail(t60 * (0.15 + 0.85 * damp), COL_BLUE, nil) end

	-- early reflections just after the pre delay
	if er > 0 then
		for i, d in ipairs({ 0.006, 0.011, 0.018, 0.026, 0.035, 0.045 }) do
			local xx = x(pre + d)
			ctx.strokeStyle = COL_ORNG
			ctx.lineWidth = 2
			ctx:beginPath(); ctx:moveTo(xx, base); ctx:lineTo(xx, y(er * (1 - i * 0.11))); ctx:stroke()
		end
	end
	if pre > 0 then vline(ctx, x(pre), top, base, "#ffffff30") end
end

document:AddEventListener("load", function()
	setup("fxgDist", { "PatchDistortionDrive", "PatchDistortionLevel", "PatchDistortionType" }, paintDist)
	setup("fxgPhaser", { "PatchPhaserManual", "PatchPhaserDepth", "PatchPhaserResonance", "PatchPhaserMix" }, paintPhaser)
	local specNames = { "PatchSpectrumWidth" }
	for i = 1, 6 do specNames[#specNames + 1] = "PatchSpectrumBand" .. i end
	local _, specCanvas = setup("fxgSpec", specNames, paintSpec)
	local _, specBg = setup("fxgSpecBg", {}, paintSpecBg)
	if specCanvas then setupSpecDrag(specCanvas) end
	setup("fxgEnh", { "PatchEnhancerSens", "PatchEnhancerMix" }, paintEnh)
	setup("fxgChorus", { "PatchChorusRate", "PatchChorusDepth", "PatchChorusDelayTime" }, paintChorus)
	setup("fxgReverb", { "PatchReverbType", "PatchReverbPreDelay", "PatchReverbEarlyRef", "PatchReverbHFDamp",
		"PatchReverbTime", "PatchReverbLevel" }, paintReverb)
	-- the sliders it follows move with the layout
	document:AddEventListener("resize", function()
		if specCanvas then specCanvas:repaint() end
		if specBg then specBg:repaint() end
	end)
end)
