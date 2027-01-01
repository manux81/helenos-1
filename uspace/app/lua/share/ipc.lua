-- IPC Inspector: shows what makes the system slow
--
-- Programs in HelenOS ask servers for everything: files, windows, network. A
-- program which waits for an answer does nothing else, so a bottleneck is
-- where most of the time is spent waiting. This program measures it, finds the
-- server at the end of the chain and says it in plain words.

local ui = require "ui"
local core = require "helenos.core"

local C = ui.colors
local GOOD, WARN, BAD = C.good, 0xf0b95a, 0xff6b6b
local ME = core.task_id()

-- What the servers are for
local ABOUT = {
	display = "draws all windows", vfs = "opens and reads files",
	loc = "finds services by name", ns = "connects programs together",
	console = "text consoles", input = "keyboard and mouse",
	output = "text screen", tcp = "network connections", udp = "network",
	inetsrv = "Internet addresses", dnsrsrv = "names of Internet servers",
	dhcp = "network settings", nconfsrv = "network settings",
	fat = "files on a FAT disk", exfat = "files on an exFAT disk",
	ext4fs = "files on an ext4 disk", cdfs = "files on a CD",
	tmpfs = "files in memory", locfs = "devices as files",
	vbd = "partitions of disks", vol = "mounts disks",
	["ata_bd"] = "disk", ["pci-ide"] = "disk", ["isa-ide"] = "disk",
	kfb = "screen", ["cmos-rtc"] = "clock of the computer",
	e1000 = "network card",
	devman = "finds devices and drivers", e1k = "network card",
	loader = "starts programs", taskmon = "watches programs which crash",
	clipboard = "copy and paste", hound = "sound", klog = "kernel messages",
	logger = "system log", rfb = "remote desktop", pci = "devices",
	kernel = "the kernel itself", init = "starts the system",
	toarudesk = "panel, dock and wallpaper", agents = "AI agents",
	terminal = "terminal", lua = "a program in Lua",
	taskmgr = "Task Manager", vterm = "terminal", ps2mouse = "mouse",
	usbhid = "USB keyboard and mouse", i8042 = "keyboard and mouse",
	xboxpad = "gamepad"
}

-- Drivers which only wait until somebody uses the mouse or the keyboard
local WAITS_FOR_USER = { usbhid = true, usbhub = true, input = true,
	ps2mouse = true, xtkbd = true, xboxpad = true }
local EVERY = 2 -- seconds

local win = ui.window { title = "IPC Inspector", width = 920, height = 600,
	resizable = true, icon = "ipc" }

local tasks = {}	-- by number: { id, name, cpu }
local links = {}	-- by "from>to": { from, to, rate, wait, load }
local problems = {}
local history = {}
local previous
local paused = false
local selected		-- number of a task
local over		-- number of a task under the mouse
local verdict, reason, state = "Measuring...",
	"The first result will be here in a moment.", C.dim

-- Texts ------------------------------------------------------------------------

local function name(id)
	local t = tasks[id]
	return t and t.name or "task " .. id
end

local function milliseconds(seconds)
	local ms = seconds * 1000
	if ms >= 100 then return string.format("%.0f ms", ms) end
	if ms >= 1 then return string.format("%.1f ms", ms) end
	return string.format("%.0f µs", ms * 1000)
end

local function count(rate)
	if rate >= 10000 then return string.format("%.0fk", rate / 1000) end
	if rate >= 1000 then return string.format("%.1fk", rate / 1000) end
	return string.format(rate >= 10 and "%.0f" or "%.1f", rate)
end

local function percent(part)
	-- A program may wait for more answers at once
	return string.format("%.0f%%", math.min(part, 1) * 100)
end

-- Measuring --------------------------------------------------------------------

local function smooth(old, new)
	return old and old * 0.5 + new * 0.5 or new
end

