-- Asks the user if a program can read the screen. It is a program of the system,
-- so that the other one cannot answer itself.

local ui = require "ui"
local screen = require "helenos.screen"

-- The user allows something here, other programs must not do it instead
ui.private()

local path, reason = arg[1], arg[2] or ""
if not path then return end
for _, p in ipairs(screen.list() or {}) do
	if p.path == path then return end
end

local name = path:match("([^/]*)%.lua$") or path
local text = name .. " would like to read the screen. It could see everything " ..
	"in windows of all applications."
if reason ~= "" then text = text .. "\nIts reason: " .. reason end
local ok, message = screen.set(path, ui.ask("Screen", text ..
	"\nYou can change it in Settings, Privacy & Security.", "Allow",
	"Not Now"))
if not ok then ui.message("Screen", "It was not saved.\n" .. message) end
