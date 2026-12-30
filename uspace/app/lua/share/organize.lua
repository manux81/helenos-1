-- Move programs from directories which were used before
--
-- Until 2026 all applications were in <disk>/Apps, commands in <disk>/Commands,
-- versions in <disk>/History and data in <disk>/AppData. Now every program has
-- its own directory, see history.lua. The startup manager runs this program with
-- the disk as its argument before other programs are started.
--
-- An original is removed only when its copy is on the disk and it is the same, so
-- it does not matter if the computer is turned off meanwhile.

local core = require "helenos.core"
local history = require "history"

local disk = assert(arg[1], "disk is missing")
local problems = 0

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
		local name = f.name:match("^(.*)%.lua$")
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
	-- Only if nothing is left there
	os.remove(old_history)
	os.remove(old)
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

-- Workspaces and the last searches have paths of applications
local function correct(path)
	local text = read_file(path)
	if not text then return end
	local new = text:gsub("(/vol/[^/\n]+)/Apps/([^/\n]-)%.lua", function(vol, name)
		local moved = vol .. "/uspace/" .. name .. "/" .. name .. ".lua"
		return read_file(moved) and moved
	end)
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

os.exit(problems == 0 and 0 or 1)
