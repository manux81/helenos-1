--[[ App: System Monitor, Icon: system-monitor ]] local ui = require "ui"
-- What the processor and the memory are doing

local core = require "helenos.core"

local C = ui.colors
local MOST = 60 -- samples in the chart
local samples = {}
local last
local now = { cpu = 0, used = 0, total = 0, tasks = 0, time = 0, top = {} }

local win = ui.window { title = "System Monitor", mode = "widget",
	width = 300, height = 210, icon = "system-monitor", resizable = true,
	refresh = 3 }

function win.on_refresh()
	local s = core.statistics()
	local cycles = {}
	for _, task in ipairs(s.tasks) do cycles[task.id] = task.cycles end
	if last then
		local busy, idle = s.busy - last.busy, s.idle - last.idle
		now.cpu = busy + idle > 0 and busy / (busy + idle) or 0
		samples[#samples + 1] = now.cpu
		if #samples > MOST then table.remove(samples, 1) end
		now.top = {}
		for _, task in ipairs(s.tasks) do
			local used = task.cycles - (last.cycles[task.id] or task.cycles)
			if used > 0 and busy + idle > 0 then
				now.top[#now.top + 1] = { used / (busy + idle),
					task.name:match("([^/:]*)$") }
			end
		end
		table.sort(now.top, function(a, b) return a[1] > b[1] end)
	end
	now.used, now.total = s.memory_used or 0, s.memory or 0
	now.tasks, now.time = #s.tasks, s.time
	last = { busy = s.busy, idle = s.idle, cycles = cycles }
end

local function percent(value)
	return string.format("%.0f%%", value * 100)
end

local function right(g, x, y, text, color, size)
	g:text(x - ui.text_width(text, size), y, text, color, size)
end

function win.on_draw(g, w, h)
	g:text(18, 14, "Processor", C.dim, 13)
	right(g, w - 18, 12, percent(now.cpu), C.text, 16)
	local chart = h - 144
	if chart > 20 then
		g:box(18, 36, w - 36, chart, 4, C.paper)
		if #samples > 1 then
			local step = (w - 36) / (MOST - 1)
			local first = w - 18 - (#samples - 1) * step
			local line, area = {}, { first, 36 + chart }
			for i, value in ipairs(samples) do
				local x = first + (i - 1) * step
				local y = 36 + (chart - 3) * (1 - value) + 1
				line[#line + 1], line[#line + 2] = x, y
				area[#area + 1], area[#area + 2] = x, y
			end
			area[#area + 1], area[#area + 2] = w - 18, 36 + chart
			g:polygon(area, C.info | 0x40000000)
			g:lines(line, C.info, 1.5)
		end
	end

	local y = h - 98
	local part = now.total > 0 and now.used / now.total or 0
	g:text(18, y, "Memory", C.dim, 13)
	right(g, w - 18, y, string.format("%.0f of %.0f MiB", now.used / 2^20,
		now.total / 2^20), C.text, 13)
	g:box(18, y + 20, w - 36, 6, 3, C.button_border)
	if part > 0.02 then
		g:box(18, y + 20, (w - 36) * part, 6, 3, part > 0.9 and C.bad or
			C.good)
	end

	for i = 1, 2 do
		local top = now.top[i]
		if top then
			g:text(18, y + 18 + i * 17, top[2], C.text, 12, "sans", w - 90)
			right(g, w - 18, y + 18 + i * 17, string.format("%.1f%%",
				top[1] * 100), C.dim, 12)
		end
	end
	g:text(18, h - 22, string.format("%d tasks, up %d:%02d:%02d", now.tasks,
		now.time // 3600, now.time // 60 % 60, now.time // 1 % 60), C.off, 11)
end

win.menu = { { text = "Open Task Manager", icon = "system-monitor",
	on_click = function() require("helenos.desktop").run("/app/taskmgr") end } }

ui.run()
