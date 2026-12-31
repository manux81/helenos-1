-- Web pages in programs: sessions of the web engine and views with pages.
-- Windows use it by win:webview, see web.txt.

local core = require "helenos.web"
local json = require "json"

local web = {}

local Session = {}
Session.__index = Session
local View = {}
View.__index = View

-- Keys of the module ui and what the engine calls them
local keys = {
	enter = 1, tab = 2, back_tab = 3, escape = 4, backspace = 5, delete = 6,
	left = 7, right = 8, up = 9, down = 10, home = 11, ["end"] = 12,
	pageup = 13, pagedown = 14, page_up = 13, page_down = 14,
	word_left = 15, word_right = 16, top = 17, bottom = 18,
	select_all = 19, copy = 20, cut = 21, undo = 22, redo = 23
}
web.keys = keys

-- Start an engine. Options: network, scripts and block_trackers are true
-- unless they are set to false, popups, files, evaluate and dark are false. Directories profile
-- (for cookies) and downloads can be nil.
function web.session(options)
	local o = {}
	for k, v in pairs(options or {}) do o[k] = v end
	for _, name in ipairs { "network", "scripts", "block_trackers" } do
		if o[name] == nil then o[name] = true end
	end
	local handle, message = core.open(o)
	if not handle then return nil, message end
	return setmetatable({ handle = handle, options = o, views = {} }, Session)
end

function Session:failed()
	return self.handle:failed()
end

-- True if something has changed since the last call
function Session:poll()
	return self.handle:poll()
end

function Session:state()
	local text, message = self.handle:state()
	if not text then return nil, message end
	return json.decode(text)
end

local function wrap(session, handle)
	local view = setmetatable({ handle = handle, session = session }, View)
	session.views[handle:id()] = view
	return view
end

function Session:view(width, height)
	local handle, message = self.handle:create(width or 1024, height or 768)
	if not handle then return nil, message end
	return wrap(self, handle)
end

-- Take a view that was opened by a page
function Session:adopt(id)
	local handle, message = self.handle:adopt(id)
	if not handle then return nil, message end
	return wrap(self, handle)
end

function Session:close()
	for _, view in pairs(self.views) do view:close() end
	self.handle:close()
end

function Session:cancel_download(id)
	local _, view = next(self.views)
	return view and view:action("cancel_download", id)
end

-- One view with its own session, for programs that need nothing else
function web.create_view(options)
	local session, message = web.session(options)
	if not session then return nil, message end
	return session:view(options and options.width, options and options.height)
end

function View:id()
	return self.handle:id()
end

function View:close()
	if self.closed then return end
	self.closed = true
	self.session.views[self:id()] = nil
	self.handle:close()
end

function View:action(name, x, y, flags, text)
	return self.handle:action(name, x, y, flags, text)
end

function View:get(name, x, y, text)
	return self.handle:get(name, x, y, text)
end

function View:get_json(name, x, y)
	local text, message = self.handle:get(name, x, y)
	if not text then return nil, message end
	return json.decode(text)
end

function View:load(url) return self:action("navigate", 0, 0, 0, url) end
function View:load_html(html) return self:action("load", 0, 0, 0, html) end
function View:reload(all) return self:action("reload", all and 1 or 0) end
function View:stop() return self:action("stop") end
function View:go_back() return self:action("back") end
function View:go_forward() return self:action("forward") end
function View:resize(width, height) return self.handle:resize(width, height) end
function View:scroll(x, y) return self:action("scroll", x, y) end
function View:scroll_to(x, y) return self:action("scroll_to", x, y) end
function View:zoom(percent) return self:action("zoom", percent) end
function View:draw() return self.handle:draw() end
function View:press(key) return self:action("press", keys[key] or 0) end
function View:write(text) return self:action("write", 0, 0, 0, text) end
function View:paste(text) return self:action("paste", 0, 0, 0, text) end
function View:click(number) return self:action("click", number) end
function View:fill(number, text)
	return self:action("fill", number, 0, 0, text)
end
function View:find(text, back, exact)
	return self:action("find", back and 1 or 0, exact and 1 or 0, 0, text or "")
end
function View:export_pdf(path) return self:action("export", 0, 0, 0, path) end
function View:state() return self:get_json("state") end
function View:get_text() return self:get("text") end
function View:get_html() return self:get("dom") end
function View:get_source() return self:get("source") end
function View:get_selection() return self:get("selection") end
function View:get_accessibility_tree() return self:get_json("tree") end
function View:get_elements() return self:get_json("elements") end
function View:get_console() return self:get_json("console") end
function View:get_network() return self:get_json("network") end
function View:get_performance() return self:get_json("performance") end
function View:context(x, y) return self:get_json("context", x, y) end
function View:evaluate(script) return self:get("value", 0, 0, script) end

-- Wait until the page is loaded, only for programs without windows
function View:wait(seconds)
	local steps = (seconds or 30) * 20
	for i = 1, steps do
		core.sleep(0.05)
		local state, message = self:state()
		if not state then return nil, message end
		-- Loading does not start at once
		if i > 4 and not state.loading then return state end
	end
	return nil, "the page is still loading"
end

return web
