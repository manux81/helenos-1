-- Settings: the panel with groups of rows on the right side of the window. A
-- page describes what it has and this module draws it and handles the mouse and
-- the keyboard. The same description is used by the search.

local ui = require "ui"
local settings = require "helenos.settings"

local C = ui.colors
local HEADER = 50
local MAX_WIDTH = 640
local PAD = 16

local M = {}

-- Break a text to lines
local function wrap(text, width, size)
	local lines, line = {}, ""
	for word in tostring(text):gmatch("%S+") do
		local longer = line == "" and word or line .. " " .. word
		if line ~= "" and ui.text_width(longer, size) > width then
			lines[#lines + 1] = line
			line = word
		else
			line = longer
		end
	end
	lines[#lines + 1] = line
	return lines
end

-- Description of a page ---------------------------------------------------------

local Page = {}
Page.__index = Page

function M.describe(def)
	local page = setmetatable({ groups = {}, def = def }, Page)
	def.build(page)
	return page
end

function Page:group(title, text)
	self.groups[#self.groups + 1] = { title = title, text = text, rows = {} }
end

function Page:add(kind, row)
	if #self.groups == 0 then self:group() end
	local rows = self.groups[#self.groups].rows
	row.kind = kind
	rows[#rows + 1] = row
	return row
end

-- { title, text, value, on_change(value) }
function Page:switch(row) return self:add("switch", row) end
-- { title, text, value, choices = { { value, name } }, on_change(value) }
function Page:choice(row) return self:add("choice", row) end
-- { title, text, value, min, max, unit, on_change(value) }
function Page:slider(row) return self:add("slider", row) end
-- { title, text, value }
function Page:info(row) return self:add("info", row) end
-- { title, text, value, on_change(text) }, the text is changed in a dialog
function Page:entry(row) return self:add("entry", row) end
-- { title, text, button, on_click }
function Page:button(row) return self:add("button", row) end
-- { title, text, items = { { text, icon, on_click } } }
function Page:menu(row) return self:add("menu", row) end
-- { title, text, selected, on_click }
function Page:option(row) return self:add("option", row) end
-- { title, text, value, icon, page = { name, build } } or on_click
function Page:link(row) return self:add("link", row) end
-- { title, value, picture(g, x, y, w, h, color), on_record(on),
--   on_change(text) }, keys for something
function Page:shortcut(row) return self:add("shortcut", row) end
-- { title, height, draw(g, w, h), on_press(x, y, w) }
function Page:custom(row) return self:add("custom", row) end

-- Tell the user why something was not possible, returns true if it was
function M.try(ok, message)
	if not ok then
		ui.message("Settings", "It was not possible.\n" ..
			tostring(message or ""))
	end
	return ok and true or false
end

-- A setting from the registry of the system, its type says how it looks
function Page:setting(key, more)
	local row = settings.describe(key)
	local value, message = settings.get(key)
	row.title = row.name
	row.name = nil
	for k, v in pairs(more or {}) do row[k] = v end
	if value == nil then
		row.value = "Not available"
		row.text = message
		return self:info(row)
	end
	row.value = value
	row.on_change = function(new)
		return M.try(settings.set(key, new))
	end
	local kinds = { bool = "switch", int = "slider", choice = "choice",
		text = "entry", color = "entry" }
	return self:add(kinds[row.type], row)
end

-- Panel -------------------------------------------------------------------------

local ACTIVE = { switch = true, choice = true, slider = true, entry = true,
	button = true, menu = true, option = true, link = true, shortcut = true }

-- Width at the right side of a row which its text cannot use
local function side_room(row)
	if row.kind == "switch" or row.kind == "option" then return 90 end
	if row.kind == "slider" then return 280 end
	if row.kind == "info" then return 200 end
	if row.kind == "button" then return ui.text_width(row.button, 14) + 70 end
	if row.kind == "link" and not row.value then return 70 end
	return 230
end

function M.create(win, x)
	local view = win:canvas { x = x, y = 0 }
	view.can_focus = true
	view.stack = {} -- open pages, the last one is visible
	view.top = 0

	local content = 0 -- height of all groups
	local held -- row whose slider is being moved, or "bar"
	local over -- row under the pointer
	local focus -- index of the row chosen by the keyboard
	local recording -- row which waits for a new shortcut

	-- Stop waiting for keys
	local function stop_recording()
		local row = recording
		recording = nil
		if row then row.on_record(false) end
	end

	local function current() return view.stack[#view.stack] end

	local function each_row(func)
		local page = current()
		for _, group in ipairs(page and page.groups or {}) do
			for _, row in ipairs(group.rows) do
				if func(row, group) then return row end
			end
		end
	end

	local function active_rows()
		local rows = {}
		each_row(function(row)
			if ACTIVE[row.kind] and not row.disabled then
				rows[#rows + 1] = row
			end
		end)
		return rows
	end

	-- Compute places of rows for a width of the panel
	local function layout(w)
		local width = math.min(w - 48, MAX_WIDTH)
		local left = (w - width) // 2
		local y = 18
		local page = current()
		for _, group in ipairs(page and page.groups or {}) do
			group.x, group.w = left, width
			group.lines = nil
			if group.title then
				group.title_y = y
				y = y + 24
			end
			if group.text then
				group.lines = wrap(group.text, width - 8, 13)
				group.text_y = y
				y = y + #group.lines * 18 + 6
			end
			group.y = y
			for _, row in ipairs(group.rows) do
				row.x, row.y, row.w = left, y, width
				if row.kind == "custom" then
					row.h = row.height
				else
					row.lines = row.text and row.text ~= "" and
						wrap(row.text, width - side_room(row) -
							(row.icon and 34 or row.picture and 42 or 0), 12) or {}
					row.h = math.max(46, 32 + #row.lines * 16 +
						(#row.lines > 0 and 8 or 0))
				end
				y = y + row.h
			end
			group.h = y - group.y
			y = y + 24
		end
		content = y
	end

	local function visible_height()
		local _, _, _, h = view:place()
		return h - HEADER
	end

	local function limit()
		view.top = math.floor(math.max(0, math.min(view.top,
			content - visible_height())))
	end

	-- Read values again, the user stays at the same place
	function view:refresh()
		local page = current()
		if not page or held or recording then return end
		self.stack[#self.stack] = M.describe(page.def)
		over = nil
		win.dirty = true
	end

	function view:open(def, title)
		self.stack[#self.stack + 1] = M.describe(def)
		self.top, over, focus = 0, nil, nil
		win.dirty = true
		if title then self:show(title) end
	end

	-- Make a row visible and choose it
	function view:show(title)
		if not title then return end
		local _, _, w = self:place()
		layout(w)
		for i, row in ipairs(active_rows()) do
			if row.title == title then
				focus = i
				self.top = row.y - 60
				limit()
				self:grab_focus()
				return
			end
		end
	end

	-- Open a page of the first level
	function view:start(def)
		stop_recording()
		self.stack = {}
		self:open(def)
	end

	function view:back()
		if #self.stack < 2 then return end
		stop_recording()
		self.stack[#self.stack] = nil
		self.top, focus = 0, nil
		self:refresh()
		win.dirty = true
	end

	local function changed(row, value)
		if value == row.value then return end
		local old = row.value
		row.value = value
		if row.on_change(value) == false then row.value = old end
		view:refresh()
	end

	-- Popup menus are in coordinates of the window
	local function popup(row, items)
		local px, py = view:place()
		win:popup(items, px + row.x + row.w - 220,
			py + HEADER + row.y - view.top + row.h - 6)
	end

	local function activate(row)
		if row.disabled then return end
		if row.kind == "switch" then
			changed(row, not row.value)
		elseif row.kind == "choice" then
			local items = {}
			for i, choice in ipairs(row.choices) do
				items[i] = { text = choice.name,
					icon = choice.value == row.value and "check" or nil,
					on_click = function() changed(row, choice.value) end }
			end
			if #items > 0 then popup(row, items) end
		elseif row.kind == "menu" then
			local items = {}
			for i, item in ipairs(row.items) do
				items[i] = item and { text = item.text, icon = item.icon,
					on_click = function()
						item.on_click(view)
						view:refresh()
					end }
			end
			popup(row, items)
		elseif row.kind == "entry" then
			local text = ui.prompt(row.title, row.question or row.title .. ":",
				tostring(row.value or ""))
			if text then changed(row, text) end
		elseif row.kind == "shortcut" then
			stop_recording()
			recording = row
			row.on_record(true)
		elseif row.page then
			view:open(row.page)
		elseif row.on_click then
			row.on_click(view)
			view:refresh()
		end
	end

	-- Drawing -----------------------------------------------------------------

	local function slider_place(row)
		return row.x + row.w - PAD - 180, 180
	end

	local function draw_switch(g, x, y, on, off)
		g:box(x, y, 42, 22, 11, on and C.accent or C.button)
		g:frame(x, y, 42, 22, 11, on and C.accent or C.button_border)
		g:circle(on and x + 31 or x + 11, y + 11, 8, off and C.off or
			on and C.accent_text or C.dim)
	end

	-- Text which ends at the right side, returns its left side
	local function draw_right(g, text, right, y, color, room)
		local width = math.min(ui.text_width(text, 14), room)
		g:text(right - width, y, text, color, 14, "sans", width + 1)
		return right - width
	end

	local function draw_row(g, row, last, chosen)
		local x, y, w, h = row.x, row.y, row.w, row.h
		if row.kind == "custom" then
			row.draw(g:part(x + 1, y + 1, w - 2, h - 2), w - 2, h - 2)
		else
			local text = row.disabled and C.off or C.text
			local right = x + w - PAD
			local middle = y + (h - 18) // 2
			if row == over and row.kind ~= "info" and not row.disabled then
				g:box(x + 3, y + 3, w - 6, h - 6, 7, C.select)
			end
			if chosen then
				g:frame(x + 2, y + 2, w - 4, h - 4, 8, C.accent, 1.5)
			end
			local tx = x + PAD
			if row.icon then
				g:icon(row.icon, tx, y + (h - 20) // 2, 20, text)
				tx = tx + 34
			elseif row.picture then
				row.picture(g, tx, y + (h - 20) // 2, 28, 20, text)
				tx = tx + 42
			end
			local ty = #row.lines > 0 and y + 11 or middle
			g:text(tx, ty, row.title, text, 14, "sans", row.kind == "info" and
				w // 2 or x + w - side_room(row) - tx + PAD)
			for i, line in ipairs(row.lines) do
				g:text(tx, ty + 6 + i * 16, line, C.dim, 12)
			end
			if row.kind == "switch" then
				draw_switch(g, right - 42, y + (h - 22) // 2, row.value,
					row.disabled)
			elseif row.kind == "slider" then
				local sx, sw = slider_place(row)
				local part = (row.value - row.min) / (row.max - row.min)
				local sy = y + h // 2
				draw_right(g, row.value .. (row.unit or ""), sx - 12, middle,
					C.dim, 60)
				g:box(sx, sy - 2, sw, 4, 2, C.button_border)
				g:box(sx, sy - 2, math.max(sw * part, 4), 4, 2, C.accent)
				g:circle(sx + sw * part, sy, 8, C.accent)
			elseif row.kind == "button" then
				local bw = ui.text_width(row.button, 14) + 28
				g:box(right - bw, y + (h - 30) // 2, bw, 30, 6, C.button,
					C.button_bottom)
				g:frame(right - bw, y + (h - 30) // 2, bw, 30, 6,
					C.button_border)
				g:text(right - bw + 14, middle, row.button, row.danger and
					C.bad or text, 14)
			elseif row.kind == "shortcut" then
				local wait = row == recording
				local value = wait and "Press keys..." or row.value ~= "" and
					row.value:gsub("%+", " + ") or "None"
				local bw = 190
				g:box(right - bw, y + (h - 28) // 2, bw, 28, 6, C.paper)
				g:frame(right - bw, y + (h - 28) // 2, bw, 28, 6, wait and
					C.accent or C.button_border)
				local vw = ui.text_width(value, 13)
				g:text(right - bw + (bw - vw) // 2, y + (h - 17) // 2, value,
					wait and C.accent or row.value == "" and C.dim or text, 13)
			elseif row.kind == "option" then
				if row.selected then
					g:icon("check", right - 20, y + (h - 20) // 2, 20, C.accent)
				end
			else
				local value = tostring(row.value or "")
				local icon
				if row.kind == "choice" then
					for _, choice in ipairs(row.choices) do
						if choice.value == row.value then value = choice.name end
					end
					if value == "" then value = "None" end
					icon = "down"
				elseif row.kind == "menu" then
					icon = "down"
				elseif row.kind == "link" or row.kind == "entry" then
					icon = "forward"
					if row.kind == "entry" and value == "" then
						value = "Not set"
					end
				end
				if icon then
					g:icon(icon, right - 16, y + (h - 16) // 2, 16, C.dim)
					right = right - 24
				end
				draw_right(g, value, right, middle, C.dim,
					row.kind == "info" and w // 2 - 40 or 190)
			end
		end
		if not last then
			g:rect(x + PAD, y + h - 1, w - 2 * PAD, 1, C.line)
		end
	end

	local function bar(w, h)
		local seen = h - HEADER - 8
		if content <= h - HEADER then return end
		local size = math.max(seen * (h - HEADER) / content, 30)
		return HEADER + 4 + view.top / (content - h + HEADER) *
			(seen - size), size
	end

	function view.on_draw(g, w, h)
		local page = current()
		g:rect(0, 0, w, h, C.face)
		if not page then return end
		layout(w)
		limit()

		local rows = active_rows()
		local chosen = view:focused() and rows[focus or 0]
		local inside = g:part(0, HEADER - view.top, w, content)
		for _, group in ipairs(page.groups) do
			if group.title then
				inside:text(group.x + 4, group.title_y, group.title, C.text, 15)
			end
			for i, line in ipairs(group.lines or {}) do
				inside:text(group.x + 4, group.text_y + (i - 1) * 18, line,
					C.dim, 13)
			end
			if #group.rows > 0 then
				inside:box(group.x, group.y, group.w, group.h, 10, C.raised)
				inside:frame(group.x, group.y, group.w, group.h, 10, C.line)
			end
			for i, row in ipairs(group.rows) do
				draw_row(inside, row, i == #group.rows, row == chosen)
			end
		end

		-- The header covers what was scrolled away
		g:rect(0, 0, w, HEADER - 1, C.face)
		g:rect(0, HEADER - 1, w, 1, view.top > 0 and C.border or C.line)
		if #view.stack > 1 then
			if over == "back" then g:box(12, 9, 32, 32, 7, C.raised) end
			g:icon("back", 18, 15, 20, C.text)
		end
		local title = page.def.name
		local tw = ui.text_width(title, 16)
		g:text((w - tw) // 2, 15, title, C.text, 16)

		local y, size = bar(w, h)
		if y then
			g:box(w - 10, y, 6, size, 3, held == "bar" and C.thumb_held or
				C.thumb)
		end
	end

	-- Mouse and keyboard --------------------------------------------------------

	local function row_at(x, y)
		if y < HEADER then return end
		y = y - HEADER + view.top
		return each_row(function(row)
			return row.y and x >= row.x and x < row.x + row.w and y >= row.y and
				y < row.y + row.h
		end)
	end

	local function slide(row, x)
		local sx, sw = slider_place(row)
		local part = math.max(0, math.min((x - sx) / sw, 1))
		row.value = math.floor(row.min + part * (row.max - row.min) + 0.5)
	end

	function view.on_mouse(e)
		local _, _, w, h = view:place()
		if e.scroll then
			view.top = view.top + e.scroll * 60
			limit()
			return
		end
		if held == "bar" then
			if e.kind == "drag" then
				local _, size = bar(w, h)
				view.top = (e.y - HEADER - 4 - (size or 0) / 2) /
					math.max(h - HEADER - 8 - (size or 0), 1) *
					(content - h + HEADER)
				limit()
			else
				held = nil
			end
			return
		elseif held then
			local row = held
			slide(row, e.x)
			if e.kind == "up" or e.kind == "click" then
				held = nil
				if row.value ~= row.before then
					if row.on_change(row.value) == false then
						row.value = row.before
					end
					view:refresh()
				end
			end
			return
		end

		local old = over
		over = e.kind ~= "leave" and row_at(e.x, e.y) or nil
		if e.y < HEADER and e.x < 52 and e.kind ~= "leave" and
		    #view.stack > 1 then
			over = "back"
		end
		if e.kind == "down" and e.left then
			focus = nil
			if recording and over ~= recording then stop_recording() end
			if over == "back" then
				view:back()
			elseif e.x >= w - 14 and bar(w, h) then
				held = "bar"
			elseif over and over.kind == "slider" then
				local sx = slider_place(over)
				if e.x >= sx - 10 and not over.disabled then
					held = over
					held.before = held.value
					slide(held, e.x)
				end
			elseif over and over.kind == "custom" then
				if over.on_press then
					over.on_press(e.x - over.x, e.y - HEADER + view.top -
						over.y, over.w)
					view:refresh()
				end
			elseif over then
				activate(over)
			end
			return
		end
		if over == old then return false end
	end

	local KEYS = { left = "Left", right = "Right", up = "Up", down = "Down",
		enter = "Enter", backspace = "Backspace", delete = "Delete",
		space = "Space", tab = "Tab", home = "Home", ["end"] = "End",
		pageup = "PageUp", pagedown = "PageDown", insert = "Insert" }

	-- Get keys for a shortcut
	local function record(e)
		local row = recording
		if not e.key then return end -- only Ctrl, Alt or Shift
		if e.key == "escape" and not (e.ctrl or e.alt) then
			stop_recording()
		elseif e.key == "backspace" and not (e.ctrl or e.alt) then
			stop_recording()
			row.on_change("")
		elseif e.ctrl or e.alt then
			stop_recording()
			row.on_change((e.ctrl and "Ctrl+" or "") .. (e.alt and "Alt+" or
				"") .. (e.shift and "Shift+" or "") ..
				(KEYS[e.key] or e.key:upper()))
		end
		view:refresh()
	end

	-- Another control or window gets keys from now
	function view:blur() stop_recording() end

	function view.on_key(e)
		if recording then
			record(e)
			return
		end
		local rows = active_rows()
		local row = rows[focus or 0]
		if e.key == "down" or e.key == "up" then
			local step = e.key == "down" and 1 or -1
			focus = math.max(1, math.min((focus or (step > 0 and 0 or 2)) +
				step, #rows))
			row = rows[focus]
			if row then
				view.top = math.max(math.min(view.top, row.y - 40),
					row.y + row.h + 20 - visible_height())
				limit()
			end
		elseif (e.key == "enter" or e.key == "space") and row then
			activate(row)
		elseif (e.key == "left" or e.key == "right") and row and
		    row.kind == "slider" then
			local step = math.max((row.max - row.min) // 20, 1)
			changed(row, math.max(row.min, math.min(row.max, row.value +
				(e.key == "right" and step or -step))))
		elseif e.key == "escape" or e.key == "backspace" or
		    e.alt and e.key == "left" then
			view:back()
		else
			return false
		end
	end

	-- Nothing may change under the hand of the user
	function view:busy() return held ~= nil end

	return view
end

return M
