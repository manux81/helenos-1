-- Settings: volume and sound cards

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

local SAMPLE = "/demo.wav"

return { name = "Sound", icon = "sound",
	keywords = "volume audio loudness speakers mixer",
	build = function(p)
		local sound, message = settings.sound()
		if not sound or #sound.devices == 0 then
			p:group()
			p:info { title = "There is no sound card",
				text = message or "The system has found no device which can " ..
					"play sounds" }
			return
		end
		p:group("Volume")
		p:setting("sound.volume")
		local file = io.open(SAMPLE)
		if file then
			file:close()
			p:button { title = "Try it", button = "Play", on_click = function()
				ui.run_program("/app/wavplay " .. SAMPLE)
			end }
		end

		if #sound.levels > 0 then p:group("Mixer") end
		for _, l in ipairs(sound.levels) do
			p:slider { title = l.name, value = l.level, min = 0,
				max = math.max(l.max, 1), on_change = function(value)
					return try(settings.set_level(l.device, l.item, value))
				end }
		end

		p:group("Devices")
		for _, name in ipairs(sound.devices) do
			p:info { title = name, icon = "sound" }
		end
	end }
