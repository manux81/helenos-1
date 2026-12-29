-- Settings: mouse

return { name = "Mouse", icon = "mouse", live = true,
	keywords = "pointer touchpad speed scrolling buttons",
	build = function(p)
		p:group("Buttons")
		p:setting("mouse.left_handed")
		p:group("Pointer", "Tablets and mice of most virtual machines say where " ..
			"the pointer is, the speed does not change them.")
		p:setting("mouse.speed")
		p:group("Wheel")
		p:setting("mouse.natural_scroll")
	end }
