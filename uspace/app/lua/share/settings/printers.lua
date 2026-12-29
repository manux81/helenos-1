-- Settings: printers

local ui = require "ui"
local print = require "helenos.print"
local try = require("settings.view").try

return { name = "Printers", icon = "print", live = true,
	keywords = "print paper jobs queue",
	build = function(p)
		local list, message = print.printers()
		p:group("Default Printer")
		if not list then
			p:info { title = "The print service does not answer",
				text = message }
		end
		local count = 0
		for _, printer in ipairs(list or {}) do
			if not printer.found then
				count = count + 1
				p:option { title = printer.name, icon = "print",
					text = printer.state_text, selected = printer.default,
					on_click = function()
						try(print.set_default(printer.id))
					end }
			end
		end
		if list and count == 0 then
			p:info { title = "There are no printers yet" }
		end

		p:group()
		local jobs = 0
		for _, job in ipairs(list and print.jobs() or {}) do
			if job.active then jobs = jobs + 1 end
		end
		p:link { title = "Printers and Jobs", icon = "list",
			text = "Find, add and remove printers, print a test page",
			value = jobs > 0 and jobs .. " in the queue" or "",
			on_click = function()
				ui.run_program("/app/lua -g /usr/share/lua/printers.lua")
			end }
	end }
