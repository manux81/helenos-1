-- Manager of applications in Lua which the user has installed

local ui = require "ui"

local win = ui.window { title = "My Apps", width = 440, height = 360,
	resizable = true, icon = "package" }
local list = win:list { x = 14, y = 14, w = -14, h = -62, row = 34 }
local empty = win:label { x = 40, y = 60, w = -40, align = "center", size = 13,
	color = ui.colors.dim,
	text = "There are no applications yet.\n" ..
		"Ask an agent for one, or use Install\nin the Lua Editor.", h = 70 }
local dir = ui.apps_dir()

local function load_list()
	list.items = {}
	list.selected = nil
	for _, file in ipairs(dir and ui.list_dir(dir) or {}) do
		if file.name:find("%.lua$") then
			local path = dir .. "/" .. file.name
			local f = io.open(path)
			local first = f and f:read("l") or ""
			if f then f:close() end
			list.items[#list.items + 1] = { path = path,
				text = first:match("App: ([^,%]]+)") or
					file.name:gsub("%.lua$", ""),
				icon = first:match("Icon: ([%w%-]+)") or
					"applications-generic" }
		end
	end
	table.sort(list.items, function(a, b) return a.text < b.text end)
	list.hidden = #list.items == 0
	empty.hidden = not list.hidden
end

local function with_selected(func)
	return function()
		local item = list.items[list.selected or 0]
		if item then func(item) end
	end
end

local function open(item)
	ui.run_program('/app/lua -g "' .. item.path .. '"')
end

list.on_open = function(_, _, item) open(item) end
win:button { x = 14, y = -46, w = 100, text = "Open", primary = true,
	on_click = with_selected(open) }
win:button { x = 124, y = -46, w = 100, text = "Edit",
	on_click = with_selected(function(item)
		ui.run_program('/app/lua -g /usr/share/lua/editor.lua "' ..
			item.path .. '"')
	end) }
win:button { x = -114, y = -46, w = -14, text = "Remove",
	on_click = with_selected(function(item)
		if ui.ask("My Apps", "Remove " .. item.text ..
		    "? This cannot be undone.", "Remove", "Keep") then
			local ok, message = os.remove(item.path)
			if not ok then ui.message("My Apps", message) end
			load_list()
		end
	end) }

load_list()
ui.run()
