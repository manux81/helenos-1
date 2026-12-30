-- Image Lab: a picture, a list of filters and their parameters
--
-- All work with pixels is in the library imagefx, see image.txt.
--
-- Arguments: path of a picture

local ui = require "ui"
local image = require "image"

local C = ui.colors
local LEFT, RIGHT, BAR = 190, 290, 48
local PAD = 10
local MIN_ZOOM, MAX_ZOOM = 0.01, 16
local CATEGORIES = { { "color", "Color" }, { "blur", "Blur and Sharpen" },
	{ "geometry", "Geometry" }, { "composite", "Compositing" },
	{ "effect", "Effects" } }

local win = ui.window { title = "Image Lab", width = 1080, height = 700,
	resizable = true, icon = "image" }

local filters, by_id = image.filters(), {}
for _, f in ipairs(filters) do by_id[f.id] = f end

local pipeline = image.pipeline()
local photo             -- original
local path              -- its file
local current = 0       -- selected filter
local zoom, left, top   -- pixels of the screen for one of the picture, corner
local fitted = true
local shown, before     -- { picture, scale, x, y } on the screen
local counts            -- histogram
local compare = false
local divider = 0.5
local working           -- job which saves or opens
local status = ""
local saved = ""        -- pipeline when it was saved the last time

local update, refresh, inspect

------------------------------------------------------------------------------
-- Canvas
------------------------------------------------------------------------------

local canvas = win:canvas { x = LEFT, y = BAR, w = -RIGHT, h = -28,
	own_colors = true }
local after             -- the picture with all filters

local function output()
	return pipeline:apply(photo)
end

local main_view = image.view(function(picture, request, seconds)
	if not picture then
		status = "It cannot be computed: " .. tostring(request)
		refresh()
		return
	end
	shown = { picture = picture, scale = request.scale, x = request.x,
		y = request.y, opaque = image.opaque(picture) }
	counts = image.histogram(picture)
	local w, h = after:size()
	status = string.format("%d x %d pixels, preview in %.0f ms", w, h,
		seconds * 1000)
	refresh()
end)

local before_view = image.view(function(picture, request)
	if picture then
		before = { picture = picture, scale = request.scale, x = request.x,
			y = request.y, opaque = image.opaque(picture) }
	end
end)

local function canvas_size()
	local _, _, w, h = canvas:place()
	return w, h
end

-- Show the whole picture
local function fit()
	if not after then return end
	local w, h = canvas_size()
	local pw, ph = after:size()
	zoom = math.min((w - 2 * PAD) / pw, (h - 2 * PAD) / ph, 1)
	zoom = math.max(zoom, MIN_ZOOM)
	left = (w - pw * zoom) / 2
	top = (h - ph * zoom) / 2
	fitted = true
end

