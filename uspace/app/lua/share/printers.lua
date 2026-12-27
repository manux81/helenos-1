-- Printers: printers in the network and their jobs

local ui = require "ui"
local print = require "helenos.print"

local C = ui.colors
local LEFT = 280
local win = ui.window { title = "Printers", width = 900, height = 560,
	resizable = true, icon = "print" }

local printers, jobs = {}, {}
local current	-- the selected printer
local searching = false
local problem	-- why the print service does not answer

local list = win:list { x = 14, y = 14, w = LEFT - 14, h = -56, row = 32 }
local add_button, find_button
local title = win:label { x = LEFT + 20, y = 16, w = -20, size = 24 }
local state = win:label { x = LEFT + 20, y = 50, w = -20, size = 13 }
local info = win:label { x = LEFT + 20, y = 70, w = -20, h = 54, size = 13,
	color = C.dim }
local empty = win:label { x = LEFT + 40, y = 190, w = -40, h = 120, size = 13,
	align = "center", color = C.dim, hidden = true }
local test_button, default_button, check_button, remove_button, use_button
local heading = win:label { x = LEFT + 20, y = 176, w = -20, size = 13,
	color = C.dim, text = "Jobs of all printers" }
local rows = win:table { x = LEFT + 20, y = 198, w = -14, h = -56,
	columns = {
		{ field = "title", title = "Document" },
		{ field = "printer", title = "Printer", width = 118 },
		{ field = "state", title = "State", width = 100 },
		{ field = "time", title = "Added", width = 128 }
	} }
local detail = win:label { x = LEFT + 20, y = -42, w = -230, h = 32, size = 12,
	color = C.dim }
local cancel_button, retry_button, forget_button

-- Say why something was not possible
local function try(ok, message)
	if not ok then ui.message("Printers", tostring(message)) end
	return ok
end

local function selected_job()
	return jobs[rows.selected or 0]
end

local COLORS = { ready = C.good, busy = C.accent, stopped = C.bad,
	offline = C.bad }

