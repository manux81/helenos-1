-- System Settings. Pages are in /usr/share/lua/settings, one module for each of
-- them, and what they change is behind helenos.settings, the same for agents and
-- other programs. A new page needs only its file and a line in PAGES.
--
-- Arguments: name of a page and of a page inside of it

local core = require "helenos.core"
local ui = require "ui"
local view_module = require "settings.view"

-- Agents have their own way to change settings, which asks the user
ui.private()

local C = ui.colors
local SIDE = 232
local ROW = 36
local PAGES = { "network", "appearance", "desktop", "multitasking", "display",
	"sound", "keyboard", "mouse", "printers", "apps", "agents", "accounts",
	"privacy", "system" }
-- Pages which were on the first level before
local MOVED = { widgets = { "apps", "Widgets" },
	startup = { "apps", "Startup Applications" },
	screens = { "display" } }

local pages, by_id = {}, {}
for i, id in ipairs(PAGES) do
	pages[i] = require("settings." .. id)
	pages[i].id = id
	by_id[id] = pages[i]
end

local sw, sh = core.screen()
local win = ui.window { title = "Settings", icon = "config",
	width = math.min(940, sw - 160), height = math.min(640, sh - 90),
	resizable = true }
local view = view_module.create(win, SIDE)
local current -- the page of the first level

win.on_draw = function(g, _, h)
	g:rect(0, 0, SIDE - 1, h, C.panel)
	g:rect(SIDE - 1, 0, 1, h, C.line)
end

-- Search --------------------------------------------------------------------------

local search = win:field { x = 12, y = 12, w = SIDE - 25, hint = "Search" }
local index -- all rows with words where they can be found

