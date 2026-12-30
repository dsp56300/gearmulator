-- Live drawings of the voice. They follow the parameters and are repainted only when one of them changes.
-- They show what the parameters do at the parameters' own scale; they are not measured from the DSP.
local function P(n) return params.get(n) or 0 end
local function graph(id, names, paint)
	local el = document:GetElementById(id)
	if not el then return end
	local cv = Element.As.Canvas(el)
	cv:setPaintFunction(function(c)
		local w, h = el.client_width, el.client_height
		if not w or w < 3 or h < 3 then return end
		c:clearRect(0, 0, w, h)
		c.lineJoin = "round"
		paint(c, w, h)
	end)
	for _, n in ipairs(names) do params.onChange(n, function() cv:repaint() end) end
	cv:repaint()
end
local function curve(c, n, x0, x1, fy, col, width, fill, base)
	local xs, ys = {}, {}
	for i = 0, n do xs[i] = x0 + (x1 - x0) * i / n; ys[i] = fy(i / n) end
	if fill then
		c.fillStyle = fill
		c:beginPath(); c:moveTo(xs[0], base)
		for i = 0, n do c:lineTo(xs[i], ys[i]) end
		c:lineTo(xs[n], base); c:closePath(); c:fill()
	end
	c.strokeStyle = col; c.lineWidth = width
	c:beginPath(); c:moveTo(xs[0], ys[0])
	for i = 1, n do c:lineTo(xs[i], ys[i]) end
	c:stroke()
end
local function lines(c, col, t)
	c.strokeStyle = col; c.lineWidth = 1
	for _, l in ipairs(t) do c:beginPath(); c:moveTo(l[1], l[2]); c:lineTo(l[3], l[4]); c:stroke() end
end
local function dial(c, w, h)
	if not THEME.round then return end
	c.fillStyle = THEME.well; c:beginPath(); c:arc(w / 2, h / 2, w / 2 - 1, 0, 2 * math.pi); c:fill()
	c:beginPath(); c:arc(w / 2, h / 2, w / 2 - 1, 0, 2 * math.pi); c:clip()
end
local function plot(c, w, h, n, x0, x1, fy, col, width, fill, base)
	if not THEME.bars then return curve(c, n, x0, x1, fy, col, width, fill, base) end
	-- segments of a tube display
	local step, seg = THEME.barW, THEME.barH
	c.fillStyle = col
	local m = math.floor((x1 - x0) / step)
	for i = 0, m - 1 do
		local y = fy((i + 0.5) / m)
		local lo, hi = math.min(y, base), math.max(y, base)
		local a, b = math.floor(lo / seg + 0.5), math.max(math.floor(hi / seg + 0.5), math.floor(lo / seg + 0.5) + 1)
		for s = a, b - 1 do c:fillRect(x0 + i * step, s * seg, step - THEME.barGap, seg - THEME.barGap) end
	end
end

local function frac(x) return x - math.floor(x) end
local function saw(t) return 1 - 2 * frac(t) end
local function pulse(t, pw) return frac(t) < pw and 1 or -1 end
local function waveValue(o, t)
	local mode, pre = P(o .. " Mode"), o .. " "
	if mode == 0 then
		local shape, pw = P(pre .. "Shape"), 0.5 - 0.48 * P(pre .. "Pulsewidth") / 127
		local n = P(pre .. "Wave Select")
		local spectral = n == 0 and math.sin(2 * math.pi * t) or n == 1 and (4 * math.abs(frac(t + 0.25) - 0.5) - 1)
			or 0.62 * math.sin(2 * math.pi * t) + 0.38 * math.sin(2 * math.pi * t * (2 + n % 11) + n)
		if shape <= 64 then local k = shape / 64; return spectral * (1 - k) + saw(t) * k end
		local k = (shape - 64) / 63
		return saw(t) * (1 - k) + pulse(t, pw) * k
	elseif mode == 1 then
		local v, d = 1 + 8 * P(pre .. "HyperSaw/Density") / 127, P(pre .. "HyperSaw/DetuneSpread") / 127
		local s, g = saw(t), 1
		for i = 1, 8 do local a = math.max(0, math.min(1, v - i)); s = s + a * saw(t * (1 + d * 0.09 * (i % 2 == 0 and i or -i)) + i * 0.13 * d); g = g + a end
		return 1.5 * s / g ^ 0.72 / 1.5
	end
	local x, n = P(pre .. "Wavetable/WaveTableIndex") / 127, P(pre .. "Wavetable/WaveTableSelect")
	local f = mode >= 4 and 2 ^ ((P(pre .. "Wavetable/FormantShift") - 64) / 48) or 1
	local s = 0
	for i = 1, 7 do
		local c = 1 + x * 6
		s = s + math.sin(2 * math.pi * i * t * (mode >= 4 and 1 or 1) + (n * i * 0.7) % 3) * math.exp(-((i - c * f) ^ 2) / 3.2)
	end
	if mode == 3 then s = s * pulse(t, 0.5 - 0.46 * P(pre .. "Pulsewidth") / 127) end
	return s * 0.62
