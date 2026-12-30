-- Settings: who can use the computer and what it remembers

local ui = require "ui"
local desktop = require "helenos.desktop"
local screen = require "helenos.screen"
local settings = require "helenos.settings"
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

local function choose_password()
	local first = ui.prompt("SSH Password", "New password, at least 8 " ..
		"characters:", "", true)
	if not first or first == "" then return end
	local second = ui.prompt("SSH Password", "The same again:", "", true)
	if not second then return end
	if first ~= second then
		ui.message("SSH Password", "They are different, nothing was changed.")
	elseif #first < 8 then
		ui.message("SSH Password", "It must have at least 8 characters.")
	else
		try(settings.ssh_password(first))
	end
end

local ssh_page = { name = "SSH", live = true, build = function(p)
	local ssh, message = settings.ssh()
	if not ssh then
		p:group()
		p:info { title = "It does not work", text = message }
		return
	end
	local ready = ssh.password or #ssh.keys > 0
	p:group(nil, "Connect from another computer by ssh and any name, for " ..
		"example ssh helenos@address. HelenOS does not have users, so " ..
		"everybody who is accepted can do everything.")
	p:setting("privacy.ssh_server", { disabled = not ready and
		not settings.get("privacy.ssh_server"),
		text = not ready and "Choose a password or add a key first" or nil })

	p:group("Password")
	p:button { title = ssh.password and "Change the password" or
		"Choose a password", button = ssh.password and "Change..." or
		"Choose...", on_click = choose_password }
	if ssh.password then
		p:button { title = "Accept only keys", button = "Remove...",
			text = "Nobody can guess a key", on_click = function()
				if ui.ask("SSH Password", "Remove the password? " ..
				    (#ssh.keys > 0 and "Only accepted keys will work." or
				    "There are no keys, so nobody could connect."),
				    "Remove", "Cancel") then
					try(settings.ssh_password(nil))
				end
			end }
	end

	p:group("Accepted Keys")
	for _, key in ipairs(ssh.keys) do
		p:menu { title = key.comment ~= "" and key.comment or key.type,
			text = key.fingerprint, icon = "lock", items = {
				{ text = "Remove", icon = "close", on_click = function()
					if ui.ask("Accepted Keys", "Do not accept this key " ..
					    "any more?", "Remove", "Cancel") then
						try(settings.ssh_remove_key(key.fingerprint))
					end
				end } } }
	end
	p:button { title = "Add a key", button = "Add...",
		text = "Line from a file like id_ed25519.pub of the other computer",
		on_click = function()
			local line = ui.prompt("Add Key", "Public key:")
			if line and line ~= "" then try(settings.ssh_add_key(line)) end
		end }
end }

return { name = "Privacy & Security", icon = "shield", live = true,
	keywords = "permissions screen capture remote access ssh telnet history recent",
	build = function(p)
		p:group("Remote Access")
		p:link { title = "SSH", icon = "lock", page = ssh_page,
			text = "Use this computer from another one, encrypted",
			value = settings.get("privacy.ssh_server") and "On" or "Off" }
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

		for _, program in ipairs(screen.list() or {}) do
			p:menu { title = program.path:match("([^/]*)%.lua$") or
				program.path, icon = "image", text = program.allowed and
				"Can read the whole screen" or "Cannot read the screen",
				items = {
					{ text = program.allowed and "Do Not Allow" or "Allow",
						icon = program.allowed and "close" or "check",
						on_click = function()
							try(screen.set(program.path,
								not program.allowed))
						end },
					{ text = "Ask Again", icon = "help",
						on_click = function()
							try(screen.set(program.path))
						end } } }
		end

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
