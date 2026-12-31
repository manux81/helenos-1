-- Windows and controls for programs in Lua, see ui.txt
--
-- Copyright (c) 2026 Manuele Conti, same license as the rest of HelenOS

local core = require "helenos.core"
local port = require "helenos.port"
local screen = require "helenos.screen"

local desktop = require "helenos.desktop"

local ui = {
	colors = {},
	theme = {
		-- Sizes in pixels, the same in all themes
		radius = 6, radius_small = 4, radius_large = 10,
		space = 14, space_small = 8,
		button_height = 30, field_height = 32,
		font_small = 12, font = 14, font_title = 20
	},
	text_width = core.text_width,
	clipboard = core.clipboard,
	run_program = core.run,
	time = core.time
}

local colors = ui.colors
local theme_version

-- Take colors of the system theme. The table stays the same.
local function update_theme()

-- Programs look like the system. Its own programs are made for it and those
-- which draw pictures say it by own_colors = true.
do
	local script = arg and arg[0] or ""
	core.style(not script:find("^/usr/share/lua/[^/]*$"),
		package.check_layout)
end
	local light
	theme_version, light = core.theme(colors)
	ui.theme.light = light
	ui.theme.name = light and "light" or "dark"
end

update_theme()

local LINE = 1.35 -- height of a line divided by size of the text

local windows = {} -- open windows, the last one was opened last
local timers = {}
local modal -- window which must be closed first
local stop -- the main loop should end

local widget_place -- defined with widgets below

local function touch()
	for _, w in ipairs(windows) do
		w.dirty = true
	end
end

-- Call a function of the program. Anything may change in it.
local function call(f, ...)
	if f then
		touch()
		return f(...)
	end
end

local function clamp(value, low, high)
	return value < low and low or value > high and high or value
end

-- Positions in texts are in bytes, characters have up to 4 of them

local function next_char(text, pos)
	pos = pos + 1
	while pos <= #text and text:byte(pos) & 0xc0 == 0x80 do
		pos = pos + 1
	end
	return pos
end

local function prev_char(text, pos)
	pos = pos - 1
	while pos > 1 and text:byte(pos) & 0xc0 == 0x80 do
		pos = pos - 1
	end
	return pos
end

-- Find the position nearest to x pixels from the start
local function pos_at(text, x, size, font)
	local pos, width = 1, 0
	while pos <= #text do
		local next_pos = next_char(text, pos)
		local w = core.text_width(text:sub(pos, next_pos - 1), size, font)
		if width + w / 2 > x then
			break
		end
		width = width + w
		pos = next_pos
	end
	return pos
end

------------------------------------------------------------------------------
-- Controls
------------------------------------------------------------------------------

local function class(parent)
	local c = setmetatable({}, { __index = parent })
	c.__index = c
	return c
end

local Control = class()

-- Negative position is from the right or bottom side, size which is not
-- positive ends that far from it.
function Control:place()
	local w, h = self.window:size()
	local x, y = self.x or 0, self.y or 0
	if x < 0 then x = w + x end
	if y < 0 then y = h + y end
	local cw, ch = self.w or 0, self.h or 0
	if cw <= 0 then cw = w - x + cw end
	if ch <= 0 then ch = h - y + ch end
	return x, y, math.max(cw, 0), math.max(ch, 0)
end

function Control:contains(px, py)
	local x, y, w, h = self:place()
	return px >= x and py >= y and px < x + w and py < y + h
end

function Control:focused()
	return self.window.focus == self and self.window.active
end

function Control:grab_focus()
	self.window:set_focus(self)
	touch()
end

function Control:remove()
	for i, c in ipairs(self.window.controls) do
		if c == self then
			table.remove(self.window.controls, i)
			break
		end
	end
	if self.window.focus == self then self.window.focus = nil end
	if self.window.held == self then self.window.held = nil end
	touch()
end

function Control:mouse() end
function Control:key() return false end

-- Label ----------------------------------------------------------------------

local Label = class(Control)

function Label:init()
	self.size = self.size or 14
	self.h = self.h or math.ceil(self.size * LINE)
end

function Label:draw(g, w)
	local text = tostring(self.text or "")
	local y = 0
	for line in (text .. "\n"):gmatch("(.-)\n") do
		local x = 0
		if self.align then
			local tw = core.text_width(line, self.size, self.font)
			x = self.align == "right" and w - tw or (w - tw) // 2
			x = math.max(x, 0)
		end
		g:text(x, y, line, self.color, self.size, self.font, w - x)
		y = y + math.ceil(self.size * LINE)
	end
end

-- Button ---------------------------------------------------------------------

local Button = class(Control)

function Button:init()
	self.h = self.h or 30
	self.w = self.w or core.text_width(self.text or "", self.size) + 28
end

function Button:draw(g, w, h)
	local top, bottom = colors.button, colors.button_bottom
	local text, border = colors.text, colors.button_border
	if self.primary then
		top, bottom = colors.accent_top, colors.accent_bottom
		border, text = bottom, colors.accent_text
	end
	if self.color then
		top, bottom = self.color, self.color
	end
	if self.disabled then
		text = colors.off
	elseif self.pressed and self.hover then
		bottom = top
		top = self.primary and colors.accent_bottom or colors.button_down
	elseif self.hover then
		border = colors.accent
	end
	g:box(0, 0, w, h, 6, top, bottom)
	g:frame(0, 0, w, h, 6, border)

	local size = self.size or 14
	local label = self.text or ""
	local tw = core.text_width(label, size)
	local x = (w - tw) // 2
	if self.icon then
		local s = math.min(size + 6, h - 4)
		if label == "" then
			g:icon(self.icon, (w - s) / 2, (h - s) / 2, s,
				self.text_color or text)
		else
			x = (w - tw - s - 6) // 2
			g:icon(self.icon, x, (h - s) / 2, s,
				self.text_color or text)
			x = x + s + 6
		end
	end
	x = math.max(x, 4)
	g:text(x, math.floor((h - size * 1.2) / 2), label,
		self.text_color or text, size, nil, w - x - 3)
end

function Button:mouse(e)
	if self.disabled then return end
	if e.kind == "down" and e.left then
		self.pressed = true
	elseif e.kind == "up" or e.kind == "click" then
		if self.pressed then
			self.pressed = false
			if self.hover then
				call(self.on_click, self)
			end
		end
	end
end

-- Check box ------------------------------------------------------------------

local Check = class(Control)

function Check:init()
	self.h = self.h or 24
	self.w = self.w or core.text_width(self.text or "") + 32
	self.checked = self.checked or false
end