end
local function wave(id, o)
	local pre = o .. " "
	graph(id, { o .. " Mode", pre .. "Shape", pre .. "Pulsewidth", pre .. "Wave Select", pre .. "HyperSaw/Density", pre .. "HyperSaw/DetuneSpread",
		pre .. "Wavetable/WaveTableIndex", pre .. "Wavetable/WaveTableSelect", pre .. "Wavetable/FormantShift" }, function(c, w, h)
		dial(c, w, h)
		local m, a = h / 2, h * (THEME.round and 0.27 or 0.36)
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 2, 0, w / 2, h } })
		local pad = THEME.round and w * 0.07 or 0
		plot(c, w, h, 260, pad, w - pad, function(t) return m - a * waveValue(o, t * 2) end, THEME.signal, THEME.line, nil, m)
	end)
end

-- magnitude of one filter; w is the frequency relative to its cutoff
local function mag(mode, w, q, poles)
	if mode >= 4 then -- analog 1..4 pole
		local n = mode - 3
		local m = 1 / (1 + w * w) ^ (n / 2)
		return n > 1 and m * (1 + (q - 0.7) * 0.9 * math.exp(-((math.log(w, 2) * 2.4) ^ 2))) or m
	end
	local re, im = 1 - w * w, w / q
	local d = math.sqrt(re * re + im * im)
	local num = mode == 0 and 1 or mode == 1 and w * w or mode == 2 and im or math.abs(re)
	return (num / math.max(d, 1e-6)) ^ (poles or 1)
