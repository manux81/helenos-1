-- Calculator

local ui = require "ui"

local win = ui.window { title = "Lua Calculator", width = 272, height = 372,
	icon = "calculator" }
local text = "" -- what is being computed
local done = false -- the text is a result

win:canvas { x = 12, y = 12, w = -12, h = 68, on_draw = function(g, w, h)
	g:box(0, 0, w, h, 8, ui.colors.paper)
	local size = 28
	local shown = text == "" and "0" or text
	while size > 12 and ui.text_width(shown, size) > w - 24 do
		size = size - 1
	end
	g:text(w - 12 - ui.text_width(shown, size), (h - size * 1.2) // 2, shown,
		done and ui.colors.accent or ui.colors.text, size)
end }

local function compute()
	local code = text:gsub("×", "*"):gsub("÷", "/"):gsub("−", "-")
	-- Only numbers and operators, so that it cannot be another program
	local f = not code:find("[^%d%.%+%-%*/%%%(%)e]") and
		load("return " .. code, "=calculator", "t", {})
	local ok, value = pcall(f or error)
	if ok and type(value) == "number" then
		if value == math.floor(value) and math.abs(value) < 1e15 then
			value = math.tointeger(value) or value
		end
		text = tostring(value)
	else
		text = "Error"
	end
	done = true
end

local function press(key)
	if key == "=" then
		if text ~= "" then compute() end
		return
	elseif key == "C" then
		text = ""
	elseif key == "⌫" then
		text = done and "" or text:sub(1, (utf8.offset(text, -1) or 1) - 1)
	else
		if done and (key:find("^[%d%.%(]") or text == "Error") then
			text = ""
		end
		text = text .. key
	end
	done = false
end

local keys = {
	"C", "(", ")", "÷",
	"7", "8", "9", "×",
	"4", "5", "6", "−",
	"1", "2", "3", "+",
	"⌫", "0", ".", "="
}

for i, key in ipairs(keys) do
	local col, row = (i - 1) % 4, (i - 1) // 4
	win:button { x = 12 + col * 63, y = 94 + row * 54, w = 59, h = 50,
		text = key, size = 18, primary = key == "=",
		text_color = key:find("^[÷×−+C()⌫]") and not key:find("^[%d=.]") and
			ui.colors.accent or nil,
		on_click = function() press(key) end }
end

function win.on_key(e)
	local map = { enter = "=", backspace = "⌫", escape = "C", delete = "C" }
	local signs = { ["*"] = "×", ["/"] = "÷", ["-"] = "−", ["="] = "=" }
	if map[e.key] then
		press(map[e.key])
	elseif e.text and signs[e.text] then
		press(signs[e.text])
	elseif e.text and e.text:find("[%d%.%+%(%)%%]") then
		press(e.text)
	end
end

ui.run()
