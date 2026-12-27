-- System Settings: appearance of the desktop, programs which start with it
-- and its widgets

local ui = require "ui"
local desktop = require "helenos.desktop"

local C = ui.colors
local side = 190
local pages = {}

local win = ui.window { title = "Settings", icon = "config",
	width = 760, height = 500, resizable = true }

local menu = win:list { x = 14, y = 14, w = side - 24, h = -14, row = 34,
	items = {} }

local function add_page(name, icon, page)
	menu.items[#menu.items + 1] = { text = name, icon = icon }
	pages[#pages + 1] = page
	page.controls = page.controls or {}
	page.name = name
	return page
end

-- Show only controls of one page
local function show_page(i)
	for n, page in ipairs(pages) do
		for _, control in ipairs(page.controls) do
			control.hidden = n ~= i
		end
	end
	menu.selected = i
	if pages[i].update then pages[i].update() end
end

menu.on_select = function(_, i) show_page(i) end

win.on_draw = function(g, w, h)
	local page = pages[menu.selected]
	if not page then return end
	g:text(side + 6, 16, page.name, C.text, 20)
	if page.draw then page.draw(g, side + 6, w, h) end
end

local function failed(text, reason)
	ui.message("Settings", text .. (reason and "\n" .. reason or ""))
end

-- Appearance ------------------------------------------------------------------

local accents = {
	{ "Usual", nil }, { "Orange", 0xe8833a }, { "Red", 0xe0565b },
	{ "Pink", 0xdb6fa8 }, { "Violet", 0x9a7fe8 }, { "Blue", 0x4c8fe8 },
	{ "Teal", 0x2fa8a0 }, { "Green", 0x4aa85a }
}

local appearance = add_page("Appearance", "image", {})

local function set_theme(name, accent)
	local ok, reason = desktop.set_theme(name, accent)
	if not ok then
		failed("The theme is used now, but it was not saved.", reason)
	end
end

-- Small picture of a window in the theme
local function draw_sample(g, w, h, light)
	local selected = ui.theme.light == light
	local back = light and 0xc9d6e6 or 0x1c2b40
	local face = light and 0xf1f4f9 or 0x0f1927
	local title = light and 0xdfe6ef or 0x17263a
	local line = light and 0xb4c0cf or 0x3c4f69
	g:box(1, 1, w - 2, h - 34, 10, back)
	g:box(26, 20, w - 60, h - 66, 6, face)
	g:box(26, 20, w - 60, 18, 6, title)
	g:circle(w - 46, 29, 4, light and 0x98a5b7 or 0x5d6b81)
	for i = 1, 3 do
		g:box(38, 36 + i * 15, (w - 90) * (1 - i * 0.2), 6, 3, line)
	end
	g:box(w - 84, h - 66, 38, 13, 4, C.accent)
	g:frame(1, 1, w - 2, h - 34, 10, selected and C.accent or C.button_border,
		selected and 2.5 or 1)
	g:text(0, h - 26, light and "Light" or "Dark",
		selected and C.text or C.dim, 14)
end

local function sample(x, light)
	return win:canvas { x = x, y = 86, w = 214, h = 164,
		on_draw = function(g, w, h) draw_sample(g, w, h, light) end,
		on_mouse = function(e)
			if e.kind == "down" then
				set_theme(light and "light" or "dark", desktop.accent())
			end
		end }
end

local swatches = win:canvas { x = side + 6, y = 296, w = 8 * 58, h = 64,
	on_draw = function(g)
		local now = desktop.accent()
		for i, accent in ipairs(accents) do
			local x = (i - 1) * 58 + 24
			local color = accent[2] or (ui.theme.light and 0xb8720b or
				0xf0b95b)
			g:circle(x, 20, 13, color)
			if accent[2] == now then
				g:circle(x, 20, 17, C.text, 2)
			end
			local size = ui.text_width(accent[1], 12)
			g:text(x - size // 2, 42, accent[1], accent[2] == now and C.text or
				C.dim, 12)
		end
	end,
	on_mouse = function(e)
		local accent = accents[e.x // 58 + 1]
		if e.kind == "down" and accent then
			set_theme(ui.theme.name, accent[2])
		end
	end }

appearance.controls = { sample(side + 6, false), sample(side + 240, true),
	swatches }

function appearance.draw(g, x)
	g:text(x, 56, "Theme", C.dim, 14)
	g:text(x, 266, "Accent color", C.dim, 14)
	g:text(x, 382, "All windows change at once, applications made by agents too.",
		C.dim, 13)
end

-- Screens ---------------------------------------------------------------------

local screens = add_page("Screens and seats", "screen", {})

screens.controls = {
	win:button { x = side + 6, y = 100, w = 220, text = "Configure Seats...",
		on_click = function()
			ui.run_program("/app/display-cfg")
		end }
}

function screens.draw(g, x)
	g:text(x, 60, "Which keyboards and mice belong together.", C.dim, 14)
end

--------------------------------------------------------------------------------

show_page(1)
if arg[1] then
	for i, page in ipairs(pages) do
		if page.name:lower():find(arg[1]:lower(), 1, true) then show_page(i) end
	end
end
ui.run()
