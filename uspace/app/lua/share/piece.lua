-- What to do with a live piece of a window, started when it was put somewhere
--
-- Simple rules are understood here and work without any agent: a number above or
-- below a limit, or any change. Everything else is a question for an agent.

local core = require "helenos.core"
local desktop = require "helenos.desktop"
local port = require "helenos.port"
local ui = require "ui"

local C = ui.colors
local id = math.tointeger(tonumber(arg[1]))
local piece = id and desktop.piece(id)
if not piece then return end

-- Name and value of the part, nil if it was only cut out of the window
local function read()
	local text = port.call(piece.task, "parts")
	if not text then return end
	local best, name, value
	for line in text:gmatch("[^\n]+") do
		local x, y, w, h, n, v = line:match(
			"^(%-?%d+)\t(%-?%d+)\t(%d+)\t(%d+)\t([^\t]*)\t(.*)$")
		if x then
			local distance = math.abs(x - piece.x) + math.abs(y - piece.y) +
				math.abs(w - piece.w) + math.abs(h - piece.h)
			-- Borders of the window can be cut off
			if distance < 12 and (not best or distance < best) then
				best, name, value = distance, n, v
			end
		end
	end
	return name, value
end

local name, value = read()
local title = name and name ~= "" and name or piece.title or "Piece"
local number_pattern = "%-?%d+[%.,]?%d*"

local function to_number(text)
	local found = tostring(text or ""):match(number_pattern)
	return found and tonumber((found:gsub(",", ".")))
end
local unit = (value or ""):match(number_pattern .. "(%s*%D*)$") or ""
if #unit > 7 then unit = "" end

-- Words for a rule, also in the language of the user
local ABOVE = { "above", "over", "more than", "greater", "higher", "exceeds", ">",
	"sopra", "supera", "oltre", "maggiore", "più di", "piu di", "sale" }
local BELOW = { "below", "under", "less than", "lower", "drops", "<", "sotto",
	"meno di", "minore", "inferiore", "scende" }
local CHANGE = { "change", "cambia", "varia" }

local function has(text, words)
	for _, word in ipairs(words) do
		if text:find(word, 1, true) then return true end
	end
end

local function understand(text)
	text = text:lower()
	local limit = to_number(text:match("[%d%-][%d%.,]*") and text or "")
	if limit and to_number(value) then
		if has(text, ABOVE) then return "above", limit end
		if has(text, BELOW) then return "below", limit end
	elseif value and value ~= "" and has(text, CHANGE) then
		return "change"
	end
end

local function show(number)
	return (string.format("%g", number)) .. unit
end

-- A small message in the corner of the screen. There is only one for a piece, it
-- says what is new until the user closes it.
local message, message_text
local function notify(text)
	if message and not message.closed then
		message_text.text = text
		return
	end
	local sw = core.screen()
	message = ui.window { title = "Notification", mode = "floating",
		width = 330, height = 92, icon = "info" }
	message.handle:move(sw - 350, 50)
	message:label { x = 18, y = 14, w = -18, text = title, size = 15 }
	message_text = message:label { x = 18, y = 38, w = -120, text = text,
		size = 13, color = C.dim }
	message:button { x = -100, y = -44, w = 84, text = "OK",
		on_click = function() message:close() end }
end

local function watch(kind, limit)
	local before = value
	local fired = false
	ui.timer(1, function()
		local place = desktop.piece(id)
		if not place or not place.window then
			-- Only the last picture is left
			if place then desktop.piece_action(id, "calm") end
			return ui.quit()
		end
		local _, now = read()
		if not now then return end
		local n = to_number(now)
		local on
		if kind == "above" then on = n and n > limit
		elseif kind == "below" then on = n and n < limit
		else on = now ~= before end
		if on and not fired then
			notify(kind == "change" and "It is " .. now .. " now" or
				"It is " .. now .. ", " .. kind .. " " .. show(limit))
		end
		if on ~= fired and kind ~= "change" then
			desktop.piece_action(id, on and "alert" or "calm")
		end
		fired = kind ~= "change" and on
		before = now
	end).quiet = true
end

-- The question ----------------------------------------------------------------

local WIDTH, HEIGHT = 340, 104
local sw, sh = core.screen()
local win = ui.window { title = title, mode = "floating", width = WIDTH,
	height = HEIGHT, icon = "star" }
local x = math.max(8, math.min(piece.left, sw - WIDTH - 8))
local y = piece.bottom + 8
if y + HEIGHT > sh - 8 then y = math.max(piece.top - HEIGHT - 8, 40) end
win.handle:move(x, y)

local info = win:label { x = 16, y = 12, w = -16, size = 13, color = C.dim }
local function describe()
	local text = title
	if value and value ~= "" and value ~= title and #value < 40 then
		text = text .. "   " .. value
	end
	info.text = piece.window and text or "The window was closed"
end
describe()

local field = win:field { x = 14, y = 36, w = -14, h = 34,
	hint = to_number(value) and "Tell me when it is above " ..
		show(math.ceil(to_number(value) * 1.5 + 1)) or
		"What should it do?" }
local help = win:label { x = 16, y = 78, w = -16, size = 11, color = C.dim,
	text = "Enter to do it, Esc to keep only the piece" }

local waiting = true
function field:on_enter(text)
	if not text:find("%S") then return win:close() end
	local kind, limit = understand(text)
	waiting = false
	if kind then
		watch(kind, limit)
		info.text = kind == "change" and "I will tell you when it changes" or
			"I will tell you when it is " .. kind .. " " .. show(limit)
		field.hidden = true
		help.text = "It works without any AI, until the piece is removed"
		ui.after(2.2, function() win:close() end)
		return
	end
	local ok, message = desktop.ask_agent("The user has taken a live piece " ..
		"out of the window \"" .. (piece.title or "") .. "\" of the " ..
		"application number " .. piece.task .. " in control_app. " ..
		(name and "It is \"" .. name .. "\"" .. (value ~= "" and
		" with the value " .. value or "") .. ", its command parts " ..
		"returns new values. " or "It is a part of its picture. ") ..
		"The user wants: " .. text)
	if not ok then ui.message(title, message) end
	ui.quit()
end

function win.on_key(e)
	if e.key == "escape" then win:close() end
end
field:grab_focus()

ui.timer(1, function()
	if waiting and (win.closed or not desktop.piece(id)) then ui.quit() end
	if not win.closed and waiting then
		_, value = read()
		describe()
	end
end).quiet = true
ui.run(true)