end
local function filterGraph(id)
	graph(id, { "Cutoff", "Filter1 Resonance", "Filter1 Mode", "Cutoff2", "Cutoff2 Offset", "Filter2 Cutoff Link", "Filter2 Resonance", "Filter2 Mode", "Filter Routing", "Filter Balance" }, function(c, w, h)
		dial(c, w, h)
		local c1 = P("Cutoff")
		local c2 = P("Filter2 Cutoff Link") == 1 and math.max(0, math.min(127, c1 + P("Cutoff2 Offset") - 64)) or P("Cutoff2")
		local q1, q2 = 0.7 * 2 ^ (P("Filter1 Resonance") / 26), 0.7 * 2 ^ (P("Filter2 Resonance") / 26)
		local m1, m2, r = P("Filter1 Mode"), P("Filter2 Mode"), P("Filter Routing")
		local b = P("Filter Balance") / 127
		local pad = THEME.round and w * 0.04 or 0
		local function f1(x) return mag(m1, 2 ^ ((x * 134 - 4 - c1) / 12.7), q1, r == 1 and 2 or 1) end
		local function f2(x) return mag(m2, 2 ^ ((x * 134 - 4 - c2) / 12.7), q2) end
		local function y(v) local db = 20 * math.log(math.max(v, 1e-5), 10); return math.max(2, math.min(h - 1, h * (THEME.round and 0.43 or 0.38) - db * h / 78)) end
		local g = {}
		for i = 1, 9 do g[#g + 1] = { w * i / 10, 0, w * i / 10, h } end
		for i = 1, 5 do g[#g + 1] = { 0, h * i / 6, w, h * i / 6 } end
		lines(c, THEME.grid, g)
		local function both(x)
			if r <= 1 then return f1(x) * f2(x) end
			return f1(x) * math.min(1, 2 * (1 - b)) * 0.5 + f2(x) * math.min(1, 2 * b) * 0.5
		end
		if not THEME.bars then
			curve(c, 160, pad, w - pad, function(x) return y(f1(x)) end, THEME.dim, 1.5)
			curve(c, 160, pad, w - pad, function(x) return y(f2(x)) end, THEME.dim, 1.5)
		end
		plot(c, w, h, 220, pad, w - pad, function(x) return y(both(x)) end, THEME.signal, THEME.line, THEME.fill, h)
		if THEME.bars then curve(c, 160, pad, w - pad, function(x) return y(f1(x)) end, THEME.second, 2); curve(c, 160, pad, w - pad, function(x) return y(f2(x)) end, THEME.second, 2) end
	end)
end
local function env(id, pre)
	local n = { pre .. "Attack", pre .. "Decay", pre .. "Sustain", pre .. "Sustain Time", pre .. "Release" }
	graph(id, n, function(c, w, h)
		local a, d, s, sl, r = P(n[1]) / 127, P(n[2]) / 127, P(n[3]) / 127, (P(n[4]) - 64) / 64, P(n[5]) / 127
		local xa, xd = 0.02 + 0.23 * a, 0.02 + 0.25 * d
		local xs = 0.75
		local e = math.max(0, math.min(1, s + sl * (sl < 0 and s or 1 - s)))
		if P(n[4]) == 0 then e = s end
		local xr = 0.01 + 0.24 * r
		local top, bot = h * 0.1, h * 0.94
		local g = {}
		for i = 1, 3 do g[#g + 1] = { w * i / 4, 0, w * i / 4, h } end
		g[#g + 1] = { 0, h / 2, w, h / 2 }
		lines(c, THEME.grid, g)
		plot(c, w, h, 240, 1, w - 1, function(x)
			local v
			if x < xa then v = x / xa
			elseif x < xa + xd then v = s + (1 - s) * (1 - (x - xa) / xd) ^ 2.6
			elseif x < xs then v = s + (e - s) * (x - xa - xd) / (xs - xa - xd)
			elseif x < xs + xr then v = e * (1 - (x - xs) / xr) ^ 2.2
			else v = 0 end
			return bot - (bot - top) * v
		end, THEME.signal, THEME.line, THEME.fill, bot)
	end)
end
local function mix(id)
	local n = { "Osc Balance", "Osc3 Volume", "Suboscillator Volume", "Noise Volume", "Ringmodulator Volume" }
	graph(id, n, function(c, w, h)
		local b = P(n[1]) / 127
		local v = { math.min(1, 2 * (1 - b)), math.min(1, 2 * b), P(n[2]) / 127, P(n[3]) / 127, P(n[4]) / 127, P(n[5]) / 127 }
		local step, seg = w / 6, THEME.barH or 5
		local m = math.floor(h / seg)
		for i = 1, 6 do for s = 1, m do
			c.fillStyle = s <= v[i] * m + 0.01 and THEME.signal or THEME.grid
			c:fillRect((i - 1) * step + 2, h - s * seg, step - 4, seg - 2)
		end end
	end)
end
local TAU = 2 * math.pi
local function rnd(i) return frac(math.sin(i * 12.9898) * 43758.5453) end
local function lfo(id, o)
	local sym = o ~= "Lfo3" and o .. " Symmetry"
	graph(id, { o .. " Shape", sym or nil }, function(c, w, h)
		local n, m, a = P(o .. " Shape"), h / 2, h * 0.38
		local s = 0.5 + ((sym and P(sym) or 64) - 64) / 127 * 0.96
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 4, 0, w / 4, h }, { w / 2, 0, w / 2, h }, { w * 3 / 4, 0, w * 3 / 4, h } })
		curve(c, 400, 0, w, function(t)
			local x = t * 2; local i, f = math.floor(x), frac(x)
			f = f < s and 0.5 * f / s or 0.5 + 0.5 * (f - s) / (1 - s)
			local v
			if n == 0 then v = math.sin(TAU * f)
			elseif n == 1 then v = 1 - 4 * math.abs(frac(f + 0.25) - 0.5)
			elseif n == 2 then v = 1 - 2 * f
			elseif n == 3 then v = f < 0.5 and 1 or -1
			elseif n == 4 or n == 5 then
				local k = math.floor((i + f) * 4); v = 2 * rnd(k + 1) - 1
				if n == 5 then local g = frac((i + f) * 4); v = v + (2 * rnd(k + 2) - 1 - v) * g * g * (3 - 2 * g) end
			else v = 0.62 * math.sin(TAU * f) + 0.38 * math.sin(TAU * f * (2 + n % 11) + n) end
			return m - a * v
		end, THEME.signal, THEME.line)
	end)
end
-- a sine through the distortion
local function dist(id)
	graph(id, { "Distortion Curve", "Distortion Intensity", "Patch Distortion/Mix" }, function(c, w, h)
		local n, k, mix = P("Distortion Curve"), P("Distortion Intensity") / 127, P("Patch Distortion/Mix") / 127
		local m, a, g = h / 2, h * 0.38, 1 + 11 * k
		local function tri(x) return 1 - 4 * math.abs(frac(x / 4 + 0.25) - 0.5) end
		local function shape(t)
			local x = math.sin(TAU * t)
			if n == 0 then return x
			elseif n <= 4 then return math.tanh and math.tanh(x * g) or (function(v) local e = math.exp(2 * v); return (e - 1) / (e + 1) end)(x * g * (0.5 + n * 0.3))
			elseif n == 5 then return math.max(-1, math.min(1, x * g))
			elseif n == 6 or n == 15 then return math.sin(x * (1 + 6 * k) * 1.57)
			elseif n == 7 then return x * (1 - k) + (2 * math.abs(x) - 1) * k
			elseif n == 8 or n == 19 then local q = 16 - 14 * k; return math.floor(x * q + 0.5) / q
			elseif n == 9 or n == 18 then local q = 48 - 42 * k; return math.sin(TAU * math.floor(t * q) / q)
			elseif n == 10 then return x * (1 - 0.7 * k)
			elseif n == 11 then return math.sin(TAU * t + 1.4 * k) * (1 - 0.7 * k)
			elseif n == 12 or n == 13 or n == 14 or n == 16 then return tri(x * (1 + 5 * k))
			elseif n == 17 then return 2 * frac(x * (1 + 4 * k) / 2 + 0.5) - 1
			else local v = x * g * 1.6; return v > 0 and 1 - math.exp(-v) or -0.75 * (1 - math.exp(v * 1.5)) end
		end
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 2, 0, w / 2, h } })
		curve(c, 160, 0, w, function(t) return m - a * math.sin(TAU * t * 1.5) end, THEME.dim, 1.5)
		if n > 0 then curve(c, 400, 0, w, function(t) local x = math.sin(TAU * t * 1.5); return m - a * (x + (shape(t * 1.5) - x) * mix) end, THEME.signal, THEME.line) end
	end)
