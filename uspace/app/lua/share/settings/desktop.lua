-- Settings: background, dock and top bar

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

local C = ui.colors
local COLORS = { "#1c2b40", "#23352d", "#3a2436", "#40301f", "#2b2b30",
	"#7d93ad", "#c9d6e6" }
local USUAL = "/usr/share/wallpaper.jpg"

local pictures = {} -- pictures which were already read

local function picture(path)
	if pictures[path] == nil then
		pictures = {}
		local ok, image = pcall(ui.image, path)
		pictures[path] = ok and image or false
	end
	return pictures[path]
end

local function is_picture(name)
	name = name:lower()
	return name:find("%.png$") or name:find("%.jpe?g$") or name:find("%.bmp$")
end

-- Pictures in disks and their folders
local function find_pictures()
	local found = {}
	local function look(dir, deep)
		for _, f in ipairs(ui.list_dir(dir) or {}) do
			if #found >= 100 then return end
			if is_picture(f.name) then
				found[#found + 1] = { dir = dir, name = f.name }
			elseif f.dir and deep > 0 then
				look(dir .. "/" .. f.name, deep - 1)
			end
		end
	end
	look("/vol", 2)
	return found
end

local pictures_page = { name = "Pictures", unlisted = true, build = function(p)
	local now = settings.get("desktop.background")
	local list = find_pictures()
	p:group(nil, #list == 0 and "There are no pictures on disks." or
		"Pictures on disks and in their folders.")
	for _, f in ipairs(list) do
		local path = f.dir .. "/" .. f.name
		p:option { title = f.name, text = f.dir, icon = "image",
			selected = path == now, on_click = function()
				try(settings.set("desktop.background", path))
			end }
	end
end }

-- The desktop in small
local function draw_desktop(g, x, y, w, h)
	local back = settings.get("desktop.background") or ""
	local color = back:match("^#(%x%x%x%x%x%x)$")
	local image = not color and (back ~= "" and picture(back) or picture(USUAL))
	if image then
		g:image(image, x, y, w, h)
	else
		g:rect(x, y, w, h, tonumber(color or "1c2b40", 16))
	end
	g:rect(x, y, w, 8, C.panel)
	local size = ({ small = 9, medium = 13, large = 17 })
		[settings.get("desktop.dock_size")] or 13
	local dx = settings.get("desktop.dock_position") == "right" and
		x + w - size - 5 or x
	g:rect(dx, y + 8, size + 5, h - 8, C.panel)
	for i = 0, 4 do
		g:box(dx + 4, y + 14 + i * (size + 1), size - 3, size - 3, 2,
			i == 0 and C.accent or C.dim)
	end
	g:frame(x, y, w, h, 3, C.border)
end

return { name = "Desktop", icon = "desktop", live = true,
	keywords = "wallpaper background picture dock taskbar clock panel top bar",
	build = function(p)
		p:group("Background")
		p:custom { title = "Preview", height = 176, draw = function(g, w)
			draw_desktop(g, (w - 240) // 2, 13, 240, 150)
		end }
		local now = settings.get("desktop.background")
		p:option { title = "Usual picture", icon = "image", selected = now == "",
			on_click = function()
				try(settings.set("desktop.background", ""))
			end }
		p:link { title = "Choose a picture", icon = "folder",
			value = now and not now:find("^#") and now:match("[^/]*$") or "",
			page = pictures_page }
		p:custom { title = "Colors", height = 58, draw = function(g, w)
			local step = w // #COLORS
			for i, color in ipairs(COLORS) do
				local x = (i - 1) * step + step // 2
				g:circle(x, 28, 14, tonumber(color:sub(2), 16))
				g:circle(x, 28, color == now and 18 or 14, color == now and
					C.accent or C.button_border, color == now and 2 or 1)
			end
		end, on_press = function(x, _, w)
			local color = COLORS[x // (w // #COLORS) + 1]
			if color then try(settings.set("desktop.background", color)) end
		end }

		p:group("Dock")
		p:setting("desktop.dock_position")
		p:setting("desktop.dock_size")
		p:setting("desktop.dock_labels")

		p:group("Clock")
		p:setting("desktop.clock_format")
		p:setting("desktop.clock_date")
		p:setting("desktop.clock_seconds")
	end }
