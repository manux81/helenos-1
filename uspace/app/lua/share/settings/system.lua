-- Settings: the computer, its disks and its power

local ui = require "ui"
local desktop = require "helenos.desktop"
local settings = require "helenos.settings"

local C = ui.colors

local function size_text(bytes)
	local units = { "B", "KB", "MB", "GB", "TB" }
	local i = 1
	while bytes >= 1024 and i < #units do
		bytes, i = bytes / 1024, i + 1
	end
	return string.format(i > 1 and bytes < 100 and "%.1f %s" or "%.0f %s", bytes,
		units[i])
end

local function time_text(seconds)
	local days, hours = seconds // 86400, seconds // 3600 % 24
	local text = hours .. " h " .. seconds // 60 % 60 .. " min"
	return days > 0 and days .. " d " .. text or text
end

local storage_page = { name = "Storage", live = true, build = function(p)
	local volumes = settings.about().volumes
	p:group("Disks")
	for _, v in ipairs(volumes) do
		p:custom { title = v.name, height = 66, draw = function(g, w)
			local used = v.size - v.free
			local part = v.size > 0 and used / v.size or 0
			local free = size_text(v.free) .. " free of " .. size_text(v.size)
			g:text(16, 12, v.name, C.text, 14)
			g:text(w - 16 - ui.text_width(free, 13), 12, free, C.dim, 13)
			g:box(16, 42, w - 32, 8, 4, C.button_border)
			if used > 0 then
				g:box(16, 42, math.max((w - 32) * part, 8), 8, 4,
					part > 0.9 and C.bad or C.accent)
			end
		end }
		p:info { title = "File system", value = v.type }
	end
	if #volumes == 0 then p:info { title = "There are no disks" } end
	p:group()
	p:link { title = "Disk Utility", icon = "drive-harddisk",
		text = "Create, format and mount partitions",
		on_click = function() desktop.run("/app/diskutil") end }
end }

local function power(question, yes, option)
	if ui.ask("System", question .. " Documents which are not saved will be " ..
	    "lost.", yes, "Cancel") and
	    not ui.run_program("/app/shutdown " .. option) then
		ui.message("Settings", "It was not possible.")
	end
end

return { name = "System", icon = "info", live = true,
	keywords = "about version processor memory storage disk restart shut down",
	build = function(p)
		local a = settings.about()
		p:group("About")
		p:info { title = "System", value = "HelenOS " .. a.release .. " (" ..
			a.codename .. ")" }
		p:info { title = "Architecture", value = a.arch }
		p:info { title = "Processors", value = (a.cpus or 0) ..
			((a.mhz or 0) > 0 and " x " .. a.mhz .. " MHz" or "") }
		if a.memory then
			p:info { title = "Memory", value = size_text(a.memory_used) ..
				" used of " .. size_text(a.memory) }
		end
		p:info { title = "Running for", value = time_text(a.uptime) }
		p:info { title = "Date and time", value = os.date("%Y-%m-%d %H:%M") }

		p:group()
		p:link { title = "Storage", icon = "drive-harddisk",
			value = #a.volumes == 1 and size_text(a.volumes[1].free) ..
				" free" or "", page = storage_page }

		p:group("Power")
		p:button { title = "Restart", button = "Restart...", on_click = function()
			power("Restart the computer?", "Restart", "-r")
		end }
		p:button { title = "Shut down", button = "Shut Down...", danger = true,
			on_click = function()
				power("Shut the computer down?", "Shut Down", "-p")
			end }
	end }