local function describe(p)
	local lines = { p.uri }
	local what = {}
	if p.known or p.found then
		if p.model then what[#what + 1] = p.model end
		if p.location then what[#what + 1] = p.location end
		what[#what + 1] = p.color and "Color" or "Black and white"
		if p.duplex then what[#what + 1] = "Both sides" end
		what[#what + 1] = p.pdf and "PDF" or p.raster and "PWG Raster" or
			"No supported format"
		if p.raster and not p.pdf and p.resolution > 0 then
			what[#what + 1] = p.resolution .. " dpi"
		end
		if #p.papers > 0 then
			what[#what + 1] = table.concat(p.papers, ", ")
		end
	end
	lines[2] = table.concat(what, "  \u{b7}  ")
	return table.concat(lines, "\n")
end

local function show_job()
	local job = selected_job()
	cancel_button.hidden = not job or not job.active
	retry_button.hidden = not job or job.active or job.state == "completed"
	forget_button.hidden = not job or job.active
	local text = ""
	if job then
		text = job.message or ""
		if job.active and job.pages > 0 and job.pages_done > 0 then
			text = job.pages_done .. " of " .. job.pages .. " pages. " .. text
		elseif text == "" and job.pages > 0 then
			text = job.pages .. (job.pages == 1 and " page" or " pages") ..
				(job.copies > 1 and ", " .. job.copies .. " copies" or "")
		end
	end
	detail.text = text
end

local function show()
	local p = current
	title.text = p and p.name or ""
	state.text = p and (p.found and "Found in the network" or
		p.state_text .. (p.message and ". " .. p.message or "") ..
		(p.default and "  \u{b7}  Default printer" or "")) or ""
	state.color = p and not p.found and COLORS[p.state] or C.dim
	info.text = p and describe(p) or ""

	local own = p and not p.found
	test_button.hidden, default_button.hidden = not own, not own
	check_button.hidden, remove_button.hidden = not own, not own
	use_button.hidden = not p or not p.found
	default_button.disabled = own and p.default

	empty.hidden = p ~= nil or #jobs > 0
	empty.text = problem and "The print service does not answer.\n" .. problem or
		searching and "Looking for printers..." or "There are no printers yet." ..
		"\nFind looks for them in the network. A printer which was not found can" ..
		"\nbe added by its address, for example ipp://192.168.1.20/ipp/print"
	rows.hidden, heading.hidden = #jobs == 0, #jobs == 0
	find_button.disabled = searching
	find_button.text = searching and "Looking..." or "Find"
	show_job()
end

local function load()
	local id = current and current.id
	local job = selected_job()
	local message
	printers, message = print.printers()
	problem = not printers and message or nil
	printers = printers or {}
	jobs = print.jobs() or {}

	current, list.items, list.selected = nil, {}, nil
	for pass = 1, 2 do
		local first = true
		for _, p in ipairs(printers) do
			if p.found == (pass == 2) then
				if first then
					first = false
					list.items[#list.items + 1] = { header = true, text =
						pass == 1 and "Printers" or "Found in the network" }
				end
				list.items[#list.items + 1] = { text = p.name, icon = "print",
					color = p.found and C.dim or nil, printer = p }
				if not current or p.id == id then
					current, list.selected = p, #list.items
				end
			end
		end
	end

	rows.rows, rows.selected = {}, nil
	for i, j in ipairs(jobs) do
		rows.rows[i] = { title = j.title, printer = j.printer_name,
			state = j.state_text, time = os.date("%d %b %H:%M", j.created) }
		if job and j.id == job.id then rows.selected = i end
	end
	if not rows.selected and #jobs > 0 then rows.selected = 1 end
	show()
end

local function find()
	if searching or not try(print.discover()) then return end
	searching = true
	show()
	ui.after(3.6, function()
		searching = false
		load()
		for _, p in ipairs(printers) do
			if p.found then return end
		end
		ui.message("Printers", "No other printers were found.\n\nThe printer " ..
			"has to be on and in the same network. In QEMU with its common " ..
			"network printers cannot be found, use Add with the address of " ..
			"the printer.")
	end)
end

local function add()
	local uri = ui.prompt("Add printer",
		"Address, for example ipp://192.168.1.20",
		"ipp://")
	if not uri or uri == "" or uri == "ipp://" then return end
	local name = ui.prompt("Add printer", "Name of the printer",
		uri:match("^file:.*/([^/]+)$") or uri:match("//([^/:]+)") or uri)
	if not name then return end
	local id = try(print.add_printer(uri, name))
	if id then current = { id = id } end
	load()
end

--[[ The page shows margins, colors, small text and lines, so that it is
possible to see what the printer can do. ]]
local function test_page()
	local p = current
	local doc = print.document { title = "Test page of " .. p.name,
		paper = p.papers[1] and p.known and p.papers[1] or "A4" }
	local w, h = doc.width, doc.height
	doc:begin_page()
	doc:frame(20, 20, w - 40, h - 40, 0, "#202327", 0.5)
	doc:text(0, 60, "HelenOS", 34, "#1f5f99", "bold", "center", w)
	doc:text(0, 104, "Test page", 16, "#202327", "sans", "center", w)
	local y = 150
	for _, line in ipairs { { "Printer", p.name }, { "Model", p.model or "-" },
	    { "Address", p.uri }, { "Paper", string.format("%s, %.0f x %.0f mm",
	    doc.setup.paper, w / 72 * 25.4, h / 72 * 25.4) },
	    { "Time", os.date("%d %B %Y %H:%M") } } do
		doc:text(60, y, line[1], 10, "#6a727c")
		doc:text(140, y, line[2], 10)
		y = y + 17
	end
	y = y + 14
	local colors = { "#d03030", "#30a050", "#3060c0", "#20a0c0", "#c030a0",
		"#e0c020", "#202327" }
	local size = (w - 120) / #colors
	for i, color in ipairs(colors) do
		doc:rect(60 + (i - 1) * size, y, size - 6, 40, color)
	end
	y = y + 52
	for i = 0, 15 do
		local v = i * 17
		doc:rect(60 + i * (w - 120) / 16, y, (w - 120) / 16 + 0.3, 26,
			v << 16 | v << 8 | v)
	end
	y = y + 44
	for i, points in ipairs { 6, 8, 10, 14, 20 } do
		doc:text(60, y, points .. " pt: The quick brown fox, qualit\u{e0}, \u{20ac}",
			points)
		y = y + points * 1.5
	end
	y = y + 16
	for i = 0, 24 do
		doc:line(60, y + 60, 60 + i * 10, y, "#202327", 0.25)
		doc:line(w - 60 - i * 6, y, w - 60 - i * 6, y + 60, "#202327",
			0.1 + i * 0.12)
	end
	doc:text(0, h - 52, "The thin line around the page is 20 points from its " ..
		"edges.", 8, "#6a727c", "sans", "center", w)
	doc:end_page()
	if try(doc:print { printer = p.id }) then
		rows.selected = nil
		load()
	end
end

add_button = win:button { x = 14, y = -44, w = 128, text = "Add...",
	on_click = add }
find_button = win:button { x = 152, y = -44, w = LEFT - 152, text = "Find",
	on_click = find }

test_button = win:button { x = LEFT + 20, y = 132, w = 130,
	text = "Print test page", primary = true, on_click = test_page }
default_button = win:button { x = LEFT + 160, y = 132, w = 124,
	text = "Use as default", on_click = function()
		if try(print.set_default(current.id)) then load() end
	end }
check_button = win:button { x = LEFT + 294, y = 132, w = 80, text = "Check",
	on_click = function()
		if try(print.check(current.id)) then
			state.text, state.color = "Asking the printer...", C.dim
		end
	end }
remove_button = win:button { x = LEFT + 384, y = 132, w = 90, text = "Remove",
	on_click = function()
		if ui.ask("Remove printer", "Remove " .. current.name ..
		    "? Its waiting jobs will not be printed.") and
		    try(print.remove_printer(current.id)) then
			current = nil
			load()
		end
	end }
use_button = win:button { x = LEFT + 20, y = 132, w = 130, text = "Add printer",
	primary = true, on_click = function()
		local id = try(print.add_printer(current.uri, current.name))
		if id then current = { id = id } end
		load()
	end }

cancel_button = win:button { x = -110, y = -44, w = -14, text = "Cancel job",
	on_click = function()
		try(print.cancel(selected_job().id))
		load()
	end }
forget_button = win:button { x = -110, y = -44, w = -14, text = "Forget",
	on_click = function()
		try(print.forget(selected_job().id))
		load()
	end }
retry_button = win:button { x = -216, y = -44, w = -120, text = "Print again",
	on_click = function()
		try(print.retry(selected_job().id))
		load()
	end }

list.on_select = function(_, _, item)
	current = item.printer
	show()
end
rows.on_select = show_job

win.on_draw = function(g, w, h)
	g:rect(LEFT + 4, 0, 1, h, C.line)
end

load()
for _, p in ipairs(printers) do
	if not p.found then print.check(p.id) end
end
local version = print.version()
ui.timer(1, function()
	local now = print.version()
	if now ~= version then
		version = now
		load()
	end
end)
ui.run()
