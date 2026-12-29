-- Settings: keyboard

return { name = "Keyboard", icon = "keyboard", live = true,
	keywords = "layout language keys typing",
	build = function(p)
		p:group("Input")
		p:setting("keyboard.layout")
	end }
