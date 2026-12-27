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

-- Applications -----------------------------------------------------------------

-- Installed applications and widgets of the system: { name, icon, path, widget }
local function find_apps()
	local res = {}
	local function add_dir(dir, system)
		for _, f in ipairs(dir and ui.list_dir(dir) or {}) do
			local path = dir .. "/" .. f.name
			local file = f.name:find("%.lua$") and io.open(path)
			if file then
				local text = file:read("a") or ""
				file:close()
				local head = text:match("^[^\n]*")
				res[#res + 1] = { path = path, system = system,
					name = head:match("App: ([^,%]]-) *[,%]]") or
						f.name:gsub("%.lua$", ""),
					icon = head:match("Icon: ([%w%-]+)") or
						"applications-generic",
					widget = text:find("mode%s*=%s*[\"']widget[\"']") ~= nil }
			end
		end
	end
	add_dir("/usr/share/lua/widgets", true)
	add_dir(ui.apps_dir())
	table.sort(res, function(a, b)
		return a.name:lower() < b.name:lower()
	end)
	return res
end

local programs = {
	{ name = "File Browser", icon = "folder", path = "/app/toaru/file-browser" },
	{ name = "Terminal", icon = "utilities-terminal", path = "/app/terminal" },
	{ name = "Task Manager", icon = "system-monitor", path = "/app/taskmgr" },
	{ name = "Preview", icon = "image", path = "/app/preview" },
	{ name = "Calculator", icon = "calculator", path = "/app/calculator" },
	{ name = "Lua Editor", icon = "code", path = "/usr/share/lua/editor.lua" },
	{ name = "IPC Inspector", icon = "ipc", path = "/usr/share/lua/ipc.lua" }
}

local entries = {} -- applications which can start with the desktop

local function load_entries()
	local message
	entries, message = desktop.startup_list()
	if not entries then
		entries = {}
		return message
	end
end

local function find_entry(path)
	for i, e in ipairs(entries) do
		if e.path == path then return e, i end
	end
end

local function save_entry(entry)
	local ok, reason = desktop.startup_set(entry)
	if not ok then failed("It was not saved.", reason) end
	load_entries()
	return ok
end

-- Widgets ---------------------------------------------------------------------

local widgets = add_page("Widgets", "widgets", {})
local widget_apps = {}

local widget_list = win:list { x = side + 6, y = 86, w = -16, h = -66, row = 34 }
local widget_button = win:button { x = side + 6, y = -48, w = 170,
	primary = true }
local arrange_button = win:button { x = side + 186, y = -48, w = 160,
	on_click = function() desktop.arrange(not desktop.arrange()) end }

local function show_widget_button()
	local app = widget_apps[widget_list.selected]
	local entry = app and find_entry(app.path)
	widget_button.disabled = not app
	widget_button.text = entry and entry.enabled and "Remove from Desktop" or
		"Add to Desktop"
	arrange_button.text = desktop.arrange() and "Done Arranging" or
		"Arrange Widgets"
end

