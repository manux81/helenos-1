-- Window with versions of an application or a command, for App.ai

local ui = require "ui"
local history = require "history"
local library = require "app-library"

local C = ui.colors

-- 2026-12-27 14:18 is 27 Dec 14:18 in the same year
local MONTHS = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
	"Oct", "Nov", "Dec" }
local function short_date(date)
	local y, m, d, time = date:match("^(%d+)-(%d+)-(%d+) (.*)$")
	if not y then return date end
	local day = tonumber(d) .. " " .. (MONTHS[tonumber(m)] or m)
	return y == os.date("%Y") and day .. " " .. time or day .. " " .. y
end

-- Show versions of the item. Function on_change is called after something was
-- changed on the disk.
return function(item, on_change)
	local versions = {}
	local win = ui.window { title = item.title .. " - Version History",
		width = 640, height = 440, resizable = true, icon = item.icon }
	local info = win:label { x = 20, y = 16, w = -20, size = 13,
		color = C.dim }
	local rows = win:table { x = 16, y = 44, w = -16, h = -62,
		columns = {
			{ field = "number", title = "Version", width = 104 },
			{ field = "date", title = "Date", width = 124 },
			{ field = "by", title = "Made by", width = 72 },
			{ field = "change", title = "Change" }
		} }
	local restore_button, compare_button, try_button, edit_button,
		forget_button

	-- The last row is the original program of the system
	local function selected_original()
		return item.extends and not item.removed and
			rows.selected == #versions + 1
	end

	local function selected_version()
		return versions[rows.selected or 0]
	end

	local function show_buttons()
		local v = selected_version()
		local original = selected_original()
		restore_button.text = item.removed and "Restore" or
			item.original and rows.selected == 1 and "Use it" or
			"Go back to it"
		if original then
			restore_button.disabled = item.original
		else
			restore_button.disabled = not v or not item.removed and
				not item.original and rows.selected == 1
		end
		compare_button.disabled = not v or #versions < 2 or
			item.removed and rows.selected == 1
		try_button.hidden = item.kind ~= "Apps"
		try_button.disabled = not v and not original
		edit_button.hidden = item.removed
		forget_button.disabled = not v or rows.selected == 1
	end

	local function show()
		versions = history.versions(item.path)
		rows.rows = {}
		for i, v in ipairs(versions) do
			rows.rows[i] = { number = v.number .. (i == 1 and
				not item.removed and not item.original and " now" or
				""),
				date = short_date(v.date), by = v.by, change = v.change }
		end
		if item.extends and not item.removed then
			rows.rows[#versions + 1] = { number = "Original" ..
				(item.original and " now" or ""), date = "",
				by = "system",
				change = "Part of the system, it is never deleted" }
		end
		rows.selected = versions[1] and 1 or nil
		rows.top = 0
		info.text = item.removed and
			"It was removed, any version can be restored." or
			"Going back makes a new version, so nothing is lost."
		show_buttons()
	end

	-- Do something with the disk and say why if it was not possible
	local function change(func, ...)
		local ok, message = func(...)
		if not ok then ui.message(item.title, tostring(message)) end
		show()
		on_change()
		return ok
	end

	local function compare()
		local v = selected_version()
		local other = versions[1]
		-- There is nothing newer than the last one, show what is new in it
		if v == other then v = versions[2] end
		local a, message = history.read(v)
		local b, other_message = history.read(other)
		if not a or not b then
			return ui.message("Compare", message or other_message)
		end

		local lines = history.compare(a, b)
		local near, added, removed = {}, 0, 0
		for i, line in ipairs(lines) do
			if line[1] ~= " " then
				for k = i - 3, i + 3 do near[k] = true end
				if line[1] == "+" then added = added + 1
				else removed = removed + 1 end
			end
		end
		local items = {}
		for i, line in ipairs(lines) do
			if near[i] then
				items[#items + 1] = { text = line[1] .. " " ..
					line[2]:gsub("\t", "    "), color = line[1] == "+" and
					C.good or line[1] == "-" and C.bad or C.dim }
			elseif near[i - 1] and i < #lines then
				items[#items + 1] = { text = "...", color = C.dim }
			end
		end

		local w = ui.window { title = item.title .. ": from version " ..
			v.number .. " to " .. other.number, width = 700, height = 460,
			resizable = true, icon = "code" }
		w:label { x = 16, y = 14, w = -16, size = 13, color = C.dim,
			text = added .. (added == 1 and " line" or " lines") .. " added, " ..
				removed .. " removed" }
		w:list { x = 14, y = 40, w = -14, h = -14, row = 20, font = "mono",
			size = 13, items = items }
	end

	restore_button = win:button { x = 16, y = -46, w = 120,
		on_click = function()
			local original = selected_original()
			if original or item.original and rows.selected == 1 then
				if change(library.use_original, item, original) then
					item.original = original
					show()
				end
				return
			end
			if change(history.restore, item.path,
			    selected_version().number) then
				item.removed = false
				item.original = false
				show()
			end
		end }
	compare_button = win:button { x = 146, y = -46, w = 90,
		text = "Compare", on_click = compare }
	try_button = win:button { x = 246, y = -46, w = 60, text = "Try",
		on_click = function()
			if selected_original() then
				if item.system then library.launch(item.system) end
				return
			end
			local v = selected_version()
			local text, message = history.read(v)
			local path = "/tmp/" .. item.name .. " " .. v.number .. ".lua"
			local file
			if text then file, message = io.open(path, "w") end
			if not file then return ui.message("Try", message) end
			file:write(text)
			file:close()
			ui.run_program('/app/lua -g "' .. path .. '"')
		end }
	edit_button = win:button { x = 316, y = -46, w = 110,
		text = "Edit Program", on_click = function()
			ui.run_program('/app/lua -g /usr/share/lua/editor.lua "' ..
				item.path .. '"')
		end }
	forget_button = win:button { x = -136, y = -46, w = -16,
		text = "Delete version", on_click = function()
			local v = selected_version()
			if ui.ask("Delete version", "Delete version " .. v.number ..
			    " of " .. item.title .. "? This cannot be undone.",
			    "Delete", "Keep") then
				change(os.remove, v.file)
			end
		end }
	rows.on_select = show_buttons
	show()
end
