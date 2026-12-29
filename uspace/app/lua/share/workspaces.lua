-- Workspaces: save open windows with their contents and open them again

local ui = require "ui"
local core = require "helenos.core"
local desktop = require "helenos.desktop"
local settings = require "helenos.settings"

local C = ui.colors
local PROGRAM = "/app/workspace"
local REOPEN = "desktop.reopen"

local win = ui.window { title = "Workspaces", width = 580, height = 420,
	resizable = true, icon = "windows" }

win:label { x = 20, y = 16, w = -20, size = 13, color = C.dim,
	text = "Save what is open now: programs, documents, texts which were " ..
		"not saved" }
win:label { x = 20, y = 34, w = -20, size = 13, color = C.dim,
	text = "and positions of windows. Open it whenever you need it." }

local list = win:list { x = 20, y = 66, w = -20, h = -118, row = 32 }
local status = win:label { x = 20, y = -44, w = -20, size = 13, color = C.dim }
local open_button, delete_button
local work -- command which is running

local function update()
	local none = not list.items[list.selected or 0]
	open_button.disabled = none or work ~= nil
	delete_button.disabled = none or work ~= nil
end

local function saved_names()
	local names = {}
	for _, dir in ipairs(desktop.workspaces()) do
		names[#names + 1] = dir:match("^(.*)%.workspace$")
	end
	return names
end

local function load_names(select)
	local names = saved_names()
	table.sort(names, function(a, b) return a:lower() < b:lower() end)
	list.items, list.selected = {}, nil
	for i, name in ipairs(names) do
		list.items[i] = { text = name, icon = "windows" }
		if name == select then list.selected = i end
	end
	if not list.selected and #names > 0 then list.selected = 1 end
	if #names == 0 then
		status.text = "Nothing is saved yet."
	end
	update()
end

local function selected()
	local item = list.items[list.selected or 0]
	return item and item.text
end

-- Run a command and say how it has ended
local function run(command, name, doing, done, failed)
	if work then return end
	local message
	work, message = core.start(PROGRAM, command, name)
	if not work then
		ui.message("Workspaces", message)
		return
	end
	status.text = doing
	update()
	local timer
	timer = ui.timer(0.3, function()
		local ok = work:finished()
		if ok == nil then return end
		timer:stop()
		work = nil
		load_names(name)
		status.text = ok and done or failed
	end)
end

local function save()
	local name = ui.prompt("Save Workspace", "Name of the workspace:",
		selected() or "")
	name = name and name:match("^%s*(.-)%s*$")
	if not name or name == "" then return end
	if #name > 40 or name:find('[^ -~]') or name:find('[/\\:*?"<>|]') or
	    name:find("^[.-]") or name:find("%.$") then
		ui.message("Workspaces", "Use at most 40 letters, digits and spaces.")
		return
	end
	for _, other in ipairs(saved_names()) do
		if other:lower() == name:lower() then
			if not ui.ask("Save Workspace", "Replace the workspace \"" ..
			    other .. "\"?", "Replace", "Cancel") then return end
			name = other
		end
	end
	run("save", name, "Saving...", "Saved.", "It was not possible to save it.")
end

local function open()
	local name = selected()
	if not name or work or not ui.ask("Open Workspace", "Other windows are " ..
	    "closed and programs running in terminals end. What is open now is " ..
	    "saved as \"Previous\".", "Open", "Cancel") then return end
	run("open", name, "Opening...", "It is open.",
		"Some windows could not be opened.")
end

local function delete()
	local name = selected()
	if name and ui.ask("Delete Workspace", "Delete \"" .. name .. "\"?",
	    "Delete", "Cancel") then
		run("delete", name, "Deleting...", "Deleted.",
			"It was not possible to delete it.")
	end
end

win:button { x = 20, y = -88, w = 130, text = "Save Current...",
	primary = true, on_click = save }
open_button = win:button { x = 160, y = -88, w = 84, text = "Open",
	on_click = open }
delete_button = win:button { x = 254, y = -88, w = 84, text = "Delete",
	on_click = delete }
win:check { x = 356, y = -86, w = -20, text = "Reopen after start",
	checked = settings.get(REOPEN) ~= false,
	on_change = function(_, on)
		local ok, message = settings.set(REOPEN, on)
		if not ok then ui.message("Workspaces", tostring(message)) end
	end }

list.on_select = update
list.on_open = open
load_names()
ui.run()