end
-- the moving voices of the chorus
local function chorus(id)
	graph(id, { "Chorus/Type", "Chorus Mix", "Chorus/Mix2", "Chorus Rate", "Chorus Depth", "Chorus/Amount", "Chorus/Speed" }, function(c, w, h)
		local n, m = P("Chorus/Type"), h / 2
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 4, 0, w / 4, h }, { w / 2, 0, w / 2, h }, { w * 3 / 4, 0, w * 3 / 4, h } })
		if n == 0 then return curve(c, 2, 0, w, function() return m end, THEME.dim, 1.5) end
		local rate = n == 6 and P("Chorus/Speed") or n == 3 and 50 or P("Chorus Rate")
		local depth = n == 6 and 90 or P("Chorus Depth")
		local mix = n == 1 and P("Chorus Mix") or (n == 4 or n == 5) and 127 or P("Chorus/Mix2")
		local v = n == 5 and 1 or n == 3 and 2 + math.floor(P("Chorus/Amount") / 26) or n == 1 and 2 or 3
		for i = 1, v do
			curve(c, 160, 0, w, function(t) return m + (i - (v + 1) / 2) * h * 0.5 / v + h * (0.02 + 0.2 * depth / 127) * math.sin(TAU * (t * (0.5 + 4 * rate / 127) + i / v)) end,
				mix > i * 8 and THEME.signal or THEME.dim, i == 1 and THEME.line or 1.6)
		end
	end)
