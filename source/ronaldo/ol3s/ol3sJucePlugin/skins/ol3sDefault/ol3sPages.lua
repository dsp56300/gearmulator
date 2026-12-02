-- The tabs and pages of the current algorithm, built from ol3sLayout (ol3sLayout.lua) whenever the
-- algorithm changes. The layout says what is on a page and where; how a control looks is decided
-- here, from what its values look like: a short choice list is a row of buttons, a slider whose
-- range has its zero (or a centered pan) inside fills out from that center, semitone pitches and
-- counts get - / + steppers.
--
-- What the unit skips for the value of another parameter carries that condition as a data
-- expression (data-class-hidden, or data-class-skipped for a table cell, which keeps its place).

-- ---- sizes, dp ---------------------------------------------------------------------------------

-- A page has one of three densities; ol3sDefault.rcss draws the same sizes for .density0-2.
local DENSITIES = {
	[0] = { control = 300, gapX = 20, thumb = 18, step = 34, buttonFont = 23, rowTitle = 140, minColumn = 230,
		maxColumn = 320, cellGap = 14, cellThumb = 16, cellStep = 32, value = 96 },
	[1] = { control = 256, gapX = 18, thumb = 16, step = 30, buttonFont = 21, rowTitle = 130, minColumn = 200,
		maxColumn = 280, cellGap = 12, cellThumb = 16, cellStep = 28, value = 88 },
	[2] = { control = 214, gapX = 14, thumb = 16, step = 28, buttonFont = 19, rowTitle = 120, minColumn = 170,
		maxColumn = 240, cellGap = 10, cellThumb = 14, cellStep = 24, value = 84 },
}

local PANEL_PAD_X = 14
local PANEL_SLACK = 2		-- dp rounding must not wrap a panel's last control
local TABLE_BLOCK_GAP = 24
local SEGMENT_GAP = 4
local SEGMENT_PADDING = 8
local MAX_SEGMENTS = 5

-- ---- parameters --------------------------------------------------------------------------------

local g_info = {}

local function info(name)
	local i = g_info[name]
	if not i then
		i = params.getInfo(name)
		-- "<short> <section title>: <label>"
		local _, colon = i.displayName:find(": ", 1, true)
		i.label = colon and i.displayName:sub(colon + 1) or i.displayName
		g_info[name] = i
	end
	return i
end

local ESCAPES = { ["<"] = "&lt;", [">"] = "&gt;", ["&"] = "&amp;", ['"'] = "&quot;" }
local function esc(text) return (text:gsub('[<>&"]', ESCAPES)) end

-- the parameter's variable in the data model: <variable>_value, <variable>_text
local function variable(name)
	local v = name:gsub("[^%w_]", "_")
	return v:find("^%a") and v or "p_" .. v
end

local function textVariable(name) return "{{" .. variable(name) .. "_text}}" end

-- a cell of the layout: the parameter's name, or { name, skip = <expression> }
local function cellName(cell) return type(cell) == "table" and cell[1] or cell end

local function skipAttribute(class, cell)
	local skip = type(cell) == "table" and cell.skip
	return skip and string.format(' data-class-%s="%s"', class, skip) or ""
end

local function hiddenAttribute(item)
	return item.hidden and string.format(' data-class-hidden="%s"', item.hidden) or ""
end

-- Roughly how wide a text is in Roboto: no layout has run when the controls are chosen, so the
-- widths are estimated per letter class
local function textWidth(text, fontSize)
	local em = 0
	for c in text:gmatch(".") do
		if ("iljtfrI1 .,:;'|!"):find(c, 1, true) then
			em = em + 0.29
		elseif ("mwMW"):find(c, 1, true) then
			em = em + 0.86
		elseif c:find("%u") then
			em = em + 0.66
		else
			em = em + 0.57
		end
	end
	return em * fontSize * 1.08
end

