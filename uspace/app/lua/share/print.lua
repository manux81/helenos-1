-- Documents and printing, see /usr/share/lua/print.txt

local core = require "helenos.print.core"
local system = require "helenos.core"

local M = {}
local Document = {}
Document.__index = Document

-- Values from the table of options which are not there are probably mistakes
local function options(t, what, allowed)
	if t == nil then return {} end
	if type(t) ~= "table" then
		error(what .. ": a table of options expected, got " .. type(t), 3)
	end
	for key in pairs(t) do
		if not allowed[key] then
			error(what .. ": unknown option " .. tostring(key), 3)
		end
	end
	return t
end

local function set(text)
	local t = {}
	for word in text:gmatch("%S+") do t[word] = true end
	return t
end

local function text_of(value)
	if value == nil then return "" end
	if math.type(value) == "float" and value == math.floor(value) and
	    math.abs(value) < 1e15 then
		return string.format("%d", value)
	end
	return tostring(value)
end

-- A picture can be a path or an image loaded before
local function image_of(image)
	if type(image) ~= "string" then return image end
	local loaded, message = system.load_image(image)
	if not loaded then error(message, 3) end
	return loaded
end

local DOCUMENT = set("title paper orientation margin margins scale header footer")

--[[ Create a document. It has either pages drawn between begin_page() and
end_page(), or contents which are divided to pages by themselves. ]]
function M.document(o)
	o = options(o, "document", DOCUMENT)
	local orientation = o.orientation or "portrait"
	if orientation ~= "portrait" and orientation ~= "landscape" then
		error("orientation must be \"portrait\" or \"landscape\"", 2)
	end
	local m = o.margins or {}
	local all = o.margin or 20
	local self = setmetatable({
		title = text_of(o.title or "Document"),
		setup = { paper = o.paper or "A4",
			landscape = orientation == "landscape",
			left = m.left or all, right = m.right or all,
			top = m.top or all, bottom = m.bottom or all,
			scale = o.scale or 100 }
	}, Document)
	-- Report wrong values now, not after everything is ready
	self.width, self.height = core.paper_size(self.setup)
	if o.header then self:header(o.header) end
	if o.footer then self:footer(o.footer) end
	return self
end

local function story(self)
	if self.drawn then
		error("this document has pages from begin_page(), use another " ..
			"document for paragraphs, tables and charts", 3)
	end
	if not self.story then
		self.story = core.story(self.title)
		self.story:header(table.unpack(self.top or {}, 1, 3))
		self.story:footer(table.unpack(self.bottom or {}, 1, 3))
	end
	return self.story
end

local function three(value)
	if type(value) == "table" then
		return { value.left or value[1], value.center or value[2],
			value.right or value[3] }
	end
	return { nil, value }
end

-- Text above and below pages: { left, center, right } or only the center
function Document:header(value)
	self.top = three(value)
	if self.story then self.story:header(table.unpack(self.top, 1, 3)) end
	return self
end

function Document:footer(value)
	self.bottom = three(value)
	if self.story then self.story:footer(table.unpack(self.bottom, 1, 3)) end
	return self
end

-- Contents divided to pages

local STYLE = set("size color align bold mono font before after spacing indent")

local function style_of(o, what)
	o = options(o, what, STYLE)
	local style = {}
	for key, value in pairs(o) do style[key] = value end
	style.bold, style.mono = nil, nil
	style.font = o.font or o.bold and "bold" or o.mono and "mono" or nil
	return style
end

local SPAN = set("1 text bold mono font color")

-- Text or a table of texts and { text, bold = true, color = "#rrggbb" }
local function spans_of(value)
	if type(value) ~= "table" then return { { text = text_of(value) } } end
	local spans = {}
	for i, part in ipairs(value) do
		if type(part) == "table" then
			for key in pairs(part) do
				if key ~= 1 and not SPAN[key] then
					error("paragraph: unknown option " .. tostring(key), 3)
				end
			end
			spans[i] = { text = text_of(part[1] or part.text),
				font = part.font or part.bold and "bold" or
					part.mono and "mono" or nil, color = part.color }
		else
			spans[i] = { text = text_of(part) }
		end
	end
	return spans
end

function Document:heading(text, level)
	story(self):text(spans_of(text), { heading = level or 1 })
	return self
end

function Document:paragraph(text, o)
	story(self):text(spans_of(text), style_of(o, "paragraph"))
	return self
end

