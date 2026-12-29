-- Settings: who can use the computer and what it remembers

local ui = require "ui"
local desktop = require "helenos.desktop"
local try = require("settings.view").try

-- Lists of documents opened by Preview
local function recent_files()
	local found = {}
	for _, vol in ipairs(ui.list_dir("/vol") or {}) do
		local path = "/vol/" .. vol.name .. "/Preview/recent.txt"
		local file = io.open(path)
		if file then
			local text = file:read("a") or ""
			file:close()
			local _, count = text:gsub("[^\n]+", "")
			if count > 0 then
				found[#found + 1] = { path = path, count = count }
			end
		end
	end
	return found
end

return { name = "Privacy & Security", icon = "shield", live = true,
	keywords = "permissions remote access telnet history recent",
	build = function(p)
		p:group("Access", "Connections of the remote terminal are not encrypted " ..
			"and ask for no password.")
		p:setting("privacy.remote_terminal")

		p:group("Permissions")
		local waiting, allowed = 0, 0
		for _, e in ipairs(desktop.startup_list() or {}) do
			if e.requested then
				waiting = waiting + 1
			elseif e.enabled then
				allowed = allowed + 1
			end
		end
		p:info { title = "Start with the desktop", text =
			"Applications ask you first, see Startup Applications in Apps",
			value = waiting > 0 and waiting .. " waiting" or
				allowed .. " allowed" }

		p:group("History")
		local files = recent_files()
		local count = 0
		for _, f in ipairs(files) do count = count + f.count end
		if count == 0 then
			p:info { title = "Recent documents", value = "None" }
		else
			p:button { title = "Recent documents", button = "Clear...",
				text = "Preview remembers " .. count, on_click = function()
					if not ui.ask("Privacy", "Forget all recent documents of " ..
					    "Preview? The documents themselves stay.", "Clear",
					    "Cancel") then
						return
					end
					for _, f in ipairs(files) do
						if not try(os.remove(f.path)) then return end
					end
				end }
		end
	end }
