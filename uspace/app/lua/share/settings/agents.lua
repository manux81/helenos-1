-- Settings: agents with AI

local settings = require "helenos.settings"
local try = require("settings.view").try

return { name = "AI & Agents", icon = "star", live = true,
	keywords = "artificial intelligence model assistant service",
	build = function(p)
		p:group("Service", "Agents, App.ai and questions from other programs " ..
			"use this service.")
		p:setting("agents.service")
		local list = settings.accounts()
		for _, a in ipairs(list or {}) do
			if a.current then
				p:info { title = "Model", value = a.model ~= "" and a.model or
					"Not known" }
			end
		end
		p:link { title = "Models and Services", icon = "config",
			text = "Choose a model or add another server",
			on_click = function() try(settings.show_accounts()) end }

		p:group("What Agents Can Change", "Agents use the same settings as this " ..
			"window. They must always ask before they change these:")
		for _, s in ipairs(settings.list()) do
			if s.sensitive then
				p:info { title = s.name, text = s.text, icon = "lock" }
			end
		end
	end }
