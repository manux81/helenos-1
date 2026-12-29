-- Settings: theme and accent color, the same for all windows

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

local C = ui.colors
local ACCENTS = { { "Usual", "" }, { "Orange", "#e8833a" }, { "Red", "#e0565b" },
	{ "Pink", "#db6fa8" }, { "Violet", "#9a7fe8" }, { "Blue", "#4c8fe8" },
	{ "Teal", "#2fa8a0" }, { "Green", "#4aa85a" } }

-- Small picture of a window in the theme
local function draw_sample(g, x, y, w, h, light, selected)
	local face = light and 0xf1f4f9 or 0x0f1927
	local line = light and 0xb4c0cf or 0x3c4f69
	g:box(x, y, w, h, 10, light and 0xc9d6e6 or 0x1c2b40)
	g:box(x + 24, y + 18, w - 58, h - 36, 6, face)
	g:box(x + 24, y + 18, w - 58, 16, 6, light and 0xdfe6ef or 0x17263a)
	g:circle(x + w - 44, y + 26, 4, light and 0x98a5b7 or 0x5d6b81)
	for i = 1, 3 do
		g:box(x + 36, y + 30 + i * 14, (w - 90) * (1 - i * 0.2), 6, 3, line)
	end
	g:box(x + w - 82, y + h - 38, 38, 12, 4, C.accent)
	g:frame(x, y, w, h, 10, selected and C.accent or C.button_border,
		selected and 2.5 or 1)
	local name = light and "Light" or "Dark"
	g:text(x + (w - ui.text_width(name, 14)) // 2, y + h + 10, name,
		selected and C.text or C.dim, 14)
end

return { name = "Appearance", icon = "palette", live = true,
	keywords = "theme style dark light color accent",
	build = function(p)
		local theme = settings.get("appearance.theme")
		local accent = settings.get("appearance.accent") or ""

		p:group("Style")
		p:custom { title = "Theme", height = 192, draw = function(g, w)
			local size = math.min((w - 72) // 2, 230)
			local x = w // 2 - size - 12
			draw_sample(g, x, 18, size, 126, true, theme == "light")
			draw_sample(g, x + size + 24, 18, size, 126, false,
				theme == "dark")
		end, on_press = function(x, _, w)
			try(settings.set("appearance.theme", x < w // 2 and "light" or
				"dark"))
		end }

		p:group("Accent Color")
		p:custom { title = "Accent color", height = 88, draw = function(g, w)
			local step = w // #ACCENTS
			for i, a in ipairs(ACCENTS) do
				local x = (i - 1) * step + step // 2
				local color = tonumber(a[2]:sub(2), 16) or
					(ui.theme.light and 0xb8720b or 0xf0b95b)
				g:circle(x, 34, 14, color)
				if a[2] == accent then g:circle(x, 34, 18, C.text, 2) end
				g:text(x - ui.text_width(a[1], 12) // 2, 60, a[1],
					a[2] == accent and C.text or C.dim, 12)
			end
		end, on_press = function(x, _, w)
			local a = ACCENTS[x // (w // #ACCENTS) + 1]
			if a then try(settings.set("appearance.accent", a[2])) end
		end }
		p:setting("appearance.accent", { title = "Other color",
			question = "Color like #4c8fe8:" })
	end }