-- Item of a list, marker is a bullet or for example "1."
function Document:item(text, marker)
	story(self):text(spans_of(text), { marker = marker or "\u{2022}",
		indent = 20, after = 3 })
	return self
end

function Document:list(items, numbered)
	for i, item in ipairs(items) do
		self:item(item, numbered and i .. "." or nil)
	end
	return self
end

-- Text with its own lines and spaces
function Document:code(text, o)
	local style = style_of(o, "code")
	style.font = style.font or "mono"
	style.size = style.size or 9
	style.spacing = style.spacing or 130
	style.exact = true
	story(self):text({ { text = text_of(text) } }, style)
	return self
end

local TABLE = set("columns rows size header")
local COLUMN = set("title field align width format")

--[[ Table. Columns are titles or { title, field, align, width, format }. Rows
are tables with values by position or by field. ]]
function Document:table(o)
	local s = story(self)
	o = options(o, "table", TABLE)
	local columns, rows = o.columns, o.rows or {}
	if type(rows) ~= "table" then error("table: rows are missing", 2) end
	local header = columns ~= nil and o.header ~= false
	if not columns then
		columns = {}
		for i = 1, rows[1] and #rows[1] or 0 do columns[i] = "" end
	end
	if #columns == 0 then error("table: columns are missing", 2) end

	local cells, align, widths = {}, {}, nil
	for i, column in ipairs(columns) do
		if type(column) ~= "table" then
			column = { title = text_of(column) }
		else
			options(column, "table column", COLUMN)
		end
		columns[i] = column
		align[i] = column.align
		if column.width then widths = widths or {} end
		if header then cells[i] = text_of(column.title or column.field) end
	end
	for i, column in ipairs(columns) do
		if widths then widths[i] = column.width or 1 end
	end

	for r, row in ipairs(rows) do
		if type(row) ~= "table" then
			error("table: row " .. r .. " is not a table", 2)
		end
		for i, column in ipairs(columns) do
			local value = row[i]
			if column.field and row[column.field] ~= nil then
				value = row[column.field]
			end
			if type(value) == "number" and not column.align then
				align[i] = "right"
			end
			if value ~= nil and type(column.format) == "function" then
				value = column.format(value, row)
			elseif value ~= nil and column.format then
				value = string.format(column.format, value)
			elseif type(value) == "boolean" then
				value = value and "Yes" or "No"
			end
			cells[#cells + 1] = text_of(value)
		end
	end
	s:table { columns = #columns, rows = #rows + (header and 1 or 0),
		cells = cells, header = header, align = align, widths = widths,
		size = o.size }
	return self
end

local CHART = set("kind title labels values series height color")

--[[ Chart. Series are { name, color, values } or numbers in one table, values
is a short way to give only one. ]]
function Document:chart(o)
	local s = story(self)
	o = options(o, "chart", CHART)
	local series = o.series
	if not series then
		if type(o.values) ~= "table" then
			error("chart: values are missing", 2)
		end
		series = { { values = o.values, color = o.color } }
	end
	local list = {}
	for i, item in ipairs(series) do
		local values = item.values or item
		list[i] = { name = item.name, color = item.color }
		for j, value in ipairs(values) do
			if type(value) ~= "number" then
				error("chart: value " .. j .. " is not a number", 2)
			end
			list[i][j] = value
		end
	end
	local labels
	if o.labels then
		labels = {}
		for i, label in ipairs(o.labels) do labels[i] = text_of(label) end
	end
	s:chart { kind = o.kind, title = o.title, labels = labels, series = list,
		height = o.height }
	return self
end

local IMAGE = set("width align caption")

--[[ On a page image(image, x, y, w, h), in a document divided by itself
image(image, { width, align, caption }). ]]
function Document:image(image, x, ...)
	if self.page then
		self.page:image(image_of(image), x, ...)
		return self
	end
	local s = story(self)
	local o = options(x, "image", IMAGE)
	s:image(image_of(image), o.width or 0, o.align or "center", o.caption)
	return self
end

-- Own drawing, func gets a canvas with the functions for pages
function Document:drawing(width, height, func)
	local s = story(self)
	local canvas = core.drawing(width, height)
	func(canvas, width, height)
	s:drawing(canvas)
	return self
end

function Document:space(height)
	story(self):space(height or 10)
	return self
end

function Document:rule()
	story(self):line()
	return self
end

function Document:page_break()
	story(self):page_break()
	return self
end

-- Pages drawn by the program

function Document:begin_page()
	if self.story then
		error("this document has paragraphs, tables or charts, use " ..
			"drawing() to add own pictures to it", 2)
	end
	if self.page then error("end_page() is missing", 2) end
	self.drawn = self.drawn or core.document(self.title)
	self.page = self.drawn:begin_page(self.width, self.height)
	return self.page
end

function Document:end_page()
	if not self.page then error("begin_page() is missing", 2) end
	core.finish(self.page)
	self.page = nil
	return self
end

local function on_page(name)
	Document[name] = function(self, ...)
		if not self.page then
			error(name .. "() draws to a page, call begin_page() first " ..
				"or use drawing()", 2)
		end
		return self.page[name](self.page, ...)
	end
end
for name in pairs(set("text line rect box frame circle polygon lines")) do
	on_page(name)
end

-- Results

-- Pages as they are on paper
local function sheets(self)
	if self.page then error("end_page() is missing", 3) end
	if not self.story and not self.drawn then
		error("the document is empty", 3)
	end
	local pages = self.drawn or self.story:layout(self.setup)
	return pages:sheets(self.setup)
end

function Document:pages()
	return sheets(self):pages()
end

--[[ Show the print dialog with a preview and wait until it is closed. Returns
true if it was printed or saved, false if not, nil and a message if it cannot
be shown. ]]
function Document:preview()
	if self.page then error("end_page() is missing", 2) end
	if not self.story and not self.drawn then
		error("the document is empty", 2)
	end
	return core.dialog(self.story or self.drawn, self.title, self.setup)
end

local function range_of(pages, total)
	if pages == nil then return end
	local from, to = text_of(pages):match("^%s*(%d+)%s*%-?%s*(%d*)%s*$")
	if not from then error("pages have to be like \"2\" or \"1-3\"", 3) end
	return tonumber(from), tonumber(to) or tonumber(from)
end

-- Returns true, or nil and a message
function Document:save_pdf(path, o)
	o = options(o, "save_pdf", set("pages"))
	return sheets(self):save_pdf(path, range_of(o.pages))
end

local PRINT = set("printer copies sides mono pages")

-- Number of a printer from its number or name
local function find_printer(printer)
	if type(printer) ~= "string" then return printer end
	local list, message = core.printers()
	if not list then return nil, message end
	for _, p in ipairs(list) do
		if p.name == printer and not p.found then return p.id end
	end
	return nil, "there is no printer " .. printer
end

local function job_params(o)
	local params = { copies = o.copies, sides = o.sides, mono = o.mono }
	if o.printer then
		local id, message = find_printer(o.printer)
		if not id then return nil, message end
		params.printer = id
	end
	return params
end

--[[ Print without asking. Returns number of the job, or nil and a message. The
job is printed later, see job(). ]]
function Document:print(o)
	o = options(o, "print", PRINT)
	local pages = sheets(self)
	local params, message = job_params(o)
	if not params then return nil, message end
	return pages:submit(params, range_of(o.pages))
end

-- Files

local function name_of(path) return path:match("[^/]+$") or path end

local function from_file(path)
	local loaded, message = core.load_file(path)
	if not loaded then return nil, path .. ": " .. message end
	if loaded == true then return true end
	local doc = M.document { title = name_of(path) }
	doc.story = loaded
	return doc
end

-- Print a text, a picture or a PDF file, options are the same as in print()
function M.file(path, o)
	o = options(o, "file", PRINT)
	local doc, message = from_file(path)
	if not doc then return nil, message end
	if doc ~= true then return doc:print(o) end
	local params
	params, message = job_params(o)
	if not params then return nil, message end
	return core.submit_file(path, name_of(path), params)
end

-- Show the print dialog for a text or a picture
function M.preview_file(path)
	local doc, message = from_file(path)
	if not doc then return nil, message end
	if doc == true then
		return nil, "there is no preview of PDF files, use file()"
	end
	return doc:preview()
end

-- Print service

M.printers = core.printers
M.jobs = core.jobs
M.version = core.version
M.add_printer = core.add_printer
M.remove_printer = core.remove_printer
M.set_default = core.set_default
M.check = core.check
M.discover = core.discover
M.cancel = core.cancel
M.retry = core.retry
M.forget = core.forget

function M.job(id)
	local list, message = core.jobs()
	if not list then return nil, message end
	for _, job in ipairs(list) do
		if job.id == id then return job end
	end
	return nil, "there is no such job"
end

return M