-- the value a center-zero slider fills out from: its zero, or a centered pan, strictly inside the
-- range
local function centerOf(i)
	local first = params.valueToText(i.name, i.min):sub(1, 1)
	if first ~= "-" and first ~= "L" then
		return nil
	end
	for v = i.min + 1, i.max - 1 do
		local text = params.valueToText(i.name, v)
		local left, right = text:match("^L(%-?%d+) R(%-?%d+)")
		if left then
			if left == right then
				return v
			end
		else
			local number = text:match("^%s*([+-]?%d*%.?%d*)")
			if number:find("%d") and tonumber(number) == 0 then
				return v
			end
		end
	end
	return nil
end

-- semitone pitches and counts, set to exact values
local STEPPED = { ["Pitch"] = true, ["Pitch R"] = true, ["Key"] = true, ["Octave Shift"] = true, ["Voice"] = true }
local function isStepper(i)
	return STEPPED[i.label] or i.label:find("^PS.* Pitch$") ~= nil
end

-- a button per option, each as wide as its text plus a share of what is left; nil when they do
-- not fit
local function segmentWidths(i, width, font)
	local count = i.max - i.min + 1
	if i.min < 0 or count > MAX_SEGMENTS then
		return nil
	end
	local used = (count - 1) * SEGMENT_GAP
	local texts = {}
	for v = i.min, i.max do
		texts[#texts + 1] = textWidth(params.valueToText(i.name, v), font) + 2 * SEGMENT_PADDING
		used = used + texts[#texts]
	end
	if used > width then
		return nil
	end
	local share = (width - used) / count
	local total = (count - 1) * SEGMENT_GAP
	local widths = {}
	for k, t in ipairs(texts) do
		widths[k] = math.floor(t + share)
		total = total + widths[k]
	end
	widths[count] = widths[count] + width - total	-- rounding
	return widths
end

-- ---- controls ----------------------------------------------------------------------------------

local g_fills = {}		-- center-zero sliders: { id, name, center, track, thumb }

local function slider(out, i, width, thumb)
	local center = centerOf(i)
	if not center then
		out[#out + 1] = string.format(
			'<input class="parameterSlider juceSlider juceSliderH" type="range" param="%s" style="width: %ddp;"/>',
			i.name, width)
		return
	end

	-- the track is drawn by the wrapper, so the fill can sit under the handle
	local track = width - 2
	local mark = thumb * 0.5 + (center - i.min) * (track - thumb) / math.max(i.max - i.min, 1) - 1
	local id = "centerFill" .. (#g_fills + 1)
	g_fills[#g_fills + 1] = { id = id, name = i.name, center = center, track = track, thumb = thumb }
	out[#out + 1] = string.format(
		'<div class="centerTrack" style="width: %ddp;"><div id="%s" class="centerFill"></div>' ..
		'<div class="centerMark" style="left: %gdp;"></div>' ..
		'<input class="parameterSlider juceSlider juceSliderH" type="range" param="%s" style="width: %ddp;"/></div>',
		width, id, mark, i.name, track)
end

local function stepButton(out, i, delta, text)
	out[#out + 1] = string.format(
		'<button class="stepButton juceButton" onclick="ol3sStep(\'%s\', %d)">%s</button>', i.name, delta, text)
end

-- One control, bound to its parameter, width wide; in a table cell a slider carries its value text,
-- a control in a panel shows it next to its title
local function control(out, i, width, inTable, d)
	if i.isBool then
		out[#out + 1] = string.format('<button class="parameterToggle juceButton" isToggle="1" param="%s">%s</button>',
			i.name, textVariable(i.name))
		return
	end
	if i.isDiscrete then
		local segments = segmentWidths(i, width, d.buttonFont)
		if not segments then
			out[#out + 1] = string.format('<combo class="parameterCombo" param="%s" style="width: %ddp;"></combo>',
				i.name, width)
			return
		end
		out[#out + 1] = '<div class="segments">'
		for v = i.min, i.max do
			out[#out + 1] = string.format(
				'<button class="segment juceButton" isToggle="1" param="%s" valueOn="%d" style="width: %ddp;">%s</button>',
				i.name, v, segments[v - i.min + 1], esc(params.valueToText(i.name, v)))
		end
		out[#out + 1] = '</div>'
		return
	end

	local stepper = isStepper(i)
	local steps = stepper and 2 * ((inTable and d.cellStep or d.step) + d.cellGap) or 0
	if stepper then
		stepButton(out, i, -1, "&#x2212;")
	end
	if stepper and inTable then
		out[#out + 1] = string.format('<div class="parameterValue stepValue" style="width: %ddp;">%s</div>', d.value,
			textVariable(i.name))
	else
		slider(out, i, width - steps - (inTable and d.value + d.cellGap or 0), inTable and d.cellThumb or d.thumb)
	end
	if stepper then
		stepButton(out, i, 1, "+")
	end
	if inTable and not stepper then
		out[#out + 1] = string.format('<div class="parameterValue">%s</div>', textVariable(i.name))
	end
end

-- ---- panels ------------------------------------------------------------------------------------

local PANELS = {}

-- single controls; slots of them fill a line of the panel, fewer leave their slots empty
function PANELS.controls(out, panel, d, slots, width)
	local inner = width - 2 * PANEL_PAD_X - PANEL_SLACK
	local controlWidth = math.max(d.control, (inner - (slots - 1) * d.gapX) // slots)

	out[#out + 1] = '<div class="controlGrid">'
	for _, cell in ipairs(panel.cells) do
		local i = info(cellName(cell))
		out[#out + 1] = string.format(
			'<div class="parameterItem"%s style="width: %ddp;"><div class="parameterHeader">' ..
			'<div class="parameterTitle">%s</div>', skipAttribute("hidden", cell), controlWidth, esc(i.label))
		if not i.isBool and not i.isDiscrete then
			out[#out + 1] = string.format('<div class="parameterValue">%s</div>', textVariable(i.name))
		end
		out[#out + 1] = '</div><div class="parameterRow">'
		control(out, i, controlWidth, false, d)
		out[#out + 1] = '</div></div>'
	end
	out[#out + 1] = '</div>'
end

-- a table of the parameters that repeat per voice, tap or band, its rows in side-by-side blocks
function PANELS.grid(out, panel, d, slots, width)
	local blocks = panel.blocks or 1
	local perBlock = (#panel.rows + blocks - 1) // blocks
	local available = (width - 2 * PANEL_PAD_X - PANEL_SLACK - (blocks - 1) * TABLE_BLOCK_GAP) // blocks
	local count = #panel.columns
	local column = math.min(math.max((available - d.rowTitle - count * d.cellGap) // count, d.minColumn), d.maxColumn)

	out[#out + 1] = '<div class="paramTable">'
	for b = 0, blocks - 1 do
		out[#out + 1] = '<div class="paramTableBlock"><div class="paramTableRow paramTableHeader">' ..
			'<div class="paramTableRowTitle"></div>'
		for _, heading in ipairs(panel.columns) do
			out[#out + 1] = string.format('<div class="paramTableHeading" style="width: %ddp;">%s</div>', column,
				esc(heading))
		end
		out[#out + 1] = '</div>'

		for r = b * perBlock + 1, math.min(#panel.rows, (b + 1) * perBlock) do
			-- a row goes when the unit skips all of its cells, a cell keeps its place
			local row = panel.rows[r]
			out[#out + 1] = string.format('<div class="paramTableRow%s"%s><div class="paramTableRowTitle">%s</div>',
				r % 2 == 0 and " odd" or "", hiddenAttribute(row), esc(row.title))
			for _, cell in ipairs(row.cells) do
				out[#out + 1] = string.format('<div class="paramTableCell" style="width: %ddp;"%s>', column,
					skipAttribute("skipped", cell))
				if cell then
					control(out, info(cellName(cell)), column, true, d)
				end
				out[#out + 1] = '</div>'
			end
			out[#out + 1] = '</div>'
		end
		out[#out + 1] = '</div>'
	end
	out[#out + 1] = '</div>'
end

-- one row of vertical sliders
function PANELS.bank(out, panel)
	out[#out + 1] = '<div class="paramBankRow">'
	for c, cell in ipairs(panel.cells) do
		if cell then
			local name = cellName(cell)
			out[#out + 1] = string.format(
				'<div class="paramBankItem"%s><div class="paramBankLabel">%s</div>' ..
				'<input class="bankSlider juceSlider juceSliderV" type="range" orientation="vertical" param="%s"/>' ..
				'<div class="paramBankValue">%s</div></div>',
				skipAttribute("hidden", cell), esc(panel.columns[c]), name, textVariable(name))
		end
	end
	out[#out + 1] = '</div>'
end

-- a channel strip per row: its sends and pan as knobs, its level as a fader
function PANELS.mixer(out, panel)
	out[#out + 1] = '<div class="mixer">'
	for _, row in ipairs(panel.rows) do
		out[#out + 1] = string.format('<div class="mixStrip"><div class="mixTitle">%s</div><div class="mixBody">',
			esc(row.title))
		for c, cell in ipairs(row.cells) do
			if cell then
				local name = cellName(cell)
				local fader = panel.columns[c] == "Level"
				out[#out + 1] = string.format('<div class="%s"%s><div class="mixLabel">%s</div>',
					fader and "mixFaderItem" or "mixKnobItem", skipAttribute("hidden", cell), esc(panel.columns[c]))
				if fader then
					out[#out + 1] = string.format(
						'<input class="faderSlider juceSlider juceSliderV" type="range" orientation="vertical" param="%s"/>',
						name)
				else
					out[#out + 1] = string.format('<knob class="mixKnob" param="%s"/>', name)
				end
				out[#out + 1] = string.format('<div class="parameterValue mixValue">%s</div></div>', textVariable(name))
			end
		end
		out[#out + 1] = '</div></div>'
	end
	out[#out + 1] = '</div>'
end

-- ---- tabs and pages ----------------------------------------------------------------------------

-- A tab: its left segment is the section's effect on/off switch (a bit of IndvOnOff_Lo/Hi), lit and
-- fixed for a section that is always on. A section whose pages are all skipped loses its tab.
local function tabRml(out, index, tab)
	out[#out + 1] = string.format('<div id="sectionTab%d" class="sectionTab"%s onclick="ol3sSelectTab(%d)">', index,
		hiddenAttribute(tab), tab.section)
	if tab.switch then
		out[#out + 1] = string.format(
			'<button id="sectionPower%d" class="sectionPower juceButton" onclick="ol3sToggleStage(%d, event)">' ..
			'<div class="sectionLed"></div></button>', index, index)
	else
		out[#out + 1] = '<div class="sectionPower fixed"><div class="sectionLed"></div></div>'
	end
	out[#out + 1] = string.format('<div class="sectionLabel">%s</div></div>', esc(tab.title))
end

-- A page stacks bands, a band puts columns side by side, a column stacks panels.
local function pageRml(out, index, tab)
	local d = DENSITIES[tab.density]
	out[#out + 1] = string.format('<div id="sectionPage%d" class="sectionPage density%d">', index, tab.density)
	for _, band in ipairs(tab.bands) do
		out[#out + 1] = string.format('<div class="pageBand" style="width: %ddp;">', band.width)
		for _, column in ipairs(band.columns) do
			out[#out + 1] = string.format('<div class="pageColumn" style="width: %ddp;">', column.width)
			for p, panel in ipairs(column.panels) do
				-- the last panel of a column grows to the band's height
				out[#out + 1] = string.format('<div class="panel%s"%s style="width: %ddp;"><div class="panelTitle">%s</div>',
					p == #column.panels and " last" or "", hiddenAttribute(panel), column.width, esc(panel.title))
				PANELS[panel.kind](out, panel, d, column.slots, column.width)
				out[#out + 1] = '</div>'
			end
			out[#out + 1] = '</div>'
		end
		out[#out + 1] = '</div>'
	end
	out[#out + 1] = '</div>'
end

-- ---- state -------------------------------------------------------------------------------------

local ASSIGN = "assign"

local g_algorithm = nil
local g_tabs = {}			-- the current algorithm's, from the layout
local g_selected = nil		-- a section, or ASSIGN; kept across algorithm changes
local g_fillListeners = {}

local function element(id) return document:GetElementById(id) end

local function stageOn(tab)
	return not tab.switch or (params.get(tab.switch[1]) >> tab.switch[2]) & 1 == 1
end

local function updateFill(fill)
	local i = info(fill.name)
	local function position(value)
		return fill.thumb * 0.5 + (value - i.min) / math.max(i.max - i.min, 1) * (fill.track - fill.thumb)
	end
	local from, to = position(fill.center), position(params.get(fill.name))
	local e = element(fill.id)
	e.style.left = string.format("%fdp", math.min(from, to))
	e.style.width = string.format("%fdp", math.abs(to - from))
end

-- which tab is selected, which stages are on, and the selected tab's page
local function update()
	local assigns = g_selected == ASSIGN
	local current = nil
	for index, tab in ipairs(g_tabs) do
		if not current and tab.section == g_selected then
			current = index
		end
	end
	if not current and not assigns and #g_tabs > 0 then
		current = 1
		g_selected = g_tabs[1].section
	end

	for index, tab in ipairs(g_tabs) do
		local e = element("sectionTab" .. index)
		e:SetClass("stageOff", not stageOn(tab))
		e:SetClass("selected", index == current)
		if tab.switch then
			element("sectionPower" .. index):SetClass("on", stageOn(tab))
		end
		element("sectionPage" .. index):SetClass("hidden", index ~= current)
	end

	element("assignTab"):SetClass("selected", assigns)
	element("assignPage"):SetClass("hidden", not assigns)
	local grid = element("parameterGrid")
	grid:SetClass("hidden", assigns)
	grid:SetClass("stageOff", current ~= nil and not stageOn(g_tabs[current]))
end

local function build(algorithm)
	for _, id in ipairs(g_fillListeners) do
		params.removeListener(id)
	end
	g_fillListeners = {}
	g_fills = {}

	g_algorithm = algorithm
	g_tabs = ol3sLayout[algorithm] or {}

	local tabs, pages = {}, {}
	for index, tab in ipairs(g_tabs) do
		tabRml(tabs, index, tab)
		pageRml(pages, index, tab)
	end
	element("sectionTabs").inner_rml = table.concat(tabs)
	element("parameterGrid").inner_rml = table.concat(pages)

	for _, fill in ipairs(g_fills) do
		g_fillListeners[#g_fillListeners + 1] = params.onChange(fill.name, function() updateFill(fill) end)
		updateFill(fill)
	end
	update()
end

-- ---- events ------------------------------------------------------------------------------------

function ol3sSelectTab(section)
	g_selected = section
	update()
	element("editorContent").scroll_top = 0
end

-- the switch on a tab: one bit of IndvOnOff_Lo/Hi, which the unit applies like any other edit
function ol3sToggleStage(index, event)
	event:StopPropagation()
	local switch = g_tabs[index].switch
	params.set(switch[1], params.get(switch[1]) ~ (1 << switch[2]))
end

-- - / + next to a slider
function ol3sStep(name, delta)
	local i = info(name)
	params.set(name, math.min(math.max(params.get(name) + delta, i.min), i.max))
end

function ol3sInit()
	params.onChange("Algorithm", function(value)
		if value ~= g_algorithm then
			build(value)
		end
	end)
	params.onChange("IndvOnOff_Lo", update)
	params.onChange("IndvOnOff_Hi", update)
	build(params.get("Algorithm"))
end
