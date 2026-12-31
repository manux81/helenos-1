-- Versions of installed applications and commands
--
-- Everything what belongs to a program is in its directory:
--
--     <disk>/uspace/Name/Name.lua              application
--     <disk>/uspace/Name/data/                 what it has saved by ui.save()
--     <disk>/uspace/Name/versions/0001.lua     all versions of it
--     <disk>/uspace/commands/name/name.lua     command for the terminal
--
-- The first line of a version says when, by whom and why it was made, the rest
-- is the program. What has versions, but the program is not there, was removed
-- and can be restored.
--
-- Other programs use it as a module or by its command line, see the end.

local core = require "helenos.core"
local desktop = require "helenos.desktop"

local history = {}
local KINDS = { "Apps", "Commands" }
local MOST = 30 -- versions of one program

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

-- Directory with programs of a kind
local function kind_dir(disk, kind)
	return disk .. "/uspace" .. (kind == "Commands" and "/commands" or "")
end

-- Path of a program with this name
function history.path(disk, kind, name)
	return kind_dir(disk, kind) .. "/" .. name .. "/" .. name .. ".lua"
end

-- Get directory of the program, or nil if it is not installed there
local function program_dir(path)
	local dir, parent, name = path:match("^(/vol/[^/]+/uspace.-/([^/]+))/([^/]+)%.lua$")
	if not dir or parent:lower() ~= name:lower() then return end
	local place = dir:match("^/vol/[^/]+/(.*)/[^/]+$")
	if place == "uspace" or place == "uspace/commands" then return dir end
end

