-- Lua Editor: write a program and run it

local ui = require "ui"
local history = require "history"
local printing = require "helenos.print"

local EXAMPLES = "/usr/share/lua/examples/"
local OUTPUT = "/tmp/lua-output-" .. os.time() .. ".txt"
local C = ui.colors

local template = [[
local ui = require "ui"

local win = ui.window { title = "My program", width = 320, height = 180 }

win:label { x = 20, y = 20, text = "What is your name?" }
local name = win:field { x = 20, y = 48, w = -20, hint = "Name" }

win:button { x = 20, y = 100, w = 120, text = "Say hello", primary = true,
	on_click = function()
		ui.message("Hello", "Nice to meet you, " .. name.text .. "!")
	end }

ui.run()
]]

-- Coloring of the text --------------------------------------------------------

local keywords = {}
for word in ([[and break do else elseif end false for function goto if in local
nil not or repeat return then true until while]]):gmatch("%a+") do
	keywords[word] = true
end

local KEYWORD, STRING, NUMBER, COMMENT, CALL

local function set_colors()
	if ui.theme.light then
		KEYWORD, STRING, NUMBER, COMMENT, CALL =
			0x8536b8, 0x2b7a26, 0xb05a10, 0x78869a, 0x1b63b0
	else
		KEYWORD, STRING, NUMBER, COMMENT, CALL =
			0xc792ea, 0xa5d6a0, 0xf0a35a, 0x64748b, 0x7cc4ff
	end
end

set_colors()