local function add_to_index(def, path, words)
	if def.unlisted then return end
	local ok, page = pcall(view_module.describe, def)
	if not ok or #path > 4 then return end
	for _, group in ipairs(page.groups) do
		for _, row in ipairs(group.rows) do
			if row.title and row.kind ~= "custom" then
				local names = {}
				for i, d in ipairs(path) do names[i] = d.name end
				index[#index + 1] = { title = row.title, path = path,
					where = table.concat(names, " > "),
					words = (row.title .. " " .. (row.text or "") .. " " ..
						(group.title or "") .. " " .. words):lower() }
			end
			if row.page then
				local inner = { table.unpack(path) }
				inner[#inner + 1] = row.page
				add_to_index(row.page, inner, words .. " " .. row.page.name)
			end
		end
	end
end

local function make_index()
	index = {}
	for _, page in ipairs(pages) do
		index[#index + 1] = { title = page.name, path = { page },
			where = "Page", words = (page.name .. " " ..
			(page.keywords or "")):lower() }
		add_to_index(page, { page }, page.name .. " " .. (page.keywords or ""))
	end
end

local function open_path(path, title)
	current = path[1]
	view:start(path[1])
	for i = 2, #path do
		view:open(path[i])
	end
	view:show(title)
end

-- The better the title matches the higher it is
local function find(text)
	local found = {}
	for i, item in ipairs(index) do
		local all, score = true, 0
		for word in text:lower():gmatch("%S+") do
			if not item.words:find(word, 1, true) then all = false end
			local at = item.title:lower():find(word, 1, true)
			score = score + (at == 1 and 2 or at and 1 or 0)
		end
		if all then
			found[#found + 1] = { item = item, score = score, order = i }
		end
	end
	table.sort(found, function(a, b)
		if a.score ~= b.score then return a.score > b.score end
		return a.order < b.order
	end)
	return found
end

local function show_results(text)
	local found = find(text)
	current = nil
	view:start { name = "Search", build = function(p)
		p:group(#found == 0 and "Nothing was found" or nil)
		for i = 1, math.min(#found, 40) do
			local item = found[i].item
			p:link { title = item.title, text = item.where,
				icon = item.path[1].icon, on_click = function()
					search.text = ""
					open_path(item.path, item.title)
				end }
		end
	end }
end

function search:on_change(text)
	if text:find("%S") then
		if not index then make_index() end
		show_results(text)
	else
		index = nil -- values and devices can be different the next time
		open_path({ pages[1] })
	end
end

function search:on_enter(text)
	local found = index and text:find("%S") and find(text)[1]
	if found then
		self.text = ""
		open_path(found.item.path, found.item.title)
	end
end

-- Navigation ------------------------------------------------------------------------

local menu = win:canvas { x = 0, y = 52, w = SIDE - 1 }
menu.can_focus = true
menu.top = 0

local function open_page(page)
	search.text = ""
	open_path({ page })
end

function menu.on_draw(g, w, h)
	menu.top = math.max(0, math.min(menu.top, #pages * ROW + 8 - h))
	for i, page in ipairs(pages) do
		local y = (i - 1) * ROW - menu.top
		if page == current then
			g:box(10, y + 1, w - 20, ROW - 3, 8, C.select)
		elseif page == menu.over then
			g:box(10, y + 1, w - 20, ROW - 3, 8, C.raised)
		end
		g:icon(page.icon, 22, y + 8, 19, C.text)
		g:text(54, y + 8, page.name, page == current and C.select_text or
			C.text, 14, "sans", w - 66)
	end
end

function menu.on_mouse(e)
	if e.scroll then
		menu.top = menu.top + e.scroll * ROW
		return
	end
	local old = menu.over
	menu.over = e.kind ~= "leave" and pages[(e.y + menu.top) // ROW + 1] or nil
	if e.kind == "down" and e.left and menu.over then
		open_page(menu.over)
	elseif old == menu.over then
		return false
	end
end

function menu.on_key(e)
	local at = 0
	for i, page in ipairs(pages) do
		if page == current then at = i end
	end
	if e.key == "down" then
		open_page(pages[math.min(at + 1, #pages)])
	elseif e.key == "up" then
		open_page(pages[math.max(at - 1, 1)])
	elseif e.key == "enter" or e.key == "right" then
		view:grab_focus()
	else
		return false
	end
end

win:set_menus {
	{ title = "Go",
		{ text = "Back", icon = "back", shortcut = "Alt-Left",
			on_click = function() view:back() end },
		{ text = "Search", shortcut = "Ctrl-F", on_click = function()
			search:grab_focus()
		end } }
}

----------------------------------------------------------------------------------------

local moved = arg[1] and MOVED[arg[1]:lower()]
local first = by_id[moved and moved[1] or (arg[1] or ""):lower()] or by_id.appearance
local inner = moved and moved[2] or arg[2]
if arg[2] == "safe" then first.safe = true end
open_page(first)
if inner then
	for _, group in ipairs(view_module.describe(first).groups) do
		for _, row in ipairs(group.rows) do
			if row.page and row.title == inner then view:open(row.page) end
		end
	end
end

-- Open the same page after the workspace is restored
local state = ui.last_state()
local ids = {}
for id, page in pairs(by_id) do ids[page] = id end
if state and by_id[state.page] then
	open_page(by_id[state.page])
	for _, name in ipairs(state.inner or {}) do
		for _, group in ipairs(view.stack[#view.stack].groups) do
			for _, row in ipairs(group.rows) do
				if row.page and row.page.name == name then
					view:open(row.page)
				end
			end
		end
	end
end
ui.keep_state(function()
	local res = { inner = {} }
	for i, page in ipairs(view.stack) do
		if i == 1 then
			res.page = ids[page.def]
		else
			res.inner[i - 1] = page.def.name
		end
	end
	return res
end)

-- Agents, other programs and the system itself can change something
ui.timer(3, function()
	local page = view.stack[#view.stack]
	if win.active and page and page.def.live and not view:busy() then
		view:refresh()
	end
end).quiet = true
win.on_theme = function() view:refresh() end
ui.run()
