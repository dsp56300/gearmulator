-- jadeBeely editor: window size and navigation.
--
-- The EDITOR and BROWSER tabs get a taller window than MAIN: the tab group marks
-- the shown page with .tabpage-active and sends a bubbling tabchange event from
-- each page it shows or hides. Whether one of the two is shown is mirrored onto
-- the body as .tallMode; the RCSS gives that body a larger height and the editor
-- window resizes to it (fixed window mode, explicit body size).
--
-- Navigation clicks the tab buttons, so the tab groups stay the one place that
-- knows which page is shown: mode tab edmode0, PATCH view tabs edview0-3,
-- tone cards btTone0-3.

local function isActive(id)
	local e = document:GetElementById(id)
	return e ~= nil and e:IsClassSet("tabpage-active")
end

local function click(id)
	local e = document:GetElementById(id)
	if e then e:Click() end
end

-- the palette rows of the tone that the TONE view shows are highlighted
local function updatePaletteSelection()
	for n = 0, 3 do
		local sel = isActive("tonePage" .. n)
		local rows = document:QuerySelectorAll(".palRow" .. string.sub("ABCD", n + 1, n + 1))
		for i = 1, #rows do rows[i]:SetClass("sel", sel) end
	end
end

local function update()
	document:SetClass("tallMode", isActive("editorTab") or isActive("browserTab"))
	updatePaletteSelection()
end

-- mode: 0 PATCH; view: 0 COMMON, 1 TONE, 2 PALETTE, 3 EFFECTS
function beelyGoto(mode, view)
	click("edmode" .. mode)
	if view then click("edview" .. view) end
end

-- select a tone; withView also switches to the TONE view (the palette letters)
function beelySelectTone(n, withView)
	click("btTone" .. n)
	if withView then beelyGoto(0, 1) end
end

function beelyPaletteJump(id)
	local e = document:GetElementById(id)
	if e then e:ScrollIntoView(true) end
end

-- SHOW TONES: hide or show one tone's rows in every palette section
local g_shown = { true, true, true, true }
function beelyPaletteShow(n)
	g_shown[n + 1] = not g_shown[n + 1]
	local t = string.sub("ABCD", n + 1, n + 1)
	local rows = document:QuerySelectorAll(".palRow" .. t)
	for i = 1, #rows do rows[i]:SetClass("hide", not g_shown[n + 1]) end
	local chip = document:GetElementById("palShow" .. t)
	if chip then chip:SetClass("on", g_shown[n + 1]) end
end

document:AddEventListener("tabchange", function() update() end)
document:AddEventListener("load", function() update() end)
