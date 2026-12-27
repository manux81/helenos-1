-- My Apps: installed applications and commands and their versions

local ui = require "ui"
local history = require "history"

local C = ui.colors
local win = ui.window { title = "My Apps", width = 880, height = 540,
	resizable = true, icon = "package" }
local dir = ui.apps_dir()
local disk = dir and dir:match("^(.*)/")
local LEFT = 270

local current	-- the selected program
local versions = {}

local list = win:list { x = 14, y = 14, w = LEFT - 14, h = -14, row = 32 }
local empty = win:label { x = LEFT + 40, y = 200, w = -40, h = 70, size = 13,
	align = "center", color = C.dim, hidden = true,
	text = disk and "There is nothing yet.\nAsk an agent for an application " ..
		"or a command,\nor use Install in the Lua Editor." or
		"There is no disk for applications." }

local title = win:label { x = LEFT + 20, y = 16, w = -20, size = 24 }
local info = win:label { x = LEFT + 20, y = 50, w = -20, size = 13,
	color = C.dim }
local open_button, edit_button, remove_button, delete_button
local heading = win:label { x = LEFT + 20, y = 134, w = -20, size = 13,
	color = C.dim, text = "Versions" }
local try_button, restore_button, compare_button, forget_button

local rows = win:table { x = LEFT + 20, y = 156, w = -14, h = -62,
	columns = {
		{ field = "number", title = "Version", width = 74 },
		{ field = "date", title = "Date", width = 124 },
		{ field = "by", title = "Made by", width = 72 },
		{ field = "change", title = "Change" }
	} }

local function selected_version()
	return versions[rows.selected or 0]
end

-- Starting with the desktop, more about it is in Settings
local desktop = require "helenos.desktop"
local startup = win:check { x = LEFT + 340, y = 86, w = -14,
	text = "Start with the desktop", hidden = true }

local function startup_entry()
	for _, e in ipairs(desktop.startup_list() or {}) do
		if current and e.path == current.path then return e end
	end
end

function startup:on_change(checked)
	local entry = startup_entry()
	if not entry then
		local file = io.open(current.path)
		local text = file and file:read("a") or ""
		if file then file:close() end
		local widget = text:find("mode%s*=%s*[\"']widget[\"']") ~= nil
		entry = { path = current.path, name = current.title, delay = 0,
			mode = widget and "widget" or "normal", restore = not widget }
	end
	entry.enabled, entry.requested = checked, false
	local ok, message = desktop.startup_set(entry)
	if not ok then
		self.checked = not checked
		ui.message("My Apps", "It was not saved.\n" .. message)
	end
end

local function show_buttons()
	local entry = startup_entry()
	startup.hidden = not current or current.removed or current.kind ~= "Apps"
	startup.checked = entry ~= nil and entry.enabled
	local v = selected_version()
	local app = current and current.kind == "Apps"
	local gone = current and current.removed
	open_button.hidden = not current or gone
	open_button.text = app and "Open" or "Terminal"
	edit_button.hidden = not current or gone
	remove_button.hidden = not current or gone
	delete_button.hidden = not gone
	restore_button.hidden = not current
	restore_button.text = gone and "Restore" or "Go back to it"
	restore_button.disabled = not v or not gone and rows.selected == 1
	compare_button.hidden = not current
	compare_button.disabled = not v or #versions < 2 or
		gone and rows.selected == 1
	try_button.hidden = not app
	try_button.disabled = not v
	forget_button.hidden = not current
	forget_button.disabled = not v or rows.selected == 1
end

-- 2026-12-27 14:18 is 27 Dec 14:18 in the same year
local MONTHS = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
	"Oct", "Nov", "Dec" }
local function short_date(date)
	local y, m, d, time = date:match("^(%d+)-(%d+)-(%d+) (.*)$")
	if not y then return date end
	local day = tonumber(d) .. " " .. (MONTHS[tonumber(m)] or m)
	return y == os.date("%Y") and day .. " " .. time or day .. " " .. y
end

local function show()
	versions = current and history.versions(current.path) or {}
	rows.rows = {}
	for i, v in ipairs(versions) do
		rows.rows[i] = { number = v.number .. (i == 1 and
			not current.removed and " now" or ""), date = short_date(v.date), by = v.by,
			change = v.change }
	end
	rows.selected = versions[1] and 1 or nil
	rows.top = 0
	title.text = current and current.title or ""
	info.text = not current and "" or current.removed and
		"It was removed. Restore it, or delete it with all its versions." or
		current.kind == "Apps" and "Application, it is in the menu Applications" or
		"Command, type " .. current.name .. " in the terminal"
	rows.hidden, heading.hidden = not current, not current
	empty.hidden = current ~= nil
	show_buttons()
end

local signature
local function read_disk()
	local items = disk and history.list(disk) or {}
	local parts = {}
	for i, item in ipairs(items) do
		local newest = history.versions(item.path)[1]
		parts[i] = item.path .. tostring(item.removed) .. item.icon ..
			(newest and newest.number or 0)
	end
	return items, table.concat(parts, "\n")
end