function Check:draw(g, w, h)
	local y = (h - 18) // 2
	g:box(0, y, 18, 18, 4, self.checked and colors.accent or colors.paper)
	g:frame(0, y, 18, 18, 4, (self.hover or self.checked) and
		colors.accent or colors.border)
	if self.checked then
		g:icon("check", 1, y + 1, 16, colors.accent_text)
	end
	g:text(26, (h - 17) // 2, self.text or "", self.color, 14, nil, w - 26)
end

function Check:mouse(e)
	if e.kind == "down" and e.left then
		self.checked = not self.checked
		call(self.on_change, self, self.checked)
	end
end

-- Slider ---------------------------------------------------------------------

local Slider = class(Control)

function Slider:init()
	self.h = self.h or 24
	self.w = self.w or 160
	self.min = self.min or 0
	self.max = self.max or 100
	self.value = self.value or self.min
end

function Slider:draw(g, w, h)
	local range = self.max - self.min
	local part = range > 0 and (self.value - self.min) / range or 0
	local x = 8 + clamp(part, 0, 1) * (w - 16)
	g:box(4, h / 2 - 2, w - 8, 4, 2, colors.line)
	g:box(4, h / 2 - 2, x - 4, 4, 2, colors.accent)
	g:circle(x, h / 2, 7, self.hover and colors.accent_top or colors.text)
end

function Slider:mouse(e)
	if (e.kind == "down" or e.kind == "drag") and e.left then
		local _, _, w = self:place()
		local value = self.min + clamp((e.x - 8) / (w - 16), 0, 1) *
			(self.max - self.min)
		if self.step then
			value = self.min + self.step *
				((value - self.min) / self.step + 0.5) // 1
		end
		if value ~= self.value then
			self.value = value
			call(self.on_change, self, value)
		end
	end
end

-- Progress -------------------------------------------------------------------

local Progress = class(Control)

function Progress:init()
	self.h = self.h or 10
	self.value = self.value or 0 -- from 0 to 1
end

function Progress:draw(g, w, h)
	g:box(0, 0, w, h, h / 2, colors.paper)
	local done = clamp(self.value, 0, 1) * w
	if done >= h then
		g:box(0, 0, done, h, h / 2, self.color or colors.accent)
	end
end

-- Menu of a control with a text. It has the function edit(what).
function Control:edit_menu(x, y, readonly)
	local left, top = self:place()
	local function item(text, icon, what, off)
		return { text = text, icon = icon, off = off,
			on_click = function() self:edit(what) end }
	end
	local none = not self:selection()
	self.window:popup({
		item("Cut", "cut", "cut", none or readonly or self.password),
		item("Copy", "copy", "copy", none or self.password),
		item("Paste", "paste", "paste", readonly), false,
		item("Select All", nil, "select_all") }, left + x, top + y)
end

-- Text field -----------------------------------------------------------------

local Field = class(Control)

function Field:init()
	self.h = self.h or 32
	self.w = self.w or 160
	self.text = self.text or ""
	self.cursor = #self.text + 1
	self.can_focus = true
end

function Field:shown()
	return self.password and ("•"):rep(utf8.len(self.text) or #self.text) or
		self.text
end

-- Position in the visible text
function Field:shown_pos(pos)
	if not self.password then return pos end
	return (utf8.len(self.text:sub(1, pos - 1)) or pos - 1) * #"•" + 1
end

function Field:draw(g, w, h)
	local focused = self:focused()
	local text = self:shown()
	-- The program may have changed the text
	self.cursor = clamp(self.cursor, 1, #self.text + 1)
	g:box(0, 0, w, h, 6, colors.paper)
	g:frame(0, 0, w, h, 6, focused and colors.accent or
		colors.button_border)
	local inside = g:part(9, 1, w - 18, h - 2)
	local y = (h - 20) // 2
	local cursor = core.text_width(text:sub(1,
		self:shown_pos(self.cursor) - 1))
	self.shift = math.max(cursor - (w - 21), 0)
	local a, b = self:selection()
	if a and focused then
		local x1 = core.text_width(text:sub(1, self:shown_pos(a) - 1))
		local x2 = core.text_width(text:sub(1, self:shown_pos(b) - 1))
		inside:rect(x1 - self.shift, y - 1, x2 - x1, 20, "#4a90e270")
	end
	if text == "" then
		inside:text(focused and 5 or 0, y, self.hint or "", colors.dim)
	else
		inside:text(-self.shift, y, text)
	end
	if focused then
		inside:rect(cursor - self.shift, y, 2, 18, colors.accent)
	end
end

-- First and last position of the selected text, or nil
function Field:selection()
	local a, b = self.anchor, self.cursor
	if not a or a == b then return nil end
	a = clamp(a, 1, #self.text + 1)
	return math.min(a, b), math.max(a, b)
end

-- The cursor goes somewhere, with Shift it selects what is between
function Field:move(pos, select)
	if not select then
		self.anchor = nil
	elseif not self.anchor then
		self.anchor = self.cursor
	end
	self.cursor = clamp(pos, 1, #self.text + 1)
end

function Field:select_all()
	self.anchor, self.cursor = 1, #self.text + 1
	touch()
end

function Field:pos_at(x)
	local pos = pos_at(self:shown(), x - 9 + (self.shift or 0))
	if self.password then
		local count = (pos - 1) // #"•"
		pos = utf8.offset(self.text, count + 1) or #self.text + 1
	end
	return pos
end

function Field:mouse(e)
	if e.kind == "down" and e.right then
		self:grab_focus()
		self:edit_menu(e.x, e.y)
	elseif e.kind == "down" and e.left then
		self:grab_focus()
		self:move(self:pos_at(e.x), e.shift)
		self.selecting = true
		-- Two clicks select a word, three of them everything
		local now = core.time()
		if self.clicked and now - self.clicked < 0.4 then
			self.clicks = self.clicks + 1
		else
			self.clicks = 1
		end
		self.clicked = now
		if self.clicks == 2 and not self.password then
			local a, b = self.cursor, self.cursor
			while a > 1 and self.text:sub(a - 1, a - 1):find("[%w_\128-\255]") do
				a = a - 1
			end
			while self.text:sub(b, b):find("[%w_\128-\255]") do b = b + 1 end
			self.anchor, self.cursor = a, b
			self.selecting = nil
		elseif self.clicks >= 2 then
			self:select_all()
			self.selecting = nil
		end
	elseif e.kind == "drag" and self.selecting then
		self:move(self:pos_at(e.x), true)
	elseif e.kind == "up" or e.kind == "click" then
		self.selecting = nil
	end
end

function Field:insert(text)
	text = text:gsub("%c", " ")
	local a, b = self:selection()
	if not a then a, b = self.cursor, self.cursor end
	self.text = self.text:sub(1, a - 1) .. text .. self.text:sub(b)
	self.cursor = a + #text
	self.anchor = nil
	call(self.on_change, self, self.text)
end

-- What menus and keys do with the text: "cut", "copy", "paste", "select_all"
function Field:edit(what)
	local a, b = self:selection()
	if what == "paste" then
		self:insert(core.clipboard() or "")
	elseif what == "select_all" then
		self:select_all()
	elseif a and not self.password then
		core.clipboard(self.text:sub(a, b - 1))
		if what == "cut" then self:insert("") end
	end
	touch()
end

function Field:key(e)
	local text, cursor = self.text, self.cursor
	local a, b = self:selection()
	local ctrl_keys = { a = "select_all", c = "copy", x = "cut", v = "paste" }
	if e.ctrl and ctrl_keys[e.key] then
		self:edit(ctrl_keys[e.key])
	elseif e.key == "left" then
		if a and not e.shift then
			self:move(a)
		elseif e.ctrl then
			local before = text:sub(1, cursor - 1)
			self:move(before:find("%S*%s*$") or 1, e.shift)
		else
			self:move(cursor > 1 and prev_char(text, cursor) or 1, e.shift)
		end
	elseif e.key == "right" then
		if b and not e.shift then
			self:move(b)
		elseif e.ctrl then
			local _, last = text:find("^%s*%S*", cursor)
			self:move((last or #text) + 1, e.shift)
		else
			self:move(cursor <= #text and next_char(text, cursor) or
				cursor, e.shift)
		end
	elseif e.key == "home" then
		self:move(1, e.shift)
	elseif e.key == "end" then
		self:move(#text + 1, e.shift)
	elseif e.ctrl then
		return false
	elseif a and (e.key == "backspace" or e.key == "delete") then
		self:insert("")
	elseif e.key == "backspace" and cursor > 1 then
		self.cursor = prev_char(text, cursor)
		self.text = text:sub(1, self.cursor - 1) .. text:sub(cursor)
		call(self.on_change, self, self.text)
	elseif e.key == "delete" and cursor <= #text then
		self.text = text:sub(1, cursor - 1) ..
			text:sub(next_char(text, cursor))
		call(self.on_change, self, self.text)
	elseif e.key == "enter" and self.on_enter then
		call(self.on_enter, self, text)
	elseif e.text then
		self:insert(e.text)
	else
		return false
	end
	return true
end

-- Scrolling is common to lists and editors -------------------------------------

local Scroll = class(Control)
local BAR = 12

-- Total and visible height in pixels
function Scroll:limit(total, visible)
	self.total, self.visible = total, visible
	self.top = clamp(self.top or 0, 0, math.max(total - visible, 0))
end

function Scroll:thumb(h)
	local size = math.max(h * self.visible / self.total, 24)
	local range = self.total - self.visible
	return range > 0 and self.top / range * (h - size) or 0, size
end

function Scroll:draw_bar(g, w, h)
	if self.total > self.visible then
		local y, size = self:thumb(h - 8)
		g:box(w - BAR + 3, y + 4, 6, size, 3,
			self.bar and colors.thumb_held or colors.thumb)
	end
end

-- Returns true if the event was for the bar or the wheel
function Scroll:scroll_mouse(e)
	local _, _, w, h = self:place()
	if e.scroll then
		self.top = clamp(self.top + e.scroll * 60, 0,
			math.max(self.total - self.visible, 0))
		return true
	end
	if e.kind == "down" and e.x >= w - BAR and self.total > self.visible then
		local y, size = self:thumb(h - 8)
		local inside = e.y >= y and e.y < y + size
		self.bar = inside and e.y - y or size / 2
	end
	if self.bar and (e.kind == "down" or e.kind == "drag") then
		local _, size = self:thumb(h - 8)
		local free = math.max(h - 8 - size, 1)
		self.top = math.floor(clamp((e.y - self.bar) / free, 0, 1) *
			(self.total - self.visible))
		return true
	end
	if self.bar and (e.kind == "up" or e.kind == "click") then
		self.bar = nil
		return true
	end
	return self.bar ~= nil
end

-- List -----------------------------------------------------------------------

local List = class(Scroll)

function List:init()
	self.items = self.items or {}
	self.row = self.row or 28
	self.can_focus = true
	self.top = 0
	self.total, self.visible = 0, 0
end

function List:draw(g, w, h)
	self:limit(#self.items * self.row, h - 4)
	g:box(0, 0, w, h, 6, colors.paper)
	local inside = g:part(1, 2, w - 2, h - 4)
	local first = self.top // self.row + 1
	for i = first, math.min(#self.items, first + h // self.row + 1) do
		local item = self.items[i]
		local y = (i - 1) * self.row - self.top
		local x = 10
		local header = type(item) == "table" and item.header
		if i == self.selected then
			inside:rect(0, y, w, self.row, colors.select)
		elseif i == self.over and not header then
			inside:rect(0, y, w, self.row, colors.raised)
		end
		if type(item) == "table" and item.icon then
			inside:icon(item.icon, x, y + (self.row - 18) / 2, 18)
			x = x + 26
		end
		inside:text(x, header and y + self.row - 20 or
			y + (self.row - 18) // 2, type(item) == "table" and
			tostring(item.text) or tostring(item), header and colors.dim or
			type(item) == "table" and item.color or colors.text,
			header and 12 or self.size or 14, self.font, w - x - BAR - 4)
	end
	g:frame(0, 0, w, h, 6, self:focused() and colors.accent or
		colors.button_border)
	self:draw_bar(g, w, h)
end

function List:select(i)
	local item = self.items[i]
	if not item or type(item) == "table" and item.header then return end
	self.selected = i
	-- Make it visible
	self.top = clamp(self.top, i * self.row - self.visible,
		(i - 1) * self.row)
	call(self.on_select, self, i, self.items[i])
end

function List:mouse(e)
	if self:scroll_mouse(e) then return end
	local i = (e.y - 2 + self.top) // self.row + 1
	self.over = e.kind ~= "leave" and self.hover and i or nil
	if e.kind == "down" and e.left then
		self:grab_focus()
		local now = core.time()
		local double = i == self.selected and self.clicked and
			now - self.clicked < 0.5
		self.clicked = now
		if self.items[i] then
			self:select(i)
			if double then
				call(self.on_open, self, i, self.items[i])
			end
		end
	end
end

-- Select the next item which is not a header
function List:move(i, step)
	while type(self.items[i]) == "table" and self.items[i].header do
		i = i + step
	end
	self:select(i)
end

function List:key(e)
	local i = self.selected
	if e.key == "down" then
		self:move((i or 0) + 1, 1)
	elseif e.key == "up" then
		self:move((i or 2) - 1, -1)
	elseif e.key == "enter" and i then
		call(self.on_open, self, i, self.items[i])
	else
		return false
	end
	return true
end

-- Table ----------------------------------------------------------------------

local Table = class(Scroll)

function Table:init()
	self.rows = self.rows or {}
	self.columns = self.columns or {}
	self.row_h = self.row_h or 32
	self.can_focus = true
	self.top = 0
	self.total, self.visible = 0, 0
end

local HEAD = 32

-- Position and width of columns, those without a width share the rest
function Table:layout(w)
	local rest, free = w - BAR - 4, 0
	for _, c in ipairs(self.columns) do
		if c.width then rest = rest - c.width else free = free + 1 end
	end
	local x, res = 2, {}
	for i, c in ipairs(self.columns) do
		local cw = c.width or math.max(rest // free, 40)
		res[i] = { x = x, w = cw }
		x = x + cw
	end
	return res
end

function Table:value(row, col)
	return self.rows[row][self.columns[col].field or col]
end

function Table:cell_text(row, col)
	local c = self.columns[col]
	local value = self:value(row, col)
	if c.format then
		return tostring(c.format(value, self.rows[row]))
	end
	return value == nil and "" or tostring(value)
end

function Table:can_edit(col)
	local c = self.columns[col]
	if not c or c.type == "check" then return false end
	if c.editable ~= nil then return c.editable end
	return self.editable
end

function Table:draw(g, w, h)
	self:limit(#self.rows * self.row_h, h - HEAD - 2)
	if self.selected and self.selected > #self.rows then
		self.selected = nil
	end
	if self.edit and self.edit.row > #self.rows then self.edit = nil end
	local cells = self:layout(w)

	local function text(to, col, y, s, color, size)
		local c, cell = self.columns[col], cells[col]
		local tw = core.text_width(s, size)
		local x = cell.x + 10
		if c.align == "right" or (c.align == nil and c.type == "number") then
			x = cell.x + cell.w - 10 - tw
		elseif c.align == "center" then
			x = cell.x + (cell.w - tw) // 2
		end
		x = math.max(x, cell.x + 10)
		to:text(x, y, s, color, size, nil, cell.x + cell.w - x - 4)
	end

	g:box(0, 0, w, h, 6, colors.paper)
	g:box(1, 1, w - 2, HEAD - 2, 5, colors.raised)
	for i, c in ipairs(self.columns) do
		text(g, i, 8, c.title or "", colors.dim, 13)
	end

	local inside = g:part(1, HEAD, w - 2, h - HEAD - 2)
	local first = self.top // self.row_h + 1
	for i = first, math.min(#self.rows, first + h // self.row_h + 1) do
		local y = (i - 1) * self.row_h - self.top
		if i == self.selected then
			inside:rect(0, y, w, self.row_h, colors.select)
		elseif i == self.over then
			inside:rect(0, y, w, self.row_h, colors.raised)
		end
		inside:rect(0, y + self.row_h - 1, w, 1, colors.line)
		for j, c in ipairs(self.columns) do
			if c.type == "check" then
				local x = cells[j].x + (cells[j].w - 18) // 2
				local cy = y + (self.row_h - 18) // 2
				local on = self:value(i, j)
				inside:box(x, cy, 18, 18, 4, on and colors.accent or
					colors.paper)
				inside:frame(x, cy, 18, 18, 4, on and colors.accent or
					colors.border)
				if on then
					inside:icon("check", x + 1, cy + 1, 16, colors.accent_text)
				end
			elseif not (self.edit and self.edit.row == i and
			    self.edit.col == j) then
				text(inside, j, y + (self.row_h - 18) // 2,
					self:cell_text(i, j), c.color, 14)
			end
		end
	end

	if self.edit then
		local x, y, cw, ch = self:edit_place(w)
		self.edit.field:draw(g:part(x, y, cw, ch), cw, ch)
	end
	if #self.rows == 0 and self.hint then
		g:text(14, HEAD + 12, self.hint, colors.dim, 14, nil, w - 28)
	end
	g:frame(0, 0, w, h, 6, self:focused() and not self.edit and
		colors.accent or colors.button_border)
	self:draw_bar(g, w, h)
end

function Table:edit_place(w)
	local cell = self:layout(w)[self.edit.col]
	return cell.x + 1, HEAD + (self.edit.row - 1) * self.row_h - self.top,
		cell.w - 2, self.row_h - 1
end

-- Start editing of a cell
function Table:start_edit(row, col)
	self:end_edit()
	if not self.rows[row] or not self:can_edit(col) then return end
	local value = self:value(row, col)
	local field = setmetatable({ window = self.window,
		text = value == nil and "" or tostring(value) }, Field)
	field:init()
	field.focused = function() return self:focused() end
	field.grab_focus = function() self:grab_focus() end
	self.selected = row
	self.edit = { row = row, col = col, field = field }
	self.top = clamp(self.top, row * self.row_h - self.visible,
		(row - 1) * self.row_h)
	touch()
end

-- Finish editing, a text which is not a number is not used in such a column
function Table:end_edit()
	local edit = self.edit
	if not edit then return end
	self.edit = nil
	local c = self.columns[edit.col]
	local value = edit.field.text
	if c.type == "number" then
		value = tonumber((value:gsub(",", ".")))
		if value == nil then return end
	end
	if self.rows[edit.row] and value ~= self:value(edit.row, edit.col) then
		self.rows[edit.row][c.field or edit.col] = value
		call(self.on_change, self, edit.row, edit.col, value)
	end
end

function Table:blur()
	self:end_edit()
end

function Table:select(i)
	if i < 1 or i > #self.rows then return end
	self.selected = i
	self.top = clamp(self.top, i * self.row_h - self.visible,
		(i - 1) * self.row_h)
	call(self.on_select, self, i, self.rows[i])
end

function Table:mouse(e)
	local _, _, w, h = self:place()
	if e.kind == "leave" then self.over = nil end
	if self.edit and e.kind == "down" then
		local x, y, cw, ch = self:edit_place(w)
		if e.x >= x and e.y >= y and e.x < x + cw and e.y < y + ch then
			e.x, e.y = e.x - x, e.y - y
			return self.edit.field:mouse(e)
		end
		self:end_edit()
	end
	if self:scroll_mouse(e) then return end
	local i = (e.y - HEAD + self.top) // self.row_h + 1
	self.over = self.hover and e.y >= HEAD and i or nil
	if e.kind ~= "down" or not e.left then return end
	self:grab_focus()
	if e.y < HEAD or not self.rows[i] then return end

	for j, cell in ipairs(self:layout(w)) do
		if e.x >= cell.x and e.x < cell.x + cell.w then
			local c = self.columns[j]
			if c.type == "check" then
				local key = c.field or j
				self.rows[i][key] = not self.rows[i][key]
				self.selected = i
				call(self.on_change, self, i, j, self.rows[i][key])
				return
			elseif i == self.selected and self:can_edit(j) then
				self:start_edit(i, j)
				return
			end
		end
	end
	self:select(i)
end

function Table:key(e)
	if self.edit then
		local row, col = self.edit.row, self.edit.col
		if e.key == "enter" then
			self:end_edit()
		elseif e.key == "escape" then
			self.edit = nil
		elseif e.key == "tab" then
			self:end_edit()
			for j = col + 1, #self.columns do
				if self:can_edit(j) then
					self:start_edit(row, j)
					break
				end
			end
		else
			return self.edit.field:key(e)
		end
		return true
	end
	local i = self.selected
	if e.key == "down" then
		self:select((i or 0) + 1)
	elseif e.key == "up" then
		self:select((i or 2) - 1)
	elseif e.key == "enter" and i then
		for j = 1, #self.columns do
			if self:can_edit(j) then
				self:start_edit(i, j)
				return true
			end
		end
		return false
	elseif e.key == "delete" and i and self.deletable then
		table.remove(self.rows, i)
		call(self.on_change, self, i)
	else
		return false
	end
	return true
end

-- Editor of a longer text ------------------------------------------------------

local Editor = class(Scroll)
local TAB = 4

function Editor:init()
	self.size = self.size or 14
	self.font = self.font == "sans" and "sans" or "mono"
	self.can_focus = true
	self.top, self.left = 0, 0
	self.total, self.visible = 0, 0
	self:set_text(self.text or "")
	self.text = nil
end

-- Replace the whole text
function Editor:set_text(text)
	self.lines = {}
	text = tostring(text):gsub("\r\n", "\n")
	for line in (text .. "\n"):gmatch("(.-)\n") do
		self.lines[#self.lines + 1] = line
	end
	self.line, self.col = 1, 1
	self.from = nil -- other end of the selection { line, col }
	self.undo_list = {}
	self.known = 0 -- lines whose state for coloring is known
	self.states = {}
	self.top, self.left = 0, 0
	self.modified = false
	touch()
end

function Editor:get_text()
	return table.concat(self.lines, "\n")
end

function Editor:row()
	return math.ceil(self.size * LINE)
end

-- Selection as line, col, line, col with the start first
function Editor:selection()
	local f = self.from
	if not f or (f[1] == self.line and f[2] == self.col) then return end
	if f[1] < self.line or (f[1] == self.line and f[2] < self.col) then
		return f[1], f[2], self.line, self.col
	end
	return self.line, self.col, f[1], f[2]
end

function Editor:selected_text()
	local l1, c1, l2, c2 = self:selection()
	if not l1 then return "" end
	if l1 == l2 then return self.lines[l1]:sub(c1, c2 - 1) end
	local parts = { self.lines[l1]:sub(c1) }
	for i = l1 + 1, l2 - 1 do
		parts[#parts + 1] = self.lines[i]
	end
	parts[#parts + 1] = self.lines[l2]:sub(1, c2 - 1)
	return table.concat(parts, "\n")
end

-- Replace the text between two positions. Everything goes through this.
function Editor:replace(l1, c1, l2, c2, text, kind)
	local old = { from = self.from }
	self.from = { l1, c1 }
	self.line, self.col = l2, c2
	old.text = self:selected_text()
	self.from = nil

	local new = {}
	for line in (text .. "\n"):gmatch("(.-)\n") do
		new[#new + 1] = line
	end
	local last = new[#new]
	new[1] = self.lines[l1]:sub(1, c1 - 1) .. new[1]
	local end_line, end_col = l1 + #new - 1, #new[#new] + 1
	new[#new] = new[#new] .. self.lines[l2]:sub(c2)

	local count = #self.lines
	table.move(self.lines, l2 + 1, count, l1 + #new)
	for i = count - (l2 - l1 + 1) + #new + 1, count do
		self.lines[i] = nil
	end
	table.move(new, 1, #new, l1, self.lines)

	self.line, self.col = end_line, end_col
	self.known = math.min(self.known, l1 - 1)
	self.modified = true

	if kind ~= "undo" then
		local list = self.undo_list
		local prev = list[#list]
		-- Letters typed one after another are undone together
		if kind == "type" and prev and prev.kind == "type" and
		    prev.l2 == l1 and prev.c2 == c1 and l1 == l2 and c1 == c2 and
		    #new == 1 and last ~= " " then
			prev.c2 = end_col
		else
			list[#list + 1] = { l1 = l1, c1 = c1, l2 = end_line,
				c2 = end_col, text = old.text, kind = kind }
			if #list > 200 then table.remove(list, 1) end
		end
	end
	self.follow = true
	call(self.on_change, self)
end

function Editor:undo()
	local u = table.remove(self.undo_list)
	if u then
		self:replace(u.l1, u.c1, u.l2, u.c2, u.text, "undo")
	end
end

function Editor:insert(text, kind)
	local l1, c1, l2, c2 = self:selection()
	if not l1 then
		l1, c1, l2, c2 = self.line, self.col, self.line, self.col
	end
	self:replace(l1, c1, l2, c2, text, kind)
end

-- Move the cursor, the selection grows if keep is set
function Editor:move(line, col, keep)
	if keep then
		self.from = self.from or { self.line, self.col }
	else
		self.from = nil
	end
	self.line = clamp(line, 1, #self.lines)
	self.col = clamp(col, 1, #self.lines[self.line] + 1)
	self.follow = true
end

function Editor:width_to(line, col)
	return core.text_width(self.lines[line]:sub(1, col - 1), self.size,
		self.font)
end

function Editor:gutter()
	return self.numbers and core.text_width("0", self.size, "mono") *
		math.max(#tostring(#self.lines), 2) + 18 or 10
end

function Editor:draw(g, w, h)
	local row = self:row()
	local pad = 6
	local gutter = self:gutter()
	local width = w - gutter - BAR

	-- Room under the last line is pleasant for writing
	self:limit(#self.lines * row, h - 2 * pad)
	if self.follow then
		self.top = clamp(self.top, self.line * row - self.visible,
			(self.line - 1) * row)
		local x = self:width_to(self.line, self.col)
		self.left = clamp(self.left, math.max(x - width + 10, 0),
			math.max(x - 10, 0))
		self.follow = false
	end

	g:box(0, 0, w, h, self.square and 0 or 6, colors.paper)
	local l1, c1, l2, c2 = self:selection()
	local first = self.top // row + 1
	local last = math.min(#self.lines, first + h // row + 1)
	local margin = g:part(0, pad, gutter, h - 2 * pad)
	local inside = g:part(gutter, pad, width, h - 2 * pad)
	if self.colorize then self:find_states(last) end

	for i = first, last do
		local y = (i - 1) * row - self.top
		local text = self.lines[i]
		if self.numbers then
			local n = tostring(i)
			margin:text(gutter - 12 - core.text_width(n, self.size,
				"mono"), y, n, i == self.line and colors.dim or
				colors.off, self.size, "mono")
		end
		if i == self.mark then
			inside:rect(0, y, width, row, colors.bad | 0x50000000)
		elseif i == self.line and self:focused() and not l1 then
			inside:rect(0, y, width, row, colors.stripe)
		end
		if l1 and i >= l1 and i <= l2 then
			local x1 = i == l1 and self:width_to(i, c1) or 0
			local x2 = i == l2 and self:width_to(i, c2) or
				self:width_to(i, #text + 1) + 6
			inside:rect(x1 - self.left, y, x2 - x1, row, colors.select)
		end
		if self.colorize then
			local x = -self.left
			for _, part in ipairs((self.colorize(text,
				self.states[i - 1]))) do
				x = inside:text(x, y + 1, part[1], part[2],
					self.size, self.font)
				if x > width then break end
			end
		else
			inside:text(-self.left, y + 1, text, colors.text, self.size,
				self.font)
		end
		if i == self.line and self:focused() then
			inside:rect(self:width_to(i, self.col) - self.left, y, 2,
				row, colors.accent)
		end
	end
	if not self.square then
		g:frame(0, 0, w, h, 6, self:focused() and colors.accent or
			colors.button_border)
	end
	self:draw_bar(g, w, h)
end

-- Function colorize(line, state) returns pieces { text, color } and the state
-- for the next line
function Editor:find_states(last)
	for i = self.known + 1, last do
		local _, state = self.colorize(self.lines[i], self.states[i - 1])
		self.states[i] = state
	end
	self.known = math.max(self.known, last)
end

-- See Field:edit()
function Editor:edit(what)
	local l1 = self:selection()
	if what == "select_all" then
		self:move(1, 1)
		self:move(#self.lines, math.huge, true)
	elseif what == "paste" then
		if self.readonly then return end
		self:insert((core.clipboard() or ""):gsub("\r", ""), "paste")
	elseif l1 then
		core.clipboard(self:selected_text())
		if what == "cut" and not self.readonly then self:insert("") end
	end
	touch()
end

function Editor:mouse(e)
	if self:scroll_mouse(e) then return end
	if e.kind == "down" and e.right then
		self:grab_focus()
		self:edit_menu(e.x, e.y, self.readonly)
		return
	end
	if not ((e.kind == "down" or e.kind == "drag") and e.left) then return end
	if e.kind == "down" then self:grab_focus() end
	local line = clamp((e.y - 6 + self.top) // self:row() + 1, 1, #self.lines)
	local col = pos_at(self.lines[line], e.x - self:gutter() + self.left,
		self.size, self.font)
	self:move(line, col, e.kind == "drag" or e.shift)
end

function Editor:key(e)
	local line, col = self.line, self.col
	local text = self.lines[line]
	local page = math.max(self.visible // self:row() - 1, 1)
	local l1, c1, l2, c2 = self:selection()

	if e.ctrl then
		if e.key == "a" then
			self:move(1, 1)
			self:move(#self.lines, math.huge, true)
		elseif e.key == "c" or e.key == "x" then
			if l1 then core.clipboard(self:selected_text()) end
			if l1 and e.key == "x" and not self.readonly then
				self:insert("")
			end
		elseif e.key == "v" and not self.readonly then
			self:insert((core.clipboard() or ""):gsub("\r", ""), "paste")
		elseif e.key == "z" and not self.readonly then
			self:undo()
		elseif e.key == "home" then
			self:move(1, 1, e.shift)
		elseif e.key == "end" then
			self:move(#self.lines, math.huge, e.shift)
		else
			return false
		end
	elseif e.key == "left" then
		if col > 1 then
			self:move(line, prev_char(text, col), e.shift)
		elseif line > 1 then
			self:move(line - 1, math.huge, e.shift)
		end
	elseif e.key == "right" then
		if col <= #text then
			self:move(line, next_char(text, col), e.shift)
		elseif line < #self.lines then
			self:move(line + 1, 1, e.shift)
		end
	elseif e.key == "up" or e.key == "down" or e.key == "pageup" or
	    e.key == "pagedown" then
		local by = (e.key == "up" or e.key == "down") and 1 or page
		if e.key == "up" or e.key == "pageup" then by = -by end
		local to = clamp(line + by, 1, #self.lines)
		self:move(to, pos_at(self.lines[to], self:width_to(line, col),
			self.size, self.font), e.shift)
	elseif e.key == "home" then
		local start = text:find("%S") or 1
		self:move(line, col == start and 1 or start, e.shift)
	elseif e.key == "end" then
		self:move(line, #text + 1, e.shift)
	elseif self.readonly then
		return false
	elseif e.key == "backspace" then
		if l1 then
			self:insert("")
		elseif col > 1 then
			self:replace(line, prev_char(text, col), line, col, "")
		elseif line > 1 then
			self:replace(line - 1, #self.lines[line - 1] + 1, line, 1, "")
		end
	elseif e.key == "delete" then
		if l1 then
			self:insert("")
		elseif col <= #text then
			self:replace(line, col, line, next_char(text, col), "")
		elseif line < #self.lines then
			self:replace(line, #text + 1, line + 1, 1, "")
		end
	elseif e.key == "enter" then
		-- Keep the indentation
		self:insert("\n" .. text:sub(1, col - 1):match("^[ \t]*"))
	elseif e.key == "tab" then
		self:insert("\t")
	elseif e.text then
		self:insert(e.text, "type")
	else
		return false
	end
	return true
end

-- Canvas ---------------------------------------------------------------------

local Canvas = class(Control)

function Canvas:init()
	self.can_focus = self.on_key ~= nil
end

function Canvas:draw(g, w, h)
	if self.on_draw then self.on_draw(g, w, h) end
end

function Canvas:mouse(e)
	if e.kind == "down" and self.can_focus then self:grab_focus() end
	return call(self.on_mouse, e)
end

function Canvas:key(e)
	if self.on_key then
		return call(self.on_key, e) ~= false
	end
	return false
end

-- Web page ---------------------------------------------------------------------

-- Views are in the process of the web engine. The control keeps the state of
-- its page in self.state and draws the picture that has come from there.
local WebView = class(Control)
local webviews = {}

-- Session for all controls which do not have their own
local web_session

local function web_open(self)
	local web = require "web"
	local session = self.session
	if not session then
		if not web_session or web_session:failed() then
			web_session = web.session { popups = false }
		end
		session = web_session
	end
	if not session then return nil end
	self.session = session
	if self.adopt then
		self.view = session:adopt(self.adopt)
		self.adopt = nil
	else
		-- Styles of pages depend on the size, so it has to be right when
		-- they load
		local _, _, w, h = self:place()
		self.view = session:view(math.max(w, 100), math.max(h, 100))
	end
	if self.view then self.view.handle:start() end
	return self.view
end

function WebView:init()
	self.can_focus = true
	self.state = {}
	self.copies = 0
	webviews[self] = true
	if not web_open(self) then
		self.failed = true
	elseif self.html then
		self:load_html(self.html)
	elseif self.url then
		self:load(self.url)
	end
end

function WebView:remove()
	webviews[self] = nil
	if self.view then self.view:close() end
	Control.remove(self)
end

function WebView:load(url)
	if self.view then
		return self.view.handle:post("navigate", 0, 0, 0, url)
	end
end

function WebView:load_html(html)
	if self.view then
		return self.view.handle:post("load", 0, 0, 0, html)
	end
end

-- Get news from the engine. It is asked in the background, a page which is
-- busy does not stop the window.
function WebView:refresh(changed)
	if self.failed then return end
	if self.session:failed() then
		self.failed = true
		self.picture = nil
		touch()
		call(self.on_fail, self)
		return
	end
	local handle = self.view.handle
	if changed then handle:refresh() end
	local text = handle:news()
	if not text then return end
	local state = require("json").decode(text)
	if not state then return end
	self.state = state
	if self.view and state.copies ~= self.copies then
		self.copies = state.copies
		-- Only the user copies, scripts can not do it
		core.clipboard(self.view:get("clipboard") or "")
	end
	if state.menu and not self.menu_shown then
		self.menu_shown = true
		self:choose(state.menu)
	elseif not state.menu then
		self.menu_shown = false
	end
	if state.choose_file and not self.choosing then
		self.choosing = true
		ui.after(0.01, function()
			local path = ui.open_file("Choose File")
			self.view:action("choose_file", 0, 0, 0, path or "")
			self.choosing = false
		end)
	end
	if not self.hidden then
		self.stale = true
		touch()
	end
	call(self.on_change, self, state)
end

-- Show options of a list in the page
function WebView:choose(menu)
	local items = {}
	local x, y = self:place()
	for i, item in ipairs(menu.items) do
		if i > 40 then break end
		items[i] = { text = (item.selected and "✓ " or "   ") .. item.text,
			on_click = function()
				self.view.handle:post("choose", i - 1)
			end }
	end
	if #items == 0 then return end
	self.window:popup(items, x + menu.x, y + menu.y)
end

function WebView:draw(g, w, h)
	if self.failed or not self.view then
		g:rect(0, 0, w, h, colors.face)
		g:text(24, 24, "The page has stopped", colors.text, 20)
		g:text(24, 56, "The rest of the program works. Load the page " ..
			"again to continue.", colors.dim)
		return
	end
	if w ~= self.shown_w or h ~= self.shown_h then
		self.shown_w, self.shown_h = w, h
		self.view.handle:refresh(w, h)
	end
	if self.stale or not self.picture then
		self.picture = self.view.handle:picture() or self.picture
		self.stale = false
	end
	if self.picture then
		g:image(self.picture, 0, 0)
	else
		g:rect(0, 0, w, h, colors.face)
	end
	if self.state.empty then
		g:rect(0, 0, w, h, colors.face)
		g:text(24, 24, "This page is empty", colors.text, 20)
		g:text(24, 56, "Its scripts have stopped with an error. They may " ..
			"need something which the browser does not have.", colors.dim)
		g:text(24, 78, "The error is in Develop, Console.", colors.dim)
	end
	-- The page is longer than the view
	local s = self.state
	if s.page_height and s.page_height > h + 8 then
		local size = math.max(h * h // s.page_height, 30)
		local top = (h - size) * s.y // math.max(s.page_height - h, 1)
		self.thumb = { top = top, size = size }
		g:box(w - 9, top + 2, 6, size - 4, 3,
			self.scrolling and colors.accent or "#80808090")
	else
		self.thumb = nil
	end
	if self.on_overlay then self.on_overlay(g, w, h) end
end

local function web_flags(e)
	return (e.shift and 4 or 0) + (e.ctrl and 8 or 0)
end

function WebView:mouse(e)
	if self.failed or not self.view then return end
	local _, _, w, h = self:place()
	if e.scroll then
		self.view.handle:post("wheel", e.x, e.y, e.scroll > 0 and 1 or 0)
		return
	end
	if e.kind == "down" then
		self:grab_focus()
		if e.left and self.thumb and e.x >= w - 12 then
			self.scrolling = e.y - self.thumb.top
			if self.scrolling < 0 or self.scrolling > self.thumb.size then
				self.scrolling = self.thumb.size // 2
			end
		elseif e.right then
			call(self.on_menu, self, e.x, e.y)
			return
		elseif e.left or e.middle then
			self.button = e.left and 1 or 2
			self.view.handle:post("mouse_down", e.x, e.y,
				self.button + web_flags(e))
		end
	end
	if self.scrolling then
		if e.kind == "up" or e.kind == "click" then
			self.scrolling = nil
			touch()
		elseif self.thumb and h > self.thumb.size then
			self.view.handle:post("scroll_to", self.state.x, (e.y - self.scrolling) *
				(self.state.page_height - h) // (h - self.thumb.size))
		end
		return
	end
	if e.kind == "up" or e.kind == "click" then
		if self.button then
			self.view.handle:post("mouse_up", e.x, e.y,
				self.button + web_flags(e))
			self.button = nil
		end
	elseif e.kind == "leave" then
		self.view.handle:post("mouse_leave", e.x, e.y)
	elseif e.kind == "move" or e.kind == "drag" then
		self.view.handle:post("mouse_move", e.x, e.y, web_flags(e))
	end
	-- The engine says what to draw
	return false
end

local web_ctrl_keys = { c = "copy", x = "cut", a = "select_all", z = "undo",
	y = "redo", left = "word_left", right = "word_right", home = "top",
	["end"] = "bottom" }

-- See Field:edit()
function WebView:edit(what)
	if self.failed or not self.view then return end
	if what == "paste" then
		self.view.handle:post("paste", 0, 0, 0, core.clipboard() or "")
	else
		self.view.handle:post("press", require("web").keys[what])
	end
end

function WebView:key(e)
	if self.failed or not self.view then return false end
	if e.alt then return false end
	if e.ctrl then
		if e.key == "v" then
			self.view.handle:post("paste", 0, 0, 0, core.clipboard() or "")
		elseif web_ctrl_keys[e.key] then
			self.view.handle:post("press", require("web").keys[web_ctrl_keys[e.key]])
		else
			return false
		end
		return true
	end
	local key = e.key
	if key == "tab" and e.shift then key = "back_tab" end
	if require("web").keys[key] then
		self.view.handle:post("press", require("web").keys[key])
	elseif e.text then
		self.view.handle:post("write", 0, 0, 0, e.text)
	else
		return false
	end
	return true
end

-- Ask engines what is new, called from the main loop
local function web_poll()
	local changed = {}
	for control in pairs(webviews) do
		local session = control.session
		if session and not control.failed then
			if changed[session] == nil then
				changed[session] = session:poll() or session:failed()
			end
			control:refresh(changed[session] or not control.known)
			control.known = true
		end
	end
	for session, yes in pairs(changed) do
		if yes and session.on_change then call(session.on_change, session) end
	end
end

------------------------------------------------------------------------------
-- Windows
------------------------------------------------------------------------------

local Window = {}
Window.__index = Window

local classes = {
	label = Label, button = Button, check = Check, slider = Slider,
	progress = Progress, field = Field, list = List, table = Table, editor = Editor,
	canvas = Canvas,
	webview = WebView
}

for name, c in pairs(classes) do
	Window[name] = function(self, options)
		local control = setmetatable({}, c)
		for k, v in pairs(options or {}) do
			control[k] = v
		end
		control.window = self
		control:init()
		self.controls[#self.controls + 1] = control
		if control.can_focus and not self.focus then
			self.focus = control
		end
		touch()
		return control
	end
end

-- Widgets --------------------------------------------------------------------

-- Widgets lie on the desktop, below all other windows. Each one has a file
-- with its place, so that it is there again after the system starts.

local PANEL = 44 -- space for the panel at the top

-- Directory on the first disk to which it is possible to write
local function find_dir(name)
	for _, volume in ipairs(core.list_dir("/vol") or {}) do
		local path = "/vol/" .. volume.name .. "/" .. name
		if volume.dir and core.make_dir(path) then
			local probe = io.open(path .. "/probe.tmp", "w")
			if probe then
				probe:close()
				os.remove(path .. "/probe.tmp")
				return path
			end
		end
	end
end

-- Name of the file with the place of a widget
local function widget_name(w)
	local script = arg and arg[0] or ""
	local id = w.id or script:match("([^/]*)%.lua$") or w.name
	return "widget-" .. (id:gsub("[^%w_%-]", "_"))
end

-- Find a place for a new widget: columns from the right side of the screen
local function find_place(w)
	local sw, sh = core.screen()
	local taken = {}
	for _, file in ipairs(core.list_dir(find_dir("AppData") or
	    "/tmp") or {}) do
		local name = file.name:match("^(widget%-.*)%.txt$")
		local place = name and name ~= w.place_name and ui.load(name)
		if type(place) == "table" and place.x and place.w then
			taken[#taken + 1] = place
		end
	end
	local x = sw - w.width - 16
	while x > 90 do
		local y = PANEL
		while y + w.height < sh - 16 do
			local hit
			for _, o in ipairs(taken) do
				if x < o.x + o.w + 12 and o.x < x + w.width + 12 and
				    y < o.y + o.h + 12 and o.y < y + w.height + 12 then
					hit = o
				end
			end
			if not hit then return x, y end
			y = math.max(hit.y + hit.h + 12, y + 1)
		end
		x = x - 20
	end
	return sw - w.width - 16, PANEL
end

-- Files in memory which say that a widget is running, and that it should end
local function widget_file(name, what)
	return "/tmp/" .. name .. "." .. what
end

-- Is there another program with this widget?
local function widget_is_running(name)
	local file = io.open(widget_file(name, "run"))
	local id = file and file:read("n")
	if file then file:close() end
	return math.type(id) == "integer" and id ~= core.task_id() and
		core.is_running(id)
end

-- A widget is on the desktop only once
local function widget_register(w)
	if widget_is_running(w.place_name) then
		print("This widget is already on the desktop.")
		os.exit(0)
	end
	os.remove(widget_file(w.place_name, "end"))
	local file = io.open(widget_file(w.place_name, "run"), "w")
	if file then
		file:write(core.task_id())
		file:close()
	end
end

function widget_place(w)
	w.width, w.height = w.width or 300, w.height or 180
	w.place_name = widget_name(w)
	widget_register(w)
	local place = ui.load(w.place_name)
	local sw, sh = core.screen()
	if not sw then return end
	if type(place) == "table" and math.type(place.x) == "integer" and
	    math.type(place.y) == "integer" then
		if w.resizable and math.type(place.w) == "integer" and
		    math.type(place.h) == "integer" then
			w.width = clamp(place.w, 80, sw)
			w.height = clamp(place.h, 60, sh)
		end
		w.left, w.top = place.x, place.y
	else
		w.left, w.top = find_place(w)
	end
	-- The screen can be smaller than the last time
	w.left = clamp(w.left, 0, math.max(sw - w.width, 0))
	w.top = clamp(w.top, 32, math.max(sh - w.height, 32))
end

-- Name of a widget which is another program
local function script_widget(script)
	local id = script:match("([^/]*)%.lua$") or ""
	return "widget-" .. (id:gsub("[^%w_%-]", "_"))
end

-- Tell a running widget to end, its name is the name of its script
function ui.end_widget(script)
	local file = io.open(widget_file(script_widget(script), "end"), "w")
	if file then file:close() end
end

function ui.widget_running(script)
	return widget_is_running(script_widget(script))
end

-- Choose where a widget which is not running will be
function ui.place_widget(script, x, y)
	local name = script_widget(script)
	local place = ui.load(name)
	if type(place) ~= "table" then place = {} end
	place.x, place.y = math.floor(x), math.floor(y)
	pcall(ui.save, name, place)
end

-- Save the place if it has changed. The user can still be moving it.
local function widget_watch(w)
	-- Settings can remove it
	local path = widget_file(w.place_name, "end")
	local file = io.open(path)
	if file then
		file:close()
		os.remove(path)
		return w:close(true)
	end
	local x, y = w.handle:position()
	if not x then return end
	local width, height = w:size()
	local now = x .. " " .. y .. " " .. width .. " " .. height
	if now == w.saved then return end
	if now ~= w.last_place then
		w.last_place = now
		return
	end
	w.saved = now
	pcall(ui.save, w.place_name, { x = x, y = y, w = width, h = height })
end

-- Menu of a widget: what the program wants and what all widgets have
local function widget_menu(w, x, y)
	local items, actions = {}, {}
	local function add(text, icon, action)
		items[#items + 1] = { text = text, icon = icon }
		actions[#items] = action
	end
	local function line()
		if #items > 0 and items[#items] then items[#items + 1] = false end
	end
	for _, item in ipairs(w.menu or {}) do
		if item.text then
			add(item.text, item.icon, item.on_click)
		else
			line()
		end
	end
	line()
	if w.on_refresh then
		add("Refresh", "refresh", function() w:refresh_now() end)
	end
	if w.on_settings then
		add("Settings...", "config", function() w.on_settings(w) end)
	end
	line()
	add(desktop.arrange() and "Done Arranging" or "Arrange Widgets",
		desktop.arrange() and "check" or "widgets",
		function() desktop.arrange(not desktop.arrange()) end)
	local entry
	for _, e in ipairs(desktop.startup_list() or {}) do
		if arg and e.path == arg[0] then entry = e end
	end
	if arg and arg[0] and arg[0]:sub(1, 1) == "/" and
	    not (entry and entry.enabled) then
		add("Keep on the Desktop...", "power", function()
			if entry and not entry.requested then
				ui.run_program("/app/lua -g /usr/share/lua/settings.lua startup")
			else
				desktop.request_startup { name = w.name, mode = "widget" }
			end
		end)
	end
	add("Remove Widget", "close", function()
		desktop.startup_remove()
		w:close()
	end)
	w.menu_actions = actions
	w.handle:popup(items, x, y)
end

local function widget_mouse(w, e)
	if e.right and not w.right_down then
		w.right_down = true
		widget_menu(w, e.x, e.y)
		return true
	end
	w.right_down = e.right
	if e.right then return true end
	if e.kind ~= "down" then return desktop.arrange() end

	local width, height = w:size()
	if desktop.arrange() then
		w.handle:drag(w.resizable and e.x > width - 22 and
			e.y > height - 22)
		return true
	end
	-- An empty place is for moving
	local over = w:control_at(e.x, e.y)
	if (not over or getmetatable(over) == Label or
	    getmetatable(over) == Canvas and not over.on_mouse) and
	    not w.on_mouse then
		w.handle:drag()
		return true
	end
end

-- What is drawn over a widget while the user is arranging them
local function draw_arranging(g, w, h, resizable)
	g:frame(1, 1, w - 2, h - 2, 9, colors.accent, 2)
	if resizable then
		for i = 1, 3 do
			g:line(w - 5 - i * 4, h - 6, w - 6, h - 5 - i * 4, colors.accent,
				1.5)
		end
	end
end

function Window:refresh_now()
	if self.closed or not self.on_refresh then return end
	call(self.on_refresh, self)
end

function ui.webview(options)
	return { kind = "webview", options = options }
end

function ui.window(options)
	local w = setmetatable({}, Window)
	for k, v in pairs(options or {}) do
		w[k] = v
	end
	w.controls = {}
	w.active = true
	w.dirty = true
	w.name = tostring(w.title or "Lua")
	w.title = nil
	if package.open_widget and #windows == 0 then
		w.mode = "widget"
		package.open_widget = nil
	end
	w.widget = w.mode == "widget"
	-- Without a frame like a widget, but above other windows
	w.floating = w.mode == "floating"
	w.mode = nil
	if w.widget then widget_place(w) end
	w.handle = core.open(w.name, w.icon, w.width or 320, w.height or 200,
		w.resizable, w.widget, w.floating)
	if w.widget then w.handle:move(w.left, w.top) end
	windows[#windows + 1] = w
	if w.menus then w:set_menus(w.menus) end
	-- Function on_refresh can be defined later
	if type(w.refresh) == "number" then
		w.refresh_timer = ui.timer(math.max(w.refresh, 1), function()
			w:refresh_now()
		end)
		-- The window is shown first
		ui.after(0.05, function() w:refresh_now() end)
	end
	return w
end

function Window:size()
	return self.handle:size()
end

-- Add a control described by ui.webview { ... }
function Window:add(control)
	return self[control.kind](self, control.options)
end

function Window:popup(items, x, y)
	local actions = {}
	for i, item in ipairs(items) do
		actions[i] = item and item.on_click
	end
	self.menu_actions = actions
	self.handle:popup(items, x, y)
end

-- For items of the menu Edit: "cut", "copy", "paste" or "select_all" in the
-- control which has the focus
function Window:edit(what)
	if self.focus and self.focus.edit then self.focus:edit(what) end
end

-- Menus in the panel of the desktop. Item with a shortcut works also in a
-- system without the panel.
function Window:set_menus(menus)
	local function part(text)
		return (tostring(text or ""):gsub("%c", " "))
	end
	local lines = {}
	self.menus = menus or {}
	self.panel_items = {}
	for _, menu in ipairs(self.menus) do
		lines[#lines + 1] = "=" .. part(menu.title)
		for _, item in ipairs(menu) do
			self.panel_items[#self.panel_items + 1] = item
			lines[#lines + 1] = item and table.concat({
				(item.off and "d" or "") ..
				(item.checked ~= nil and "t" or "") ..
				(item.checked and "c" or ""), part(item.icon),
				part(item.shortcut), part(item.text) }, "\t") or "-"
		end
	end
	self.handle:menus(table.concat(lines, "\n") .. "\n")
end

local function shortcut_of(e)
	return (e.ctrl and "ctrl-" or "") .. (e.alt and "alt-" or "") ..
		(e.shift and "shift-" or "") .. tostring(e.key)
end

local function menu_shortcut(w, e)
	if not e.key then return end
	local pressed = shortcut_of(e)
	for _, item in ipairs(w.panel_items or {}) do
		if item and item.shortcut and not item.off and
		    item.shortcut:lower() == pressed then
			call(item.on_click)
			return true
		end
	end
end

function Window:set_title(title)
	self.handle:title(title)
	self.dirty = true
end

function Window:set_focus(control)
	local old = self.focus
	self.focus = control
	if old and old ~= control and old.blur then old:blur() end
	touch()
end

-- Close the window. Function on_close can return false to keep it.
function Window:close(force)
	if self.closed then return end
	if not force and call(self.on_close, self) == false then return end
	if self.closed then return end
	self.closed = true
	for _, c in ipairs({ table.unpack(self.controls) }) do
		if webviews[c] then c:remove() end
	end
	self.handle:close()
	for i, w in ipairs(windows) do
		if w == self then
			table.remove(windows, i)
			break
		end
	end
end

function Window:redraw()
	self.dirty = false
	if self.widget or self.floating then
		-- It is always possible to read it, whatever is under it
		local opacity = clamp(self.opacity or 0.88, 0, 1)
		self.handle:clear((self.color or colors.face) & 0xffffff |
			math.floor(opacity * 255) << 24, self.own_colors)
	end
	local g = self.handle:draw()
	local w, h = g:size()
	if self.own_colors then g:own_colors() end
	if not self.widget and not self.floating then
		g:rect(0, 0, w, h, self.color or colors.face)
	end
	if self.on_draw then self.on_draw(g, w, h) end
	for _, c in ipairs(self.controls) do
		if not c.hidden then
			local x, y, cw, ch = c:place()
			local part = g:part(x, y, cw, ch)
			if c.own_colors then part:own_colors() end
			c:draw(part, cw, ch)
		end
	end
	if self.widget then
		if desktop.arrange() then
			draw_arranging(g, w, h, self.resizable)
		else
			g:frame(0, 0, w, h, 10, colors.border)
		end
	elseif self.floating then
		g:frame(0, 0, w, h, 10, colors.border)
	end
	self.handle:show()
	if package.check_layout and not self.checked then
		self.checked = true
		ui.check_layout(self)
	end
end

function Window:control_at(x, y)
	for i = #self.controls, 1, -1 do
		local c = self.controls[i]
		if not c.hidden and c:contains(x, y) then return c end
	end
end

function Window:on_event_mouse(e)
	if self.widget and widget_mouse(self, e) then return end
	local over = e.kind ~= "leave" and self:control_at(e.x, e.y) or nil

	if self.over ~= over then
		if self.over then
			self.over.hover = false
			if self.over ~= self.held then
				self.over:mouse({ type = "mouse", kind = "leave",
					x = -1, y = -1 })
			end
		end
		self.over = over
		if over then over.hover = true end
		self.dirty = true
	end
	if e.kind == "down" then
		self.held = over
		-- Finish editing before a button does something
		if self.focus and over ~= self.focus and self.focus.blur then
			self.focus:blur()
		end
	end

	-- The control which was pressed gets everything until it is released
	local target = self.held or over
	if e.kind == "up" or e.kind == "click" then self.held = nil end
	if target then
		local x, y = target:place()
		e.x, e.y = e.x - x, e.y - y
		local result = target:mouse(e)
		if e.kind ~= "move" or e.scroll or target.on_mouse and
		    result ~= false or target.items or target.rows then
			self.dirty = true
		end
	elseif self.on_mouse then
		call(self.on_mouse, e)
	end
end

function Window:on_event_key(e)
	self.dirty = true
	if menu_shortcut(self, e) then return end
	if self.focus and not self.focus.hidden and self.focus:key(e) then
		return
	end
	if e.key == "tab" then
		-- Go to the next control
		local count = #self.controls
		local start = 0
		for i, c in ipairs(self.controls) do
			if c == self.focus then start = i end
		end
		for i = 1, count do
			local c = self.controls[(start + i - 1) % count + 1]
			if c.can_focus and not c.hidden then
				self:set_focus(c)
				return
			end
		end
	elseif e.key == "enter" then
		for _, c in ipairs(self.controls) do
			if c.primary and not c.disabled and not c.hidden then
				return call(c.on_click, c)
			end
		end
	end
	if self.on_key then
		call(self.on_key, e)
	elseif e.key == "escape" and self == modal then
		self:close()
	end
end

local names = {}
for name, c in pairs(classes) do names[c] = name end

local function serialize(value, depth)
	local kind = type(value)
	if kind == "number" then
		if value ~= value or value == math.huge or value == -math.huge then
			return "nil"
		end
		return math.type(value) == "integer" and
			(value == math.mininteger and "math.mininteger" or
			string.format("%d", value)) or string.format("%.17g", value)
	elseif kind == "string" then
		return (string.format("%q", value):gsub("\\\n", "\\n"))
	elseif kind == "boolean" then
		return tostring(value)
	elseif kind ~= "table" then
		error("cannot save a " .. kind)
	end
	assert(depth < 20, "data are nested too deep")

	local indent = ("\t"):rep(depth + 1)
	local parts, count = {}, #value
	for i = 1, count do
		parts[i] = indent .. serialize(value[i], depth + 1)
	end
	for k, v in pairs(value) do
		if not (math.type(k) == "integer" and k >= 1 and k <= count) then
			parts[#parts + 1] = indent .. "[" .. serialize(k, depth + 1) ..
				"] = " .. serialize(v, depth + 1)
		end
	end
	return "{\n" .. table.concat(parts, ",\n") .. "\n" ..
		("\t"):rep(depth) .. "}"
end

------------------------------------------------------------------------------
-- Commands for agents and other programs
------------------------------------------------------------------------------

-- Each program with a window has them without any work: what is in its windows
-- can be read and used. The program can add commands of its own.

local commands, command_list = {}, {}
local serving -- number of the command which is being done
local port_open = false

-- Name for people: the text, or the label on the left or above
local function name_of(w, c)
	local kind = names[getmetatable(c)]
	if c.name then return tostring(c.name) end
	if kind ~= "field" and kind ~= "editor" and type(c.text) == "string" and
	    c.text ~= "" then
		return c.text
	end
	if type(c.title) == "string" then return c.title end
	if kind == "button" then return tostring(c.icon or "") end
	if kind == "label" then return "" end
	local x, y, _, h = c:place()
	local best, distance = nil, 60
	for _, o in ipairs(w.controls) do
		if names[getmetatable(o)] == "label" and not o.hidden and
		    tostring(o.text or "") ~= "" then
			local ox, oy, ow, oh = o:place()
			local d
			if oy < y + h and y < oy + oh and ox < x then
				d = math.max(x - ox - ow, 0) / 4
			elseif oy + oh <= y + 6 and ox < x + 40 and ox + ow > x then
				d = math.max(y - oy - oh, 0)
			end
			if d and d < distance then
				best, distance = tostring(o.text), d
			end
		end
	end
	return best or type(c.hint) == "string" and c.hint or ""
end

-- Call func(control, kind and number, name, window) for each visible control
local function each_control(func)
	local numbers = {}
	-- Others wait while a dialog is open
	local dialog = modal and not modal.closed and modal
	for _, w in ipairs({ table.unpack(windows) }) do
		if not dialog or w == dialog then
			for _, c in ipairs(w.controls) do
				local kind = names[getmetatable(c)]
				if not c.hidden and kind ~= "canvas" then
					numbers[kind] = (numbers[kind] or 0) + 1
					local result = func(c, kind .. " " .. numbers[kind],
						name_of(w, c), w)
					if result then return result end
				end
			end
		end
	end
end

local function item_text(item)
	return tostring(type(item) == "table" and
		(item.text or item.title or item.name) or item)
end

-- What a control contains
local function contents(c, kind)
	if kind == "field" then
		return " = " .. (c.password and "(hidden)" or
			string.format("%q", tostring(c.text)))
	elseif kind == "check" then
		return c.checked and " = on" or " = off"
	elseif kind == "slider" then
		return string.format(" = %g (%g to %g)", c.value, c.min, c.max)
	elseif kind == "progress" then
		return string.format(" = %d %%", (tonumber(c.value) or 0) * 100)
	elseif kind == "button" then
		return c.disabled and " (disabled)" or ""
	elseif kind == "editor" then
		return " = " .. string.format("%q", c:get_text())
	elseif kind == "list" or kind == "table" then
		local lines = { ":" }
		local rows = kind == "list" and c.items or c.rows
		if kind == "table" then
			local titles = {}
			for i, col in ipairs(c.columns) do
				titles[i] = tostring(col.title or col.field or i)
			end
			lines[1] = " (" .. table.concat(titles, " | ") .. "):"
		end
		for i, row in ipairs(rows) do
			if i > 200 then
				lines[#lines + 1] = "    ... " .. #rows .. " rows"
				break
			end
			local text
			if kind == "list" then
				text = item_text(row)
			else
				text = {}
				for j in ipairs(c.columns) do
					text[j] = tostring(c:cell_text(i, j) or "")
				end
				text = table.concat(text, " | ")
			end
			lines[#lines + 1] = "    " .. i .. ". " .. text ..
				(c.selected == i and " (selected)" or "")
		end
		return table.concat(lines, "\n")
	end
	return ""
end

local function state()
	local lines, last = {}, nil
	each_control(function(c, id, name, w)
		if w ~= last then
			lines[#lines + 1] = string.format("Window %q", w.name)
			last = w
		end
		lines[#lines + 1] = "  " .. id ..
			(name ~= "" and string.format(" %q", name) or "") ..
			contents(c, id:match("^%a+"))
	end)
	if #lines == 0 then
		return "The windows do not contain any controls which can be read."
	end
	return table.concat(lines, "\n")
end

-- Rectangles of what can be taken out of windows, with values
local function parts()
	local lines = {}
	local function clean(text) return (tostring(text or ""):gsub("%c+", " ")) end
	for _, w in ipairs(windows) do
		local left, top = w.handle:inside()
		local width, height = w:size()
		local function add(x, y, pw, ph, name, value)
			lines[#lines + 1] = string.format("%d\t%d\t%d\t%d\t%s\t%s",
				left + x // 1, top + y // 1, pw // 1, ph // 1, clean(name),
				clean(value))
		end
		lines[#lines + 1] = "Window\t" .. clean(w.name)
		if w.widget then add(0, 0, width, height, w.name, "") end
		for _, c in ipairs(w.controls) do
			local x, y, cw, ch = c:place()
			local kind = names[getmetatable(c)]
			local name = kind == "canvas" and (c.name or w.name) or
				name_of(w, c)
			local value = c.password and "" or kind == "check" and
				(c.checked and "on" or "off") or
				kind == "progress" and string.format("%d%%",
				(tonumber(c.value) or 0) * 100) or c.value or
				(kind == "label" or kind == "field") and c.text or ""
			if type(value) == "function" then value = value(c) end
			if type(c.parts) == "function" then
				for _, p in ipairs(c:parts()) do
					add(x + p.x, y + p.y, p.w, p.h, p.name, p.value)
				end
			elseif (kind == "canvas" or kind == "webview" or kind == "editor") and
			    cw * ch > width * height / 2 then
				-- Any rectangle can be cut out of something so large
				goto continue
			elseif not c.hidden and kind ~= "button" then
				add(x, y, cw, ch, name, value)
			end
			::continue::
		end
	end
	return table.concat(lines, "\n") .. "\n"
end

local function find_control(name, kinds)
	name = tostring(name):lower()
	return each_control(function(c, id, text)
		if kinds:find(id:match("^%a+"), 1, true) and
		    (id == name or text:lower() == name) then
			return c
		end
	end) or error("There is no " .. name .. " in the windows, see command " ..
		"state.", 0)
end

local automatic = {
	{ name = "state", read = true, args = {},
		text = "Get everything in windows of the application and values " ..
			"of controls", run = state },
	{ name = "parts", read = true, args = {},
		text = "Get x, y, width, height, name and value of parts of windows",
		run = parts },
	{ name = "press", args = { "button" },
		text = "Press a button, by its name or for example button 2",
		run = function(a)
			local c = find_control(a.button, "button")
			if c.disabled then error("The button is disabled.", 0) end
			call(c.on_click, c)
			return state()
		end },
	{ name = "set", args = { "control", "value" },
		text = "Write to a field, an editor or a slider, or switch a " ..
			"check on or off",
		run = function(a)
			local c = find_control(a.control, "field editor slider check")
			local kind = names[getmetatable(c)]
			if kind == "field" then
				c.text = a.value
				c.cursor = #c.text + 1
				c.from = nil
				call(c.on_change, c, c.text)
			elseif kind == "editor" then
				if c.readonly then
					error("This text cannot be changed.", 0)
				end
				c:replace(1, 1, #c.lines, #c.lines[#c.lines] + 1, a.value)
			elseif kind == "slider" then
				local value = tonumber(a.value)
				if not value or value < c.min or value > c.max then
					error("The value has to be a number from " .. c.min ..
						" to " .. c.max .. ".", 0)
				end
				c.value = value
				call(c.on_change, c, value)
			elseif a.value == "on" or a.value == "off" then
				if c.checked ~= (a.value == "on") then
					c.checked = not c.checked
					call(c.on_change, c, c.checked)
				end
			else
				error("The value can be on or off.", 0)
			end
			return state()
		end },
	{ name = "select", args = { "list", "item" },
		text = "Select an item of a list or a table by its number or text",
		run = function(a)
			local c = find_control(a.list, "list table")
			local rows = c.items or c.rows
			local index = math.tointeger(tonumber(a.item))
			for i, row in ipairs(rows) do
				if not index and (c.items and item_text(row) or
				    tostring(c:cell_text(i, 1))) == a.item then
					index = i
				end
			end
			if not index or not rows[index] then
				error("There is no such item.", 0)
			end
			c:select(index)
			return state()
		end },
	{ name = "enter", args = { "field" },
		text = "Press Enter in a field",
		run = function(a)
			local c = find_control(a.field, "field")
			call(c.on_enter, c, c.text)
			return state()
		end }
}
for _, c in ipairs(automatic) do commands[c.name] = c end

-- Offer a command to agents and other programs: name, text, args (names of
-- arguments), read = true if it changes nothing, run(args) which returns the
-- answer. It gets arguments as texts.
function ui.command(options)
	assert(type(options.name) == "string" and
		options.name:match("^[%w_]+$") and options.name ~= "describe" and
		options.name ~= "menu", "command needs a simple name")
	assert(type(options.run) == "function", "command needs function run")
	options.args = options.args or {}
	if not commands[options.name] then
		command_list[#command_list + 1] = options.name
	end
	commands[options.name] = options
end

-- The program of the system whose place this one takes, or nil:
-- open{ minimized = true, on_ready = function } starts it, describe() and
-- call(command, args) control it. If it stays minimized, it ends with this one.
function ui.original()
	local file = io.open(arg and arg[0] or "")
	local head = file and file:read("l") or ""
	if file then file:close() end
	local program = head:match("^%-%-%[%[ App: .-, Extends: ([^,]-) %]%]")
	if not program then return end

	local original = { program = program }
	local function running()
		for _, app in ipairs(port.list() or {}) do
			if app.number == original.number then return true end
		end
	end

	function original:open(options)
		options = options or {}
		if self.number and running() then
			if not options.minimized then
				self.hidden = false
				desktop.task_windows(self.number, "activate")
			end
			if options.on_ready then options.on_ready(self) end
			return true
		end
		self.number = nil
		self.hidden = options.minimized
		local before, left = { [desktop.task()] = true }, 50
		for _, app in ipairs(port.list() or {}) do
			before[app.number] = true
		end
		if not core.run((program:find("%.lua$") and "/app/lua -g " or "") ..
		    program .. " " .. (options.args or "")) then
			return false
		end
		local timer
		timer = ui.timer(0.2, function()
			left = left - 1
			for _, app in ipairs(port.list() or {}) do
				if not before[app.number] and app.ready and
				    (not options.minimized or desktop.task_windows(
				    app.number, "minimize") > 0) then
					self.number = app.number
					timer:stop()
					if options.on_ready then options.on_ready(self) end
					return
				end
			end
			if left <= 0 then
				timer:stop()
				if options.on_ready then
					options.on_ready(nil, "It has not started.")
				end
			end
		end)
		return true
	end

	function original:describe()
		if not self.number then return nil, "It is not open." end
		return port.describe(self.number)
	end

	function original:call(command, args)
		if not self.number then return nil, "It is not open." end
		return port.call(self.number, command, args)
	end
	ui.end_original = function()
		-- The user has not seen it, so it would stay there forgotten
		if original.number and original.hidden and running() then
			desktop.task_windows(original.number, "close")
		end
	end
	return original
end

-- Other programs must not control this one, for example because the user
-- allows something in it
function ui.private()
	port_open = true
	port.refuse()
end

local function describe_commands()
	local lines, seen = {}, {}
	local function add(name)
		local c = commands[name]
		if seen[name] then return end
		seen[name] = true
		lines[#lines + 1] = table.concat({ c.read and "read" or "change",
			name, table.concat(c.args, ","),
			(tostring(c.text or ""):gsub("%c", " ")) }, "\t")
	end
	for _, name in ipairs(command_list) do add(name) end
	for _, c in ipairs(automatic) do add(c.name) end
	return table.concat(lines, "\n") .. "\n"
end

local function answer(ok, text)
	-- It could be answered when a dialog was opened
	if serving then
		port.answer(serving, ok, text)
		serving = nil
	end
end

local function run_command(name, args)
	if name == "describe" then return describe_commands() end
	local c = commands[name] or error("There is no such command.", 0)
	for _, arg in ipairs(c.args) do
		if not args[arg] and not c.optional then
			error("Argument " .. arg .. " is missing.", 0)
		end
	end
	local result = c.run(args)
	if type(result) == "table" then return serialize(result, 0) end
	return result == nil and "Done." or tostring(result)
end

-- Do commands which have come from other programs
local function serve()
	if not port_open and #windows > 0 then
		port_open = true
		port.start()
	end
	while not serving do
		local number, name, args = port.next()
		if not number then return end
		serving = number
		local ok, result = pcall(run_command, name, args)
		answer(ok, tostring(result))
		if name ~= "describe" and (commands[name] or {}).read ~= true then
			touch()
		end
	end
end

------------------------------------------------------------------------------
-- Main loop
------------------------------------------------------------------------------

local function find_window(handle)
	for _, w in ipairs(windows) do
		if w.handle == handle then return w end
	end
end

local function process(e)
	local w = find_window(e.window)
	if not w then return end

	if e.type == "resize" then
		if core.theme() ~= theme_version then
			update_theme()
			call(w.on_theme, w)
			touch()
		end
		-- It has to be confirmed by drawing
		w:redraw()
		call(w.on_resize, w)
		return
	elseif e.type == "focus" then
		w.active = e.focused
		w.dirty = true
		if e.focused and modal and w ~= modal then modal.handle:focus() end
		return
	elseif e.type == "menu" then
		call(w.menu_actions and w.menu_actions[e.item])
		return
	elseif e.type == "panel" then
		local item = (w.panel_items or {})[e.item]
		-- A dialog has to be answered first
		if item and not item.off and (not modal or w == modal) then
			call(item.on_click)
			w.dirty = true
		end
		return
	elseif e.type == "redraw" then
		w.dirty = true
		return
	end

	if modal and w ~= modal then return end
	if e.type == "close" then
		w:close()
	elseif e.type == "mouse" then
		w:on_event_mouse(e)
	elseif e.type == "key" then
		w:on_event_key(e)
	end
end

local function run_timers()
	local now = core.time()
	for i = #timers, 1, -1 do
		local t = timers[i]
		if t and not t.stopped and t.at <= now then
			if t.interval then
				-- Skip those which could not be done in time
				t.at = math.max(t.at + t.interval, now)
			else
				t.stopped = true
			end
			-- Those which only wait do not change windows
			-- A quiet one says itself if something visible has changed
			if not t.quiet then
				call(t.func, t)
			elseif t.func(t) then
				touch()
			end
		end
	end
	for i = #timers, 1, -1 do
		if timers[i].stopped then table.remove(timers, i) end
	end
end

local function loop(done)
	local watched = 0
	while not done() do
		if core.time() - watched >= 1 then
			watched = core.time()
			for _, w in ipairs({ table.unpack(windows) }) do
				if w.widget then widget_watch(w) end
			end
		end
		if core.theme() ~= theme_version then
			update_theme()
			for _, w in ipairs({ table.unpack(windows) }) do
				call(w.on_theme, w)
			end
			touch()
		end
		if next(webviews) then web_poll() end
		for _, w in ipairs({ table.unpack(windows) }) do
			if w.dirty and not w.closed then w:redraw() end
		end

		local wait = 1
		local now = core.time()
		for _, t in ipairs(timers) do
			wait = math.min(wait, math.max(t.at - now, 0))
		end

		-- Draw only once after more events
		local e = core.wait(wait)
		local count = 0
		while e do
			process(e)
			count = count + 1
			e = count < 50 and not done() and core.wait(0) or nil
		end
		if not done() then run_timers() end
		if not done() then serve() end
	end
end

-- Process events until all windows are closed or ui.quit() is called
-- Show windows until all of them are closed. With background = true it runs until
-- ui.quit().
function ui.run(background)
	stop = false
	loop(function()
		return stop or not background and #windows == 0
	end)
	if ui.end_original then ui.end_original() end
end

function ui.quit()
	stop = true
end

local function add_timer(seconds, interval, func)
	assert(type(func) == "function", "function expected")
	local t = { at = core.time() + seconds, interval = interval, func = func }
	function t:stop()
		self.stopped = true
	end
	timers[#timers + 1] = t
	return t
end

-- Call the function repeatedly
function ui.timer(seconds, func)
	seconds = math.max(seconds, 0.01)
	return add_timer(seconds, seconds, func)
end

-- Call the function once
function ui.after(seconds, func)
	return add_timer(seconds, nil, func)
end

-- Get text from the Internet in the background and call func(text), or
-- func(nil, message) if it has failed. The window works meanwhile.
local fetch_count = 0

function ui.fetch(url, func)
	assert(type(url) == "string" and url:find("^https?://"),
		"address like https://... expected")
	assert(type(func) == "function", "function expected")
	fetch_count = fetch_count + 1
	local path = string.format("/tmp/fetch-%d-%d", core.task_id(), fetch_count)
	local work, message = core.start("/app/download", "-q", "-o", path, url)
	local started = core.time()
	local request = {}
	local timer
	local function finish(text, reason)
		timer:stop()
		if work then work:stop() end
		os.remove(path)
		if not request.stopped then call(func, text, reason) end
	end
	timer = ui.timer(0.2, function()
		local ok = false
		if work then ok = work:finished() end
		if request.stopped then
			finish()
		elseif ok == nil then
			if core.time() - started > 40 then
				finish(nil, "the server does not answer")
			end
		elseif ok then
			local file = io.open(path, "rb")
			local text = file and file:read("a")
			if file then file:close() end
			finish(text, not text and "the answer was lost" or nil)
		else
			finish(nil, message or
				"there is no connection or the server has refused it")
		end
	end)
	timer.quiet = true
	function request:stop() self.stopped = true end
	return request
end

function ui.image(path)
	return core.load_image(path)
end

------------------------------------------------------------------------------
-- Files and data of programs
------------------------------------------------------------------------------

ui.list_dir = core.list_dir
ui.make_dir = core.make_dir

-- Where installed applications are, nil if there is no disk
function ui.apps_dir()
	return find_dir("uspace")
end

-- Directory of this program if it is installed. The Lua Editor runs a copy of
-- the program, but it has the same data.
local own_dir
local function program_dir()
	if own_dir == nil then
		local script = arg and arg[0] or ""
		own_dir = script:match("^(/vol/[^/]+/uspace/.+)/[^/]+%.lua$") or false
		local name = script:match("^/tmp/([^/]+)%.lua$")
		local dir = name and find_dir("uspace")
		if dir then
			local file = io.open(dir .. "/" .. name .. "/" .. name .. ".lua")
			if file then
				file:close()
				own_dir = dir .. "/" .. name
			end
		end
	end
	return own_dir
end

-- Where data of this program are
function ui.data_dir()
	local dir = program_dir()
	if dir and core.make_dir(dir .. "/data") then return dir .. "/data" end
	return find_dir("AppData") or "/tmp"
end

-- Where documents for the user belong. Every application has its directory
-- there, it stays when the application is deleted.
-- Screen: the user has to allow it, screen_access() asks him. It returns
-- "allowed", "denied" or "asked", which means that there is no answer yet.
ui.screen_access = screen.request
ui.screen_capture = screen.capture
ui.mouse_position = screen.pointer
ui.screen_size = core.screen

function ui.screen_pixel(x, y)
	local picture, message = screen.capture(x, y, 1, 1)
	if not picture then return nil, message end
	local r, g, b, a = picture:pixel(0, 0)
	if a == 0 then return nil, "it is not on the screen" end
	return r, g, b
end

function ui.pictures_dir()
	return find_dir("My Pictures")
end

function ui.documents_dir()
	local dir = find_dir("Documents")
	local name = dir and program_dir() and program_dir():match("[^/]+$")
	if name and core.make_dir(dir .. "/" .. name) then
		return dir .. "/" .. name
	end
	return dir
end

local function data_path(name)
	assert(type(name) == "string" and name:find("^[%w_%-]+$"),
		"name of data can have only letters, digits, _ and -")
	local shared = find_dir("AppData")
	local place = (shared or "/tmp") .. "/" .. name .. ".txt"
	-- Positions of widgets are together, new ones look for a free place
	if not program_dir() or name:find("^widget%-") then
		return place, shared ~= nil
	end
	-- Several programs can use the same data from older versions of the system
	local own = ui.data_dir() .. "/" .. name .. ".txt"
	for _, path in ipairs { own, own .. ".new", place } do
		local file = io.open(path)
		if file then
			file:close()
			return path == place and place or own, true
		end
	end
	return own, true
end

-- Save a table or another value under a name. Returns true if it is on a disk,
-- otherwise it is lost when the system restarts.
function ui.save(name, value)
	local text = "return " .. serialize(value, 0) .. "\n"
	local path, disk = data_path(name)
	-- The previous version is there until the new one is complete
	for _, to in ipairs { path .. ".new", path } do
		local file, message = io.open(to, "w")
		if not file then error(message, 2) end
		file:write(text)
		file:close()
		core.sync(to)
	end
	os.remove(path .. ".new")
	return disk
end

-- Load what was saved, or return the default
function ui.load(name, default)
	local path = data_path(name)
	for _, from in ipairs { path, path .. ".new" } do
		-- It is only data, not a program
		local f = loadfile(from, "t", {})
		local ok, value = pcall(f or error)
		if ok and value ~= nil then return value end
	end
	return default
end

------------------------------------------------------------------------------
-- Checking of the layout, for those who cannot see the window
------------------------------------------------------------------------------

local function describe(c)
	local text = c.text or c.hint or c.title
	return names[getmetatable(c)] ..
		(type(text) == "string" and ' "' .. text:sub(1, 30) .. '"' or "")
end

local function check_layout(w)
	local width, height = w:size()
	print(string.format("[Window] %s, inside %d x %d", w.name, width, height))
	local seen = {}
	for _, c in ipairs(w.controls) do
		if not c.hidden then
			local x, y, cw, ch = c:place()
			local function report(text)
				print(string.format("[Layout] %s at x = %d, y = %d, w = %d," ..
					" h = %d %s", describe(c), x, y, cw, ch, text))
			end
			if cw < 1 or ch < 1 then
				report("has no size")
			elseif x < 0 or y < 0 or x + cw > width or y + ch > height then
				report("does not fit in the window")
			end
			if type(c.text) == "string" and names[getmetatable(c)] ~= "field"
			    and names[getmetatable(c)] ~= "editor" then
				local extra = names[getmetatable(c)] == "button" and
					(c.icon and 32 or 7) or
					names[getmetatable(c)] == "check" and 26 or 0
				for line in (c.text .. "\n"):gmatch("(.-)\n") do
					local tw = core.text_width(line, c.size, c.font)
					if tw + extra > cw then
						report("needs width " .. tw + extra)
					end
				end
			end
			if names[getmetatable(c)] ~= "canvas" then
				for _, o in ipairs(seen) do
					if x < o.x + o.w and o.x < x + cw and
					    y < o.y + o.h and o.y < y + ch then
						report("overlaps " .. describe(o.control))
					end
				end
				seen[#seen + 1] = { x = x, y = y, w = cw, h = ch,
					control = c }
			end
		end
	end
end

ui.check_layout = check_layout

-- Programs made for older versions call these functions. The system does not
-- open windows from the last time any more.
function ui.keep_state() end
function ui.last_state() end

------------------------------------------------------------------------------
-- Dialogs, they wait for the user
------------------------------------------------------------------------------

local function run_modal(w)
	local previous = modal
	modal = w
	-- The other program cannot wait for the user
	answer(true, "A window was opened, it waits for an answer.\n" .. state())
	loop(function()
		return w.closed or stop
	end)
	w:close(true)
	modal = previous
	if modal then modal.handle:focus() end
	touch()
end

-- Break lines which are too long
local function wrap(text, width, size, font)
	local lines = {}
	for line in (text .. "\n"):gmatch("(.-)\n") do
		local current = ""
		for space, word in line:gmatch("(%s*)(%S+)") do
			if current ~= "" and core.text_width(current .. space .. word,
			    size, font) > width then
				lines[#lines + 1] = current
				current = word
			else
				current = current .. space .. word
			end
		end
		lines[#lines + 1] = current
	end
	return lines
end

-- Show a message
function ui.message(title, text, font)
	text = tostring(text)
	local w
	if font then
		w = ui.window { title = title, width = 560, height = 300,
			resizable = true, icon = "help" }
		local e = w:editor { x = 14, y = 14, w = -14, h = -58,
			readonly = true }
		e:set_text(text)
	else
		local lines = wrap(text, 330)
		w = ui.window { title = title, width = 380, icon = "help",
			height = #lines * 19 + 90 }
		w:label { x = 24, y = 22, w = -20, h = #lines * 19,
			text = table.concat(lines, "\n") }
	end
	w:button { x = -104, y = -44, w = 90, text = "OK", primary = true,
		on_click = function() w:close() end }
	run_modal(w)
end

-- Ask a question, returns true or false
function ui.ask(title, text, yes, no)
	local lines = wrap(tostring(text), 330)
	local w = ui.window { title = title, width = 380, icon = "help",
		height = #lines * 19 + 90 }
	local answer = false
	w:label { x = 24, y = 22, w = -20, h = #lines * 19,
		text = table.concat(lines, "\n") }
	w:button { x = -204, y = -44, w = 90, text = no or "No",
		on_click = function() w:close() end }
	w:button { x = -104, y = -44, w = 90, text = yes or "Yes", primary = true,
		on_click = function()
			answer = true
			w:close()
		end }
	run_modal(w)
	return answer
end

-- Ask for a text, returns nil if the user cancels it. What is written is not
-- visible if it is a password.
function ui.prompt(title, text, value, password)
	local w = ui.window { title = title, width = 420, height = 142,
		icon = "help" }
	local answer
	local field
	local function accept()
		answer = field.text
		w:close()
	end
	w:label { x = 20, y = 18, w = -20, text = text }
	field = w:field { x = 20, y = 46, w = -20, text = value or "",
		password = password,
		on_enter = accept }
	w:button { x = -204, y = -44, w = 90, text = "Cancel",
		on_click = function() w:close() end }
	w:button { x = -104, y = -44, w = 90, text = "OK", primary = true,
		on_click = accept }
	run_modal(w)
	return answer
end

-- Choose an existing file, returns its path or nil. Table types has endings of
-- names, for example { "png", "jpg" }. The directory is optional.
function ui.open_file(title, types, dir)
	local w = ui.window { title = title, width = 560, height = 430,
		icon = "open", resizable = true }
	local allowed, answer = nil, nil
	if types then
		allowed = {}
		for _, t in ipairs(types) do allowed[t:lower()] = true end
	end
	local path, list
	local function show(where)
		local files = core.list_dir(where == "" and "/" or where)
		if not files then return end
		dir = where
		local items = {}
		for _, f in ipairs(files) do
			local ending = f.name:match("%.([^.]+)$") or ""
			if f.dir or not allowed or allowed[ending:lower()] then
				items[#items + 1] = { text = f.name, dir = f.dir,
					icon = f.dir and "folder" or "file" }
			end
		end
		table.sort(items, function(a, b)
			if a.dir ~= b.dir then return a.dir end
			return a.text:lower() < b.text:lower()
		end)
		if dir ~= "" then
			table.insert(items, 1, { text = "..", dir = true, icon = "up" })
		end
		list.items, list.selected, list.top = items, nil, 0
		path.text = dir .. "/"
		path.cursor = #path.text + 1
		touch()
	end
	local function open()
		local text = path.text:gsub("(.)/+$", "%1")
		if core.list_dir(text) then return show(text == "/" and "" or text) end
		answer = text
		w:close()
	end
	local function choose(_, _, item)
		if item.text == ".." then
			return show(dir:match("^(.*)/[^/]*$") or "")
		elseif item.dir then
			return show(dir .. "/" .. item.text)
		end
		open()
	end
	list = w:list { x = 14, y = 14, w = -14, h = -100,
		on_open = choose,
		on_select = function(_, _, item)
			if item.text ~= ".." then
				path.text = dir .. "/" .. item.text
				path.cursor = #path.text + 1
			end
		end }
	path = w:field { x = 14, y = -90, w = -14, name = "Path", on_enter = open }
	w:button { x = -204, y = -44, w = 90, text = "Cancel",
		on_click = function() w:close() end }
	w:button { x = -104, y = -44, w = 90, text = "Open", primary = true,
		on_click = open }
	local start = (dir or "/vol"):gsub("/+$", "")
	show("")
	show(start)
	run_modal(w)
	return answer
end

-- Say what to do when controls are made without a window
local control_names = { label = true, button = true, check = true,
	slider = true, progress = true, field = true, list = true, table = true,
	editor = true, canvas = true }

setmetatable(ui, { __index = function(_, name)
	if control_names[name] then
		error(string.format("there is no ui.%s, controls belong to a window: " ..
			"local win = ui.window { ... } and then " ..
			"win:%s { x = 20, y = 20, ... }", name, name), 2)
	end
end })

return ui
