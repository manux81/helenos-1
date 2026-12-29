-- Settings: accounts in the Internet

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

return { name = "Online Accounts", icon = "person", live = true,
	keywords = "sign in login user key",
	build = function(p)
		local list, message = settings.accounts()
		p:group("Services with AI", "Their keys stay in the configuration of " ..
			"agents, other programs cannot read them.")
		if not list then
			p:info { title = "Agents do not answer", text = message }
			return
		end
		for _, a in ipairs(list) do
			if a.ready then
				p:menu { title = a.name, icon = "person",
					text = a.user ~= "" and a.user or a.model,
					value = a.current and "Used" or "Signed in", items = {
						{ text = "Sign Out", icon = "exit",
							on_click = function()
								if ui.ask("Online Accounts", "Sign out of " ..
								    a.name .. "? Its key will be deleted.",
								    "Sign Out", "Cancel") then
									try(settings.sign_out(a.id))
								end
							end } } }
			else
				p:button { title = a.name, icon = "person",
					button = "Sign In...", on_click = function()
						try(settings.show_accounts())
					end }
			end
		end
	end }
