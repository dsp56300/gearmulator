-- Program tables. Array indices start at one, pitches are absolute 1/128 semitones.
-- Only the skin owns the open sheet, selection, uncommitted drag and Cancel snapshot.
local OFF, PITCH, DRUMS = 0, 1, 2
local modes = {[OFF]="Off", "Pitch Table", "Drum Map"}
local notes = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}
local fields = {sound="drumSound", route="drumVoice", volume="drumVolume", pitch="drumPitch", pan="drumPan"}
local units = soniq.pitchUnits
local pitchCells, drumCells, piano = {}, {}, {}
local sounds, routes, masks
local revision, mode, pending, sheet
local input, initial, refreshing, lastClick
local selected, focus, anchor, octaves
local values, original, drag
local function el(id) return document:GetElementById(id) end
local function click(id, fn) el(id):AddEventListener("click", fn) end
local function clamp(v, low, high) return math.max(low, math.min(v, high)) end
local function round(v) return v < 0 and math.ceil(v - .5) or math.floor(v + .5) end
local function note(n) return notes[n % 12 + 1] .. (n // 12 - 1) end
local function pitchKey(i) return soniq.firstPitch + i - 1 end
local function drumKey(i) return soniq.firstDrum + i - 1 end
local function equal(i) return pitchKey(i) * units end
local function cents(i)
	local offset = values[i] - equal(i)
	return offset == 0 and "0" or string.format("%+.2f", offset * 100 / units)
end

local function position(cell, x, y)
	cell.style.left, cell.style.top = x .. "dp", y .. "dp"
end

local function pitchPosition(cell, i, offset)
	position(cell, (i-1) % 12 * 79, (i-1) // 12 * 43 + offset)
end

local function add(parent, classes, id)
	local cell = parent:AppendChild(document:CreateElement("div"))
	cell.class_name, cell.id = classes, id
	return cell
end

local function textNode(parent)
	return Element.As.ElementText(parent:AppendChild(document:CreateTextNode("")))
end

local function updatePitch(i)
	local c = pitchCells[i]
	local played = note((values[i] + units // 2) // units)
	local amount = cents(i)
	if c.played.text ~= played then c.played.text = played end
	if c.amount.text ~= amount then c.amount.text = amount end
end

local function updateDrum(i)
	local d, cell, key = values[i], drumCells[i], piano[i]
	local mask = masks[d.route + 1]
	for _, target in ipairs({cell, key}) do
		target:SetClass("romVoice", mask == nil)
		for v = 0, 3 do target:SetClass("route" .. v, mask == (1 << v)) end
	end
	cell:SetClass("mutedDrum", d.sound == 0)
	local name = i == #values and "C7+" or note(drumKey(i))
	local sound = sounds[d.sound + 1]:gsub("&", "&amp;"):gsub("<", "&lt;"):gsub(">", "&gt;")
	cell.inner_rml = "<span class='keyName'>" .. name .. "</span>" .. routes[d.route + 1]
		.. "<div class='keyData'>" .. sound .. "</div>"
end

local function refreshSelection()
	if sheet == PITCH then
		local count = 0
		for i, cell in ipairs(pitchCells) do
			if selected[i] then count = count + 1 end
			cell.root:SetClass("chosen", selected[i] == true)
			cell.root:SetClass("focusedKey", i == focus)
		end
		el("tableSelection").inner_rml = count .. " selected"
		el("selectAllPitch"):SetClass("clearSelection", count == #values)
		el("selectAllPitch"):SetAttribute("aria-label", count == #values and "Clear selection" or "Select all")
		el("allOctaves"):SetClass("lit", octaves)
	elseif sheet == DRUMS then
		for i, cell in ipairs(drumCells) do
			cell:SetClass("chosen", i == focus)
			cell:SetClass("focusedKey", i == focus)
			piano[i]:SetClass("chosen", i == focus)
		end
		refreshing = true
		for field, id in pairs(fields) do
			el(id):SetAttribute("value", values[focus][field] + (field == "pitch" and 16 or 0))
		end
		refreshing = false
	end
end

local function selectKey(i, extend, toggle)
	if sheet == PITCH then
		local enable = not toggle or not selected[i]
		if not extend then anchor = i end
		if not toggle then selected = {} end
		for j = math.min(i, anchor), math.max(i, anchor) do
			if octaves then
				for k = (j-1) % 12 + 1, #values, 12 do selected[k] = enable or nil end
			else
				selected[j] = enable or nil
			end
		end
		if not next(selected) then selected[i] = true end
		if not selected[i] then
			i = 1
			while not selected[i] do i = i + 1 end
		end
	end
	focus = i
	refreshSelection()
end

local function write()
	soniq.writeTable(revision, values)
end

local function setOffset(delta)
	for i in pairs(selected) do
		values[i] = clamp(equal(i) + delta, 0, soniq.maxPitch)
		updatePitch(i)
	end
	write()
end

local function finishEntry(commit)
	if not initial then return end
	local text = tostring(input:GetAttribute("value") or "")
	local changed = text ~= initial
	initial = nil
	input:Blur()
	input:SetClass("editing", false)
	if not commit or not changed or sheet ~= PITCH then return end
	text = text:match("^%s*(.-)%s*$"):gsub(",", ".")
	local n = text:match("^[+-]?%d*%.?%d*$") and tonumber(text)
	if n then setOffset(round(clamp(n, -12800, 12800) * units / 100)) end
end

local function beginEntry()
	initial = cents(focus)
	pitchPosition(input, focus, 19)
	input:SetClass("editing", true)
	input:SetAttribute("value", initial)
	soniq.selectText("pitchCents")
end

local function bindPitch(cell, i)
	cell:AddEventListener("mousedown", function(e)
		local p = e.parameters
		if (p.button or 0) ~= 0 then return end
		finishEntry(true)
		local extend = (p.shift_key or 0) ~= 0
		local toggle = (p.ctrl_key or 0) ~= 0 or (p.meta_key or 0) ~= 0
		-- Ctrl-click toggles a key even on hosts that use it for the plugin menu.
		if toggle then e:StopPropagation() end
		if extend or toggle or not selected[i] then
			selectKey(i, extend, toggle)
		else
			anchor, focus = i, i
			refreshSelection()
		end
		drag = {y=p.mouse_y, skip=extend or toggle, start={}}
		for j in pairs(selected) do drag.start[j] = values[j] end
		soniq.audition(pitchKey(i))
	end)
	cell:AddEventListener("drag", function(e)
		if not drag or drag.skip then return end
		local delta = round((drag.y - e.parameters.mouse_y) / document.context.dp_ratio)
		if not drag.moved and delta == 0 then return end
		drag.moved, lastClick = true, nil
		for j, start in pairs(drag.start) do
			local v = clamp(start + delta, 0, soniq.maxPitch)
			if values[j] ~= v then
				values[j] = v
				updatePitch(j)
			end
		end
	end)
	cell:AddEventListener("dragend", function()
		if drag and drag.moved then write() end
		drag = nil
	end)
	-- The second press may still become a drag. Wait for release to reset.
	cell:AddEventListener("dblclick", function()
		if drag then drag.double = lastClick == i end
	end)
	cell:AddEventListener("click", function()
		if not drag or drag.moved or drag.skip then return end
		lastClick = i
		if drag.double then setOffset(0) else beginEntry() end
		drag = nil
	end)
end

local function createPitchGrid()
	local grid = el("pitchGrid")
	for i = 1, #values do
		local name = note(pitchKey(i))
		local cell = add(grid, "tableCell pitchCell", "pitchKey" .. pitchKey(i))
		pitchPosition(cell, i, 0)
		cell:SetClass("sharp", name:find("#") ~= nil)
		cell.inner_rml = "<span class='keyName'>" .. name .. "</span>"
		local played = textNode(cell)
		local amount = cell:AppendChild(document:CreateElement("div"))
		amount:SetClass("keyData", true)
		pitchCells[i] = {root=cell, played=played, amount=textNode(amount)}
		bindPitch(cell, i)
	end
end

local function createDrumGrid()
	local grid, keyboard, white = el("drumGrid"), el("drumKeys"), 0
	for i = 1, #values do
		local n = drumKey(i)
		local black = note(n):find("#") ~= nil
		local cell = add(grid, "tableCell drumCell", "drumKey" .. n)
		position(cell, (i-1) % 9 * 105, (i-1) // 9 * 42)
		cell:SetClass("sharp", black)
		local key = add(keyboard, black and "piano black" or "piano white", "piano" .. n)
		if i == #values then
			key.class_name = "piano tail"
			position(key, 893, 0)
			key.inner_rml = "C7+"
		else
			position(key, white * 24 - (black and 7 or 0), 0)
			if not black then white = white + 1 end
			if n % 12 == 0 then key.inner_rml = note(n) end
		end
		local function press(e)
			if (e.parameters.button or 0) ~= 0 then return end
			selectKey(i)
			if not document:IsClassSet("noDrumWave") then soniq.audition(n) end
		end
		cell:AddEventListener("mousedown", press)
		key:AddEventListener("mousedown", press)
		drumCells[i], piano[i] = cell, key
	end
end

local function close()
	soniq.followKeys(false)
	soniq.audition()
	pending, sheet, drag, lastClick = nil, nil, nil, nil
	finishEntry(false)
	el("modeSheet"):SetClass("shown", false)
	el("tableSheet"):SetClass("shown", false)
end

local function routeNames()
	local names = {}
	for i, mask in ipairs(masks) do
		local parts = {}
		for v = 0, 3 do
			if mask & (1 << v) ~= 0 then parts[#parts+1] = v + 1 end
		end
		names[i] = #parts > 0 and "D" .. table.concat(parts, "+") or "Off"
	end
	for i = 1, 4 do names[#names+1] = "ROM " .. i end
	return names
end

local function open()
	if mode == OFF then return end
	sheet, octaves = mode, false
	soniq.followKeys(true)
	if sheet == PITCH then
		original, values = soniq.pitches(), soniq.pitches()
		if not pitchCells[1] then createPitchGrid() end
		for i = 1, #values do updatePitch(i) end
		focus = 60 - soniq.firstPitch + 1
	else
		original = soniq.drums()
		values, masks = soniq.drums()
		routes = routeNames()
		refreshing = true
		controls.options("drumVoice", routes)
		refreshing = false
		if not drumCells[1] then createDrumGrid() end
		for i = 1, #values do updateDrum(i) end
		local _, _, _, _, last = soniq.state()
		focus = last < 0 and 2 or clamp(last - soniq.firstDrum + 1, 1, #values)
	end
	anchor, selected = focus, {[focus]=true}
	el("tableTitle").inner_rml = sheet == PITCH and "Custom Pitch Table" or "Drum Map"
	el("tableSheet"):SetClass("shown", true)
	refreshSelection()
end

local function requestMode(nextMode)
	if nextMode == mode then open(); return end
	pending = nextMode
	local target, old = modes[nextMode], modes[mode]
	local title = mode == OFF and "Replace voices 5 + 6 with " .. target .. "?"
		or nextMode == OFF and "Remove " .. old .. "?" or "Replace " .. old .. " with " .. target .. "?"
	local message = mode == OFF and "This permanently replaces voices 5 and 6. " or "The current " .. old .. " will be lost. "
	if nextMode == DRUMS then
		message = message .. "Voices 1–4 will use the factory drum map."
	elseif nextMode == PITCH then
		message = message .. "The new table starts in equal temperament."
	else
		message = message .. "Voices 5 and 6 will be initialized. Their old sound cannot be restored."
	end
	if mode == DRUMS then message = message .. " Voices 1–4 will return to the default wave." end
	if nextMode == DRUMS and document:IsClassSet("noDrumWave") then
		message = message .. " This ROM lacks the drum-map wave. Use an SD-1 ROM for playback."
	end
	el("modeTitle").inner_rml, el("modeMessage").inner_rml = title, message
	el("confirmMode"):SetClass("removeTable", nextMode == OFF)
	el("confirmMode"):SetAttribute("aria-label", nextMode == OFF and "Remove" or "Replace")
	el("modeSheet"):SetClass("shown", true)
end

local function tuning(id, root)
	values = soniq.pitches(id, root)
	for i = 1, #values do updatePitch(i) end
	write()
end

local function choice(id) return math.tointeger(el(id):GetAttribute("value") or 0) end

function setupProgramTables()
	for i = OFF, DRUMS do click("programMode"..i, function() requestMode(i) end) end
	click("cancelMode", close)
	click("confirmMode", function()
		local nextMode = pending
		close()
		if nextMode then soniq.switchMode(revision, nextMode, true) end
	end)
	for _, id in ipairs({"editDrums", "editProgramTable", "tableTab"}) do click(id, open) end
	click("applyTable", function() finishEntry(true); close() end)
	click("cancelTable", function()
		if sheet then soniq.writeTable(revision, original) end
		close()
	end)

	controls.options("temperament", {"Equal temperament", "Just intonation", "Pythagorean",
		"Quarter-comma meantone", "Werckmeister III", "All C4"})
	controls.options("tonic", notes)
	el("temperament"):SetAttribute("value", 0)
	el("tonic"):SetAttribute("value", 0)
	click("loadTuning", function() tuning(choice("temperament"), choice("tonic")) end)
	click("equalPitch", function() tuning(0, 0) end)
	click("allOctaves", function() octaves = not octaves; selectKey(focus) end)
	click("selectAllPitch", function()
		for i = 1, #values do
			if not selected[i] then
				for j = 1, #values do selected[j] = true end
				refreshSelection()
				return
			end
		end
		selectKey(focus)
	end)
	input = el("pitchCents")
	input:AddEventListener("blur", function() finishEntry(true) end)
	input:AddEventListener("keydown", function(e)
		local keys, k = rmlui.key_identifier, e.parameters.key_identifier
		if k == keys.ESCAPE or k == keys.RETURN or k == keys.NUMPADENTER then
			e:StopPropagation()
			finishEntry(k ~= keys.ESCAPE)
		end
	end)

	local volumes, pitches = {}, {}
	for i = 0, 15 do volumes[i+1] = tostring(i) end
	for i = -16, 15 do pitches[i+17] = i > 0 and "+" .. i or tostring(i) end
	sounds = soniq.drumSounds()
	controls.options("drumSound", sounds)
	controls.options("drumVolume", volumes)
	controls.options("drumPitch", pitches)
	controls.options("drumPan", {"VOICE","L3","L2","L1","CENTER","R1","R2","R3"})
	for field, id in pairs(fields) do
		el(id):AddEventListener("change", function()
			if refreshing or sheet ~= DRUMS then return end
			values[focus][field] = choice(id) - (field == "pitch" and 16 or 0)
			write()
			updateDrum(focus)
		end)
	end
	click("resetMap", function()
		values = soniq.drums(true)
		write()
		for i = 1, #values do updateDrum(i) end
		refreshSelection()
	end)
end

function programTablesLoaded(version, current)
	close()
	revision, mode = version, current
	document:SetClass("hasTable", mode ~= OFF)
	document:SetClass("pitchMode", mode == PITCH)
	document:SetClass("drumMode", mode == DRUMS)
	for i = OFF, DRUMS do el("programMode"..i):SetClass("lit", i == mode) end
	el("editProgramTable"):SetAttribute("aria-label", "Edit " .. modes[mode])
	el("tableTab"):SetAttribute("aria-label", "Edit " .. modes[mode])
end

function programTableNote(n)
	if not sheet or (drag and drag.moved) then return end
	finishEntry(true)
	local first = sheet == PITCH and soniq.firstPitch or soniq.firstDrum
	selectKey(clamp(n - first + 1, 1, #values))
end
