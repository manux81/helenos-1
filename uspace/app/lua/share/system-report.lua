-- System Report: a printed report about this computer with real numbers

local core = require "helenos.core"
local print = require "helenos.print"

local INTERVAL = 2
local MB = 1024 * 1024

-- What has changed in a few seconds says more than sums since the start
local first = core.statistics()
core.sleep(INTERVAL)
local now = core.statistics()

local before = {}
for _, task in ipairs(first.tasks) do before[task.id] = task end
local busy = math.max(now.busy - first.busy, 0)
local cycles = math.max(busy + now.idle - first.idle, 1)

local function share(value, of) return 100 * value / math.max(of, 1) end
local function megabytes(value) return string.format("%.1f MB", value / MB) end

local names, tasks, task_memory = {}, {}, 0
for _, task in ipairs(now.tasks) do
	local old = before[task.id]
	local short = task.name:match("([^/]+)$") or task.name
	names[task.id] = short
	task_memory = task_memory + task.memory
	tasks[#tasks + 1] = { id = task.id, name = task.name, short = short,
		memory = task.memory, total = task.cycles,
		cpu = old and share(math.max(task.cycles - old.cycles, 0), cycles) or 0 }
end
table.sort(tasks, function(a, b)
	if a.memory ~= b.memory then return a.memory > b.memory end
	return a.id < b.id
end)

local old_calls = {}
for _, link in ipairs(first.links) do
	local key = link.from .. ">" .. link.to
	old_calls[key] = (old_calls[key] or 0) + link.calls
end
-- Two tasks can have more connections, they are one line of the table
-- Programs can have more connections, they are one line of the table
local links, found, calls = {}, {}, 0
for _, link in ipairs(now.links) do
	local from = names[link.from] or "ended task"
	local to = names[link.to] or "ended task"
	local key, ids = from .. ">" .. to, link.from .. ">" .. link.to
	local row = found[key]
	if not row then
		row = { calls = 0, old = 0, from = from, to = to }
		found[key], links[#links + 1] = row, row
	end
	row.calls = row.calls + link.calls
	row.old = row.old + (old_calls[ids] or 0)
	old_calls[ids] = nil
end
for _, row in ipairs(links) do
	local new = math.max(row.calls - row.old, 0)
	row.rate = new / INTERVAL
	calls = calls + new
end
table.sort(links, function(a, b) return a.calls > b.calls end)

local up = math.floor(now.time)
local uptime = string.format("%d h %02d min", up // 3600, up % 3600 // 60)

local doc = print.document {
	title = "System report",
	header = { "HelenOS", nil, "{date}" },
	footer = { "{title}", nil, "Page {page} of {pages}" }
}

doc:image("/data/web/helenos.png", { width = 150, align = "left" })
doc:heading("System report")
doc:paragraph({ "The computer has been running for ", { uptime, bold = true },
	" and runs ", { #tasks .. " tasks", bold = true }, ". They use ",
	{ megabytes(now.memory_used), bold = true }, " of ",
	megabytes(now.memory), " of memory. In the last ", INTERVAL ..
	" seconds the processor was busy for ",
	{ string.format("%.0f %%", share(busy, cycles)), bold = true },
	" of time and tasks called each other ",
	{ string.format("%.0f times", calls / INTERVAL), bold = true },
	" per second." }, { align = "justify" })

-- Four boxes with the main numbers
doc:drawing(480, 74, function(g)
	local boxes = {
		{ "Memory in use", string.format("%.0f %%",
			share(now.memory_used, now.memory)), "#1f5f99" },
		{ "Processor", string.format("%.0f %%", share(busy, cycles)),
			"#3a8f5c" },
		{ "Processors", string.format("%d", now.cpus), "#7a4f9a" },
		{ "Calls per second", string.format("%.0f", calls / INTERVAL),
			"#b8661f" }
	}
	for i, box in ipairs(boxes) do
		local x = (i - 1) * 122
		g:box(x, 4, 114, 62, 6, "#f2f5f8")
		g:rect(x, 10, 3, 50, box[3])
		g:text(x + 12, 13, box[1], 9, "#5a6470")
		g:text(x + 12, 29, box[2], 22, box[3], "bold")
	end
end)

doc:heading("Memory", 2)
local labels, values, rest = {}, {}, now.memory_used
for i = 1, math.min(5, #tasks) do
	labels[i], values[i] = tasks[i].short, tasks[i].memory / MB
	rest = rest - tasks[i].memory
end
if rest > 0 then
	labels[#labels + 1], values[#values + 1] = "Other tasks and kernel", rest / MB
end
labels[#labels + 1] = "Free"
values[#values + 1] = (now.memory - now.memory_used) / MB
doc:chart { kind = "pie", title = "Who uses the memory", labels = labels,
	values = values, height = 150 }

doc:heading("Processor", 2)
local active = { table.unpack(tasks) }
table.sort(active, function(a, b) return a.cpu > b.cpu end)
labels, values = {}, {}
for i = 1, math.min(6, #active) do
	labels[i], values[i] = active[i].short, active[i].cpu
end
doc:chart { kind = "bar", labels = labels, height = 170, values = values,
	title = "The busiest tasks, percent of time in " .. INTERVAL .. " seconds" }

doc:heading("Communication", 2)
doc:paragraph("Parts of HelenOS are separate tasks that call each other. " ..
	"These pairs have called the most since the start of the system.")
local rows = {}
for i = 1, math.min(12, #links) do rows[i] = links[i] end
doc:table { rows = rows, columns = {
	{ title = "From", field = "from", width = 4 },
	{ title = "To", field = "to", width = 4 },
	{ title = "Calls", field = "calls", width = 2, format = "%d" },
	{ title = "Per second now", field = "rate", width = 3,
		format = "%.0f" } } }

doc:heading("All tasks", 2)
doc:table { rows = tasks, size = 9, columns = {
	{ title = "Number", field = "id", width = 1.5 },
	{ title = "Program", field = "name", width = 6 },
	{ title = "Memory", field = "memory", width = 2, align = "right",
		format = megabytes },
	{ title = "Processor", field = "cpu", width = 2, align = "right",
		format = "%.1f %%" } } }
doc:paragraph("Memory shared by several tasks is counted in each of them.",
	{ size = 8, color = "#6a727c", before = 4 })

if arg and arg[1] then
	local ok, message = doc:save_pdf(arg[1])
	if not ok then error(message, 0) end
	_G.print("Saved: " .. arg[1])
	return
end
local ok, message = doc:preview()
if ok == nil then error(message, 0) end