local function measure()
	local now = core.statistics()
	local before = previous
	previous = now
	now.by_link, now.by_task = {}, {}
	for _, l in ipairs(now.links) do
		-- There may be more connections between the same programs
		local key = l.from .. ">" .. l.to
		local sum = now.by_link[key] or { from = l.from, to = l.to,
			calls = 0, wait = 0 }
		sum.calls, sum.wait = sum.calls + l.calls, sum.wait + l.wait
		now.by_link[key] = sum
	end
	for _, t in ipairs(now.tasks) do now.by_task[t.id] = t end
	if not before then return false end

	local dt = math.max(now.time - before.time, 0.1)
	local cpu_time = (now.busy + now.idle - before.busy - before.idle) /
		math.max(now.cpus, 1)
	local new_tasks, new_links = {}, {}
	for id, t in pairs(now.by_task) do
		local old = before.by_task[id]
		local used = old and cpu_time > 0 and
			math.max(t.cycles - old.cycles, 0) / cpu_time or 0
		-- Only the end of a path like /srv/hid/display
		new_tasks[id] = { id = id, name = t.name:match("[^/:]+$") or t.name,
			cpu = smooth(tasks[id] and tasks[id].cpu, used) }
	end
	for key, l in pairs(now.by_link) do
		local old = before.by_link[key] or { calls = 0, wait = 0 }
		local calls = math.max(l.calls - old.calls, 0)
		local wait = math.max(l.wait - old.wait, 0)
		local last = links[key]
		local from = new_tasks[l.from]
		local each = calls > 0 and wait / calls or 0
		-- Something like "tell me when a key is pressed" takes long, but
		-- nobody is slowed down by it
		local events = each > 0.25 and calls / dt < 4 or
			from and WAITS_FOR_USER[from.name] and each > 0.002
		if events then calls, wait = 0, 0 end
		local link = { from = l.from, to = l.to,
			rate = smooth(last and last.rate, calls / dt),
			load = smooth(last and last.load, wait / dt),
			events = events }
		link.wait = link.rate > 0.01 and link.load / link.rate or 0
		if link.rate > 0.05 and new_tasks[l.from] and new_tasks[l.to] and
		    l.from ~= l.to and l.from ~= ME and l.to ~= ME then
			new_links[key] = link
		end
	end
	tasks, links = new_tasks, new_links
	return true
end

-- Looking for bottlenecks --------------------------------------------------------

local function color_of(link)
	if link.load >= 0.5 then return BAD end
	if link.load >= 0.15 then return WARN end
	return GOOD
end

-- Follow the chain to the server which really does the work
local function find_cause(id, seen)
	local worst
	for _, l in pairs(links) do
		if l.from == id and not seen[l.to] and
		    (not worst or l.load > worst.load) then
			worst = l
		end
	end
	if worst and worst.load >= 0.3 and
	    (tasks[id] and tasks[id].cpu or 0) < 0.3 then
		seen[worst.to] = true
		return find_cause(worst.to, seen)
	end
	return id
end

