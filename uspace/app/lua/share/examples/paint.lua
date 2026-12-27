-- Drawing with the mouse

local ui = require "ui"

local win = ui.window { title = "Paint", width = 560, height = 400,
	resizable = true, icon = "applications-painting" }
local palette = { 0xffffff, 0xf0b95a, 0xff7b7b, 0x62d26f, 0x5aa9f0, 0xb48cf2 }
local color = palette[2]
local strokes = {}

win:canvas { x = 0, y = 46, own_colors = true, -- it is a picture
	on_draw = function(g, w, h)
		g:rect(0, 0, w, h, ui.colors.paper)
		for _, s in ipairs(strokes) do
			if #s.points == 2 then
				g:circle(s.points[1], s.points[2], s.width / 2, s.color)
			else
				g:lines(s.points, s.color, s.width)
			end
		end
	end,
	on_mouse = function(e)
		if not e.left then return end
		if e.kind == "down" then
			strokes[#strokes + 1] = { points = {}, color = color,
				width = win.size_slider.value }
		end
		local s = strokes[#strokes]
		if s and (e.kind == "down" or e.kind == "drag") then
			local n = #s.points
			s.points[n + 1], s.points[n + 2] = e.x, e.y
		end
	end }

for i, c in ipairs(palette) do
	win:canvas { x = 10 + (i - 1) * 32, y = 9, w = 28, h = 28,
		own_colors = true,
		on_draw = function(g)
			g:circle(14, 14, 10, c)
			if c == color then g:circle(14, 14, 13, c, 1.5) end
		end,
		on_mouse = function(e)
			if e.kind == "down" then color = c end
		end }
end
win.size_slider = win:slider { x = 214, y = 11, w = 120, min = 1, max = 24,
	value = 4 }
win:button { x = -166, y = 8, w = 74, text = "Undo",
	on_click = function() table.remove(strokes) end }
win:button { x = -84, y = 8, w = 74, text = "Clear",
	on_click = function() strokes = {} end }

ui.run()
