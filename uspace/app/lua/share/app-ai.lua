-- App.ai: applications, widgets and commands which were installed, or made by
-- the user or by an agent. The field at the top finds them, and asks an agent to
-- make a new one or to change one of them.
--
-- What is on the disk is in module app-library, versions in app-versions.

local core = require "helenos.core"
local desktop = require "helenos.desktop"
local ui = require "ui"
local library = require "app-library"
local show_versions = require "app-versions"

local C = ui.colors
local NAME = "App.ai"
local CELL_W, CELL_H = 124, 138 -- the smallest place for an application
local TILE, GLYPH = 72, 40
local MOVE = 6 -- pixels, less than that is a click
local HOLD = 0.6 -- seconds of a long press

local sw, sh = core.screen()
local win = ui.window { title = NAME, mode = "floating", icon = "widgets",
	width = math.min(860, sw - 170), height = math.min(580, sh - 90),
	resizable = true, opacity = 0.9 }

local items, signature = {}, nil -- everything, in the order of the user
local shown = {} -- what is visible now
local category = "All"
local group -- the open group, its name
local selected -- index in shown, chosen by the keyboard
local over -- index in shown, under the pointer
local editing = false -- removing and moving of applications
local target -- the application which an agent should change
local preview -- the application in the preview
local press -- pressed button of the mouse
local top, total = 0, 0 -- scrolling of the grid

local CATEGORIES = {
	{ "All", function(i) return not i.removed end },
	{ "Apps", function(i)
		return i.kind == "Apps" and not i.widget and not i.removed
	end },
	{ "Widgets", function(i) return i.widget and not i.removed end },
	{ "Commands", function(i) return i.kind == "Commands" and not i.removed end },
	{ "Made with AI", function(i) return i.ai and not i.removed end },
	{ "System", function(i) return library.is_system(i) end },
	{ "Removed", function(i) return i.removed end }
}

-- What is in the list -----------------------------------------------------------

local search -- the field, defined below

local function in_category(item)
	for _, c in ipairs(CATEGORIES) do
		if c[1] == category then return c[2](item) end
	end
end

local function is_shown(item, text)
	if text ~= "" then
		return not item.members and in_category(item) and
			item.title:lower():find(text, 1, true)
	elseif group then
		return item.group == group and not item.removed
	end
	-- Groups are only among everything, categories are groups themselves
	return in_category(item) and (category ~= "All" or not item.group)
end