local function analyze()
	problems = {}
	local most = 0
	for _, l in pairs(links) do
		most = math.max(most, l.load)
		if l.load >= 0.15 then
			problems[#problems + 1] = { color = color_of(l),
				weight = l.load, link = l, task = l.to,
				title = name(l.from) .. " waits for " .. name(l.to),
				text = milliseconds(l.wait) .. " for each of " ..
					count(l.rate) .. " calls a second" }
		elseif l.rate >= 3000 then
			problems[#problems + 1] = { color = WARN, link = l,
				weight = 0.1, task = l.from,
				title = name(l.from) .. " asks " .. name(l.to) ..
					" too often",
				text = count(l.rate) .. " small calls a second" }
		end
	end
	for id, t in pairs(tasks) do
		if t.cpu >= 0.3 and id ~= ME and t.name ~= "kernel" then
			problems[#problems + 1] = { weight = t.cpu, task = id,
				color = t.cpu >= 0.7 and BAD or WARN,
				title = name(id) .. " is computing",
				text = "it uses " .. percent(t.cpu) .. " of a processor" }
		end
	end
	table.sort(problems, function(a, b) return a.weight > b.weight end)
	history[#history + 1] = math.min(most, 1)
	if #history > 90 / EVERY then table.remove(history, 1) end

	local p = problems[1]
	if not p then
		verdict, state = "No bottleneck", GOOD
		reason = "Programs get their answers quickly."
		return
	end
	state = p.color
	verdict = p.title
	if not p.link then
		reason = "This is normal if it has a lot of work. Otherwise it may " ..
			"be stuck in a loop."
		return
	end
	local cause = find_cause(p.link.to, { [p.link.from] = true,
		[p.link.to] = true })
	local busy = tasks[cause] and tasks[cause].cpu or 0
	if cause ~= p.link.to then
		reason = "The time is lost in " .. name(cause) ..
			(ABOUT[name(cause)] and " (" .. ABOUT[name(cause)] .. ")" or "")
	else
		reason = name(cause) .. (ABOUT[name(cause)] and " (" ..
			ABOUT[name(cause)] .. ")" or "") .. " takes " ..
			milliseconds(p.link.wait) .. " for one answer"
	end
	reason = reason .. (busy >= 0.3 and ", it uses " .. percent(busy) ..
		" of a processor." or p.link.rate >= 500 and
		", many calls could be joined to one." or ".")
end

-- Top: the answer in one sentence -------------------------------------------------

win:canvas { x = 0, y = 0, w = 0, h = 92, on_draw = function(g, w)
	g:circle(40, 44, 20, state | 0x30000000)
	g:circle(40, 44, 10, state)
	g:text(74, 18, verdict, C.text, 22, "sans", w - 330)
	g:text(74, 52, reason, C.dim, 13, "sans", w - 330)

	-- How it was in the last minute and a half
	local x0, y0, cw, ch = w - 236, 16, 216, 46
	g:box(x0, y0, cw, ch, 6, C.paper)
	if #history > 1 then
		local points = {}
		for i, v in ipairs(history) do
			points[#points + 1] = x0 + cw - (#history - i) * cw / (90 / EVERY - 1)
			points[#points + 1] = y0 + ch - 4 - v * (ch - 8)
		end
		g:part(x0, y0, cw, ch):lines((function()
			local p = {}
			for i = 1, #points, 2 do
				p[i], p[i + 1] = points[i] - x0, points[i + 1] - y0
			end
			return p
		end)(), state, 2)
	end
	g:text(x0, y0 + ch + 3, "Longest waiting, last 90 seconds", C.dim, 11)
end }

-- Left: what slows the system down, the worst first --------------------------------

local CARD = 72

win:canvas { x = 0, y = 92, w = 320, h = -52,
	on_draw = function(g, w, h)
		g:rect(0, 0, w + 1, 1, C.line)
		g:text(20, 14, "What slows it down", C.dim, 12)
		if #problems == 0 then
			g:box(20, 38, w - 40, 84, 8, C.raised)
			g:icon("check", 34, 66, 26, GOOD)
			g:text(74, 62, "Nothing", C.text, 15)
			g:text(74, 82, "Nobody waits for long", C.dim, 12)
			return
		end
		for i, p in ipairs(problems) do
			local y = 38 + (i - 1) * (CARD + 8)
			if y + CARD > h then break end
			local on = p.task == (over or selected)
			g:box(20, y, w - 40, CARD, 8, on and C.select or C.raised)
			g:box(20, y, 4, CARD, 2, p.color)
			g:text(36, y + 9, p.title, C.text, 14, "sans", w - 72)
			g:text(36, y + 29, p.text, C.dim, 12, "sans", w - 72)
			g:box(36, y + 53, w - 120, 6, 3, C.paper)
			g:box(36, y + 53, math.max((w - 120) *
				math.min(p.weight, 1), 6), 6, 3, p.color)
			g:text(w - 72, y + 47, percent(p.weight), p.color, 13)
		end
	end,
	on_mouse = function(e)
		if e.kind == "down" then
			local p = problems[(e.y - 38) // (CARD + 8) + 1]
			selected = p and p.task ~= selected and p.task or nil
		end
		return e.kind ~= "move"
	end }

-- Right: map of who asks and who answers ----------------------------------------------

local places = {} -- { x, y, w, h, id }

local function shade(color, alpha)
	return color & 0xffffff | alpha << 24
end

local function draw_map(g, w, h)
	places = {}
	g:rect(0, 0, 1, h, C.line)
	g:rect(0, 0, w, 1, C.line)
	g:text(24, 14, "Who asks", C.dim, 12)
	g:text(w - 190, 14, "Who answers", C.dim, 12)

	-- Only the most important links, or those of the selected program
	local focus = selected and tasks[selected] and selected
	local shown = {}
	for _, l in pairs(links) do
		if not focus or l.from == focus or l.to == focus then
			shown[#shown + 1] = l
		end
	end
	local function weight(l) return l.load + l.rate / 20000 end
	table.sort(shown, function(a, b) return weight(a) > weight(b) end)

	local box_h, gap = 40, 10
	local most = math.max((h - 48) // (box_h + gap), 1)
	local left, right, at = {}, {}, { {}, {} }
	local used = {}
	for _, l in ipairs(shown) do
		local a, b = at[1][l.from], at[2][l.to]
		if (a or #left < most) and (b or #right < most) and #used < 16 then
			if not a then
				a = { id = l.from, sum = 0, load = 0 }
				at[1][l.from] = a
				left[#left + 1] = a
			end
			if not b then
				b = { id = l.to, sum = 0, load = 0, rate = 0 }
				at[2][l.to] = b
				right[#right + 1] = b
			end
			a.load = a.load + l.load
			b.load = b.load + l.load
			b.rate = b.rate + l.rate
			used[#used + 1] = l
		end
	end
	if #used == 0 then
		g:text(24, 60, "All programs are quiet.", C.dim, 14)
		return
	end

	-- Servers near those who ask them, so that lines do not cross much
	for i, a in ipairs(left) do a.pos = i end
	for _, b in ipairs(right) do
		local sum, total = 0, 0
		for _, l in ipairs(used) do
			if l.to == b.id then
				sum = sum + at[1][l.from].pos * (weight(l) + 0.001)
				total = total + weight(l) + 0.001
			end
		end
		b.pos = sum / total
	end
	table.sort(right, function(a, b) return a.pos < b.pos end)

	local bw = 166
	local function arrange(list, x)
		local free = h - 40 - #list * box_h
		local space = math.min(free / (#list + 1), 34)
		local y = 36 + (h - 40 - #list * box_h - (#list - 1) * space) / 2
		for _, n in ipairs(list) do
			n.x, n.y = x, y
			y = y + box_h + space
		end
	end
	arrange(left, 24)
	arrange(right, w - bw - 24)

	-- Thicker lines where more time is lost
	local x1, x2 = 24 + bw, w - bw - 24
	for i = #used, 1, -1 do
		local l = used[i]
		local a, b = at[1][l.from], at[2][l.to]
		local y1, y2 = a.y + box_h / 2, b.y + box_h / 2
		local bright = not over or over == l.from or over == l.to
		local width = 1.5 + 14 * math.sqrt(math.min(l.load, 1))
		local points = {}
		for k = 0, 20 do
			local t = k / 20
			local s = t * t * (3 - 2 * t)
			points[#points + 1] = x1 + (x2 - x1) * t
			points[#points + 1] = y1 + (y2 - y1) * s
		end
		g:lines(points, shade(color_of(l), bright and 0x90 or 0x20), width)
		if (focus or over) and bright then
			local text = milliseconds(l.wait)
			local tw = ui.text_width(text, 11)
			-- Labels of lines to one place would be over each other
			local t = over == l.to and 0.3 or 0.65
			local s = t * t * (3 - 2 * t)
			local cx, cy = x1 + (x2 - x1) * t, y1 + (y2 - y1) * s
			g:box(cx - tw / 2 - 6, cy - 9, tw + 12, 18, 9, C.face)
			g:text(math.floor(cx - tw / 2), math.floor(cy - 7), text,
				C.text, 11)
		end
	end

	local function card(n, text, color)
		local on = n.id == selected or n.id == over
		local cpu = tasks[n.id].cpu
		g:box(n.x, n.y, bw, box_h, 8, on and C.select or C.raised)
		g:frame(n.x, n.y, bw, box_h, 8, on and C.accent or C.line)
		g:text(n.x + 12, math.floor(n.y + 4), name(n.id), C.text, 13, "sans",
			bw - 24)
		g:text(n.x + 12, math.floor(n.y + 20), text, color, 11, "sans",
			bw - 24)
		if cpu >= 0.02 then
			g:box(n.x + 8, n.y + box_h - 4, (bw - 16) * math.min(cpu, 1), 2,
				1, cpu >= 0.7 and BAD or cpu >= 0.3 and WARN or
				C.accent)
		end
		places[#places + 1] = { x = n.x, y = n.y, w = bw, h = box_h,
			id = n.id }
	end
	for _, a in ipairs(left) do
		card(a, a.load >= 0.01 and "waits " .. percent(a.load) ..
			" of the time" or "waits very little",
			a.load >= 0.5 and BAD or a.load >= 0.15 and WARN or C.dim)
	end
	for _, b in ipairs(right) do
		card(b, count(b.rate) .. " calls/s, " .. milliseconds(b.rate > 0 and
			b.load / b.rate or 0), b.load >= 0.5 and BAD or
			b.load >= 0.15 and WARN or C.dim)
	end
end

win:canvas { x = 320, y = 92, w = 0, h = -52, on_draw = draw_map,
	on_mouse = function(e)
		local hit
		for _, p in ipairs(places) do
			if e.kind ~= "leave" and e.x >= p.x and e.x < p.x + p.w and
			    e.y >= p.y and e.y < p.y + p.h then
				hit = p.id
			end
		end
		local same = over == hit
		over = hit
		if e.kind == "down" then
			selected = hit ~= selected and hit or nil
		end
		return not (same and e.kind == "move")
	end }

-- Bottom: explanation and buttons ---------------------------------------------------

win:canvas { x = 0, y = -52, w = -232, h = 0, on_draw = function(g, w)
	g:rect(0, 0, w, 1, C.line)
	local id = over or selected
	if not id or not tasks[id] then
		for i, item in ipairs { { GOOD, "quick" }, { WARN, "waits a lot" },
		    { BAD, "bottleneck" } } do
			g:circle(28 + (i - 1) * 104, 26, 5, item[1])
			g:text(40 + (i - 1) * 104, 18, item[2], C.dim, 12)
		end
		g:text(350, 18, "Thicker line: more time lost. Click a program " ..
			"for details.", C.dim, 12, "sans", w - 354)
		return
	end
	local asks, answers = 0, 0
	for _, l in pairs(links) do
		if l.from == id then asks = asks + l.rate end
		if l.to == id then answers = answers + l.rate end
	end
	g:text(20, 18, name(id) .. (ABOUT[name(id)] and ": " .. ABOUT[name(id)] or
		"") .. ". Asks " .. count(asks) .. " times a second, answers " ..
		count(answers) .. " times, uses " .. percent(tasks[id].cpu) ..
		" of a processor.", C.text, 13, "sans", w - 30)
end }
win.on_draw = function(g, w, h)
	g:rect(0, h - 52, w, 1, C.line)
end
win:button { x = -222, y = -41, w = 92, text = "Pause", on_click = function(b)
	paused = not paused
	b.text = paused and "Continue" or "Pause"
end }
win:button { x = -122, y = -41, w = 106, text = "All numbers",
	on_click = function() ui.run_program("/app/ipc-inspector") end }

local function step()
	if not paused and measure() then analyze() end
end

step()
ui.timer(EVERY, step)
ui.run()