function widgets.update()
	load_entries()
	widget_apps = {}
	widget_list.items = {}
	for _, app in ipairs(find_apps()) do
		if app.widget then
			local entry = find_entry(app.path)
			widget_apps[#widget_apps + 1] = app
			widget_list.items[#widget_apps] = { icon = app.icon,
				text = app.name .. (entry and entry.enabled and
					"  -  on the desktop" or "") }
		end
	end
	widget_list.selected = widget_list.selected or widget_apps[1] and 1
	show_widget_button()
end

local function toggle_widget()
	local app = widget_apps[widget_list.selected]
	if not app then return end
	local entry = find_entry(app.path)
	if entry and entry.enabled then
		desktop.startup_remove(app.path)
		ui.end_widget(app.path)
	elseif save_entry { path = app.path, name = app.name, mode = "widget",
	    enabled = true, delay = 0 } then
		ui.run_program('/app/lua -g -w "' .. app.path .. '"')
	end
	widgets.update()
end

widget_button.on_click = toggle_widget
widget_list.on_select = show_widget_button
widget_list.on_open = toggle_widget
widgets.controls = { widget_list, widget_button, arrange_button }

function widgets.draw(g, x)
	g:text(x, 56, "They lie on the desktop below all windows. Agents can make " ..
		"more of them.", C.dim, 13)
end

-- Startup ---------------------------------------------------------------------

local startup = add_page("Startup", "power", {})
local MODES = { "normal", "minimized", "widget" }
local current -- the selected entry

local entry_list = win:list { x = side + 6, y = 86, w = 250, h = -66, row = 34,
	color = nil }
local right = side + 276

local enabled = win:check { x = right, y = 122, w = -14,
	text = "Start with the desktop" }
local mode_buttons = {}
for i, name in ipairs { "Normal", "Minimized", "Widget" } do
	mode_buttons[i] = win:button { x = right + (i - 1) * 90, y = 190, w = 86,
		text = name, on_click = function()
			current.mode = MODES[i]
			save_entry(current)
			startup.update()
		end }
end
local delay = win:slider { x = right, y = 262, w = 180, min = 0, max = 60,
	step = 1 }
local restore = win:check { x = right, y = 300, w = -14,
	text = "Put its window where it was" }
local allow = win:button { x = right, y = 344, w = 110, text = "Allow",
	primary = true }
local deny = win:button { x = right + 120, y = 344, w = 110, text = "Not Now" }
local add_button = win:button { x = side + 6, y = -48, w = 120, text = "Add..." }
local remove = win:button { x = side + 136, y = -48, w = 120, text = "Remove" }

local details = { enabled, mode_buttons[1], mode_buttons[2], mode_buttons[3],
	delay, restore, allow, deny }

local function show_entry()
	current = entries[entry_list.selected]
	local visible = menu.selected and pages[menu.selected] == startup
	for _, control in ipairs(details) do
		control.hidden = not visible or not current
	end
	remove.disabled = not current
	if not current then return end
	enabled.checked = current.enabled
	delay.value = math.min(current.delay, 60)
	restore.checked = current.restore
	restore.disabled = current.mode == "widget"
	local lua = current.path:find("%.lua$") ~= nil
	for i, button in ipairs(mode_buttons) do
		button.primary = current.mode == MODES[i]
		button.disabled = MODES[i] == "widget" and not lua
	end
	allow.hidden = not visible or not current.requested
	deny.hidden = allow.hidden
	enabled.hidden = not visible or current.requested
end

function startup.update()
	local path = current and current.path
	startup.message = load_entries()
	local icons = {}
	for _, app in ipairs(find_apps()) do icons[app.path] = app.icon end
	for _, app in ipairs(programs) do icons[app.path] = app.icon end
	entry_list.items = {}
	entry_list.selected = entries[1] and 1 or nil
	for i, e in ipairs(entries) do
		entry_list.items[i] = { text = e.name ~= "" and e.name or e.path,
			icon = icons[e.path] or "applications-generic",
			color = e.requested and C.accent or e.failing and C.bad or
				not e.enabled and C.dim or nil }
		if e.path == path then entry_list.selected = i end
	end
	show_entry()
end

entry_list.on_select = show_entry

function enabled:on_change(checked)
	current.enabled = checked
	save_entry(current)
	startup.update()
end

function restore:on_change(checked)
	current.restore = checked
	save_entry(current)
end

local save_delay
function delay:on_change(value)
	local entry = current
	entry.delay = math.tointeger(value) or math.floor(value)
	if save_delay then save_delay:stop() end
	save_delay = ui.after(0.6, function() save_entry(entry) end)
end

local function answer(yes)
	current.requested = false
	current.enabled = yes
	save_entry(current)
	startup.update()
end

allow.on_click = function() answer(true) end
deny.on_click = function() answer(false) end

remove.on_click = function()
	if current.mode == "widget" then ui.end_widget(current.path) end
	local ok, reason = desktop.startup_remove(current.path)
	if not ok then failed("It was not removed.", reason) end
	startup.update()
end

add_button.on_click = function()
	local apps = {}
	for _, app in ipairs(find_apps()) do apps[#apps + 1] = app end
	for _, app in ipairs(programs) do apps[#apps + 1] = app end
	local w = ui.window { title = "Add Startup Application", width = 340,
		height = 400, icon = "power" }
	local list = w:list { x = 14, y = 14, w = -14, h = -60, row = 32 }
	for i, app in ipairs(apps) do
		list.items[i] = { text = app.name, icon = app.icon }
	end
	local function add()
		local app = apps[list.selected]
		if not app then return end
		w:close()
		if find_entry(app.path) then
			current = find_entry(app.path)
		elseif save_entry { path = app.path, name = app.name, enabled = true,
		    mode = app.widget and "widget" or "normal", delay = 0,
		    restore = not app.widget } then
			current = find_entry(app.path)
		end
		startup.update()
	end
	list.on_open = add
	w:button { x = -114, y = -44, w = 100, text = "Add", primary = true,
		on_click = add }
end

startup.controls = { entry_list, add_button, remove,
	table.unpack(details) }

function startup.draw(g, x, w, h)
	g:text(x, 56, startup.safe and "Nothing was started this time, because " ..
		"the system did not survive the last starts." or
		"These applications start by themselves when the desktop is ready.",
		startup.safe and C.bad or C.dim, 13)
	if not current then
		g:text(right, 96, startup.message or "There is nothing yet.", C.dim, 14)
		return
	end
	g:text(right, 92, current.name ~= "" and current.name or current.path,
		C.text, 16, "sans", w - right - 14)
	if current.requested then
		g:text(right, 122, "It asks for your permission.", C.accent, 14)
	end
	g:text(right, 166, "How it opens", C.dim, 13)
	g:text(right, 236, "Wait before it", C.dim, 13)
	g:text(right + 192, 260, current.delay .. " s", C.text, 14)
	if current.requested then
		if current.reason ~= "" then
			g:text(right, 386, current.reason, C.dim, 13, "sans",
				w - right - 14)
		end
	elseif current.failing then
		g:text(right, 344, "It was disabled because it failed too often.",
			C.bad, 13, "sans", w - right - 14)
	end
	g:text(right, h - 40, current.path, C.off, 12, "sans", w - right - 14)
end

-- Screens ---------------------------------------------------------------------

local screens = add_page("Screens", "screen", {})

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
startup.safe = arg[2] == "safe"
if arg[1] then
	for i, page in ipairs(pages) do
		if page.name:lower():find(arg[1]:lower(), 1, true) then show_page(i) end
	end
end
-- Agents and applications can change it too
ui.timer(3, function()
	local page = pages[menu.selected]
	if page == widgets or page == startup and not save_delay then
		page.update()
	end
	if save_delay and save_delay.stopped then save_delay = nil end
end)
win.on_theme = function()
	if pages[menu.selected].update then pages[menu.selected].update() end
end
ui.run()
