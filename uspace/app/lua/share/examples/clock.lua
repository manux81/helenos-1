-- Clock drawn by vector graphics

local ui = require "ui"

local win = ui.window { title = "Lua Clock", width = 280, height = 320,
	resizable = true, icon = "clock" }

local function hand(g, cx, cy, turn, length, width, color)
	local a = turn * 2 * math.pi
	g:line(cx, cy, cx + math.sin(a) * length, cy - math.cos(a) * length,
		color, width)
end

win:canvas { on_draw = function(g, w, h)
	local t = os.date("*t")
	local cx, cy = w / 2, (h - 36) / 2 + 4
	local r = math.min(w, h - 36) / 2 - 12

	g:circle(cx, cy, r, ui.colors.paper)
	g:circle(cx, cy, r, ui.colors.border, 2)
	for i = 0, 59 do
		local a = i / 60 * 2 * math.pi
		local from = i % 5 == 0 and r - 12 or r - 6
		g:line(cx + math.sin(a) * from, cy - math.cos(a) * from,
			cx + math.sin(a) * (r - 4), cy - math.cos(a) * (r - 4),
			i % 5 == 0 and ui.colors.text or ui.colors.off,
			i % 5 == 0 and 2 or 1)
	end

	local minutes = t.min + t.sec / 60
	hand(g, cx, cy, (t.hour % 12 + minutes / 60) / 12, r * 0.5, 5,
		ui.colors.text)
	hand(g, cx, cy, minutes / 60, r * 0.75, 3, ui.colors.text)
	hand(g, cx, cy, t.sec / 60, r * 0.82, 1.5, ui.colors.accent)
	g:circle(cx, cy, 5, ui.colors.accent)

	local text = os.date("%d.%m.%Y  %H:%M:%S")
	g:text((w - ui.text_width(text)) // 2, h - 28, text, ui.colors.dim)
end }

ui.timer(1, function() end) -- the window is drawn again after each call
ui.run()
