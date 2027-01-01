-- Filters: a photo with three sliders which can be saved

local ui = require "ui"
local image = require "image"

local win = ui.window { title = "Filters", width = 640, height = 520,
	resizable = true, icon = "image" }
local photo, picture
local message = "Open a picture"

local view = image.view(function(result, _, problem)
	picture = result or picture
	if not result then message = problem end
end)

local canvas = win:canvas { x = 14, y = 14, w = -14, h = -118,
	own_colors = true }

function canvas.on_draw(g, w, h)
	if not picture then
		g:text(20, 20, message, ui.colors.dim)
		return
	end
	local pw, ph = picture:size()
	g:image(picture, (w - pw) // 2, (h - ph) // 2)
end

local sliders = {}

local function result()
	return photo:exposure(sliders.exposure.value)
		:saturation(sliders.saturation.value)
		:gaussian_blur(sliders.blur.value)
end

local function update()
	if not photo then return end
	local _, _, w, h = canvas:place()
	view:show(result(), { width = w, height = h })
end

for i, s in ipairs { { "exposure", "Exposure", -3, 3, 0 },
	{ "saturation", "Saturation", 0, 3, 1 }, { "blur", "Blur", 0, 20, 0 } } do
	local x = 14 + (i - 1) * 200
	win:label { x = x, y = -106, text = s[2] }
	sliders[s[1]] = win:slider { x = x, y = -84, w = 180, min = s[3],
		max = s[4], value = s[5], on_change = update }
end

win:button { x = 14, y = -44, w = 100, text = "Open...", icon = "open",
	on_click = function()
		local path = ui.open_file("Open", image.open_types,
			ui.pictures_dir())
		if not path then return end
		local img, problem = image.open(path)
		if not img then return ui.message("Open", problem) end
		photo = img
		update()
	end }

win:button { x = -114, y = -44, w = -14, text = "Save...", icon = "save",
	primary = true, on_click = function()
		if not photo then return end
		local path = ui.save_file("Save (PNG, JPEG, BMP or TIFF)",
			(ui.pictures_dir() or "/tmp") .. "/filtered.png", image.save_types)
		if not path then return end
		local ok, problem = result():save(path)
		if not ok then ui.message("Save", problem) end
	end }

win.on_resize = update
ui.run()
