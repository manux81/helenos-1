-- Print a file, started by the file manager

local ui = require "ui"
local print = require "helenos.print"

local path = arg[1]
local name = path:match("([^/]+)$") or path

local function fail(message)
	ui.message("Print", message)
	os.exit(1)
end

local file, message = io.open(path, "rb")
if not file then fail(message) end
local start = file:read(5)
file:close()

if start ~= "%PDF-" then
	local ok
	ok, message = print.preview_file(path)
	if ok == nil then fail(message) end
	return
end

-- A PDF file is sent as it is, there is nothing to show before
local printers
printers, message = print.printers()
if not printers then fail(message) end
for _, p in ipairs(printers) do
	if p.default then
		if ui.ask("Print", "Print " .. name .. " on " .. p.name .. "?") then
			local id
			id, message = print.file(path)
			if not id then fail(message) end
		end
		return
	end
end
fail("There is no default printer. Add one in the application Printers.")
