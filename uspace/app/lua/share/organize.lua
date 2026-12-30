-- Move programs from directories which were used before
--
-- Until 2026 all applications were in <disk>/Apps, commands in <disk>/Commands,
-- versions in <disk>/History and data in <disk>/AppData. Now every program has
-- its own directory, see history.lua. The startup manager runs this program with
-- the disk as its argument before other programs are started.
--
-- When it runs for the first time, it also puts files which are at the beginning
-- of the disk to Documents. Later the user can have files where he wants.
--
-- An original is removed only when its copy is on the disk and it is the same, so
-- it does not matter if the computer is turned off meanwhile.

local core = require "helenos.core"
local history = require "history"

local disk = assert(arg[1], "disk is missing")
local problems = 0
local LOG = disk .. "/AppData/organize.txt"

-- What was moved: { from, to }
local moved = {}

local function read_file(path)
	local file, message = io.open(path, "rb")
	if not file then return nil, message end
	local text = file:read("a")
	file:close()
	return text
end

local function write_file(path, text)
	local file, message = io.open(path, "wb")
	if not file then return nil, message end
	local ok
	ok, message = file:write(text)
	local closed, close_message = file:close()
	if not ok or not closed then return nil, message or close_message end
	core.sync(path)
	return true
end

local function failed(path, message)
	problems = problems + 1
	print("Cannot move " .. path .. ": " .. tostring(message))
	return false
end

-- Move a file. The one which is already there is replaced.
local function move(from, to)
	local text, message = read_file(from)
	if not text then return failed(from, message) end
	if read_file(to) ~= text then
		local ok
		ok, message = write_file(to, text)
		if not ok or read_file(to) ~= text then
			-- The original stays, a part of it would only be a problem
			os.remove(to)
			return failed(from, message or "the copy is different")
		end
	end
	return os.remove(from)
end

local function files(dir)
	return core.list_dir(dir) or {}
end

-- Move versions of a program
local function move_versions(from, path)
	local dir = path:match("^(.*)/") .. "/versions"
	local known = {}
	local last = 0
	for _, v in ipairs(history.versions(path)) do
		known[v.number] = true
		last = math.max(last, v.number)
	end
	local list = files(from)
	table.sort(list, function(a, b) return a.name < b.name end)
	if #list > 0 and (not history.prepare(path) or not core.make_dir(dir)) then
		return failed(from, "cannot make " .. dir)
	end
	for _, f in ipairs(list) do
		local number = tonumber(f.name:match("^(%d+)%.lua$"))
		local to = dir .. "/" .. f.name
		if number and known[number] and
		    read_file(to) ~= read_file(from .. "/" .. f.name) then
			-- An older system was used after the change
			last = last + 1
			to = string.format("%s/%04d.lua", dir, last)
		end
		if number then move(from .. "/" .. f.name, to) end
	end
	os.remove(from)
end

-- Programs which are installed: { path, text }
local programs = {}

for _, kind in ipairs { "Apps", "Commands" } do
	local old = disk .. "/" .. kind
	local old_history = disk .. "/History/" .. kind
	for _, f in ipairs(files(old_history)) do
		if f.dir then
			move_versions(old_history .. "/" .. f.name,
				history.path(disk, kind, f.name))
		end
	end
	for _, f in ipairs(files(old)) do
		-- Names from other systems can be in capitals
		local name = not f.dir and f.name:match("^(.*)%.[lL][uU][aA]$")
		if name then
			local from = old .. "/" .. f.name
			local path = history.path(disk, kind, name)
			local ok, message = history.prepare(path)
			if ok and read_file(path) then
				ok, message = history.keep(path)
			end
			if ok then move(from, path) else failed(from, message) end
		elseif f.name:find("%.lua%.new$") then
			-- It was not written completely
			os.remove(old .. "/" .. f.name)
		end
	end
	os.remove(old_history)
	for _, item in ipairs(history.list(disk)) do
		if item.kind == kind then
			-- Removed programs can be restored, they need data too
			local last = history.versions(item.path)[1]
			programs[#programs + 1] = { path = item.path,
				text = read_file(item.path) or
					last and history.read(last) or "" }
		end
	end
end
os.remove(disk .. "/History")

-- Data belong to a program if no other one has their name in its text. Those
-- which are used by more programs stay together.
for _, f in ipairs(files(disk .. "/AppData")) do
	local name = f.name:match("^([%w_%-]+)%.%w+$")
	if name and not f.dir and not name:find("^widget%-") then
		local owner
		local count = 0
		for _, p in ipairs(programs) do
			local uses = p.text:find('"' .. name .. '"', 1, true) or
				p.text:find("'" .. name .. "'", 1, true) or
				p.text:find(f.name, 1, true)
			if uses then
				owner, count = p, count + 1
				-- It would look for them in the old directory
				if p.text:find("AppData", 1, true) then count = 9 end
			end
		end
		local dir = owner and owner.path:match("^(.*)/") .. "/data"
		if count == 1 and not read_file(dir .. "/" .. f.name) and
		    core.make_dir(dir) then
			move(disk .. "/AppData/" .. f.name, dir .. "/" .. f.name)
		end
	end
end

-- Directories of the system at the beginning of the disk
local SYSTEM = { appdata = true, agents = true, preview = true, print = true,
	uspace = true, documents = true, apps = true, commands = true,
	history = true, ["lost+found"] = true,
	["system volume information"] = true }

