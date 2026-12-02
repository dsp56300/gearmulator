-- jadeBeely editor: hover tips.
--
-- An element with a "tip" attribute explains itself in #hoverTip while the
-- pointer is over it: why a control is read-only or disabled, where its value is
-- set. "tip-img" adds a picture above the text, or shows it alone (the velocity
-- curves). Scripts may change or clear the attributes at any time (an empty tip
-- shows nothing); they are read again on every hover.

local function absPos(e)
	local x, y, n, d = 0, 0, e, 0
	while n and d < 40 do
		x = x + (n.offset_left or 0); y = y + (n.offset_top or 0)
		n = n.offset_parent; d = d + 1
	end
	return x, y
end

local function tipOwner(el)
	local d = 0
	while el and d < 12 do
		local t = el:GetAttribute("tip")
		local img = el:GetAttribute("tip-img")
		if t or (img and img ~= "") then return el, t or "" end
		el = el.parent_node; d = d + 1
	end
	return nil, nil
end

-- the element whose tip shows; it also carries "tip-active", because two Lua
-- handles of one element do not compare equal
local g_owner = nil

local function hide()
	if g_owner then g_owner:RemoveAttribute("tip-active") end
	g_owner = nil
	local tip = document:GetElementById("hoverTip")
	if tip then tip:SetClass("on", false) end
end

local function show(owner, text)
	local tip = document:GetElementById("hoverTip")
	if not tip then return end
	if g_owner then g_owner:RemoveAttribute("tip-active") end
	g_owner = owner
	owner:SetAttribute("tip-active", "1")
	local img = owner:GetAttribute("tip-img")
	local hasImg = img and img ~= ""
	if hasImg then text = '<img class="tipImg" src="' .. img .. '"/>' .. text end
	tip.inner_rml = text
	tip:SetClass("imgOnly", hasImg and text == '<img class="tipImg" src="' .. img .. '"/>')
	tip:SetClass("on", true)

	-- centred under the element, or above it in the lower half of the editor
	-- (.above moves it up by its own height: the new content is not laid out
	-- yet, its size is not known here)
	local root = tip.parent_node
	local rx, ry = 0, 0
	if root then rx, ry = absPos(root) end
	local x, y = absPos(owner)
	local halfW = (tip.offset_width or 0) / 2
	local left = x - rx + (owner.offset_width or 0) / 2
	left = math.max(halfW, math.min(left, (root and root.offset_width or 0) - halfW))
	local above = y - ry > (root and root.offset_height or 0) / 2
	tip:SetClass("above", above)
	local top = above and (y - ry - 6) or (y - ry + (owner.offset_height or 0) + 6)
	tip.style.left = string.format("%dpx", math.floor(left))
	tip.style.top = string.format("%dpx", math.floor(top))
end

document:AddEventListener("load", function()
	document:AddEventListener("mouseover", function(ev)
		local owner, text = tipOwner(ev.target_element)
		local img = owner and owner:GetAttribute("tip-img")
		if not owner or (text == "" and not (img and img ~= "")) then
			-- entering an element also sends mouseover to its newly hovered
			-- ancestors, in either order: they do not end the tip of an element
			-- still under the pointer
			if g_owner and g_owner:IsPseudoClassSet("hover") then return end
			hide()
			return
		end
		if not owner:GetAttribute("tip-active") then show(owner, text) end
	end)
	-- leaving the element for an ancestor that was already hovered sends no
	-- mouseover: its own mouseout ends the tip
	document:AddEventListener("mouseout", function(ev)
		local t = ev.target_element
		if t and t:GetAttribute("tip-active") then hide() end
	end)
	document:AddEventListener("mousedown", function() hide() end)
end)
