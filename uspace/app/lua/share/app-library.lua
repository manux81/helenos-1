-- Applications, widgets and commands which are on this computer
--
-- App.ai shows what is here. It has nothing about windows, so that other
-- programs, for example one which exchanges applications with other people, can
-- use it too. Versions are in module history.

local core = require "helenos.core"
local desktop = require "helenos.desktop"
local history = require "history"
local ui = require "ui"

local library = {}
local MENU = "/cfg/toaru/panel.menu"
local WIDGETS = "/usr/share/lua/widgets"

local apps_dir = ui.apps_dir()
library.disk = apps_dir and apps_dir:match("^(.*)/")

local function read_file(path)
	local file, message = io.open(path, "r")
	if not file then return nil, message end
	local text = file:read("a")
	file:close()
	return text
end

local function write_file(path, text)
	local file, message = io.open(path, "w")
	if not file then return nil, message end
	local ok
	ok, message = file:write(text)
	local closed, close_message = file:close()
	if not ok or not closed then return nil, message or close_message end
	core.sync(path)
	return true
end

-- Applications of the system are those in a menu, and its widgets. Submenus are
-- groups.
local system_items
local function find_system()
	if system_items then return system_items end
	system_items = {}
	local seen, names = {}, {}
	local group
	for line in (read_file(MENU) or ""):gmatch("[^\n]+") do
		local id, name = line:match("^&([^,]*),[^,]*,(.+)$")
		if id then names[id] = name end
		if line:sub(1, 1) == ":" then group = names[line:sub(2)] end
		local command, icon, title = line:match("^([^:&%-,][^,]*),([^,]*),(.+)$")
		if command and not seen[command] then
			seen[command] = true
			system_items[#system_items + 1] = { key = command,
				title = title, icon = icon, kind = "System", group = group,
				command = command:gsub("^terminal ", "/app/terminal -c ") }
		end
	end
	for _, f in ipairs(core.list_dir(WIDGETS) or {}) do
		local path = WIDGETS .. "/" .. f.name
		local file = f.name:find("%.lua$") and io.open(path)
		if file then
			local head = file:read("l") or ""
			file:close()
			system_items[#system_items + 1] = { key = path, path = path,
				title = head:match("App: ([^,%]]-) *[,%]]") or
					f.name:gsub("%.lua$", ""),
				icon = head:match("Icon: ([%w%-]+)") or "widgets",
				kind = "System", widget = true, group = "Widgets",
				command = '/app/lua -g "' .. path .. '"' }
		end
	end
	table.sort(system_items, function(a, b)
		return a.title:lower() < b.title:lower()
	end)
	return system_items
end

