-- Joystick: shows what is pressed on a gamepad

local ui = require "ui"
local gamepad = require "helenos.gamepad"

local C = ui.colors
local win = ui.window { title = "Joystick", width = 720, height = 500,
	resizable = true, icon = "gamepad" }

local pad, name, info
local state = {}
local pressed = ""	-- what was pressed last, and its number in the device
local number
local glow = {}		-- buttons which were pressed a while ago, from 1 to 0
local trail = { {}, {} }	-- where the sticks have been
local shaking		-- until this time
local looked = 0
local shake

local BUTTONS = { "a", "b", "x", "y", "lb", "rb", "lt", "rt", "up", "down",
	"left", "right", "back", "start", "guide", "left_stick", "right_stick" }

local function find()
	local list = gamepad.list() or {}
	for _, n in ipairs(list) do
		pad = gamepad.open(n)
		info = pad and pad:info()
		if info then
			name = n
			return
		end
	end
	pad = nil
end

-- Mix two colors, k is from 0 to 1
local function mix(a, b, k)
	local function part(shift)
		return math.floor((a >> shift & 255) * (1 - k) +
			(b >> shift & 255) * k) << shift
	end
	return part(16) | part(8) | part(0)
end

local function light(button, from)
	return mix(from or C.button, C.accent, glow[button] or 0)
end

local function centered(g, x, y, text, color, size)
	g:text(x - ui.text_width(text, size) / 2, y - size * 0.62, text, color,
		size)
end