end
local function eq(id)
	local n = { "LowEQ Gain", "LowEQ Frequency", "MidEQ Gain", "MidEQ Frequency", "MidEQ Q-Factor", "HighEQ Gain", "HighEQ Frequency" }
	graph(id, n, function(c, w, h)
		local m = h / 2
		local g = {}
		for i = 1, 9 do g[#g + 1] = { w * i / 10, 0, w * i / 10, h } end
		for i = -2, 2 do g[#g + 1] = { 0, m + i * h * 0.2, w, m + i * h * 0.2 } end
		lines(c, THEME.grid, g)
		local function db(p) return (P(p) - 64) / 64 end
		-- 20 Hz to 20 kHz; the bands reach from 32 to 458 Hz, 20 Hz to 20 kHz and 1.8 to 20 kHz
		local lf, mf, hf = 0.07 + 0.38 * P(n[2]) / 127, P(n[4]) / 127, 0.65 + 0.35 * P(n[7]) / 127
		local q = 22 * 2 ^ (P(n[5]) / 26 - 2)
		curve(c, 220, 0, w, function(x)
			local v = db(n[1]) / (1 + math.exp((x - lf) * 34)) + db(n[3]) / (1 + ((x - mf) * q) ^ 2) + db(n[6]) / (1 + math.exp((hf - x) * 34))
			return math.max(2, math.min(h - 2, m - v * h * 0.4))
		end, THEME.signal, THEME.line, THEME.fill, m)
	end)
end
-- the echoes: left above, right below the line
local function delay(id)
	local n = { "Delay Send", "Delay Mode", "Delay Type", "Delay Time", "Delay Clock", "Delay Feedback", "Delay/Tape Delay Feedback", "Delay/Tape Delay Time", "Delay Tape Delay Left Clock", "Delay Tape Delay Right Clock", "Delay Tape Delay Ratio" }
	graph(id, n, function(c, w, h)
		local m, kind, mode = h / 2, P(n[3]), P(n[2])
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 4, 0, w / 4, h }, { w / 2, 0, w / 2, h }, { w * 3 / 4, 0, w * 3 / 4, h } })
		c.fillStyle = THEME.signal; c:fillRect(0, h * 0.08, 3, h * 0.84)
		if kind == 0 and mode == 0 then return end
		local function part(s) local x, y = string.match(s or "", "(%d+)/(%d+)"); return x and tonumber(x) / tonumber(y) end
		local l, r = 1, 1
		local base = 0.05 + 0.2 * P(n[4]) / 127
		if kind == 0 then
			local text = params.getText("Delay Mode") or ""
			local x, y = string.match(text, "(%d)[:+](%d)")
			if x then l, r = tonumber(x), tonumber(y); if mode > 5 then base = 0.055 else r = l / r; l = 1; r = 1 / r end end
			local q = P(n[5]) > 0 and part(params.getText("Delay Clock")); if q and mode < 6 then base = q * 0.55 end
		elseif kind == 1 then base = 0.5; l, r = part(params.getText(n[9])) or 0.25, part(params.getText(n[10])) or 0.25
		else base = 0.05 + 0.2 * P(n[8]) / 127; r = part(params.getText(n[11])) or 1 end
		local fb = P(kind == 0 and n[6] or n[7]) / 127
		local a = 0.25 + 0.75 * P(n[1]) / 127
		for side = 0, 1 do
			local d, v = math.max(0.02, base * (side == 0 and l or r)), a
			local x = d
			while x < 1 and v > 0.02 do
				local y = v * h * 0.42
				c:fillRect(x * w, side == 0 and m - y or m + 1, 3, y); x = x + d; v = v * fb
			end
		end
	end)
