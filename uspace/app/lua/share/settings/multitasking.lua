-- Settings: windows and running programs

local ui = require "ui"
local desktop = require "helenos.desktop"
local settings = require "helenos.settings"
local try = require("settings.view").try

return { name = "Multitasking", icon = "windows", live = true,
	keywords = "windows menus task manager close minimize snap snapping " ..
		"tile halves shortcuts rectangle",
	build = function(p)
		p:group("Top Bar", "Programs which are already open keep their menus " ..
			"where they are.")
		p:setting("multitasking.panel_menus")

		p:group("Windows")
		p:link { title = "Window Snapping", icon = "windows",
			text = "Shortcuts, edges of the screen and gaps",
			page = require "settings.snapping" }

		p:group("Open Windows")
		local list = settings.windows()
		for _, w in ipairs(list) do
			p:menu { title = w.title ~= "" and w.title or "(no name)",
				value = w.minimized and "Minimized" or "", items = {
					{ text = "Show", icon = "windows", on_click = function()
						try(settings.window(w.id, "activate"))
					end },
					{ text = "Minimize", icon = "down", on_click = function()
						try(settings.window(w.id, "minimize"))
					end },
					{ text = "Close", icon = "close", on_click = function()
						try(settings.window(w.id, "close"))
					end } } }
		end
		if #list == 0 then p:info { title = "There are no windows" } end

		p:group("Programs")
		p:link { title = "Task Manager", icon = "system-monitor",
			text = "Processors, memory and running tasks",
			on_click = function() desktop.run("/app/taskmgr") end }
	end }