local function load_list(path)
	local items, now = read_disk()
	-- Programs from the time when there were no versions
	for _, item in ipairs(items) do
		if not item.removed and #history.versions(item.path) == 0 then
			history.keep(item.path)
			now = nil
		end
	end
	if not now then items, now = read_disk() end
	signature = now

	path = path or current and current.path
	current, list.items, list.selected = nil, {}, nil
	local group
	for _, item in ipairs(items) do
		local name = item.removed and "Removed" or
			item.kind == "Apps" and "Applications" or "Commands"
		if name ~= group then
			group = name
			list.items[#list.items + 1] = { text = name, header = true }
		end
		list.items[#list.items + 1] = { text = item.title, icon = item.icon,
			color = item.removed and C.dim or nil, item = item }
		if not current or item.path == path then
			current, list.selected = item, #list.items
		end
	end
	show()
end

-- Do something with the disk, say why if it was not possible, and show changes
local function change(func, ...)
	local ok, message = func(...)
	if not ok then ui.message("My Apps", tostring(message)) end
	load_list()
	return ok
end

local function open()
	if not current or current.removed then return end
	if current.kind == "Apps" then
		ui.run_program('/app/lua -g "' .. current.path .. '"')
	else
		ui.run_program("/app/terminal /app/bdsh")
	end
end

local function delete()
	local count = #versions
	if not ui.ask("Delete forever", "Delete " .. current.title .. " and " ..
	    (count == 1 and "its only version" or "all its " .. count ..
	    " versions") .. "? This cannot be undone.", "Delete", "Keep") then
		return
	end
	local files = current.kind == "Apps" and
		history.data_files(current.path, disk) or {}
	if not change(history.delete, current.path) or #files == 0 then return end
	if ui.ask("Delete forever", "Delete also the data which it has saved? " ..
	    "Nothing else uses them.", "Delete", "Keep") then
		for _, file in ipairs(files) do os.remove(file.path) end
	end
end

local function compare()
	local v = selected_version()
	local other = versions[1]
	-- There is nothing newer than the last one, show what is new in it
	if v == other then v = versions[2] end
	local a, message = history.read(v)
	local b, other_message = history.read(other)
	if not a or not b then
		return ui.message("Compare", message or other_message)
	end

	local lines = history.compare(a, b)
	local near, added, removed = {}, 0, 0
	for i, line in ipairs(lines) do
		if line[1] ~= " " then
			for k = i - 3, i + 3 do near[k] = true end
			if line[1] == "+" then added = added + 1
			else removed = removed + 1 end
		end
	end
	local items = {}
	for i, line in ipairs(lines) do
		if near[i] then
			items[#items + 1] = { text = line[1] .. " " ..
				line[2]:gsub("\t", "    "), color = line[1] == "+" and
				C.good or line[1] == "-" and C.bad or C.dim }
		elseif near[i - 1] and i < #lines then
			items[#items + 1] = { text = "...", color = C.dim }
		end
	end

	local w = ui.window { title = current.title .. ": from version " ..
		v.number .. " to " .. other.number, width = 700, height = 460,
		resizable = true, icon = "code" }
	w:label { x = 16, y = 14, w = -16, size = 13, color = C.dim,
		text = added .. (added == 1 and " line" or " lines") .. " added, " ..
			removed .. " removed" }
	w:list { x = 14, y = 40, w = -14, h = -14, row = 20, font = "mono",
		size = 13, items = items }
end

open_button = win:button { x = LEFT + 20, y = 82, w = 100, text = "Open",
	primary = true, on_click = open }
edit_button = win:button { x = LEFT + 130, y = 82, w = 90, text = "Edit",
	on_click = function()
		ui.run_program('/app/lua -g /usr/share/lua/editor.lua "' ..
			current.path .. '"')
	end }
remove_button = win:button { x = LEFT + 230, y = 82, w = 90, text = "Remove",
	on_click = function()
		local path = current.path
		if change(history.remove, path) then desktop.startup_remove(path) end
	end }
delete_button = win:button { x = LEFT + 20, y = 82, w = 130,
	text = "Delete forever", on_click = delete }

restore_button = win:button { x = LEFT + 20, y = -46, w = 120,
	on_click = function()
		change(history.restore, current.path, selected_version().number)
	end }
compare_button = win:button { x = LEFT + 150, y = -46, w = 100,
	text = "Compare", on_click = compare }
try_button = win:button { x = LEFT + 260, y = -46, w = 80, text = "Try",
	on_click = function()
		local v = selected_version()
		local text, message = history.read(v)
		local path = "/tmp/" .. current.name .. " " .. v.number .. ".lua"
		local file
		if text then file, message = io.open(path, "w") end
		if not file then return ui.message("Try", message) end
		file:write(text)
		file:close()
		ui.run_program('/app/lua -g "' .. path .. '"')
	end }
forget_button = win:button { x = -134, y = -46, w = -14,
	text = "Delete version", on_click = function()
		local v = selected_version()
		if ui.ask("Delete version", "Delete version " .. v.number .. " of " ..
		    current.title .. "? This cannot be undone.", "Delete",
		    "Keep") then
			change(os.remove, v.file)
		end
	end }

list.on_select = function(_, _, item)
	current = item.item
	show()
end
list.on_open = open
rows.on_select = show_buttons

win.on_draw = function(g, w, h)
	g:rect(LEFT + 4, 0, 1, h, C.line)
end

load_list()
-- An agent may change something in the meantime
ui.timer(3, function()
	if disk and select(2, read_disk()) ~= signature then load_list() end
end)
ui.run()
