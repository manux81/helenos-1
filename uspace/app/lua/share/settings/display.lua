-- Settings: screen and seats

local ui = require "ui"
local desktop = require "helenos.desktop"
local settings = require "helenos.settings"

return { name = "Display", icon = "screen",
	keywords = "resolution monitor screens seats",
	build = function(p)
		local about = settings.about()
		p:group("Screen")
		p:info { title = "Resolution", value = about.width and
			about.width .. " x " .. about.height or "Not known",
			text = "It is chosen by the boot loader or the graphics card" }

		p:group("Seats", "More people can use one computer, each with an own " ..
			"keyboard and mouse.")
		p:link { title = "Configure Seats", icon = "person",
			text = "Which keyboards and mice belong together",
			on_click = function() desktop.run("/app/display-cfg") end }
	end }
