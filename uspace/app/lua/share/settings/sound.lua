-- Settings: volume and sound cards

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

local MUSIC = "/usr/share/music/demo2.xm"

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
		p:setting("sound.mute")
		p:setting("sound.startup")
		p:button { title = "Try it", button = "Play", on_click = function()
			ui.run_program("/app/lua -g /usr/share/lua/music.lua " .. MUSIC)
		end }

		if #sound.programs > 0 then
			p:group("Programs", "What plays now")
		end
		for _, l in ipairs(sound.programs) do
			p:slider { title = l.name:match("([^/:]+)/*$") or l.name,
				value = l.volume,
				min = 0, max = 100, on_change = function(value)
					return try(settings.set_program_volume(l.name, value,
						false))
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
