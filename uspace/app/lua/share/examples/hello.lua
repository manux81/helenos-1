-- The smallest useful program: a window with a button

local ui = require "ui"

local win = ui.window { title = "Hello", width = 300, height = 150 }
local label = win:label { x = 20, y = 24, w = -20, text = "Hello from Lua!",
	size = 18, align = "center" }
local count = 0

win:button { x = 90, y = 80, w = 120, text = "Click me", primary = true,
	on_click = function()
		count = count + 1
		label.text = "Clicked " .. count .. " times"
	end }

ui.run()
