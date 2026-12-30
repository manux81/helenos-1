-- Asks the user if an application can start with the desktop. It is a program
-- of the system, so that the application cannot answer itself.

local ui = require "ui"
local desktop = require "helenos.desktop"

-- The user allows something here, other programs must not do it instead
ui.private()

local entry
for _, e in ipairs(desktop.startup_list() or {}) do
	if e.path == arg[1] then entry = e end
end
if not entry or not entry.requested then return end

local name = entry.name ~= "" and entry.name or
	entry.path:match("([^/]*)%.lua$") or entry.path
local text = name .. " would like to start every time with the desktop" ..
	(entry.mode == "widget" and " as a widget" or
	entry.mode == "minimized" and ", minimized" or "") ..
	(entry.delay > 0 and ", after " .. entry.delay .. " seconds" or "") .. "."
if entry.reason ~= "" then
	text = text .. "\nIts reason: " .. entry.reason
end
entry.enabled = ui.ask("Startup", text ..
	"\nYou can change it in Settings.", "Allow", "Not Now")
entry.requested = false
local ok, message = desktop.startup_set(entry)
if not ok then ui.message("Startup", "It was not saved.\n" .. message) end