-- Which part has to be computed
local function visible(img)
	local w, h = canvas_size()
	local pw, ph = img:size()
	local scale = math.min(zoom, 1)
	local ratio = scale / zoom
	local x = math.max(math.floor(-left * ratio), 0)
	local y = math.max(math.floor(-top * ratio), 0)
	local x1 = math.min(math.ceil((w - left) * ratio) + 1, pw * scale // 1)
	local y1 = math.min(math.ceil((h - top) * ratio) + 1, ph * scale // 1)
	if x1 <= x or y1 <= y then return end
	return { scale = scale, x = x, y = y, w = x1 - x, h = y1 - y }
end

-- Compute what is visible
function update()
	if not photo then return end
	local problem
	after, problem = output()
	if not after then
		status = "It cannot be computed: " .. problem
		return refresh()
	end
	if fitted or not zoom then fit() end
	local request = visible(after)
	if request then
		-- The part before the edited filter does not have to be repeated
		if current > 1 then
			request.keep = pipeline:apply(photo, current - 1)
		end
		main_view:show(after, request)
	end
	if compare then
		request = visible(photo)
		if request then before_view:show(photo, request) end
	end
	refresh()
end

local function draw_picture(g, item)
	local k = zoom / item.scale
	local w, h = item.picture:size()
	local x, y = left + item.x * k, top + item.y * k
	w, h = w * k, h * k
	if not item.opaque then
		-- Squares are seen where it is transparent
		g:rect(x, y, w, h, 0xffffff)
		for j = 0, h // 16 do
			for i = j % 2, w // 16, 2 do
				g:rect(x + i * 16, y + j * 16, math.min(16, w - i * 16),
					math.min(16, h - j * 16), 0xd0d0d0)
			end
		end
	end
	g:image(item.picture, math.floor(x + 0.5), math.floor(y + 0.5),
		math.floor(w + 0.5), math.floor(h + 0.5))
end

function canvas.on_draw(g, w, h)
	g:rect(0, 0, w, h, C.paper)
	if not photo then
		local text = working and "Opening..." or
			"Click here to open a picture"
		g:icon("image", w / 2 - 24, h / 2 - 50, 48, C.dim)
		g:text((w - ui.text_width(text, 14)) / 2, h / 2 + 10, text, C.dim)
		return
	end
	if shown then draw_picture(g, shown) end
	if compare then
		local x = w * divider // 1
		local part = g:part(0, 0, x, h)
		part:own_colors()
		part:rect(0, 0, x, h, C.paper)
		if before then draw_picture(part, before) end
		g:rect(x - 1, 0, 2, h, C.accent)
		g:circle(x, h / 2, 7, C.accent)
		g:text(8, 8, "Before", C.text, 12)
		g:text(w - 40, 8, "After", C.text, 12)
	end
end

local function set_zoom(value, x, y)
	if not after then return end
	local w, h = canvas_size()
	x, y = x or w / 2, y or h / 2
	value = math.max(math.min(value, MAX_ZOOM), MIN_ZOOM)
	left = x - (x - left) * value / zoom
	top = y - (y - top) * value / zoom
	zoom, fitted = value, false
	update()
end

local grab

local open

function canvas.on_mouse(e)
	if not photo then
		if e.kind == "down" then open() end
		return false
	end
	if e.scroll and e.scroll ~= 0 then
		set_zoom(zoom * (e.scroll < 0 and 1.25 or 0.8), e.x, e.y)
	elseif e.kind == "down" and e.left then
		local w = canvas_size()
		if compare and math.abs(e.x - w * divider) < 10 then
			grab = { divider = true }
		else
			grab = { x = e.x - left, y = e.y - top }
		end
	elseif e.kind == "drag" and grab then
		if grab.divider then
			divider = math.max(0, math.min(1, e.x / (canvas_size())))
		else
			left, top, fitted = e.x - grab.x, e.y - grab.y, false
			update()
		end
	elseif e.kind == "up" or e.kind == "click" then
		grab = nil
	else
		return false
	end
end

------------------------------------------------------------------------------
-- Files
------------------------------------------------------------------------------

local function changed()
	return pipeline:count() > 0 and pipeline:text() ~= saved
end

-- Look at a job which works in the background
local function follow(job, text, done)
	working = job
	status = text
	refresh()
	local timer
	timer = ui.timer(0.05, function()
		if job:done() then
			timer:stop()
			working = nil
			done()
			refresh()
			return
		end
		local now = string.format("%s %.0f %%", text, job:progress() * 100)
		if now ~= status then
			status = now
			refresh()
		end
	end)
end

local function open_path(where, text)
	if working then return end
	local job, message = image.start_open(where)
	if not job then return ui.message("Open", message) end
	follow(job, "Opening", function()
		local img, problem = image.opened(job)
		if not img then
			status = "It was not opened."
			return ui.message("Open", where .. "\n" .. problem)
		end
		photo, path = img, where
		shown, before, counts, zoom, fitted = nil, nil, nil, nil, true
		win:set_title((where:match("[^/]+$") or where) .. " - Image Lab")
		if text then pipeline:parse(text) end
		update()
	end)
end

function open()
	local where = ui.open_file("Open Picture", image.open_types,
		path and path:match("^(.*)/") or ui.pictures_dir())
	if where then open_path(where) end
end

local function export()
	if not photo or working then return end
	local name = path and path:match("([^/]+)%.[^.]+$") or "picture"
	local where = ui.prompt("Export",
		"File, its end chooses PNG, JPEG, BMP or TIFF:",
		(ui.pictures_dir() or "/tmp") .. "/" .. name .. "-edited.png")
	if not where then return end
	local file = io.open(where, "r")
	if file then
		file:close()
		if not ui.ask("Export", where .. " already exists.\nReplace it?",
		    "Replace") then
			return
		end
	end
	local img, problem = output()
	local job
	if img then job, problem = img:start_save(where) end
	if not job then return ui.message("Export", problem) end
	local list = pipeline:text()
	follow(job, "Saving", function()
		local ok, message = job:result()
		if not ok then
			status = "It was not saved."
			return ui.message("Export", message)
		end
		saved = list
		status = "Saved to " .. where
	end)
end

local function save_filters()
	local text, problem = pipeline:text()
	if not text then return ui.message("Save Filters", problem) end
	local where = ui.prompt("Save Filters", "Path of the file:",
		(ui.documents_dir() or "/tmp") .. "/filters.json")
	if not where then return end
	local file, message = io.open(where, "w")
	if not file then return ui.message("Save Filters", message) end
	file:write(text)
	file:close()
	status = "Saved to " .. where
end

local function load_filters()
	local where = ui.open_file("Load Filters", { "json" },
		ui.documents_dir())
	if not where then return end
	local file, message = io.open(where, "r")
	if not file then return ui.message("Load Filters", message) end
	local ok, problem = pipeline:parse(file:read("a"))
	file:close()
	if not ok then return ui.message("Load Filters", problem) end
	current = pipeline:count()
	inspect()
	update()
end

------------------------------------------------------------------------------
-- Library of filters
------------------------------------------------------------------------------

local library
local search = win:field { x = PAD, y = PAD, w = LEFT - 2 * PAD, h = 30,
	hint = "Search", name = "Search filters" }

local function add_filter(id)
	local parameters = {}
	for _, p in ipairs(by_id[id].parameters) do
		if p.type == "image" then
			local where = ui.open_file("Picture for " .. by_id[id].name,
				image.open_types, ui.pictures_dir())
			if not where then return end
			local img, problem = image.open(where)
			if not img then return ui.message("Open", problem) end
			parameters[p.name] = img
		end
	end
	pipeline:add(id, parameters, current + 1)
	current = current + 1
	inspect()
	update()
end

local function fill_library()
	local items = {}
	local text = search.text:lower()
	for _, category in ipairs(CATEGORIES) do
		local first = true
		for _, f in ipairs(filters) do
			if f.category == category[1] and (f.name:lower():find(text, 1,
			    true) or f.description:lower():find(text, 1, true)) then
				if first then
					items[#items + 1] = { text = category[2], header = true }
					first = false
				end
				items[#items + 1] = { text = f.name, id = f.id }
			end
		end
	end
	library.items, library.top = items, 0
end

library = win:list { x = PAD, y = PAD + 38, w = LEFT - 2 * PAD, h = -28,
	row = 25, size = 13,
	on_select = function(self, _, item)
		self.selected = nil
		add_filter(item.id)
	end }
search.on_change = fill_library
fill_library()

------------------------------------------------------------------------------
-- Histogram and the list of used filters
------------------------------------------------------------------------------

win:canvas { x = -RIGHT + PAD, y = PAD, w = -PAD, h = 84, own_colors = true,
	on_draw = function(g, w, h)
		g:box(0, 0, w, h, 6, C.paper)
		if not counts then return end
		local most = 1
		-- Pure black and white would hide everything else
		for _, c in ipairs { "red", "green", "blue" } do
			for i = 2, 255 do most = math.max(most, counts[c][i]) end
		end
		for _, c in ipairs { { "light", 0x808080 }, { "red", 0xe05050 },
			{ "green", 0x50b060 }, { "blue", 0x5080e0 } } do
			local points = {}
			for i = 1, 256, 2 do
				local v = math.min((counts[c[1]][i] + counts[c[1]][i + 1]) /
					2 / most, 1)
				points[#points + 1] = 4 + (i - 1) / 255 * (w - 8)
				points[#points + 1] = h - 4 - math.sqrt(v) * (h - 8)
			end
			if c[1] == "light" then
				points[#points + 1], points[#points + 2] = w - 4, h - 4
				points[#points + 1], points[#points + 2] = 4, h - 4
				g:polygon(points, "#80808060")
			else
				g:lines(points, c[2], 1.5)
			end
		end
	end }

local stack = win:table { x = -RIGHT + PAD, y = 104, w = -PAD, h = 172,
	row_h = 27, hint = "Choose filters on the left", columns = {
		{ field = "enabled", type = "check", width = 36 },
		{ field = "name", title = "Filters" }
	}, rows = {} }

function stack.on_change(_, row)
	if stack.rows[row] then
		pipeline:enable(row, stack.rows[row].enabled)
		current = row
		inspect()
		update()
	end
end

function stack.on_select(_, row)
	current = row
	pipeline:commit()
	inspect()
end

local function move(by)
	local to = current + by
	if current < 1 or to < 1 or to > pipeline:count() then return end
	pipeline:move(current, to)
	current = to
	inspect()
	update()
end

local function remove()
	if current < 1 then return end
	pipeline:remove(current)
	current = math.min(current, pipeline:count())
	inspect()
	update()
end

local up = win:button { x = -RIGHT + PAD, y = 284, w = 40, h = 28, icon = "up",
	text = "", name = "Move Up", on_click = function() move(-1) end }
local down = win:button { x = -RIGHT + PAD + 46, y = 284, w = 40, h = 28,
	icon = "down", text = "", name = "Move Down",
	on_click = function() move(1) end }
local reset = win:button { x = -RIGHT + PAD + 92, y = 284, w = 80, h = 28,
	text = "Reset", on_click = function()
		local f = by_id[pipeline:get(current).id]
		for _, p in ipairs(f.parameters) do
			if p.type ~= "image" then
				pipeline:set(current, p.name, p.default)
			end
		end
		inspect()
		update()
	end }
local drop = win:button { x = -90, y = 284, w = -PAD, h = 28, text = "Remove",
	on_click = remove }

------------------------------------------------------------------------------
-- Parameters
------------------------------------------------------------------------------

local controls = {}

local function control(kind, options)
	local c = win[kind](win, options)
	controls[#controls + 1] = c
	return c
end

local function title_of(name)
	return (name:gsub("_", " "):gsub("^%l", string.upper))
end

-- Set a parameter and say why it is not possible
local function set(name, value)
	local ok, problem = pcall(pipeline.set, pipeline, current, name, value)
	if ok then
		update()
	else
		status = tostring(problem):gsub("^.-:%d+: ", "")
	end
	return ok
end

local function number_text(value)
	return (string.format("%.3f", value):gsub("%.?0+$", ""))
end

local function add_number(p, value, y)
	local wide = p.max - p.min > 1000
	local slider
	control("label", { x = -RIGHT + PAD, y = y + 6, w = 160,
		text = title_of(p.name) .. (p.unit and " (" .. p.unit .. ")" or ""),
		size = 13 })
	local field = control("field", { x = -84, y = y, w = -PAD, h = 26,
		text = number_text(value), name = title_of(p.name) .. " value" })
	function field.on_enter()
		local new = tonumber((field.text:gsub(",", ".")))
		if new and set(p.name, new) then
			pipeline:commit()
			if slider then slider.value = new end
		else
			field.text = number_text(pipeline:get(current).parameters[p.name])
		end
	end
	-- A slider would be too rough for positions in a large picture
	if wide then return y + 32 end
	slider = control("slider", { x = -RIGHT + PAD - 4, y = y + 27,
		w = RIGHT - 2 * PAD + 8, min = p.min, max = p.max, value = value,
		step = p.type == "int" and 1 or nil, name = title_of(p.name),
		on_change = function(_, new)
			field.text = number_text(new)
			set(p.name, new)
		end })
	return y + 54
end

local function add_check(p, value, y)
	control("check", { x = -RIGHT + PAD, y = y + 2, text = title_of(p.name),
		checked = value, on_change = function(_, new)
			set(p.name, new)
			pipeline:commit()
		end })
	return y + 32
end

local function add_choice(p, value, y)
	control("label", { x = -RIGHT + PAD, y = y + 6, w = 100, size = 13,
		text = title_of(p.name) })
	local width = (RIGHT - 2 * PAD - 100) // #p.choices
	for i, choice in ipairs(p.choices) do
		control("button", { x = -RIGHT + PAD + 100 + (i - 1) * width, y = y,
			w = width - 4, h = 26, size = 12, text = title_of(choice),
			primary = choice == value, on_click = function()
				set(p.name, choice)
				pipeline:commit()
				inspect()
			end })
	end
	return y + 34
end

local function add_color(p, value, y)
	local text = string.format("#%06x", value)
	control("label", { x = -RIGHT + PAD, y = y + 6, w = 90, size = 13,
		text = title_of(p.name) })
	control("canvas", { x = -122, y = y + 1, w = 24, h = 24,
		own_colors = true, on_draw = function(g, w, h)
			g:box(0, 0, w, h, 4, value)
			g:frame(0, 0, w, h, 4, C.border)
		end })
	local field = control("field", { x = -92, y = y, w = -PAD, h = 26,
		text = text, name = title_of(p.name) })
	function field.on_enter()
		if set(p.name, field.text) then pipeline:commit() end
		inspect()
	end
	return y + 34
end

-- Curve which is changed by the mouse
local channel = "curve"

local function add_curve(value, y)
	local held
	local size = RIGHT - 2 * PAD
	local tall = 170
	for i, name in ipairs { "curve", "red", "green", "blue" } do
		control("button", { x = -RIGHT + PAD + (i - 1) * size // 4, y = y,
			w = size // 4 - 4, h = 24, size = 12,
			text = name == "curve" and "All" or title_of(name),
			primary = channel == name, on_click = function()
				channel = name
				pipeline:commit()
				inspect()
			end })
	end
	local points = value[channel]
	control("canvas", { x = -RIGHT + PAD, y = y + 30, w = size, h = tall,
		own_colors = true,
		on_draw = function(g, w, h)
			g:box(0, 0, w, h, 6, C.paper)
			for i = 1, 3 do
				g:line(w * i / 4, 0, w * i / 4, h, C.line, 1)
				g:line(0, h * i / 4, w, h * i / 4, C.line, 1)
			end
			local line = { 0, h - points[2] * h }
			for i = 1, #points, 2 do
				line[#line + 1] = points[i] * w
				line[#line + 1] = h - points[i + 1] * h
			end
			line[#line + 1], line[#line + 2] = w, h - points[#points] * h
			g:lines(line, C.dim, 1.5)
			for i = 1, #points, 2 do
				g:circle(points[i] * w, h - points[i + 1] * h, 5,
					held == i and C.accent or C.text)
			end
		end,
		on_mouse = function(e)
			local x = math.max(0, math.min(1, e.x / size))
			local v = math.max(0, math.min(1, 1 - e.y / tall))
			local function near()
				for i = 1, #points, 2 do
					if math.abs(points[i] - x) < 0.05 and
					    math.abs(points[i + 1] - v) < 0.06 then
						return i
					end
				end
			end
			if e.kind == "down" and e.right then
				local i = near()
				if i and #points > 4 then
					table.remove(points, i)
					table.remove(points, i)
					set(channel, points)
				end
			elseif e.kind == "down" and e.left then
				held = near()
				if not held and #points < 32 then
					held = #points + 1
					for i = #points - 1, 1, -2 do
						if points[i] > x then held = i end
					end
					table.insert(points, held, x)
					table.insert(points, held + 1, v)
				end
			elseif e.kind == "drag" and held then
				-- Points stay in their order
				local low = held > 1 and points[held - 2] + 0.01 or 0
				local high = points[held + 2] and points[held + 2] - 0.01 or 1
				points[held] = math.max(low, math.min(high, x))
				points[held + 1] = v
				set(channel, points)
			elseif e.kind == "up" or e.kind == "click" then
				held = nil
				pipeline:commit()
			else
				return false
			end
		end })
	control("label", { x = -RIGHT + PAD, y = y + 34 + tall, size = 12,
		color = C.dim, text = "The right button removes a point" })
	return y + tall + 60
end

local function add_list(p, value, y)
	control("label", { x = -RIGHT + PAD, y = y, w = -PAD, size = 13,
		text = title_of(p.name) })
	local texts = {}
	local row = p.type == "points" and 2 or 5
	local fields = {}
	for i = 1, #value, row do
		local part = {}
		for j = i, math.min(i + row - 1, #value) do
			part[#part + 1] = number_text(value[j])
		end
		texts[#texts + 1] = table.concat(part, "  ")
	end
	local function read()
		local list = {}
		for _, f in ipairs(fields) do
			for number in f.text:gmatch("%S+") do
				list[#list + 1] = tonumber(number) or 1e9
			end
		end
		if set(p.name, list) then pipeline:commit() end
	end
	y = y + 22
	for i, text in ipairs(texts) do
		fields[i] = control("field", { x = -RIGHT + PAD, y = y, w = -PAD,
			h = 26, text = text, name = title_of(p.name) .. " " .. i,
			on_enter = read })
		y = y + 30
	end
	return y + 4
end

-- Make controls for the selected filter
function inspect()
	for _, c in ipairs(controls) do c:remove() end
	controls = {}
	refresh()
	if current < 1 or current > pipeline:count() then return end
	local item = pipeline:get(current)
	local f = by_id[item.id]
	local y = 326
	control("label", { x = -RIGHT + PAD, y = y, w = -PAD, text = f.name,
		size = 16 })
	local lines = {}
	local line = ""
	for word in f.description:gmatch("%S+") do
		local longer = line == "" and word or line .. " " .. word
		if ui.text_width(longer, 12) > RIGHT - 2 * PAD then
			lines[#lines + 1], line = line, word
		else
			line = longer
		end
	end
	lines[#lines + 1] = line
	control("label", { x = -RIGHT + PAD, y = y + 24, w = -PAD, size = 12,
		h = #lines * 16, color = C.dim, text = table.concat(lines, "\n") })
	y = y + 34 + #lines * 16
	if item.id == "curves" then
		add_curve(item.parameters, y)
		return
	end
	for _, p in ipairs(f.parameters) do
		local value = item.parameters[p.name]
		if p.type == "float" or p.type == "int" then
			y = add_number(p, value, y)
		elseif p.type == "bool" then
			y = add_check(p, value, y)
		elseif p.type == "choice" then
			y = add_choice(p, value, y)
		elseif p.type == "color" then
			y = add_color(p, value, y)
		elseif p.type == "image" then
			local name = (value:info().path or "a picture"):match("[^/]+$")
			control("label", { x = -RIGHT + PAD, y = y + 4, w = -PAD,
				size = 13, text = "Picture: " .. name })
			y = y + 28
		else
			y = add_list(p, value, y)
		end
	end
end

------------------------------------------------------------------------------
-- Toolbar, menus and status
------------------------------------------------------------------------------

local function step(redo)
	local done
	if redo then done = pipeline:redo() else done = pipeline:undo() end
	if not done then return end
	current = math.min(current, pipeline:count())
	if current == 0 and pipeline:count() > 0 then current = 1 end
	inspect()
	update()
end

local function toggle_compare()
	compare = not compare
	update()
end

local function button(x, w, text, icon, func, name)
	return win:button { x = LEFT + x, y = PAD, w = w, h = 30, text = text,
		icon = icon, name = name, on_click = func }
end

button(0, 84, "Open", "open", open)
local export_button = button(90, 92, "Export", "save", export)
local undo_button = button(194, 58, "Undo", nil, function() step(false) end)
local redo_button = button(256, 58, "Redo", nil, function() step(true) end)
button(326, 32, "-", nil, function() set_zoom((zoom or 1) / 1.25) end,
	"Zoom Out")
local percent = button(362, 62, "100 %", nil, function() set_zoom(1) end,
	"Actual Size")
button(428, 32, "+", nil, function() set_zoom((zoom or 1) * 1.25) end,
	"Zoom In")
button(464, 42, "Fit", nil, function() fitted = true update() end)
local compare_button = button(510, 82, "Compare", nil, toggle_compare)

local status_label = win:label { x = LEFT + 2, y = -22, w = -RIGHT, size = 12,
	color = C.dim }

local function set_menus()
	win:set_menus {
		{ title = "File",
			{ text = "Open...", icon = "open", shortcut = "Ctrl-O",
				on_click = open },
			{ text = "Export...", icon = "save", shortcut = "Ctrl-S",
				on_click = export, off = not photo },
			false,
			{ text = "Load Filters...", on_click = load_filters },
			{ text = "Save Filters...", on_click = save_filters,
				off = pipeline:count() == 0 } },
		{ title = "Edit",
			{ text = "Undo", shortcut = "Ctrl-Z", off = not
				pipeline:can_undo(), on_click = function() step(false) end },
			{ text = "Redo", shortcut = "Ctrl-Y", off = not
				pipeline:can_redo(), on_click = function() step(true) end },
			false,
			{ text = "Remove Filter", off = current < 1,
				on_click = remove } },
		{ title = "View",
			{ text = "Fit in Window", on_click = function()
				fitted = true
				update()
			end },
			{ text = "Actual Size", on_click = function() set_zoom(1) end },
			{ text = "Before and After", checked = compare,
				on_click = toggle_compare } } }
end

local menu_state

-- Show the state in all controls
function refresh()
	local rows = {}
	for i = 1, pipeline:count() do
		local item = pipeline:get(i)
		rows[i] = { enabled = item.enabled, name = item.name }
	end
	stack.rows, stack.selected = rows, current > 0 and current or nil
	up.disabled = current < 2
	down.disabled = current < 1 or current >= #rows
	reset.disabled = current < 1
	drop.disabled = current < 1
	export_button.disabled = not photo or working ~= nil
	undo_button.disabled = not pipeline:can_undo()
	redo_button.disabled = not pipeline:can_redo()
	compare_button.primary = compare
	percent.text = string.format("%.0f %%", (zoom or 1) * 100)
	status_label.text = status
	-- Making of menus is not needed for each movement of a slider
	local now = table.concat({ tostring(photo ~= nil), #rows, current,
		tostring(undo_button.disabled), tostring(redo_button.disabled),
		tostring(compare) }, " ")
	if now ~= menu_state then
		menu_state = now
		set_menus()
	end
end

function win.on_key(e)
	if e.key == "delete" then remove() end
end

win.on_resize = update

function win.on_close()
	if working then
		ui.message("Image Lab", "Wait until the file is complete.")
		return false
	end
	if photo and changed() then
		return ui.ask("Image Lab", "Close it without exporting?", "Close",
			"Cancel")
	end
end

------------------------------------------------------------------------------
-- Commands for agents and other programs
------------------------------------------------------------------------------

ui.command { name = "open_picture", text = "Open a picture from a file",
	args = { "path" }, run = function(args)
		open_path(args.path)
		return "It is being opened, see get_filters."
	end }
ui.command { name = "get_filters", read = true,
	text = "Get the open file and filters which are used, as JSON",
	run = function()
		return (path or "No picture is open") .. "\n" ..
			assert(pipeline:text())
	end }
ui.command { name = "set_filters", args = { "filters" },
	text = "Replace filters by an array in JSON like " ..
		'[{"id":"exposure","parameters":{"value":0.5}}]',
	run = function(args)
		local ok, problem = pipeline:parse(args.filters)
		if not ok then error(problem, 0) end
		current = pipeline:count()
		inspect()
		update()
		return "There are " .. pipeline:count() .. " filters."
	end }
ui.command { name = "export", args = { "path" },
	text = "Save the result in the full size to PNG, JPEG, BMP or TIFF",
	run = function(args)
		if not photo then error("No picture is open.", 0) end
		local img = assert(output())
		local job, problem = img:start_save(args.path)
		if not job then error(problem, 0) end
		follow(job, "Saving", function()
			local ok, message = job:result()
			status = ok and "Saved to " .. args.path or
				"It was not saved: " .. message
		end)
		return "It is being saved."
	end }

inspect()
refresh()
if arg[1] then open_path(arg[1]) end
ui.run()