local function filter()
	local text = target and "" or search.text:lower()
	shown = {}
	for _, item in ipairs(items) do
		if is_shown(item, text) then shown[#shown + 1] = item end
	end
	selected, over = nil, nil
	win.dirty = true
end

-- Those which are not empty. The others would only be in the way.
local function used_categories()
	local res = {}
	for _, c in ipairs(CATEGORIES) do
		for _, item in ipairs(items) do
			if c[2](item) then
				res[#res + 1] = c[1]
				break
			end
		end
	end
	return res
end

-- Put items with the same group together. One item is not worth a group.
local function add_groups(list)
	local groups, order = {}, {}
	for _, item in ipairs(list) do
		if item.group and not item.removed then
			if not groups[item.group] then
				groups[item.group] = {}
				order[#order + 1] = item.group
			end
			table.insert(groups[item.group], item)
		end
	end
	for _, name in ipairs(order) do
		if #groups[name] > 1 then
			list[#list + 1] = { key = "group:" .. name, title = name,
				members = groups[name] }
		else
			groups[name][1].group = nil
		end
	end
	if group and not (groups[group] and #groups[group] > 1) then group = nil end
end

local function load_items()
	local list
	list, signature = library.list()
	add_groups(list)
	local place = {}
	for i, key in ipairs(ui.load("app-ai", {})) do place[key] = i end
	for i, item in ipairs(list) do
		-- New ones are at the end
		item.place = place[item.key] or 100000 + i
	end
	table.sort(list, function(a, b) return a.place < b.place end)
	items = list

	local found = false
	for _, name in ipairs(used_categories()) do
		found = found or name == category
	end
	if not found then category = "All" end
	filter()
end

-- Remember the order after applications which are shown were moved. The others
-- stay where they were.
local function save_order()
	local moved, count = {}, 0
	for _, item in ipairs(shown) do moved[item] = true end
	local keys = {}
	for i, item in ipairs(items) do
		if moved[item] then
			count = count + 1
			items[i] = shown[count]
		end
		keys[i] = items[i].key
	end
	local ok, message = pcall(ui.save, "app-ai", keys)
	if not ok then ui.message(NAME, "The order was not saved.\n" .. message) end
end

-- Actions -----------------------------------------------------------------------

local function failed(text, message)
	ui.message(NAME, text .. "\n" .. tostring(message))
end

local function open_group(name)
	group = name
	top = 0
	filter()
end

local function launch(item)
	if item.members then return open_group(item.title) end
	if item.removed then return show_versions(item, load_items) end
	if library.launch(item) then
		win:close()
	else
		failed(item.title .. " was not started.", "")
	end
end

-- Start a conversation with an agent, its window shows what happens
local function ask(text)
	if target and library.is_system(target) then
		text = "Extend the application of the system " .. target.title ..
			", its program is " .. desktop.program(target.command) ..
			". Make an application which takes its place. What is new: " ..
			text
	elseif target then
		text = "Change the installed " .. (target.kind == "Apps" and
			"application " or "command ") .. target.title .. ", its program is " ..
			target.path .. ". What to change: " .. text
	end
	local ok, message = desktop.ask_agent(text)
	if not ok then return failed("The agent was not started.", message) end
	win:close()
end

local menu_x, menu_y = 0, 0 -- where the last menu was

local function set_target(item)
	target = item
	search.text = ""
	search.hint = item and library.is_system(item) and
		"What should " .. item.title .. " do more?" or
		item and "What should change in " .. item.title .. "?" or
		"Find an application, or say what to make"
	filter()
end

local function remove(item)
	if not ui.ask("Remove " .. item.title, "Remove " .. item.title ..
	    "? Its versions stay, so it can be restored in " .. NAME .. ".",
	    "Remove", "Cancel") then
		return
	end
	local ok, message = library.remove(item)
	if not ok then failed("It was not removed.", message) end
	load_items()
end

local function delete_forever(item)
	if not ui.ask("Delete forever", "Delete " .. item.title ..
	    " with all its versions? This cannot be undone.", "Delete", "Keep") then
		return
	end
	local files = item.kind == "Apps" and library.data_files(item) or {}
	local ok, message = library.delete(item)
	if not ok then
		failed("It was not deleted.", message)
	elseif #files > 0 and ui.ask("Delete forever", "Delete also the data " ..
	    "which it has saved? Nothing else uses them.", "Delete", "Keep") then
		for _, file in ipairs(files) do os.remove(file.path) end
		library.clean(item)
	end
	load_items()
end

local function duplicate(item)
	local title, message = library.duplicate(item)
	if not title then failed("It was not duplicated.", message) end
	load_items()
end

local function export(item)
	local path = ui.prompt("Export " .. item.title, "File for the program:",
		(ui.documents_dir() or library.disk) .. "/" .. item.name .. ".lua")
	if not path or path == "" then return end
	local file = io.open(path)
	if file then
		file:close()
		if not ui.ask("Export", path .. " exists. Replace it?", "Replace",
		    "Cancel") then
			return
		end
	end
	local ok, message = library.export(item, path)
	if not ok then return failed("It was not exported.", message) end
	ui.message("Export", item.title .. " is in " .. path)
end

local function add_to_desktop(item, x, y)
	local ok, message = library.add_to_desktop(item, x, y)
	if not ok then return failed("It was not added.", message) end
	-- Show it, unless the user has just put it somewhere
	if not x then win:close() end
end

local function kind_name(item)
	return item.widget and "Widget" or item.kind == "Commands" and "Command" or
		"Application"
end

local function author(version)
	return version.by == "agent" and "AI" or version.by
end

local function show_info(item)
	local lines = { kind_name(item) .. (library.is_system(item) and
		" of the system" or "") }
	local newest = item.versions and item.versions[1]
	if newest then
		local oldest = item.versions[#item.versions]
		lines[#lines + 1] = "Version " .. newest.number .. ", " ..
			newest.date .. ", made by " .. author(newest)
		if oldest ~= newest then
			lines[#lines + 1] = "The oldest known version is from " ..
				oldest.date
		end
	end
	if item.widget and not item.removed then
		lines[#lines + 1] = library.on_desktop(item) and
			"It is on the desktop" or "It is not on the desktop"
	end
	if item.removed then
		lines[#lines + 1] = "It was removed"
	elseif item.system then
		lines[#lines + 1] = item.original and "The original " ..
			item.system.title .. " of the system is used now" or
			"It takes the place of " .. item.system.title ..
			" of the system"
	end
	lines[#lines + 1] = item.path or item.command
	ui.message(item.title, table.concat(lines, "\n"))
end

local function set_extends(item, program)
	local ok, message = library.set_extends(item, program)
	if not ok then failed("It was not changed.", message) end
	load_items()
end

-- Choose which program of the system it should replace
local function choose_extends(item)
	local menu = {}
	for _, i in ipairs(items) do
		if library.is_system(i) and not i.widget then
			menu[#menu + 1] = { text = i.title, icon = i.icon,
				on_click = function()
					set_extends(item, desktop.program(i.command))
				end }
		end
	end
	win:popup(menu, menu_x, menu_y)
end

local function use_original(item, original)
	local ok, message = library.use_original(item, original)
	if not ok then failed("It was not changed.", message) end
	load_items()
end

-- All what can be done with an application. Each one says when it is possible.
local function mine(i)
	return not i.members and not library.is_system(i) and not i.removed
end
local function any(i) return not i.removed end
local ACTIONS = {
	{ "Open", "open", any, launch },
	{ "Quick Preview", "image", any, function(i) preview = i end },
	false,
	{ "Edit with AI", "star", mine, set_target },
	{ "Extend with AI", "star", function(i)
		return library.is_system(i) and not i.widget
	end, set_target },
	{ "Use the Original", "back", function(i)
		return mine(i) and i.system and not i.original
	end, function(i) use_original(i, true) end },
	{ "Use Instead of the Original", "forward", function(i)
		return mine(i) and i.system and i.original
	end, function(i) use_original(i, false) end },
	{ "Take the Place of...", "windows", function(i)
		return mine(i) and i.kind == "Apps" and not i.widget and
			not i.extends
	end, choose_extends },
	{ "Do Not Take Its Place", "windows", function(i)
		return mine(i) and i.extends ~= nil
	end, function(i) set_extends(i) end },
	{ "Add to Desktop", "widgets", function(i)
		return i.widget and not i.removed and not library.on_desktop(i)
	end, function(i) add_to_desktop(i) end },
	{ "Remove from Desktop", "widgets", library.on_desktop,
		library.remove_from_desktop },
	false,
	{ "Get Info", "help", function() return true end, show_info },
	{ "Version History", "clock", function(i)
		return not library.is_system(i)
	end, function(i) show_versions(i, load_items) end },
	{ "Duplicate", "file", mine, duplicate },
	{ "Export...", "save", mine, export },
	false,
	{ "Remove...", "close", mine, remove },
	{ "Delete Forever...", "close", function(i) return i.removed end,
		delete_forever }
}

local function show_menu(item, x, y)
	local menu = {}
	menu_x, menu_y = x, y
	for _, action in ipairs(ACTIONS) do
		if not action then
			if #menu > 0 and menu[#menu] then menu[#menu + 1] = false end
		elseif action[3](item) then
			menu[#menu + 1] = { text = action[1], icon = action[2],
				on_click = function() action[4](item) end }
		end
	end
	if not menu[#menu] then menu[#menu] = nil end
	win:popup(menu, x, y)
end

-- Search and prompt ---------------------------------------------------------------

search = win:field { x = 62, y = 24, w = -72, h = 44 }

function search:draw(g, w, h)
	local focused = self:focused()
	local inside = g:part(0, 0, w, h)
	local y = (h - 22) // 2
	self.cursor = math.max(1, math.min(self.cursor, #self.text + 1))
	local cursor = ui.text_width(self.text:sub(1, self.cursor - 1), 16)
	-- Clicks count with 9 pixels at the left side
	self.shift = math.max(cursor - (w - 16), 0) + 9
	if self.text == "" then
		inside:text(focused and 5 or 0, y, self.hint, C.dim, 16, nil, w)
	else
		inside:text(9 - self.shift, y, self.text, C.text, 16)
	end
	if focused then
		inside:rect(cursor + 9 - self.shift, y, 2, 21, C.accent)
	end
end

local function send()
	if search.text:find("%S") then ask(search.text) end
end

function search:on_change()
	top = 0
	if not target then filter() end
end

function search:on_enter(text)
	if target then
		send()
	elseif selected or text ~= "" and shown[1] then
		launch(shown[selected or 1])
	else
		send()
	end
end

local send_button = win:canvas { x = -66, y = 28, w = 36, h = 36 }

function send_button:draw(g, w, h)
	local ready = search.text ~= ""
	if ready then g:box(0, 0, w, h, 8, C.accent) end
	g:icon(ready and "send" or "star", 8, 8, 20, ready and C.accent_text or nil)
end

function send_button:mouse(e)
	if e.kind == "down" and e.left then send() end
end

-- Categories ----------------------------------------------------------------------

local tabs = win:canvas { x = 28, y = 82, w = -28, h = 30 }

-- Calls func(name, x, width) for each category
function tabs:each(func)
	local x = 0
	for _, name in ipairs(used_categories()) do
		local w = ui.text_width(name, 13) + 26
		func(name, x - (self.left or 0), w)
		x = x + w + 6
	end
	return x - 6
end

function tabs:draw(g, w, h)
	if group and search.text == "" then
		if self.pointed == true then
			g:box(0, 1, ui.text_width(group, 15) + 44, h - 2, 14, C.raised)
		end
		g:icon("back", 8, 6, 18, C.accent)
		g:text(32, 5, group, C.text, 15)
		return
	end
	self:each(function(name, x, tw)
		local on = name == category
		if on or name == self.pointed then
			g:box(x, 1, tw, h - 2, 14, on and C.accent or C.raised)
		end
		g:text(x + 13, 7, name, on and C.accent_text or C.dim, 13)
	end)
end

function tabs:mouse(e)
	local _, _, w = self:place()
	if group and search.text == "" then
		local on = e.kind ~= "leave" and e.x < ui.text_width(group, 15) + 44
		if on ~= self.pointed then win.dirty = true end
		self.pointed = on
		if on and e.kind == "down" and e.left then
			self.pointed = nil
			open_group(nil)
		end
		return
	end
	if e.scroll then
		local width = self:each(function() end)
		self.left = math.max(math.min((self.left or 0) + e.scroll * 40,
			width - w), 0)
	end
	local pointed
	if e.kind ~= "leave" then
		self:each(function(name, x, tw)
			if e.x >= x and e.x < x + tw then pointed = name end
		end)
	end
	if pointed ~= self.pointed then
		self.pointed = pointed
		win.dirty = true
	end
	if e.kind == "down" and e.left and pointed then
		category = pointed
		open_group(nil)
	end
end

-- Applications ----------------------------------------------------------------------

local grid = win:canvas { x = 20, y = 122, w = -20, h = -20 }

function grid:columns(w)
	local count = math.max(w // CELL_W, 1)
	return count, w / count
end

-- Number of the place at a position, it can be empty
function grid:index_at(x, y)
	local _, _, w = self:place()
	local columns, width = self:columns(w)
	if x < 0 or x >= w or y + top < 0 then return end
	return math.floor(y + top) // CELL_H * columns + math.floor(x / width) + 1
end

-- Position of the tile with the icon
function grid:tile(i)
	local _, _, w = self:place()
	local columns, width = self:columns(w)
	return (i - 1) % columns * width + (width - TILE) / 2,
		(i - 1) // columns * CELL_H - top + 10, width
end

-- Divide a name to at most two lines, the second one can be cut
local function label_lines(text, room)
	if ui.text_width(text, 13) <= room then return { text } end
	local first
	for pos in text:gmatch("() ") do
		if ui.text_width(text:sub(1, pos - 1), 13) > room then break end
		first = pos
	end
	if not first then return { text } end
	return { text:sub(1, first - 1), text:sub(first + 1) }
end

-- Icon of an item, some have only a picture which is not for this size
local function draw_icon(g, name, x, y, size, color)
	if not g:icon(name, x, y, size, color) then
		g:icon("applications-generic", x, y, size, color)
	end
end

function grid:draw_item(g, item, x, y, width, marked)
	if marked then
		g:box(x + (TILE - width) / 2 + 3, y - 8, width - 6, CELL_H - 6, 12,
			C.select)
	end
	g:box(x, y, TILE, TILE, 17, C.raised, C.paper)
	g:frame(x, y, TILE, TILE, 17, C.border)
	local place = (TILE - GLYPH) / 2
	local color = item.removed and C.off or nil
	if item.members then
		for i = 1, math.min(#item.members, 4) do
			draw_icon(g, item.members[i].icon, x + 11 + (i - 1) % 2 * 27,
				y + 11 + (i - 1) // 2 * 27, 23)
		end
	else
		draw_icon(g, item.icon, x + place, y + place, GLYPH, color)
	end
	if item.ai then
		g:icon("star", x + TILE - 19, y + 5, 14, C.accent)
	end
	-- It never goes out of the marked place
	local room = math.floor(width) - 18
	for i, line in ipairs(label_lines(item.title, room)) do
		local tw = math.min(ui.text_width(line, 13), room)
		g:text(x + (TILE - tw) / 2, y + TILE + 8 + (i - 1) * 17, line,
			item.removed and C.dim or C.text, 13, nil, tw + 1)
	end
	if editing and mine(item) then
		g:circle(x + 3, y + 3, 11, C.border)
		g:circle(x + 3, y + 3, 10, C.raised)
		g:icon("close", x - 4, y - 4, 14, C.text)
	end
end

function grid:draw(g, w, h)
	local columns = self:columns(w)
	total = math.ceil(#shown / columns) * CELL_H
	top = math.max(math.min(top, total - h), 0)

	for i, item in ipairs(shown) do
		local x, y, width = self:tile(i)
		if y + CELL_H > 0 and y < h and not (press and press.moved and
		    press.item == item) then
			self:draw_item(g, item, x, y, width, i == selected or
				i == over and not editing)
		end
	end
	if press and press.moved then
		-- The one which is being moved is under the pointer
		self:draw_item(g, press.item, press.x - TILE / 2,
			press.y - TILE / 2, CELL_W)
	end
	if #shown == 0 then
		local text = search.text ~= "" and not target and
			"There is no such application. Press Enter and an agent will " ..
			"do what you wrote." or library.disk and "There is nothing here." or
			"There is no disk for applications."
		local tw = math.min(ui.text_width(text, 14), w)
		g:text((w - tw) / 2, h / 2 - 20, text, C.dim, 14, nil, tw + 1)
	end
	if total > h then
		local size = math.max(h * h / total, 30)
		g:box(w - 5, top / (total - h) * (h - size), 5, size, 2.5, C.thumb)
	end
end

local function set_over(i)
	i = i and shown[i] and i or nil
	if i ~= over then
		over = i
		win.dirty = true
	end
end

-- The button was released
function grid:release(e)
	local p = press
	press = nil
	win.dirty = true
	p.timer:stop()
	if p.moved then
		local w, h = win:size()
		local gx, gy = self:place()
		local x, y = e.x + gx, e.y + gy
		if x >= 0 and y >= 0 and x < w and y < h then
			save_order()
			return
		end
		filter()
		local left, up = win.handle:position()
		if p.item.widget and not p.item.removed and left then
			add_to_desktop(p.item, math.max(left + x - 40, 0),
				math.max(up + y - 20, 0))
		end
	elseif p.held then
		return
	elseif not editing then
		launch(p.item)
	elseif p.cross and mine(p.item) then
		remove(p.item)
	end
end

function grid:drag(e)
	local p = press
	if not p.moved and math.abs(e.x - p.from_x) +
	    math.abs(e.y - p.from_y) < MOVE then
		return
	end
	p.moved = true
	p.timer:stop()
	p.x, p.y = e.x, e.y
	win.dirty = true
	-- Others make place for it
	local to = self:index_at(e.x, e.y)
	local _, _, _, h = self:place()
	if not to or e.y < 0 or e.y >= h then return end
	to = math.min(to, #shown)
	for i, item in ipairs(shown) do
		if item == p.item then
			if i ~= to then table.insert(shown, to, table.remove(shown, i)) end
			return
		end
	end
end

function grid:mouse(e)
	if e.scroll then
		top = top + e.scroll * 60
		win.dirty = true
		return
	end
	if press then
		if e.kind == "up" or e.kind == "click" then
			self:release(e)
		elseif e.kind == "drag" then
			self:drag(e)
		end
		return
	end

	local i = e.kind ~= "leave" and self:index_at(e.x, e.y) or nil
	local item = i and shown[i]
	set_over(i)
	-- The right button may come with any kind of event
	local right = e.right and not self.right
	self.right = e.right
	if right then
		if item and not item.members then
			local x, y = self:place()
			selected = i
			show_menu(item, x + e.x, y + e.y)
		end
		return
	end
	if e.kind ~= "down" or not e.left then return end
	if not item then
		if editing then
			editing = false
			win.dirty = true
		else
			win.handle:drag()
		end
		return
	end

	selected = nil
	local x, y = self:tile(i)
	local p = { item = item, from_x = e.x, from_y = e.y, x = e.x, y = e.y,
		cross = math.abs(e.x - x - 3) < 13 and math.abs(e.y - y - 3) < 13 }
	press = p
	p.timer = ui.after(HOLD, function()
		if press == p and not p.moved and not editing then
			editing, p.held = true, true
		end
	end)
end

-- Move the selection by the keyboard
local function select_next(step)
	local columns = grid:columns(select(3, grid:place()))
	local by = step == "down" and columns or step == "up" and -columns or
		step == "right" and 1 or -1
	if #shown == 0 then return end
	selected = selected and math.max(math.min(selected + by, #shown), 1) or 1
	local _, y = grid:tile(selected)
	local _, _, _, h = grid:place()
	if y < 10 then
		top = top + y - 10
	elseif y + CELL_H - 10 > h then
		top = top + y + CELL_H - 10 - h
	end
end

-- Preview -----------------------------------------------------------------------------

-- It covers everything else while it is visible
local cover = win:canvas { x = 0, y = 0, w = 0, h = 0, hidden = true }
local CARD_W, CARD_H = 400, 300

function cover:draw(g, w, h)
	local item = preview
	if not item then return end
	g:box(1, 1, w - 2, h - 2, 9, C.face | 0xc8000000)
	local x, y = (w - CARD_W) // 2, (h - CARD_H) // 2
	g:box(x, y, CARD_W, CARD_H, 14, C.raised, C.face)
	g:frame(x, y, CARD_W, CARD_H, 14, C.border)

	local function center(text, top_y, color, size)
		local tw = math.min(ui.text_width(text, size), CARD_W - 48)
		g:text(x + (CARD_W - tw) / 2, y + top_y, text, color, size, nil, tw + 1)
	end
	draw_icon(g, item.icon, x + CARD_W / 2 - 44, y + 26, 88)
	center(item.title, 130, C.text, 22)
	local newest = item.versions and item.versions[1]
	center(kind_name(item) .. (newest and ", version " .. newest.number ..
		", made by " .. author(newest) or " of the system"), 164, C.dim, 13)
	if newest then
		center(newest.change, 194, C.text, 14)
		center(newest.date, 218, C.dim, 13)
	end
	center("Enter opens it, Space closes the preview", CARD_H - 34, C.dim, 12)
end

function cover:mouse(e)
	if e.kind == "down" then
		preview, self.hidden = nil, true
		win.dirty = true
	end
end

-- Keys --------------------------------------------------------------------------------

local field_key = search.key
local ARROWS = { up = true, down = true, left = true, right = true }

function search:key(e)
	if preview then
		if e.key == "enter" then
			launch(preview)
		elseif e.key == "space" or e.key == "escape" then
			preview = nil
		end
		return true
	end
	if e.key == "space" and not target and (self.text == "" or selected) then
		local item = shown[selected or over or 0]
		if item and item.members then
			launch(item)
		else
			preview = item
		end
		return true
	end
	if ARROWS[e.key] and not target and (self.text == "" or e.key == "up" or
	    e.key == "down") then
		select_next(e.key)
		return true
	end
	return field_key(self, e)
end

function win.on_key(e)
	if e.key ~= "escape" then return end
	if editing then
		editing = false
	elseif target then
		set_target(nil)
	elseif group and search.text == "" then
		open_group(nil)
	else
		win:close()
	end
end

-- Window ------------------------------------------------------------------------------

function win.on_draw(g, w)
	g:box(24, 24, w - 48, 44, 10, C.paper)
	g:frame(24, 24, w - 48, 44, 10, search:focused() and C.accent or
		C.button_border)
	if target then
		g:icon("star", 34, 36, 20, C.accent)
	else
		g:circle(43, 44, 6, C.dim, 1.8)
		g:line(47.5, 48.5, 52, 53, C.dim, 1.8)
	end
	cover.hidden = preview == nil
end

function win.on_mouse(e)
	if e.kind ~= "down" or not e.left then return end
	local w, h = win:size()
	win.handle:drag(e.x > w - 20 and e.y > h - 20)
end

set_target(nil)
load_items()

-- An agent may change something in the meantime
local watch = ui.timer(3, function()
	if not press and select(2, library.list()) ~= signature then load_items() end
end)
watch.quiet = true
ui.run()
