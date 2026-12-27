--[[ App: Clock and Calendar, Icon: clock ]] local ui = require "ui"

local C = ui.colors
local days = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" }
local settings = ui.load("clock-widget", { monday = true, seconds = false })
local shift = 0 -- shown month, 0 is the current one

local win = ui.window { title = "Clock and Calendar", mode = "widget",
	width = 300, height = 300, icon = "clock" }

local function text_right(g, x, y, text, color, size)
	g:text(x - ui.text_width(text, size), y, text, color, size)
end

win.on_draw = function(g, w)
	local now = os.date("*t")
	g:text(18, 14, os.date(settings.seconds and "%H:%M:%S" or "%H:%M"),
		C.text, 38)
	text_right(g, w - 18, 22, os.date("%A"), C.text, 14)
	text_right(g, w - 18, 42, os.date("%d %B %Y"), C.dim, 12)
	g:rect(18, 70, w - 36, 1, C.line)

	-- Noon is safe when clocks change
	local first = os.date("*t", os.time { year = now.year,
		month = now.month + shift, day = 1, hour = 12 })
	local count = os.date("*t", os.time { year = first.year,
		month = first.month + 1, day = 0, hour = 12 }).day
	g:text(18, 80, os.date("%B %Y", os.time(first)), C.text, 14)

	local start = settings.monday and 1 or 0
	local cell = (w - 28) / 7
	local function draw(text, column, y, color)
		g:text(14 + column * cell + (cell - ui.text_width(text, 13)) / 2, y,
			text, color, 13)
	end
	for i = 0, 6 do draw(days[(i + start) % 7 + 1], i, 106, C.dim) end
	local column = (first.wday - 1 - start) % 7
	for day = 1, count do
		local place = column + day - 1
		local x, y = place % 7, 130 + place // 7 * 27
		local today = shift == 0 and day == now.day
		if today then
			g:circle(14 + x * cell + cell / 2, y + 9, 12.5, C.accent)
		end
		draw(tostring(day), x, y, today and C.accent_text or
			(x + start) % 7 % 6 == 0 and C.dim or C.text)
	end
end

win:button { x = -66, y = 76, w = 24, h = 24, icon = "back",
	on_click = function() shift = shift - 1 end }
win:button { x = -38, y = 76, w = 24, h = 24, icon = "forward",
	on_click = function() shift = shift + 1 end }

local function save()
	ui.save("clock-widget", settings)
end

win.menu = {
	{ text = "This Month", icon = "calendar",
		on_click = function() shift = 0 end },
	{ text = "Show or Hide Seconds", icon = "clock", on_click = function()
		settings.seconds = not settings.seconds
		save()
	end },
	{ text = "Week Starts on Monday or Sunday", icon = "calendar",
		on_click = function()
			settings.monday = not settings.monday
			save()
		end }
}

ui.timer(1, function() end)
ui.run()
