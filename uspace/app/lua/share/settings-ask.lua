-- Asks the user if a program can change a setting. It is a program of the system,
-- so that the other one cannot answer itself.

local ui = require "ui"
local settings = require "helenos.settings"

-- The user allows something here, other programs must not do it instead
ui.private()

local ok, setting = pcall(settings.describe, arg[1])
local value = ok and settings.parse(arg[1], arg[2] or "")
if value == nil then return end

local name = tostring(arg[2])
for _, choice in ipairs(setting.choices or {}) do
	if choice.value == value then name = choice.name end
end
if name == "" then name = "the usual value" end
if ui.ask("Settings", "A program would like to change " .. setting.name ..
    " to " .. name .. ".\n" .. setting.text .. ".", "Allow", "Not Now") then
	local done, message = settings.set(arg[1], value)
	if not done then
		ui.message("Settings", "It was not possible.\n" .. message)
	end
end
