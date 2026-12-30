-- Settings: installed applications, widgets and what starts with the desktop

local ui = require "ui"
local desktop = require "helenos.desktop"
local try = require("settings.view").try

local M = { name = "Apps", icon = "applications-generic", live = true,
	keywords = "applications programs widgets startup autostart login" }

local PROGRAMS = {
	{ name = "File Browser", icon = "folder", path = "/app/toaru/file-browser" },
	{ name = "Terminal", icon = "utilities-terminal", path = "/app/terminal" },
	{ name = "Task Manager", icon = "system-monitor", path = "/app/taskmgr" },
	{ name = "Preview", icon = "image", path = "/app/preview" },
	{ name = "Calculator", icon = "calculator", path = "/app/calculator" },
	{ name = "Lua Editor", icon = "code", path = "/usr/share/lua/editor.lua" },
	{ name = "IPC Inspector", icon = "ipc", path = "/usr/share/lua/ipc.lua" }
}

-- Applications and widgets in Lua: { name, icon, path, widget, system }
local function find_apps()
	local res = {}
	local function add_dir(dir, system)
		for _, f in ipairs(dir and ui.list_dir(dir) or {}) do
			local path = dir .. "/" .. f.name
			-- Installed ones have their directories
			if not system then path = path .. "/" .. f.name .. ".lua" end
			local file = path:find("%.lua$") and io.open(path)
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

local function find_entry(path)
	for _, e in ipairs(desktop.startup_list() or {}) do
		if e.path == path then return e end
	end
end

local function save(entry)
	return try(desktop.startup_set(entry))
end

local function run(app)
	if app.path:find("%.lua$") then
		ui.run_program('/app/lua -g "' .. app.path .. '"')
	else
		ui.run_program(app.path)
	end
end

-- Startup ---------------------------------------------------------------------

local function remove_entry(entry)
	if entry.mode == "widget" then ui.end_widget(entry.path) end
	return try(desktop.startup_remove(entry.path))
end

local function entry_page(path, name)
	return { name = name, unlisted = true, live = true, build = function(p)
		local e = find_entry(path)
		p:group()
		if not e then
			p:info { title = "It does not start with the desktop any more" }
			return
		end
		if e.requested then
			p:info { title = "It asks for your permission",
				text = e.reason ~= "" and "Its reason: " .. e.reason or nil }
			local function answer(yes)
				e.requested, e.enabled = false, yes
				save(e)
			end
			p:button { title = "Start with the desktop", button = "Allow",
				on_click = function() answer(true) end }
			p:button { title = "Do not start it", button = "Not Now",
				on_click = function() answer(false) end }
		else
			p:switch { title = "Start with the desktop", value = e.enabled,
				text = e.failing and
					"It was disabled because it failed too often" or nil,
				on_change = function(on)
					e.enabled = on
					return save(e)
				end }
		end
		local modes = { { value = "normal", name = "Normal" },
			{ value = "minimized", name = "Minimized" } }
		if path:find("%.lua$") then
			modes[3] = { value = "widget", name = "Widget" }
		end
		p:choice { title = "How it opens", value = e.mode, choices = modes,
			on_change = function(mode)
				e.mode = mode
				return save(e)
			end }
		p:slider { title = "Wait before it", value = math.min(e.delay, 60),
			min = 0, max = 60, unit = " s", on_change = function(delay)
				e.delay = delay
				return save(e)
			end }
		p:switch { title = "Put its window where it was", value = e.restore,
			disabled = e.mode == "widget", on_change = function(on)
				e.restore = on
				return save(e)
			end }
		p:group()
		p:button { title = "Remove it from the list", text = path,
			button = "Remove", danger = true, on_click = function(view)
				if remove_entry(e) then view:back() end
			end }
	end }
end