-- State is the end of a long string or comment which continues, or nil
local function colorize(line, state)
	local parts = {}
	local pos = 1
	local function add(to, color)
		parts[#parts + 1] = { line:sub(pos, to), color }
		pos = to + 1
	end

	if state then
		local _, stop = line:find(state.close, 1, true)
		if not stop then
			return { { line, state.color } }, state
		end
		add(stop, state.color)
	end

	while pos <= #line do
		local comment = line:match("^%-%-", pos)
		local level = line:match(comment and "^%-%-%[(=*)%[" or "^%[(=*)%[", pos)
		if level then
			local close = "]" .. level .. "]"
			local color = comment and COMMENT or STRING
			local _, stop = line:find(close, pos + 2, true)
			add(stop or #line, color)
			if not stop then
				return parts, { close = close, color = color }
			end
		elseif comment then
			add(#line, COMMENT)
		else
			local c = line:sub(pos, pos)
			local _, stop
			if c == '"' or c == "'" then
				local i = pos + 1
				while i <= #line and line:sub(i, i) ~= c do
					i = i + (line:sub(i, i) == "\\" and 2 or 1)
				end
				add(math.min(i, #line), STRING)
			elseif c:find("%d") then
				_, stop = line:find("^[%w%.]+", pos)
				add(stop, NUMBER)
			elseif c:find("[%a_]") then
				_, stop = line:find("^[%w_]+", pos)
				local word = line:sub(pos, stop)
				add(stop, keywords[word] and KEYWORD or
					line:find("^%s*[%({\"]", stop + 1) and CALL or C.text)
			else
				_, stop = line:find("^[^%w_\"'%-%[]+", pos)
				add(stop or pos, C.text)
			end
		end
	end
	return parts, nil
end

-- Window ----------------------------------------------------------------------

local path = ...
local state = ui.last_state()
if state then path = state.path end
local win = ui.window { title = "Lua Editor", width = 760, height = 540,
	resizable = true, icon = "code" }
local editor = win:editor { x = 0, y = 46, h = -132, square = true,
	numbers = true, colorize = colorize }
function win.on_theme()
	set_colors()
	-- States of lines have colors too
	editor.states = {}
end
win:label { x = 12, y = -126, w = -12, text = "Output", size = 12, color = C.dim }
local output = win:editor { x = 0, y = -106, square = true, readonly = true,
	size = 13 }
local running = false
local shown = ""

win.on_draw = function(g, w, h)
	g:rect(0, h - 132, w, 1, C.line)
end

local function update()
	win:set_title((editor.modified and "* " or "") ..
		(path and path:match("[^/]*$") or "New program") .. " - Lua Editor")
end

local function open(name)
	local file, message = io.open(name, "r")
	if not file then
		ui.message("Lua Editor", message)
		return
	end
	editor:set_text(file:read("a"))
	editor.mark = nil
	file:close()
	path = name
	update()
end

local function write(name)
	-- Installed programs have versions
	local kept, reason = history.keep(name)
	if not kept then return false, reason end
	local file, message = io.open(name, "w")
	if not file then return false, message end
	file:write(editor:get_text(), "\n")
	file:close()
	history.add(name, "you", "Edited in the Lua Editor")
	return true
end

local function save_as()
	local name = ui.prompt("Save program", "Path of the file:", path and
		not path:find(EXAMPLES, 1, true) and path or
		(ui.documents_dir() or "/tmp") .. "/")
	if not name then return end
	if not name:find("%.%w+$") then name = name .. ".lua" end
	local ok, message = write(name)
	if ok then
		path = name
		editor.modified = false
	else
		ui.message("Lua Editor", "Cannot save it: " .. message)
	end
	update()
end

local function save()
	if not path or path:find(EXAMPLES, 1, true) then return save_as() end
	local ok, message = write(path)
	if ok then
		editor.modified = false
	else
		ui.message("Lua Editor", "Cannot save it: " .. message)
	end
	update()
end

local function show_output(text)
	if text ~= shown then
		shown = text
		output:set_text(text)
		output:move(#output.lines, 1)
	end
end

-- Make an application of the program, it is then in App.ai
local function install()
	local dir = ui.apps_dir()
	if not dir then
		return ui.message("Install", "There is no disk for applications.")
	end
	local first = editor.lines[1]
	local name = ui.prompt("Install", "Name of the application:",
		first:match("App: ([^,%]]+)") or first:match("^%-%- (.*)") or "")
	name = name and name:gsub("[,%[%]\"/\\:*?<>|%c]", " ")
	if not name or not name:find("%S") then return end

	local icon = first:match("Icon: ([%w%-]+)") or "applications-generic"
	local head = "--[[ App: " .. name .. ", Icon: " .. icon .. " ]]"
	if first:find("^%-%-%[%[ App:") then
		editor.lines[1] = first:gsub("^%-%-%[%[.-%]%]", function()
			return head
		end)
	else
		editor.lines[1] = head .. " " .. first
	end
	editor:set_text(editor:get_text())
	name = name:match("^%s*(.-)[%s.]*$")
	if name:lower() == "commands" then name = name .. " App" end
	path = dir .. "/" .. name .. "/" .. name .. ".lua"
	local ok, message = history.prepare(path)
	if ok then ok, message = write(path) end
	if ok then
		ui.message("Install", name .. " is now in App.ai.")
	else
		ui.message("Install", message)
	end
	update()
end

-- Programs are run from a copy, so they do not have to be saved first
local function run()
	editor.mark = nil
	local name = "/tmp/" .. (path and path:match("[^/]*$") or "program.lua")
	local ok, message = write(name)
	if not ok then
		show_output("Cannot write " .. name .. ": " .. message)
		return
	end
	os.remove(OUTPUT)
	running = ui.run_program("/app/lua -g -o " .. OUTPUT .. ' "' .. name ..
		'"')
	show_output(running and "" or "Cannot run the program")
end

local function can_leave()
	return not editor.modified or ui.ask("Lua Editor",
		"The program was changed. Continue without saving it?", "Continue",
		"Back")
end

-- The program writes its output to a file
ui.timer(0.5, function()
	if not running then return end
	local file = io.open(OUTPUT, "r")
	if not file then return end
	local text = file:read("a") or ""
	file:close()
	show_output(text)
	if text:find("%[Finished%]\n$") or text:find("%[Error%]\n$") then
		running = false
		local line = text:match("[%w_%-]+%.lua:(%d+):")
		if line and text:find("%[Error%]\n$") then
			editor.mark = tonumber(line)
			editor:move(editor.mark, 1)
		end
	end
end)

-- Text is printed as it is now, saved or not
local function print_program()
	local doc = printing.document { title = path and path:match("[^/]+$") or
		"Program", header = { "{title}", nil, "{date}" },
		footer = { nil, nil, "Page {page} of {pages}" } }
	doc:code(editor:get_text())
	local ok, message = doc:preview()
	if ok == nil then ui.message("Print", message) end
end

local function button(x, w, text, icon, on_click, primary)
	win:button { x = x, y = 8, w = w, text = text, icon = icon,
		on_click = on_click, primary = primary }
end

local function new_program()
	if can_leave() then
		path = nil
		editor:set_text(template)
		update()
	end
end

local function ask_open()
	if not can_leave() then return end
	local name = ui.prompt("Open program", "Path of the file:", path or
		EXAMPLES .. "clock.lua")
	if name then open(name) end
end

button(10, 80, "Run", "forward", run, true)
button(102, 80, "New", "new", new_program)
button(188, 84, "Open", "open", ask_open)
button(278, 82, "Save", "save", save)
button(366, 90, "Save as", nil, save_as)
button(462, 84, "Install", nil, install)
button(552, 80, "Print", "print", print_program)

win:set_menus {
	{ title = "File",
		{ text = "New", icon = "new", shortcut = "Ctrl-N",
			on_click = new_program },
		{ text = "Open...", icon = "open", shortcut = "Ctrl-O",
			on_click = ask_open },
		false,
		{ text = "Save", icon = "save", shortcut = "Ctrl-S",
			on_click = save },
		{ text = "Save As...", on_click = save_as },
		false,
		{ text = "Print...", icon = "print", shortcut = "Ctrl-P",
			on_click = print_program } },
	{ title = "Program",
		{ text = "Run", icon = "forward", shortcut = "Ctrl-R",
			on_click = run },
		{ text = "Install in App.ai", icon = "widgets",
			on_click = install } }
}

editor.on_change = function()
	editor.mark = nil
	update()
end
win.on_close = function()
	return can_leave()
end
function win.on_key(e)
	if e.key == "f5" then run() end
end

if path then
	open(path)
else
	editor:set_text(template)
	update()
end
-- After the workspace is restored continue where the user was
if state then editor:set_state(state.editor) end
ui.keep_state(function()
	return { path = path, editor = editor:get_state() }
end)
ui.run()
os.remove(OUTPUT)