local function draw_stick(g, x, y, button, sx, sy, points)
	g:circle(x, y, 43, C.paper)
	g:circle(x, y, 43, C.border, 1.5)
	for i, p in ipairs(points) do
		g:circle(x + p[1] * 30, y + p[2] * 30, 2 + i / #points * 3,
			mix(C.paper, C.accent, i / #points * 0.5))
	end
	g:circle(x + sx * 18, y + sy * 18, 27, light(button, C.raised))
	g:circle(x + sx * 18, y + sy * 18, 27, C.border, 1.5)
	g:circle(x + sx * 20, y + sy * 20, 17, C.border, 1)
end

local function draw_round(g, x, y, button, text)
	local k = glow[button] or 0
	g:circle(x, y, 19 + 2 * k, light(button))
	g:circle(x, y, 19 + 2 * k, k > 0 and C.accent or C.border, 1.5)
	centered(g, x, y, text, k > 0.5 and C.accent_text or C.text, 15)
end

local function draw_bar(g, x, y, w, button, value, text)
	g:box(x, y, w, 20, 6, C.button)
	if value > 0.02 then g:box(x, y, math.max(w * value, 10), 20, 6,
		C.accent) end
	g:frame(x, y, w, 20, 6, glow[button] and glow[button] > 0 and C.accent or
		C.border, 1.5)
	centered(g, x + w / 2, y + 10, text, value > 0.5 and C.accent_text or
		C.text, 12)
end

local function draw_pad(g, cx, cy)
	-- Body
	local function at(points)
		for i = 1, #points, 2 do
			points[i] = points[i] + cx
			points[i + 1] = points[i + 1] + cy
		end
		return points
	end
	g:circle(cx - 168, cy + 82, 62, C.raised)
	g:circle(cx + 168, cy + 82, 62, C.raised)
	g:polygon(at { -226, 62, -196, -72, -110, -100, 110, -100, 196, -72, 226,
		62, 168, 144, 120, 104, -120, 104, -168, 144 }, C.raised)
	g:lines(at { -228, 66, -197, -72, -110, -100, 110, -100, 197, -72, 228,
		66 }, C.border, 1.5)

	draw_bar(g, cx - 190, cy - 162, 130, "lt", state.left_trigger or 0, "LT")
	draw_bar(g, cx + 60, cy - 162, 130, "rt", state.right_trigger or 0, "RT")
	draw_bar(g, cx - 190, cy - 134, 130, "lb", state.lb and 1 or 0, "LB")
	draw_bar(g, cx + 60, cy - 134, 130, "rb", state.rb and 1 or 0, "RB")

	-- Cross
	local x, y = cx - 128, cy - 28
	g:box(x - 14, y - 44, 28, 88, 6, C.button)
	g:box(x - 44, y - 14, 88, 28, 6, C.button)
	for _, d in ipairs { { "up", 0, -1 }, { "down", 0, 1 }, { "left", -1, 0 },
		{ "right", 1, 0 } } do
		local px, py = x + d[2] * 29, y + d[3] * 29
		if (glow[d[1]] or 0) > 0 then
			g:box(px - 14, py - 14, 28, 28, 6, light(d[1]))
		end
		local ax, ay = d[3], d[2]
		g:polygon({ px + d[2] * 6, py + d[3] * 6, px - d[2] * 3 + ax * 6,
			py - d[3] * 3 + ay * 6, px - d[2] * 3 - ax * 6,
			py - d[3] * 3 - ay * 6 }, (glow[d[1]] or 0) > 0.5 and
			C.accent_text or C.dim)
	end

	x = cx + 128
	draw_round(g, x, y + 32, "a", "A")
	draw_round(g, x + 32, y, "b", "B")
	draw_round(g, x - 32, y, "x", "X")
	draw_round(g, x, y - 32, "y", "Y")

	for _, b in ipairs { { "back", -44, "BACK" }, { "start", 44, "START" } } do
		g:box(cx + b[2] - 22, cy - 46, 44, 18, 9, light(b[1]))
		g:frame(cx + b[2] - 22, cy - 46, 44, 18, 9, C.border, 1)
		centered(g, cx + b[2], cy - 18, b[3], C.dim, 10)
	end
	g:circle(cx, cy - 68, 13, light("guide"))
	g:circle(cx, cy - 68, 13, C.border, 1.5)

	draw_stick(g, cx - 62, cy + 52, "left_stick", state.left_x or 0,
		state.left_y or 0, trail[1])
	draw_stick(g, cx + 62, cy + 52, "right_stick", state.right_x or 0,
		state.right_y or 0, trail[2])
end

win.on_draw = function(g, w, h)
	if not pad then
		g:icon("gamepad", w / 2 - 40, h / 2 - 90, 80, C.dim)
		centered(g, w / 2, h / 2 + 14, "Connect a gamepad by USB", C.text, 18)
		centered(g, w / 2, h / 2 + 42,
			"It will be found by itself, buttons light up when you press them",
			C.dim, 13)
		return
	end
	g:text(24, 18, info.name, C.text, 20, nil, w - 170)
	g:text(24, 46, string.format("%04x:%04x, %s", info.vendor, info.product,
		info.kind == "xbox" and "Xbox mode" or info.kind == "ps3" and
		"PlayStation 3 mode" or info.buttons .. " buttons"), C.dim, 12)
	draw_pad(g, w / 2, h / 2 + 46)
	centered(g, w / 2, h - 22, pressed ~= "" and "Last: " .. pressed .. (number and
		", button " .. number .. " of the device" or "") or
		"Press something", C.dim, 12)
end

shake = win:button { x = -112, y = 18, w = 92, h = 32, text = "Shake",
	hidden = true, on_click = function()
		if pad and pad:rumble(0.9, 0.6) then
			shaking = ui.time() + 0.5
		else
			pressed = "this gamepad cannot be shaken"
		end
	end }

ui.timer(1 / 30, function()
	local now = ui.time()
	if not pad then
		-- Nothing is drawn while there is nothing
		if now - looked < 1 then return end
		looked = now
		find()
		if not pad then return end
		shake.hidden = info.kind ~= "xbox"
	end
	local new = pad:state()
	if not new then
		pad:close()
		pad, state, trail, glow = nil, {}, { {}, {} }, {}
		pressed, number, shake.hidden = "", nil, true
		return
	end
	if shaking and now > shaking then
		pad:rumble(0, 0)
		shaking = nil
	end
	for _, b in ipairs(BUTTONS) do
		if new[b] and not state[b] then
			pressed, number = b:gsub("_", " "):upper(), nil
		end
		glow[b] = new[b] and 1 or math.max((glow[b] or 0) - 0.15, 0)
	end
	for i, axis in ipairs { { "left_x", "left_y" }, { "right_x", "right_y" } } do
		local t = trail[i]
		t[#t + 1] = { new[axis[1]], new[axis[2]] }
		if #t > 12 then table.remove(t, 1) end
	end
	-- Numbers help with a gamepad which has buttons in a strange order
	local fresh = new.raw & ~(state.raw or 0)
	for i = 0, 31 do
		if fresh >> i & 1 == 1 then number = i + 1 end
	end
	state = new
end)

ui.run()
