-- Settings: places of windows, opened from the page Multitasking

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

-- Which part of the screen it is: x, y, width and height from 0 to 1
local GROUPS = {
	{ "Halves", {
		{ "left_half", 0, 0, 1 / 2, 1 }, { "right_half", 1 / 2, 0, 1 / 2, 1 },
		{ "top_half", 0, 0, 1, 1 / 2 }, { "bottom_half", 0, 1 / 2, 1, 1 / 2 } } },
	{ "Quarters", {
		{ "top_left", 0, 0, 1 / 2, 1 / 2 },
		{ "top_right", 1 / 2, 0, 1 / 2, 1 / 2 },
		{ "bottom_left", 0, 1 / 2, 1 / 2, 1 / 2 },
		{ "bottom_right", 1 / 2, 1 / 2, 1 / 2, 1 / 2 } } },
	{ "Thirds", {
		{ "first_third", 0, 0, 1 / 3, 1 },
		{ "center_third", 1 / 3, 0, 1 / 3, 1 },
		{ "last_third", 2 / 3, 0, 1 / 3, 1 },
		{ "first_two_thirds", 0, 0, 2 / 3, 1 },
		{ "last_two_thirds", 1 / 3, 0, 2 / 3, 1 } } },
	{ "Size", {
		{ "maximize", 0, 0, 1, 1 },
		{ "almost_maximize", 0.1, 0.1, 0.8, 0.8 },
		{ "maximize_height", 0.3, 0, 0.4, 1 },
		{ "larger", 0.15, 0.15, 0.7, 0.7 },
		{ "smaller", 0.3, 0.3, 0.4, 0.4 },
		{ "center", 0.25, 0.25, 0.5, 0.5 },
		{ "restore" } } }
}

-- Shortcuts which the system has at first
local USUAL = { left_half = "Left", right_half = "Right", top_half = "Up",
	bottom_half = "Down", top_left = "U", top_right = "I", bottom_left = "J",
	bottom_right = "K", first_third = "A", center_third = "S",
	last_third = "D", first_two_thirds = "Q", last_two_thirds = "E",
	maximize = "Enter", almost_maximize = false, maximize_height = "Shift+Up",
	larger = "=", smaller = "-", center = "C", restore = "Backspace" }

local function picture(place)
	return function(g, x, y, w, h, color)
		g:frame(x, y, w, h, 3, color, 1.2)
		if place[2] then
			local iw, ih = w - 6, h - 6
			g:box(x + 3 + place[2] * iw, y + 3 + place[3] * ih,
				math.max(place[4] * iw - 1, 2),
				math.max(place[5] * ih - 1, 2), 1, color)
		else
			g:icon("undo", x + (w - 12) // 2, y + (h - 12) // 2, 12, color)
		end
	end
end

return { name = "Window Snapping", live = true, build = function(p)
	p:group("Snapping", "Place windows to halves, quarters and thirds of the " ..
		"screen.")
	p:setting("windows.snap")
	p:setting("windows.gap")

	p:group("Shortcuts", "Click a shortcut and press new keys, with Ctrl or " ..
		"Alt. Backspace alone removes it, Escape keeps the old one.")
	p:setting("windows.shortcuts")
	p:setting("windows.cycle")
	for _, group in ipairs(GROUPS) do
		p:group(group[1])
		for _, place in ipairs(group[2]) do
			local key = "windows." .. place[1]
			local row = settings.describe(key)
			p:shortcut { title = row.name, picture = picture(place),
				value = settings.get(key) or "",
				disabled = not settings.get("windows.shortcuts"),
				-- The display server has to let keys through meanwhile
				on_record = function(on)
					settings.set("windows.pause", on)
				end,
				on_change = function(new)
					return try(settings.set(key, new))
				end }
		end
	end

	p:group()
	p:button { title = "Usual shortcuts", button = "Restore",
		text = "Forget all changes of shortcuts", on_click = function()
			for name, keys in pairs(USUAL) do
				settings.set("windows." .. name,
					keys and "Ctrl+Alt+" .. keys or "")
			end
		end }
end }