-- Make the directory for a program which is going to be installed
function history.prepare(path)
	local dir = program_dir(path)
	if not dir then return nil, "it is not a place for a program" end
	local part = dir:match("^/vol/[^/]+")
	for name in dir:sub(#part + 1):gmatch("/[^/]+") do
		part = part .. name
		if not core.make_dir(part) then return nil, "cannot make " .. part end
	end
	return true
end

local function history_dir(path)
	local dir = program_dir(path)
	return dir and dir .. "/versions"
end

-- Versions from the newest one: { number, date, by, change, file }
function history.versions(path)
	local dir = history_dir(path)
	local res = {}
	for _, f in ipairs(dir and core.list_dir(dir) or {}) do
		local number = tonumber(f.name:match("^(%d+)%.lua$"))
		local file = number and io.open(dir .. "/" .. f.name)
		if file then
			local head = file:read("l") or ""
			file:close()
			local date, by, change = head:match(
				"^%-%-%[%[ Version %d+ | (.-) | (.-) | (.*) %]%]$")
			-- A file which was not written completely has no head
			if date then
				res[#res + 1] = { number = number, date = date, by = by,
					change = change, file = dir .. "/" .. f.name }
			end
		end
	end
	table.sort(res, function(a, b) return a.number > b.number end)
	return res
end

-- Program of the system whose place an application takes, from its first line
function history.extends(text)
	return text and text:match("^%-%-%[%[ App: [^\n]-, Extends: ([^\n,]-) %]%]")
end

-- Use an application instead of the program of the system which it extends, or
-- the original one
function history.stand_in(path, on)
	local program = history.extends(read_file(path))
	if not program then return true end
	if on then return desktop.set_extension(program, path) end
	if desktop.extension(program) ~= path then return true end
	return desktop.set_extension(program)
end

-- Program of a version
function history.read(version)
	local text, message = read_file(version.file)
	if not text then return nil, message end
	return (text:gsub("^[^\n]*\n", "", 1))
end

function history.find(path, number)
	for _, v in ipairs(history.versions(path)) do
		if v.number == number then return v end
	end
end

-- Remember the installed program as a new version, if it is not the last one.
-- Returns its number, or nil and a message.
function history.add(path, by, change)
	local dir = history_dir(path)
	if not dir then return nil, "it is not installed" end
	local text, message = read_file(path)
	if not text then return nil, message end

	local versions = history.versions(path)
	local last = versions[1]
	if last and history.read(last) == text then return last.number end

	if not core.make_dir(dir) then return nil, "cannot make " .. dir end
	change = change:gsub("%c+", " "):gsub("%]%]", "] ]")
	if utf8.len(change) and utf8.len(change) > 160 then
		change = change:sub(1, utf8.offset(change, 158) - 1) .. "..."
	end
	local number = last and last.number + 1 or 1
	local ok
	ok, message = write_file(string.format("%s/%04d.lua", dir, number),
		string.format("--[[ Version %d | %s | %s | %s ]]\n", number,
		os.date("%Y-%m-%d %H:%M"), by, change) .. text)
	if not ok then return nil, message end
	for i = MOST, #versions do os.remove(versions[i].file) end
	return number
end

-- Call it before the program is replaced, so that nothing is lost
function history.keep(path)
	if not program_dir(path) or not read_file(path) then return true end
	return history.add(path, "you", #history.versions(path) == 0 and
		"First known version" or "Changed without a version")
end

-- Make an old version the installed one. It becomes a new version, so it is
-- possible to go back again.
function history.restore(path, number, by)
	local version = history.find(path, number)
	if not version then return nil, "there is no version " .. number end
	local text, message = history.read(version)
	if not text then return nil, message end
	local ok
	ok, message = history.keep(path)
	if not ok then return nil, message end
	ok, message = history.prepare(path)
	if not ok then return nil, message end
	ok, message = write_file(path, text)
	if not ok then return nil, message end
	ok, message = history.stand_in(path, true)
	if not ok then return nil, message end
	return history.add(path, by or "you", "Restored version " .. number)
end

-- Remove the program, its versions stay
function history.remove(path)
	local ok, message = history.keep(path)
	if not ok then return nil, message end
	ok, message = history.stand_in(path, false)
	if not ok then return nil, message end
	return os.remove(path)
end

-- Delete the program with all its versions
function history.delete(path)
	local dir = history_dir(path)
	if not dir then return nil, "it is not installed" end
	for _, f in ipairs(core.list_dir(dir) or {}) do
		local ok, message = os.remove(dir .. "/" .. f.name)
		if not ok then return nil, message end
	end
	os.remove(dir)
	if read_file(path) then
		history.stand_in(path, false)
		local ok, message = os.remove(path)
		if not ok then return nil, message end
	end
	history.clean(path)
	return true
end

-- Remove empty directories of a deleted program
function history.clean(path)
	local dir = program_dir(path)
	for _, name in ipairs { "/data", "/versions", "" } do
		if #(core.list_dir(dir .. name) or { 1 }) == 0 then
			os.remove(dir .. name)
		end
	end
end

-- All programs: { name, title, icon, kind, path, removed, widget, extends }
function history.list(disk)
	local res = {}
	for _, kind in ipairs(KINDS) do
		local function add(name)
			local removed = true
			local dir = kind_dir(disk, kind) .. "/" .. name
			local path = history.path(disk, kind, name)
			-- FAT can change the case of the directory
			for _, f in ipairs(core.list_dir(dir) or {}) do
				local file = f.name:match("^(.*)%.lua$")
				if file and file:lower() == name:lower() then
					path, removed = dir .. "/" .. f.name, false
					name = file
				end
			end
			local item = { name = name, title = name, kind = kind,
				path = path, removed = removed,
				icon = kind == "Commands" and "utilities-terminal" or
					"applications-generic" }
			local text
			if removed then
				local last = history.versions(path)[1]
				if not last then return end
				text = history.read(last)
			else
				text = read_file(path)
			end
			if kind == "Apps" and text then
				local first = text:match("^[^\n]*")
				item.title = first:match("App: ([^,%]]+)") or name
				item.icon = first:match("Icon: ([%w%-]+)") or item.icon
				item.extends = history.extends(text)
			end
			item.widget = kind == "Apps" and text ~= nil and
				text:find("mode%s*=%s*[\"']widget[\"']") ~= nil
			res[#res + 1] = item
		end
		for _, f in ipairs(core.list_dir(kind_dir(disk, kind)) or {}) do
			if f.dir and (kind == "Commands" or
			    f.name:lower() ~= "commands") then
				add(f.name)
			end
		end
	end
	table.sort(res, function(a, b)
		if a.removed ~= b.removed then return b.removed end
		if a.kind ~= b.kind then return a.kind < b.kind end
		return a.title:lower() < b.title:lower()
	end)
	return res
end

-- Files with data which only this program has saved by ui.save()
function history.data_files(path, disk)
	local function names(p, removed)
		local last = removed and history.versions(p)[1]
		local text = removed and last and history.read(last) or
			read_file(p) or ""
		local res = {}
		for _, quote in ipairs { '"', "'" } do
			for name in text:gmatch("ui%.[sl][ao][va][ed]%s*%(?%s*" .. quote ..
			    "([%w_%-]+)" .. quote) do
				res[name] = true
			end
		end
		return res
	end
	local mine, others = {}, {}
	for _, item in ipairs(history.list(disk)) do
		local found = names(item.path, item.removed)
		if item.path == path then
			mine = found
		else
			for name in pairs(found) do others[name] = true end
		end
	end
	local res = {}
	local dir = program_dir(path) .. "/data"
	for _, f in ipairs(core.list_dir(dir) or {}) do
		res[#res + 1] = { name = f.name, path = dir .. "/" .. f.name }
	end
	-- Older programs can have them together with others
	for name in pairs(mine) do
		local file = disk .. "/AppData/" .. name .. ".txt"
		if not others[name] and read_file(file) then
			res[#res + 1] = { name = name, path = file }
		end
	end
	table.sort(res, function(a, b) return a.name < b.name end)
	return res
end

-- What has to change to get text b from text a: list of { sign, line }, where
-- the sign is " ", "-" or "+"
function history.compare(a, b)
	local function split(text)
		local lines = {}
		for line in (text:gsub("\n$", "") .. "\n"):gmatch("(.-)\n") do
			lines[#lines + 1] = line
		end
		return lines
	end
	a, b = split(a), split(b)
	local first, na, nb = 1, #a, #b
	while first <= na and first <= nb and a[first] == b[first] do
		first = first + 1
	end
	while na >= first and nb >= first and a[na] == b[nb] do
		na, nb = na - 1, nb - 1
	end

	local res = {}
	local function add(sign, line) res[#res + 1] = { sign, line } end
	for i = 1, first - 1 do add(" ", a[i]) end
	local i, j = first, first
	if (na - first + 1) * (nb - first + 1) <= 400000 then
		-- Longest common part of the rest
		local len = { [na + 1] = {} }
		for x = na, first, -1 do
			local row, below = {}, len[x + 1]
			for y = nb, first, -1 do
				row[y] = a[x] == b[y] and (below[y + 1] or 0) + 1 or
					math.max(below[y] or 0, row[y + 1] or 0)
			end
			len[x] = row
		end
		while i <= na and j <= nb do
			if a[i] == b[j] then
				add(" ", a[i])
				i, j = i + 1, j + 1
			elseif (len[i + 1][j] or 0) >= (len[i][j + 1] or 0) then
				add("-", a[i])
				i = i + 1
			else
				add("+", b[j])
				j = j + 1
			end
		end
	end
	for x = i, na do add("-", a[x]) end
	for y = j, nb do add("+", b[y]) end
	for x = na + 1, #a do add(" ", a[x]) end
	return res
end

-- Command line, used by agents:
--     lua history.lua keep PATH
--     lua history.lua add PATH BY CHANGE
--     lua history.lua list DISK
--     lua history.lua versions|remove DISK NAME
--     lua history.lua restore DISK NAME VERSION
if arg and arg[0] and arg[0]:find("history%.lua$") then
	local action, where, name, last = table.unpack(arg)
	local function check(ok, message)
		if not ok then
			print("Error: " .. tostring(message))
			os.exit(1)
		end
		return ok
	end
	local function describe(item)
		return (item.kind == "Apps" and "application " or "command ") ..
			item.title .. (item.removed and " (removed)" or "")
	end
	local function find()
		for _, item in ipairs(history.list(where)) do
			if item.name == name or item.title == name then return item end
		end
		check(false, "there is no application or command " .. tostring(name))
	end

	check(where, "arguments are missing")
	if action == "keep" then
		check(history.keep(where))
	elseif action == "add" then
		print("Version " .. check(history.add(where, name or "you",
			last or "")))
	elseif action == "list" then
		local items = history.list(where)
		for _, item in ipairs(items) do
			local extends = item.extends and not item.removed and
				", extends " .. item.extends .. (desktop.extension(
				item.extends) == item.path and "" or
				", but the original is used") or ""
			print(describe(item) .. ", versions: " ..
				#history.versions(item.path) .. extends)
		end
		if #items == 0 then print("Nothing is installed.") end
	elseif action == "versions" then
		local item = find()
		print(describe(item))
		for _, v in ipairs(history.versions(item.path)) do
			print(string.format("%d, %s, by %s: %s, %s", v.number, v.date,
				v.by, v.change, v.file))
		end
		if item.extends then
			print("-1, the original program " .. item.extends)
		end
	elseif action == "remove" then
		local item = find()
		check(not item.removed, "it was already removed")
		check(history.remove(item.path))
		print("Removed. It can be restored, in App.ai too.")
	elseif action == "restore" then
		local item = find()
		local number = tonumber(last) or 0
		if number == -1 then
			check(item.extends, "it does not extend the system")
			check(desktop.set_extension(item.extends))
			print("The original program is used again. Restore a version " ..
				"to use the application.")
			return history
		end
		if number == 0 then
			-- The last one of what was removed, otherwise the one before
			local v = history.versions(item.path)[item.removed and 1 or 2]
			number = check(v, "there is no older version").number
		end
		print("Restored version " .. number .. " as version " ..
			check(history.restore(item.path, number, "agent")) ..
			". Windows which are already open still run the old one.")
	else
		check(false, "unknown action " .. tostring(action))
	end
end

return history