local KINDS = {
	["Source Code"] = "c h cpp hpp py lua js ts sh s asm rs go java json xml yaml yml " ..
		"toml ini cfg conf patch diff html css sql mk",
	["My Pictures"] = "png jpg jpeg gif bmp tga svg webp ico",
	[""] = "pdf txt md csv doc docx odt rtf xls xlsx ppt pptx"
}

-- Directory in Documents for a file
local function documents_for(name)
	local ext = (name:match("%.(%w+)$") or ""):lower()
	local dir = disk .. "/Documents"
	for kind, list in pairs(KINDS) do
		if ext ~= "" and (" " .. list .. " "):find(" " .. ext .. " ", 1, true) then
			return kind == "" and dir or dir .. "/" .. kind
		end
	end
	return dir .. "/Other Files"
end

local function exists(path)
	local file = io.open(path, "rb")
	if file then file:close() end
	return file ~= nil or core.list_dir(path) ~= nil
end

-- Get a name which is not used there
local function free_name(dir, name)
	local base, ext = name:match("^(.+)(%.[^.]*)$")
	if not base then base, ext = name, "" end
	local path = dir .. "/" .. name
	for i = 2, 99 do
		if not exists(path) then return path end
		path = string.format("%s/%s %d%s", dir, base, i, ext)
	end
end

local function move_tree(from, to)
	if not core.make_dir(to) then return failed(from, "cannot make " .. to) end
	local ok = true
	for _, f in ipairs(files(from)) do
		local a, b = from .. "/" .. f.name, to .. "/" .. f.name
		if f.dir then
			ok = move_tree(a, b) and ok
		else
			ok = move(a, b) and ok
		end
	end
	return ok and os.remove(from)
end

-- Replace a path in a text. It is not the path if the name continues.
local function replace_path(text, from, to)
	local pattern = from:gsub("%p", "%%%0") .. "%f[^%w_%-]"
	return (text:gsub(pattern, (to:gsub("%%", "%%%%"))))
end

-- Change the path in programs which use it, their versions are kept
local function change_programs(users, from, to)
	for _, p in ipairs(users) do
		local text = replace_path(p.text, from, to)
		-- A removed program only has versions, it stays removed
		local installed = read_file(p.path) and history.keep(p.path)
		if installed and text ~= p.text and write_file(p.path, text) then
			p.text = text
			history.add(p.path, "you", "Files were moved to " .. to)
		end
	end
end

-- Move a file or a directory which is not in its place
local function tidy(dir, f)
	local from = dir .. "/" .. f.name
	local users = {}
	local lower = f.name:lower()
	for _, p in ipairs(programs) do
		-- Names are the same in lower and upper case
		if p.text:lower():find(lower, 1, true) then
			users[#users + 1] = p
			if replace_path(p.text, from, "") == p.text or
			    p.path:find("/commands/", 1, true) and f.dir then
				-- It makes the path in another way, so it has to stay
				moved[#moved + 1] = { from, nil,
					p.path:match("([^/]+)%.lua$") }
				return
			end
		end
	end
	local place
	if #users == 1 and f.dir then
		place = users[1].path:match("^(.*)/") .. "/data"
	else
		place = f.dir and disk .. "/Documents" or documents_for(f.name)
	end
	if not core.make_dir(disk .. "/Documents") or not core.make_dir(place) then
		return failed(from, "cannot make " .. place)
	end
	local to = free_name(place, f.name)
	if to and (f.dir and move_tree(from, to) or not f.dir and move(from, to)) then
		moved[#moved + 1] = { from, to }
		change_programs(users, from, to)
	end
end

if not read_file(LOG) then
	for _, f in ipairs(files(disk)) do
		if not (f.dir and SYSTEM[f.name:lower()]) and
		    f.name:sub(1, 1) ~= "." then
			tidy(disk, f)
		end
	end
end

-- What is left there was not a program
for _, kind in ipairs { "Apps", "Commands" } do
	local old = disk .. "/" .. kind
	for _, f in ipairs(files(old)) do
		if f.dir or not f.name:lower():find("%.lua$") then tidy(old, f) end
	end
	os.remove(old)
end

if #moved > 0 or not read_file(LOG) then
	local lines = { read_file(LOG) or "Files which were moved:\n" }
	for _, m in ipairs(moved) do
		lines[#lines + 1] = m[2] and m[1] .. " -> " .. m[2] .. "\n" or
			m[1] .. " stays, it is used by " .. m[3] .. "\n"
	end
	core.make_dir(disk .. "/AppData")
	write_file(LOG, table.concat(lines))
end

-- Workspaces and the last searches have paths of applications
local function correct(path)
	local text = read_file(path)
	if not text then return end
	local new = text:gsub("(/vol/[^/\n]+)/Apps/([^/\n]-)%.lua", function(vol, name)
		local path = vol .. "/uspace/" .. name .. "/" .. name .. ".lua"
		return read_file(path) and path
	end)
	for _, m in ipairs(moved) do
		if m[2] then new = replace_path(new, m[1], m[2]) end
	end
	if new ~= text then write_file(path, new) end
end

local desktop = disk .. "/AppData/Desktop"
local places = { desktop .. "/Session" }
for _, f in ipairs(files(desktop .. "/Workspaces")) do
	places[#places + 1] = desktop .. "/Workspaces/" .. f.name
end
for _, dir in ipairs(places) do
	correct(dir .. "/workspace.txt")
	correct(dir .. "/workspace.bak")
end
correct(disk .. "/agents/recent.txt")
correct(disk .. "/Preview/recent.txt")

os.exit(problems == 0 and 0 or 1)