local add_page = { name = "Add Application", unlisted = true,
	build = function(p)
		local apps = find_apps()
		for _, app in ipairs(PROGRAMS) do apps[#apps + 1] = app end
		p:group()
		for _, app in ipairs(apps) do
			if not find_entry(app.path) then
				p:link { title = app.name, icon = app.icon,
					value = app.widget and "Widget" or "",
					on_click = function(view)
						if save { path = app.path, name = app.name,
						    enabled = true, delay = 0, restore = not app.widget,
						    mode = app.widget and "widget" or "normal" } then
							view:back()
						end
					end }
			end
		end
	end }

local startup_page = { name = "Startup Applications", live = true,
	build = function(p)
		local list, message = desktop.startup_list()
		p:group(nil, M.safe and "Nothing was started this time, because the " ..
			"system did not survive the last starts." or
			"They start by themselves when the desktop is ready.")
		if not list then
			p:info { title = "The list cannot be read", text = message }
			return
		end
		local icons = {}
		for _, app in ipairs(find_apps()) do icons[app.path] = app.icon end
		for _, app in ipairs(PROGRAMS) do icons[app.path] = app.icon end
		for _, e in ipairs(list) do
			local name = e.name ~= "" and e.name or e.path
			p:link { title = name,
				icon = icons[e.path] or "applications-generic",
				value = e.requested and "Asks for permission" or
					e.failing and "Failed" or e.enabled and "On" or "Off",
				page = entry_page(e.path, name) }
		end
		p:link { title = "Add an application", icon = "new", page = add_page }
	end }

-- Widgets ---------------------------------------------------------------------

local widgets_page = { name = "Widgets", live = true, build = function(p)
	p:group(nil, "They lie on the desktop below all windows. Agents can make " ..
		"more of them.")
	for _, app in ipairs(find_apps()) do
		if app.widget then
			local e = find_entry(app.path)
			p:switch { title = app.name, icon = app.icon,
				text = app.system and "Part of the system" or "Installed",
				value = e ~= nil and e.enabled, on_change = function(on)
					if not on then
						ui.end_widget(app.path)
						return try(desktop.startup_remove(app.path))
					end
					if not save { path = app.path, name = app.name,
					    mode = "widget", enabled = true, delay = 0 } then
						return false
					end
					ui.run_program('/app/lua -g -w "' .. app.path .. '"')
				end }
		end
	end
	p:group()
	p:switch { title = "Arrange widgets", value = desktop.arrange(),
		text = "Move and resize them with the mouse",
		on_change = function(on) desktop.arrange(on) end }
end }

--------------------------------------------------------------------------------

local function app_page(app)
	return { name = app.name, unlisted = true, build = function(p)
		p:group()
		p:button { title = "Open the application", button = "Open",
			on_click = function() run(app) end }
		p:switch { title = "Start with the desktop",
			value = (find_entry(app.path) or {}).enabled == true,
			on_change = function(on)
				local e = find_entry(app.path) or { path = app.path,
					name = app.name, mode = "normal", delay = 0,
					restore = true }
				e.enabled, e.requested = on, false
				return save(e)
			end }
		p:info { title = "File", text = app.path }
	end }
end

function M.build(p)
	p:group()
	p:link { title = "Startup Applications", icon = "power",
		text = "What starts with the desktop", page = startup_page }
	p:setting("desktop.reopen")
	p:link { title = "Workspaces", icon = "windows",
		text = "Save open windows and open them again",
		on_click = function()
			ui.run_program("/app/lua -g /usr/share/lua/workspaces.lua")
		end }
	p:link { title = "Widgets", icon = "widgets",
		text = "What lies on the desktop", page = widgets_page }
	p:link { title = "App.ai", icon = "star",
		text = "Make, change and remove applications with AI",
		on_click = function()
			ui.run_program("/app/lua -g /usr/share/lua/app-ai.lua")
		end }

	p:group("Installed Applications")
	local count = 0
	for _, app in ipairs(find_apps()) do
		if not app.widget then
			count = count + 1
			p:link { title = app.name, icon = app.icon, page = app_page(app) }
		end
	end
	if count == 0 then
		p:info { title = ui.apps_dir() and "Nothing is installed yet" or
			"Applications need a disk",
			text = "Programs of the system are in the menu Applications" }
	end
end

return M
