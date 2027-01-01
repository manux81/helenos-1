-- Tools for developers of pages: requests of a page and what takes its time

local ui = require "ui"
local json = require "json"
local colors = ui.colors

local devtools = {}

local ROW, HEAD, DETAILS = 24, 26, 118
local BAR = 40

-- Kinds of work in the order of the engine: name, title, color
local WORK = {
	{ "html", "HTML", "#4a90e2" },
	{ "css", "Style sheets", "#a878dc" },
	{ "compile", "Script reading", "#b98a2a" },
	{ "scripts", "Scripts", "#dcae34" },
	{ "boxes", "Style and boxes", "#e07296" },
	{ "layout", "Layout", "#e07a3c" },
	{ "pictures", "Pictures", "#45b08c" },
	{ "fonts", "Fonts", "#8c98aa" },
	{ "unpack", "Unpacking", "#3fb2c8" },
	{ "draw", "Drawing", "#6abf4b" }
}

local function time_text(us)
	if us >= 10000000 then return string.format("%.0f s", us / 1000000) end
	if us >= 1000000 then return string.format("%.2f s", us / 1000000) end
	if us >= 10000 then return string.format("%.0f ms", us / 1000) end
	return string.format("%.1f ms", us / 1000)
end

local function size_text(n)
	if n >= 1048576 then return string.format("%.1f MB", n / 1048576) end
	if n >= 1024 then return string.format("%.1f KB", n / 1024) end
	return string.format("%d B", n)
end

local function split(url)
	local host, path = url:match("^%w+://([^/]*)([^?#]*)")
	local name = (path or ""):match("([^/]+)/?$")
	return host or "", name or host or url
end

local function short_type(r)
	local t = r.type:match("^[^;]*"):lower()
	return t:match("javascript") and "js" or t:match("^image/(%w+)") or
		t:match("^text/(%w+)") or t:match("font") and "font" or
		t:match("/(.+)$") or ""
end

local function right(g, x, y, text, color, size)
	g:text(x - ui.text_width(text, size), y, text, color, size)
end

-- Distance of marks on an axis in microseconds, about count of them
local function axis_step(length, count)
	local step = 1000
	while length / step > count do
		if length / (step * 2) <= count then return step * 2 end
		if length / (step * 5) <= count then return step * 5 end
		step = step * 10
	end
	return step
end

