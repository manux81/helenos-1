-- Notepad: opens a file given as an argument

local ui = require "ui"

local path = ...
local win = ui.window { title = "Notepad", width = 560, height = 400,
	resizable = true, icon = "file" }
local editor = win:editor { x = 0, y = 46, square = true }

local function update()
	win:set_title((editor.modified and "* " or "") .. (path or "New file") ..
		" - Notepad")
end

local function can_leave()
	return not editor.modified or ui.ask("Notepad",
		"The text was changed. Continue without saving it?", "Continue",
		"Back")
end

local function open(name)
	local file, message = io.open(name, "r")
	if not file then
		ui.message("Notepad", message)
		return
	end
	editor:set_text(file:read("a"))
	file:close()
	path = name
	update()
end

local function save()
	if not path then
		path = ui.prompt("Save as", "Path of the file:",
			(ui.documents_dir() or "/tmp") .. "/")
		if not path then return end
	end
	local file, message = io.open(path, "w")
	if file then
		file:write(editor:get_text())
		file:close()
		editor.modified = false
	else
		ui.message("Notepad", message)
		path = nil
	end
	update()
end

local function new_file()
	if can_leave() then
		path = nil
		editor:set_text("")
		update()
	end
end

local function ask_open()
	if can_leave() then
		local name = ui.prompt("Open", "Path of the file:", path or "/")
		if name then open(name) end
	end
end

win:button { x = 10, y = 8, text = "New", icon = "new", w = 84,
	on_click = new_file }
win:button { x = 102, y = 8, text = "Open", icon = "open", w = 90,
	on_click = ask_open }
win:button { x = 200, y = 8, text = "Save", icon = "save", w = 86,
	on_click = save }

editor.on_change = update
win.on_close = can_leave
win:set_menus {
	{ title = "File",
		{ text = "New", icon = "new", shortcut = "Ctrl-N",
			on_click = new_file },
		{ text = "Open...", icon = "open", shortcut = "Ctrl-O",
			on_click = ask_open },
		false,
		{ text = "Save", icon = "save", shortcut = "Ctrl-S",
			on_click = save } }
}

-- After the workspace is restored continue where the user was
local state = ui.last_state()
if state then path = state.path end
if path then open(path) else update() end
if state then editor:set_state(state.editor) end
ui.keep_state(function()
	return { path = path, editor = editor:get_state() }
end)
ui.run()
