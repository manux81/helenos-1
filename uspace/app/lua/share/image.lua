-- Processing of pictures, described in /usr/share/lua/image.txt
--
-- Filters are in the library imagefx, this module only adds what is easier in
-- Lua: descriptions as tables and pictures which follow changes.

local fx = require "helenos.imagefx"
local json = require "json"

local image = {
	open = fx.open,
	start_open = fx.start_open,
	opened = fx.opened,
	from = fx.from,
	histogram = fx.count,
	opaque = fx.opaque,
	describe = fx.describe
}

-- Endings of files which can be opened and saved
image.open_types = { "png", "jpg", "jpeg", "bmp", "gif", "tif", "tiff", "tga" }
image.save_types = { "png", "jpg", "jpeg", "bmp", "tif", "tiff" }

-- Descriptions of all filters, or of one filter or a category
function image.filters(what)
	return json.decode(fx.describe(what))
end

-- Empty list of filters, or one from text made by pipeline:text()
function image.pipeline(text)
	local pipeline = fx.pipeline()
	if text then
		local ok, message = pipeline:parse(text)
		if not ok then return nil, message end
	end
	return pipeline
end

-- Pictures for a window ------------------------------------------------------

-- How long an old request can hold the new one, when nothing else was shown
local PATIENCE = 0.4

local View = {}
View.__index = View

-- Computes pictures in the background. Function ready(picture, request, time)
-- is called with each of them, or with nil and a message.
function image.view(ready)
	return setmetatable({ ready = ready, shown = 0 }, View)
end

function View:start()
	local next = self.next
	self.next = nil
	self.request = next.request
	self.began = require("ui").time()
	self.job, self.problem = next.image:start_render(next.request)
	if not self.job then self.ready(nil, self.problem) end
end

function View:poll()
	local now = require("ui").time()
	local news = false
	if self.job and self.job:done() then
		local job, request = self.job, self.request
		self.job = nil
		local picture, message = job:result()
		if picture then
			self.shown, news = now, true
			self.ready(picture, request, now - self.began)
		elseif not self.next then
			news = true
			self.ready(nil, message)
		end
	elseif self.job and self.next and now - self.shown < PATIENCE then
		-- What is being computed is already old. It is finished only if
		-- nothing has been shown for some time.
		self.job:cancel()
	end
	if not self.job and self.next then self:start() end
	if not self.job and self.timer then
		self.timer:stop()
		self.timer = nil
	end
	-- The window is drawn again only if there is something new
	return news
end

-- Ask for a picture, see image:render(). Only the last request is important.
function View:show(img, request)
	self.next = { image = img, request = request or {} }
	if not self.job then self:start() end
	if not self.timer then
		self.timer = require("ui").timer(0.02, function()
			return self:poll()
		end)
		self.timer.quiet = true
	end
end

function View:busy()
	return self.job ~= nil
end

function View:stop()
	self.next = nil
	if self.job then self.job:cancel() end
end

return image