end
local function reverb(id)
	local n = { "Reverb Send", "Reverb Mode", "Reverb Type", "Reverb Time", "Reverb Predelay", "Reverb Clock", "Reverb Damping" }
	graph(id, n, function(c, w, h)
		local m = h / 2
		lines(c, THEME.grid, { { 0, m, w, m }, { w / 4, 0, w / 4, h }, { w / 2, 0, w / 2, h }, { w * 3 / 4, 0, w * 3 / 4, h } })
		c.fillStyle = THEME.signal; c:fillRect(0, h * 0.08, 3, h * 0.84)
		if P(n[2]) == 0 then return end
		local pre = P(n[6]) > 0 and 0.12 or 0.02 + 0.2 * P(n[5]) / 127
		local len = (0.08 + 0.9 * P(n[4]) / 127) * (0.55 + 0.2 * P(n[3]))
		local a = 0.25 + 0.75 * P(n[1]) / 127
		for i = 0, math.floor(w / 4) do
			local x = pre + i * 4 / w
			local v = a * math.exp(-(x - pre) * 3.2 / len) * (0.45 + 0.55 * rnd(i + 3))
			if x < 1 and v > 0.015 then local y = v * h * 0.42; c:fillRect(x * w, m - y, 2, 2 * y) end
		end
	end)
end
local function arp(id)
	local n = { "Arpeggiator/UserPatternLength", "Arp Mode", "Arp Pattern Selct" }
	for i = 1, 32 do n[#n + 1] = "Step " .. i .. " Velocity"; n[#n + 1] = "Step " .. i .. " Length"; n[#n + 1] = "Step " .. i .. " Bitfield" end
	graph(id, n, function(c, w, h)
		local step, g, seg = w / 32, {}, THEME.barH or 6
		local lit = P(n[2]) > 0 and P(n[3]) == 0
		for i = 1, 3 do g[#g + 1] = { 0, h * i / 4, w, h * i / 4 } end
		for i = 0, 8 do g[#g + 1] = { i * step * 4, 0, i * step * 4, h } end
		lines(c, THEME.grid, g)
		for i = 1, 32 do
			local s = "Step " .. i .. " "
			if i <= P(n[1]) + 1 then
				c.fillStyle = P(s .. "Bitfield") == 0 and THEME.fill or lit and THEME.signal or THEME.off
				local x, bar = (i - 1) * step + 2, math.max(3, (step - 3) * P(s .. "Length") / 127)
				for k = 1, math.max(1, math.floor(h / seg * P(s .. "Velocity") / 127 + 0.5)) do c:fillRect(x, h - k * seg, bar, seg - 2) end
			end
		end
	end)
end
local function partName()
	local el = document:GetElementById("partNo")
	if not el then return end
	local function set() el.inner_rml = "PART " .. (params.getCurrentPart() + 1) end
	params.onPartChanged(set); set()
end
-- A frame event also limits the window to 60 redraws per second, without one the plug-in draws about 95 all the time.
local function lamps()
	if not document:GetElementById("lamp1") then return end
	document:SetAttribute("onframe", "")
	document:AddEventListener("frame", function()
		for i = 1, 3 do document:GetElementById("lamp" .. i).style.opacity = tostring((leds.get("lfo" .. i) or 0) ^ 0.2) end
	end)
end
function initSkin()
	wave("gOsc1", "Osc1"); wave("gOsc2", "Osc2"); filterGraph("gFilter")
	env("gEnvF", "Filter Env "); env("gEnvA", "Amp Env "); mix("gMix")
	for i = 1, 3 do lfo("gLfo" .. i, "Lfo" .. i) end
	env("gEnv3", "Envelope 3/"); env("gEnv4", "Envelope 4/")
	dist("gDist"); chorus("gChorus"); eq("gEq"); delay("gDelay"); reverb("gReverb"); arp("gArp"); partName(); lamps()
end