local function draw_axis(g, x, y, w, h, length)
	local step = axis_step(length, math.max(w // 80, 1))
	local at = step
	while at < length do
		local mark = x + math.floor(at / length * w)
		g:line(mark + 0.5, y, mark + 0.5, y + h, colors.line, 1)
		g:text(mark + 4, y + 4, time_text(at), colors.dim, 11)
		at = at + step
	end
end

-- Open tools. get_view returns the view which is shown now, reload loads its
-- page again.
function devtools.open(kind, get_view, reload)
	local win = ui.window { title = "Developer Tools", width = 900,
		height = 560, resizable = true, icon = "chart" }
	local tool = { kind = kind }
	local network, work = { requests = {} }, { sums = {}, slices = {} }
	local texts = {}
	local top, selected = 0, nil
	local buttons = {}

	local function ask()
		local view = get_view()
		if view and view.view and not view.failed then
			view.view.handle:ask(tool.kind == "network" and "network" or
				"performance")
		end
	end

	local function choose(what)
		tool.kind = what
		for name, b in pairs(buttons) do
			b.text_color = name == what and colors.accent or nil
		end
		top = 0
		ask()
	end

	buttons.network = win:button { x = 8, y = 6, w = 96, text = "Network",
		on_click = function() choose("network") end }
	buttons.performance = win:button { x = 110, y = 6, w = 116,
		text = "Performance",
		on_click = function() choose("performance") end }
	win:button { x = -104, y = 6, w = 96, text = "Reload", icon = "refresh",
		on_click = function()
			selected = nil
			reload()
		end }

	local canvas = win:canvas { x = 0, y = BAR, w = 0, h = 0,
		own_colors = true }

	-- Requests ---------------------------------------------------------------

	local function details(g, r, y, w)
		local line = y + 8

		local function put(name, value, color)
			g:text(12, line, name, colors.dim, 12)
			g:text(110, line, value, color or colors.text, 12, nil, w - 122)
			line = line + 18
		end

		g:rect(0, y, w, DETAILS, colors.raised)
		g:line(0, y + 0.5, w, y + 0.5, colors.line, 1)
		put("Address", r.url)
		put("Answer", r.error and r.error or r.status == 0 and "Waiting" or
			r.method .. " " .. r.status .. "   " .. r.type,
			r.error and colors.bad)
		put("Size", size_text(r.received) .. " transferred, " ..
			size_text(r.size) .. " after unpacking")
		put("Connection", r.kept and "Not needed, the answer was in the cache" or
			r.reused and "Used again" or r.connected and
			"New, " .. time_text(r.connected - r.start) or "Not made yet")
		put("Waiting", r.headers and time_text(r.headers -
			(r.connected or r.start)) .. " for the server" or "-")
		put("Receiving", r["end"] and r.headers and
			time_text(r["end"] - r.headers) or "-")
	end

	local function draw_network(g, w, h)
		local list = network.requests
		local bottom = h - ROW - (selected and DETAILS or 0)
		local graph = math.max(w * 11 // 20, 420)
		local length = 1000
		local received, size, failed, last = 0, 0, 0, 0

		for _, r in ipairs(list) do
			last = math.max(last, r["end"] or network.now)
			received = received + r.received
			size = size + r.size
			if r.error or r.status >= 400 then failed = failed + 1 end
		end
		length = math.max(last * 21 // 20, length)
		top = math.max(math.min(top, #list - (bottom - HEAD) // ROW), 0)

		g:rect(0, 0, w, h, colors.paper)
		g:rect(0, 0, w, HEAD, colors.raised)
		g:text(12, 6, "Status", colors.dim, 12)
		g:text(62, 6, "File", colors.dim, 12)
		g:text(graph - 210, 6, "Type", colors.dim, 12)
		right(g, graph - 84, 6, "Size", colors.dim, 12)
		right(g, graph - 12, 6, "Time", colors.dim, 12)
		draw_axis(g, graph, 0, w - graph, bottom, length)
		g:line(0, HEAD - 0.5, w, HEAD - 0.5, colors.line, 1)

		local rows = g:part(0, HEAD, w, math.max(bottom - HEAD, 1))
		for i = 1, (bottom - HEAD) // ROW + 1 do
			local r = list[top + i]
			if not r then break end
			local y = (i - 1) * ROW
			local bad = r.error or r.status >= 400
			local host, name = split(r.url)
			local stop = r["end"] or network.now

			if r.id == selected then
				rows:rect(0, y, w, ROW, colors.stripe)
			end
			rows:text(12, y + 5, r.error and "Error" or r.status > 0 and
				tostring(r.status) or "...", bad and colors.bad or
				colors.dim, 12)
			local width = math.min(ui.text_width(name, 13), graph - 290)
			rows:text(62, y + 4, name, colors.text, 13, nil, graph - 290)
			if graph - 290 - width > 60 then
				rows:text(72 + width, y + 5, host, colors.dim, 11, nil,
					graph - 300 - width)
			end
			rows:text(graph - 210, y + 5, short_type(r), colors.dim, 12,
				nil, 60)
			right(rows, graph - 84, y + 5, r.kept and "cache" or size_text(r.received),
				colors.dim, 12)
			right(rows, graph - 12, y + 5, time_text(stop - r.start),
				colors.text, 12)

			-- Connecting, waiting for the server, receiving
			local from = r.start
			local function part(to, color)
				if not to then return end
				local x0 = graph + math.floor(from / length * (w - graph))
				local x1 = graph + math.floor(to / length * (w - graph))
				rows:rect(x0, y + 7, math.max(x1 - x0, 2), ROW - 14, color)
				from = to
			end
			if not r.reused and not r.kept then
				part(r.connected or stop, "#dcae34")
			end
			if r.connected or r.reused then
				part(r.headers or stop, "#8c98aa")
			end
			if r.headers then part(stop, "#4a90e2") end
		end

		for _, r in ipairs(list) do
			if r.id == selected then details(g, r, bottom, w) end
		end
		g:rect(0, h - ROW, w, ROW, colors.raised)
		g:line(0, h - ROW + 0.5, w, h - ROW + 0.5, colors.line, 1)
		g:text(12, h - ROW + 5, string.format("%d requests   %s " ..
			"transferred   %s unpacked   %s%s", #list, size_text(received),
			size_text(size), time_text(last), failed > 0 and "   " ..
			failed .. " failed" or ""), colors.dim, 12)
		local x = w - 12
		for _, item in ipairs { { "Receiving", "#4a90e2" },
		    { "Waiting", "#8c98aa" }, { "Connecting", "#dcae34" } } do
			right(g, x, h - ROW + 5, item[1], colors.dim, 12)
			x = x - ui.text_width(item[1], 12) - 14
			g:rect(x, h - ROW + 8, 9, 9, item[2])
			x = x - 14
		end
	end

	-- Work --------------------------------------------------------------------

	local function draw_work(g, w, h)
		local left, lane = 210, 22
		local length = math.max(work.loaded or work.now or 0,
			work.first_drawn or 0, 1000) * 21 // 20
		local busy, most = 0, 1

		for _, s in ipairs(work.sums) do
			busy = busy + s.time
			most = math.max(most, s.time)
		end
		g:rect(0, 0, w, h, colors.paper)

		local cards = {
			{ "First shown", work.first_drawn },
			{ "Loaded", work.loaded },
			{ "Work of the engine", busy }
		}
		for i, card in ipairs(cards) do
			local x = 12 + (i - 1) * 190
			g:text(x, 12, card[1], colors.dim, 12)
			g:text(x, 28, card[2] and time_text(card[2]) or "...",
				colors.text, 22)
		end

		local y = 70
		g:text(12, y + 4, "While the page was loading", colors.dim, 12)
		draw_axis(g, left, y, w - left - 12, HEAD + #WORK * lane, length)
		y = y + HEAD
		for i, kind in ipairs(WORK) do
			local sum = work.sums[i]
			g:rect(12, y + 6, 10, 10, kind[3])
			g:text(30, y + 4, kind[2], colors.text, 12)
			right(g, left - 12, y + 4, sum and time_text(sum.time) or "",
				colors.dim, 12)
			g:line(0, y + lane - 0.5, w, y + lane - 0.5, colors.line, 1)
			y = y + lane
		end
		local graph = g:part(left, 70 + HEAD, math.max(w - left - 12, 1),
			#WORK * lane)
		for _, s in ipairs(work.slices) do
			if s[2] < length then
				local x = math.floor(s[2] / length * (w - left - 12))
				local sw = math.floor(s[3] / length * (w - left - 12))
				graph:rect(x, s[1] * lane + 4, math.max(sw, 1), lane - 8,
					WORK[s[1] + 1][3])
			end
		end

		y = y + 14
		g:text(12, y, "Longest pieces of work", colors.dim, 12)
		y = y + 22
		for i = top + 1, #work.longest do
			local s = work.longest[i]
			if y > h - 18 then break end
			g:rect(12, y + 3, 10, 10, WORK[s[1] + 1][3])
			g:text(30, y, WORK[s[1] + 1][2], colors.text, 12)
			right(g, left - 12, y, time_text(s[3]), colors.text, 12)
			g:text(left, y, "at " .. time_text(s[2]), colors.dim, 12)
			g:text(left + 90, y, s[4] or "", colors.dim, 12, nil,
				w - left - 102)
			y = y + 20
		end
	end

	function canvas.on_draw(g, w, h)
		if tool.kind == "network" then
			draw_network(g, w, h)
		else
			draw_work(g, w, h)
		end
	end

	function canvas.on_mouse(e)
		if e.scroll then
			top = math.max(top + (e.scroll > 0 and 3 or -3), 0)
			if tool.kind ~= "network" then
				top = math.min(top, math.max(#work.longest - 3, 0))
			end
			return
		end
		if e.kind ~= "down" then return false end
		if tool.kind == "network" and e.y > HEAD then
			local r = network.requests[top + (e.y - HEAD) // ROW + 1]
			local _, h = win:size()
			h = h - BAR - ROW - (selected and DETAILS or 0)
			if e.y < h then
				selected = r and r.id ~= selected and r.id or nil
			end
		end
	end

	-- Answers come in the background --------------------------------------------

	local function take()
		local view = get_view()
		if not view or not view.view then return end
		-- The window with the page was closed
		if view.view.closed then
			win:close()
			return
		end
		local what, text = view.view.handle:answer()
		if text and text ~= texts[what] then
			local data = json.decode(text)
			texts[what] = text
			if data and what == "network" then
				network = data
			elseif data then
				work = data
				work.longest = {}
				for i, s in ipairs(work.slices) do work.longest[i] = s end
				table.sort(work.longest, function(a, b)
					return a[3] > b[3]
				end)
				while #work.longest > 60 do table.remove(work.longest) end
			end
			win.dirty = true
		end
	end

	work.longest = {}
	choose(kind)
	local timer = ui.timer(0.5, function()
		take()
		if not tool.closed then ask() end
	end)
	-- Other windows do not change
	timer.quiet = true
	function win.on_close()
		timer:stop()
		tool.closed = true
	end

	tool.show = choose
	return tool
end

return devtools