-- What is installed and the system: { key, title, icon, kind = "Apps" |
-- "Commands" | "System", path, command, removed, widget, ai, versions, group,
-- extends, system = what it extends, original = that is used instead of it }.
-- The second result changes when something in the list has changed.
function library.list()
	local res, parts = {}, {}
	for _, item in ipairs(library.disk and history.list(library.disk) or {}) do
		local versions = history.versions(item.path)
		if not item.removed and #versions == 0 then
			-- It is from the time when there were no versions
			history.keep(item.path)
			versions = history.versions(item.path)
		end
		item.key = item.path
		item.group = item.kind == "Commands" and "Commands" or nil
		item.versions = versions
		for _, v in ipairs(versions) do
			if v.by == "agent" then item.ai = true end
		end
		item.command = item.kind == "Apps" and
			'/app/lua -g "' .. item.path .. '"' or
			"/app/terminal /app/bdsh"
		res[#res + 1] = item
		parts[#parts + 1] = table.concat({ item.path, item.title, item.icon,
			tostring(item.removed), versions[1] and versions[1].number or 0 },
			"|")
	end
	-- Those which are extended are a version of the application
	local extended = {}
	for _, item in ipairs(res) do
		if item.extends and not item.removed then
			local used = desktop.extension(item.extends)
			item.original = not used and not extended[item.extends]
			extended[item.extends] = extended[item.extends] or item
			parts[#parts + 1] = item.key .. "=" .. tostring(used)
		end
	end
	for _, item in ipairs(find_system()) do
		local by = extended[desktop.program(item.command)]
		if by then
			by.system = item
		else
			res[#res + 1] = item
		end
	end
	return res, table.concat(parts, "\n")
end

-- Is it a part of the system, which cannot be changed or removed?
function library.is_system(item)
	return item.kind == "System"
end

function library.launch(item)
	if item.original and item.system then item = item.system end
	return ui.run_program(item.command)
end

-- Use the original program of the system again, or the application instead of it
function library.use_original(item, original)
	return desktop.set_extension(item.extends, not original and item.path or
		nil)
end

-- Let an application take the place of a program of the system, or of nothing
function library.set_extends(item, program)
	local text, message = read_file(item.path)
	if not text then return nil, message end
	local ok
	ok, message = history.keep(item.path)
	if ok then ok, message = history.stand_in(item.path, false) end
	if not ok then return nil, message end

	if not text:find("^%-%-%[%[ App: ") then
		text = "--[[ App: " .. item.title .. ", Icon: " .. item.icon ..
			" ]] " .. text
	end
	text = text:gsub("^(%-%-%[%[ App: [^\n]-) %]%]", function(head)
		return head:gsub(", Extends: .*$", "") ..
			(program and ", Extends: " .. program or "") .. " ]]"
	end)
	ok, message = write_file(item.path, text)
	if ok then ok, message = history.stand_in(item.path, true) end
	if not ok then return nil, message end
	return history.add(item.path, "you", program and
		"Takes the place of " .. program or "It is on its own again")
end

-- Remove a program, its versions stay
function library.remove(item)
	local ok, message = history.remove(item.path)
	if not ok then return nil, message end
	desktop.startup_remove(item.path)
	if item.widget then ui.end_widget(item.path) end
	return true
end

-- Delete a program with all its versions
function library.delete(item)
	return history.delete(item.path)
end

-- Remove what is empty after data were deleted
function library.clean(item)
	history.clean(item.path)
end

-- Files with data which only this program has saved
function library.data_files(item)
	return history.data_files(item.path, library.disk)
end

-- Make another program which is the same. Returns its name.
function library.duplicate(item)
	local text, message = read_file(item.path)
	if not text then return nil, message end
	local app = item.kind == "Apps"
	local path, name, title
	local number = 1
	repeat
		local copy = (app and " Copy" or "-copy") ..
			(number > 1 and (app and " " or "-") .. number or "")
		name, title = item.name .. copy, item.title .. copy
		path = history.path(library.disk, item.kind, name)
		number = number + 1
		local used = io.open(path)
		if used then used:close() end
	until not used and #history.versions(path) == 0

	if app then
		local head, rest = text:match("^([^\n]*)(.*)$")
		local count
		head, count = head:gsub("App: [^,%]]+", function(old)
			return "App: " .. title .. old:match("%s*$")
		end, 1)
		-- Only one of them can take the place of a program
		head = head:gsub(", Extends: [^\n]- %]%]", " ]]", 1)
		if count > 0 then text = head .. rest end
	end
	local ok
	ok, message = history.prepare(path)
	if not ok then return nil, message end
	ok, message = write_file(path, text)
	if not ok then return nil, message end
	ok, message = history.add(path, "you", "Copy of " .. item.title)
	if not ok then return nil, message end
	return title
end

-- Write a program to a file. It is complete, its first line has the name and
-- the icon.
function library.export(item, path)
	local text, message = read_file(item.path)
	if not text then return nil, message end
	return write_file(path, text)
end

-- Is it a widget which is on the desktop, also after the system starts?
function library.on_desktop(item)
	if not item.widget or item.removed then return false end
	for _, e in ipairs(desktop.startup_list() or {}) do
		if e.path == item.path then return e.enabled end
	end
	return false
end

-- Put a widget on the desktop. Without a position it finds a place itself.
function library.add_to_desktop(item, x, y)
	local ok, message = desktop.startup_set { path = item.path,
		name = item.title, mode = "widget", enabled = true, delay = 0 }
	if not ok then return nil, message end

	local function start()
		if x then ui.place_widget(item.path, x, y) end
		ui.run_program('/app/lua -g -w "' .. item.path .. '"')
	end
	if not ui.widget_running(item.path) then
		start()
	elseif x then
		-- The running one has to end, it looks for that every second
		ui.end_widget(item.path)
		local left = 25
		local timer
		timer = ui.timer(0.2, function()
			left = left - 1
			if left > 0 and ui.widget_running(item.path) then return end
			timer:stop()
			if left > 0 then start() end
		end)
		timer.quiet = true
	end
	return true
end

function library.remove_from_desktop(item)
	desktop.startup_remove(item.path)
	ui.end_widget(item.path)
	return true
end

return library
