-- Browser: pages are shown by the web engine in another process

local ui = require "ui"
local web = require "web"
local colors = ui.colors

local SEARCH = "https://html.duckduckgo.com/html/?q="
local TABS, BAR = 38, 44
local ZOOMS = { 50, 67, 80, 90, 100, 110, 125, 150, 175, 200, 250, 300 }

local win = ui.window { title = "Browser", width = 1120, height = 740,
	resizable = true, icon = "network" }

local bookmarks = ui.load("bookmarks", {})
local history = ui.load("history", {})
local downloads_dir = ui.list_dir("/vol/DATA") and
	"/vol/DATA/Downloads" or "/tmp/Downloads"

local options = ui.load("options", { scripts = true, block_trackers = true })

local tabs, current = {}, nil
local sessions = {}
local address, find_field
local finding = false
local closed = {}
local add_tab, show_tab, update, navigate, show_text

-- Engines ------------------------------------------------------------------

-- There is one engine for the web, one for private tabs, which forgets
-- everything, and one for files, so that no web page can read files.
local function get_session(kind)
	local session = sessions[kind]
	if session and not session:failed() then return session end
	local message
	session, message = web.session {
		network = true, scripts = options.scripts,
		block_trackers = options.block_trackers, evaluate = true, popups = true,
		files = kind == "files",
		profile = kind == "web" and ui.data_dir() or nil,
		downloads = downloads_dir
	}
	if not session then
		ui.message("Browser", "The web engine cannot start: " ..
			tostring(message))
		return nil
	end
	sessions[kind] = session
	session.kind = kind
	session.downloads = {}

	-- Tabs opened by pages and downloads
	function session.on_change()
		local state = session:state()
		if not state then return end
		local known = {}
		for _, t in ipairs(tabs) do
			if t.view.session == session and t.view.view then
				known[t.view.view:id()] = t
			end
		end
		for _, v in ipairs(state.views) do
			if v.opener ~= 0 and not known[v.id] and
			    not session.views[v.id] then
				add_tab(nil, { kind = kind, adopt = v.id,
					background = not v.foreground })
			end
		end
		for _, d in ipairs(state.downloads) do
			local old = session.downloads[d.id]
			if old and old.status == "running" and d.status ~= "running" then
				session.finished = d
				session.finished_at = ui.time()
			end
			session.downloads[d.id] = d
		end
	end
	return session
end

-- Pages of the browser itself ------------------------------------------------

local function escape(text)
	return (tostring(text):gsub("[&<>\"]", { ["&"] = "&amp;",
		["<"] = "&lt;", [">"] = "&gt;", ["\""] = "&quot;" }))
end

local function hex(color)
	if type(color) == "number" then
		return string.format("#%06x", color & 0xffffff)
	end
	return tostring(color):sub(1, 7)
end

local function page(title, body)
	return "<!DOCTYPE html><html><head><title>" .. escape(title) ..
		"</title><style>body{background:" .. hex(colors.face) .. ";color:" ..
		hex(colors.text) .. ";font-family:sans-serif;margin:48px auto;" ..
		"max-width:760px}h1{font-size:26px;font-weight:normal}" ..
		"h2{font-size:15px;color:" .. hex(colors.dim) ..
		";font-weight:normal;margin-top:36px;border-bottom:1px solid " ..
		hex(colors.line) .. ";padding-bottom:6px}a{color:" ..
		hex(colors.accent) .. ";text-decoration:none}p{margin:9px 0}" ..
		"small{color:" .. hex(colors.dim) .. "}</style></head><body>" ..
		body .. "</body></html>"
end

local function links(list, count)
	local out = {}
	for i = 1, math.min(#list, count) do
		local e = list[i]
		out[#out + 1] = string.format("<p><a href=\"%s\">%s</a> " ..
			"<small>%s</small></p>", escape(e.url),
			escape(e.title ~= "" and e.title or e.url),
			escape(e.url:match("^%w+://([^/]+)") or ""))
	end
	return table.concat(out)
end

local function start_page(private)
	if private then
		return page("Private Tab", "<h1>Private tab</h1><p>Pages opened " ..
			"here are not added to the history and their cookies are " ..
			"forgotten when the last private tab is closed.</p><p><small>" ..
			"Servers and the network still see the visits. Downloaded " ..
			"files stay on the disk.</small></p>")
	end
	local body = "<h1>Browser</h1>"
	if #bookmarks > 0 then
		body = body .. "<h2>Bookmarks</h2>" .. links(bookmarks, 24)
	end
	if #history > 0 then
		body = body .. "<h2>Recent</h2>" .. links(history, 12)
	end
	if #bookmarks + #history == 0 then
		body = body .. "<p>Write an address or words to search above.</p>"
	end
	return page("New Tab", body)
end

-- Tabs -----------------------------------------------------------------------

local function resolve(text)
	text = text:match("^%s*(.-)%s*$")
	if text == "" then return nil end
	if text:sub(1, 1) == "/" then
		local path = text:gsub("[^%w/._~-]", function(c)
			return string.format("%%%02X", c:byte())
		end)
		return "file://" .. path
	end
	if text:find("^%a[%w+.-]*://") or text:find("^about:") then return text end
	if not text:find("%s") and (text:find("^[%w-]+%.[%w.-]*%w[:/?]?") or
	    text:find("^localhost") or text:find("^%[")) then
		return "https://" .. text
	end
	local words = text:gsub("[^%w._~-]", function(c)
		return string.format("%%%02X", c:byte())
	end)
	return SEARCH .. words
end

local function make_view(tab)
	local session = get_session(tab.kind)
	if not session then return false end
	local view = win:webview { x = 0, y = TABS + BAR, w = 0, h = 0,
		session = session, adopt = tab.adopt, hidden = tab ~= current }
	tab.adopt = nil
	tab.view = view

	function view.on_change(_, state)
		-- Pages made by the browser have no address
		tab.internal = state.url == "data:" or state.url == ""
		if state.url ~= tab.seen and not tab.internal and
		    not state.loading then
			tab.seen = state.url
			if tab.kind == "web" and state.url:find("^https?:") then
				for i, h in ipairs(history) do
					if h.url == state.url then
						table.remove(history, i)
						break
					end
				end
				table.insert(history, 1, { url = state.url,
					title = state.title, time = os.time() })
				while #history > 500 do table.remove(history) end
				ui.save("history", history)
			end
		end
		if not tab.internal then tab.url = state.url end
		if tab == current then update() end
	end

	function view.on_fail()
		tab.crashed = true
		update()
	end

	function view.on_overlay(g, w, h)
		local session, state = view.session, view.state
		local text = state.status or ""
		if session.finished and ui.time() - session.finished_at < 6 then
			local d = session.finished
			text = d.status == "done" and "Downloaded " .. d.name or
				"Not downloaded: " .. d.name .. ", " ..
				(d.error or d.status)
		elseif not state.loading and (text == "Done" or text == "" or
		    text:find("^Done")) then
			return
		end
		local tw = math.min(ui.text_width(text, 12), w // 2)
		g:box(6, h - 26, tw + 16, 20, 6, colors.raised)
		g:frame(6, h - 26, tw + 16, 20, 6, colors.border)
		g:text(14, h - 24, text, colors.dim, 12, nil, tw)
	end

	function view.on_menu(_, x, y)
		tab:menu(x, y)
	end
	return true
end

local Tab = {}
Tab.__index = Tab

function Tab:title()
	local t = self.view and self.view.state.title
	if self.crashed then return "Stopped" end
	if t and t ~= "" then return t end
	return self.internal ~= false and "New Tab" or self.url or "New Tab"
end

local function save_dialog(name)
	local safe = name:gsub("[/\\:*?\"<>|%c]", "_"):sub(1, 60)
	return ui.save_file("Save as PDF", (ui.documents_dir() or "/tmp") .. "/" ..
		(safe ~= "" and safe or "page") .. ".pdf", { "pdf" })
end

function Tab:menu(x, y)
	local v = self.view.view
	local c = v and v:context(x, y)
	if not c then return end
	local items = {}
	local function add(text, icon, func, off)
		items[#items + 1] = { text = text, icon = icon, off = off,
			on_click = func }
	end
	if c.link then
		add("Open Link in New Tab", "new", function()
			add_tab(c.link, { kind = self.kind, background = true })
		end)
		add("Open Link in Private Tab", "lock", function()
			add_tab(c.link, { kind = "private" })
		end)
		add("Copy Link", "copy", function() ui.clipboard(c.link) end)
		items[#items + 1] = false
	end
	if c.image then
		add("Open Picture in New Tab", "image", function()
			add_tab(c.image, { kind = self.kind })
		end)
		add("Copy Address of Picture", "copy", function()
			ui.clipboard(c.image)
		end)
		items[#items + 1] = false
	end
	if c.can_copy then
		add("Copy", "copy", function() v:press("copy") end)
	end
	if c.field then
		if c.can_copy then
			add("Cut", "cut", function() v:press("cut") end)
		end
		add("Paste", "paste", function() v:paste(ui.clipboard() or "") end)
		add("Select All", nil, function() v:press("select_all") end)
	end
	if c.can_copy or c.field then items[#items + 1] = false end
	add("Back", "back", function() v:go_back() end, not self.view.state.back)
	add("Forward", "forward", function() v:go_forward() end,
		not self.view.state.forward)
	add("Reload", "refresh", function() navigate("reload") end)
	items[#items + 1] = false
	add("Page Source", "code", function() show_text("source") end)
	win:popup(items, x, y + TABS + BAR)
end

function add_tab(url, options)
	options = options or {}
	local kind = options.kind or "web"
	if url and url:find("^file:") then
		kind = "files"
	elseif kind == "files" and url and not url:find("^file:") then
		kind = "web"
	end
	local tab = setmetatable({ kind = kind, adopt = options.adopt,
		internal = not url and not options.adopt }, Tab)
	local at = #tabs + 1
	for i, t in ipairs(tabs) do
		if t == current then at = i + 1 end
	end
	if not make_view(tab) then return nil end
	table.insert(tabs, at, tab)
	if url then
		tab.url = url
		tab.view:load(url)
	elseif tab.internal then
		tab.view:load_html(start_page(kind == "private"))
	end
	if not options.background or not current then
		show_tab(tab)
		if tab.internal then
			address.text = ""
			win:set_focus(address)
		else
			win:set_focus(tab.view)
		end
	end
	return tab
end

function show_tab(tab)
	if current and current.view then current.view.hidden = true end
	current = tab
	tab.view.hidden = false
	win:set_focus(tab.view)
	address.edited = false
	update()
end

local function close_tab(tab)
	for i, t in ipairs(tabs) do
		if t == tab then
			table.remove(tabs, i)
			if tab.url and tab.kind ~= "private" then
				closed[#closed + 1] = tab.url
			end
			tab.view:remove()
			if tab == current then
				current = nil
				local next_tab = tabs[i] or tabs[i - 1]
				if next_tab then show_tab(next_tab) end
			end
			break
		end
	end
	-- Forget what private tabs have left
	if tab.kind == "private" and sessions.private then
		local used = false
		for _, t in ipairs(tabs) do
			used = used or t.kind == "private"
		end
		if not used then
			sessions.private:close()
			sessions.private = nil
		end
	end
	if #tabs == 0 then win:close() end
end

-- Go to an address or do what the toolbar does
function navigate(where)
	local tab = current
	if not tab then return end
	if tab.crashed or tab.view.failed then
		local url = (where == "reload" or where == "stop") and tab.url or
			resolve(where)
		tab.view:remove()
		tab.crashed = false
		if make_view(tab) then
			show_tab(tab)
			if url then tab.view:load(url) end
		end
		return
	end
	local v = tab.view.view
	if where == "reload" then
		if tab.internal then
			tab.view:load_html(start_page(tab.kind == "private"))
		else
			v.handle:post("reload", 1)
		end
		return
	end
	local url = resolve(where)
	if not url then return end
	-- Files have another engine than the web
	local kind = url:find("^file:") and "files" or
		tab.kind == "files" and "web" or tab.kind
	if kind ~= tab.kind then
		tab.view:remove()
		tab.kind = kind
		if not make_view(tab) then return end
		show_tab(tab)
	end
	tab.url = url
	local ok, message = tab.view:load(url)
	if not ok then
		tab.view:load_html(page("Not Opened", "<h1>The page cannot be " ..
			"opened</h1><p>" .. escape(url) .. "</p><p><small>" ..
			escape(message or "") .. "</small></p>"))
	end
	win:set_focus(tab.view)
end

-- Strip with tabs ------------------------------------------------------------

local strip = win:canvas { x = 0, y = 0, w = 0, h = TABS }
local over

local function tab_width(w)
	return math.min((w - 46) // math.max(#tabs, 1), 220)
end

function strip.on_draw(g, w, h)
	local tw = tab_width(w)
	g:rect(0, 0, w, h, colors.face)
	for i, tab in ipairs(tabs) do
		local x = 8 + (i - 1) * tw
		local active = tab == current
		if active or over == i then
			g:box(x, 5, tw - 4, h - 5, 7, active and colors.raised or
				colors.stripe)
		end
		local tx = x + 10
		if tab.kind == "private" then
			g:icon("lock", tx, 13, 14, colors.accent)
			tx = tx + 19
		elseif tab.kind == "files" then
			g:icon("folder", tx, 13, 14, colors.dim)
			tx = tx + 19
		elseif tab.view.state.loading then
			g:circle(tx + 5, 20, 4, colors.accent)
			tx = tx + 16
		end
		g:text(tx, 11, tab:title(), active and colors.text or colors.dim,
			13, nil, math.max(x + tw - 28 - tx, 1))
		if active or over == i then
			g:icon("close", x + tw - 25, 13, 14, colors.dim)
		end
	end
	g:icon("new", 12 + #tabs * tw, 11, 18, colors.dim)
end

function strip.on_mouse(e)
	local w = win:size()
	local tw = tab_width(w)
	local i = (e.x - 8) // tw + 1
	local before = over
	over = e.kind ~= "leave" and e.x >= 8 and tabs[i] and i or nil
	if e.kind == "down" then
		if tabs[i] and e.x >= 8 then
			if e.middle or e.left and e.x > 8 + i * tw - 30 then
				close_tab(tabs[i])
			elseif e.left then
				show_tab(tabs[i])
			end
		elseif e.left and e.x < 8 + #tabs * tw + 34 then
			add_tab()
		end
	elseif over == before then
		return false
	end
end

-- Toolbar --------------------------------------------------------------------

local bar = win:canvas { x = 0, y = TABS, w = 0, h = BAR }
function bar.on_draw(g, w, h)
	g:rect(0, 0, w, h, colors.raised)
	g:line(0, h - 0.5, w, h - 0.5, colors.line, 1)
end

local back = win:button { x = 8, y = TABS + 7, w = 32, icon = "back", text = "",
	name = "Back", on_click = function() current.view.view.handle:post("back") end }
local forward = win:button { x = 44, y = TABS + 7, w = 32, icon = "forward",
	text = "", name = "Forward",
	on_click = function() current.view.view.handle:post("forward") end }
local reload = win:button { x = 80, y = TABS + 7, w = 32, icon = "refresh",
	text = "", name = "Reload", on_click = function()
		if current.view.state.loading and not current.crashed then
			current.view.view.handle:post("stop")
		else
			navigate("reload")
		end
	end }
address = win:field { x = 120, y = TABS + 6, w = -92, name = "Address",
	hint = "Address or search", on_enter = function(_, text)
		address.edited = false
		navigate(text)
	end, on_change = function() address.edited = true end }
-- A click selects the whole address, so that writing replaces it
do
	local field = getmetatable(address)
	function address:mouse(e)
		local fresh = e.kind == "down" and not self:focused()
		field.mouse(self, e)
		if fresh and e.left then self.whole = true end
		if e.kind == "drag" and self:selection() then self.whole = false end
		if (e.kind == "up" or e.kind == "click") and self.whole then
			self.whole = false
			self:select_all()
		end
	end
end
local star = win:button { x = -84, y = TABS + 7, w = 34, icon = "bookmark",
	text = "", name = "Bookmark" }
local more = win:button { x = -44, y = TABS + 7, w = 34, icon = "list", text = "",
	name = "Menu" }

local function bookmark_index(url)
	for i, b in ipairs(bookmarks) do
		if b.url == url then return i end
	end
	return nil
end

local function toggle_bookmark()
	if not current or not current.url or current.internal then return end
	local i = bookmark_index(current.url)
	if i then
		table.remove(bookmarks, i)
	else
		table.insert(bookmarks, { url = current.url,
			title = current:title() })
	end
	ui.save("bookmarks", bookmarks)
	update()
end
star.on_click = toggle_bookmark

-- Find in page ---------------------------------------------------------------

local find_label, find_close

local function search(back_way)
	if current.view.view then
		current.view.view.handle:post("find", back_way and 1 or 0, 0, 0,
			find_field.text)
	end
end

local function show_find(show)
	finding = show
	for _, c in ipairs { find_field, find_label, find_close } do
		c.hidden = not show
	end
	for _, t in ipairs(tabs) do t.view.h = show and -44 or 0 end
	if show then
		win:set_focus(find_field)
	elseif current then
		current.view.view:find("")
		win:set_focus(current.view)
	end
end

find_field = win:field { x = 10, y = -38, w = 300, hint = "Find in page",
	hidden = true, on_enter = function() search(false) end,
	on_change = function() search(false) end }
find_label = win:label { x = 324, y = -32, w = 300, text = "", hidden = true,
	color = colors.dim }
find_close = win:button { x = -44, y = -37, w = 34, icon = "close", text = "",
	name = "Close Find", hidden = true,
	on_click = function() show_find(false) end }

-- Other actions --------------------------------------------------------------

local function zoom(step)
	local now = current.view.state.zoom or 100
	local new = 100
	if step > 0 then
		new = ZOOMS[#ZOOMS]
		for i = #ZOOMS, 1, -1 do
			if ZOOMS[i] > now then new = ZOOMS[i] end
		end
	elseif step < 0 then
		new = ZOOMS[1]
		for _, z in ipairs(ZOOMS) do
			if z < now then new = z end
		end
	end
	current.view.view.handle:post("zoom", new)
end

local function save_pdf()
	local path = save_dialog(current:title())
	if not path or path == "" then return end
	local ok, message = current.view.view:export_pdf(path)
	ui.message("Save as PDF", ok and "Saved to " .. path or
		"It cannot be saved: " .. tostring(message))
end

local function print_page()
	local path = "/tmp/browser-page.pdf"
	local ok, message = current.view.view:export_pdf(path)
	if ok then
		ok, message = require("helenos.preview").open(path)
	end
	if not ok then
		ui.message("Print", "The page cannot be printed: " ..
			tostring(message))
	end
end

-- Requests of the page and what takes its time
local tools

local function show_tools(kind)
	if tools and not tools.closed then
		tools.show(kind)
	else
		tools = require("devtools").open(kind, function()
			return current and current.view
		end, function() navigate("reload") end)
	end
end

-- Tests of pages and of the engine
local function run_tests(what)
	local webtest = require "webtest"
	local url = current and not current.internal and current.url
	if what == "page" and not (url and url:find("^https?:")) then
		ui.message("Test This Page", "Open a page from the web first.")
		return
	end
	webtest.open { what = what, url = url,
		-- The page is tested with its cookies, as the user sees it
		session = what == "page" and current.view.session or nil,
		sites = webtest.sites(bookmarks), scripts = options.scripts,
		block_trackers = options.block_trackers,
		open = function(address) add_tab(address) end }
end

-- Change the list of sites for tests
local function edit_test_sites()
	local webtest = require "webtest"
	local w = ui.window { title = "My Sites for Tests", width = 620,
		height = 420, resizable = true, icon = "list" }
	local editor = w:editor { x = 0, y = 0, w = 0, h = -48,
		text = table.concat(webtest.sites(bookmarks), "\n") }
	w:label { x = 14, y = -32, w = -200, text = "One address on every line",
		color = colors.dim }
	w:button { x = -192, y = -39, w = 86, text = "Cancel",
		on_click = function() w:close() end }
	w:button { x = -98, y = -39, w = 86, text = "Save", primary = true,
		on_click = function()
			local list = {}
			for line in editor:get_text():gmatch("[^\n]+") do
				local url = line:find("%S") and resolve(line)
				if url and url:find("^https?://") then
					list[#list + 1] = url
				end
			end
			webtest.save_sites(list)
			w:close()
		end }
end

local function add_test_site()
	local webtest = require "webtest"
	local url = current and not current.internal and current.url
	if not url or not url:find("^https?:") then
		ui.message("Test", "Open a page from the web first.")
		return
	end
	local list = webtest.sites(bookmarks)
	for _, known in ipairs(list) do
		if known == url then return end
	end
	list[#list + 1] = url
	webtest.save_sites(list)
end

-- Source, messages and elements of the page
function show_text(kind)
	local v = current and current.view.view
	if not v then return end
	local titles = { source = "Page Source", dom = "Document Now",
		console = "Console", elements = "Elements" }
	local w = ui.window { title = titles[kind], width = 780, height = 520,
		resizable = true, icon = "code" }
	local editor = w:editor { x = 0, y = 0, w = 0,
		h = kind == "console" and -46 or 0, readonly = true, numbers = true,
		size = 13, font = "mono" }
	local function fill()
		if kind == "source" then
			editor:set_text(v:get_source() or "")
		elseif kind == "dom" then
			local text = (v:get_html() or ""):gsub("><", ">\n<")
			editor:set_text(text)
		elseif kind == "console" then
			local out = {}
			for _, m in ipairs(v:get_console() or {}) do
				out[#out + 1] = m.level .. "  " .. m.text
			end
			editor:set_text(table.concat(out, "\n"))
		else
			local out = {}
			for _, e in ipairs(v:get_accessibility_tree() or {}) do
				out[#out + 1] = string.format("%-8s %4s  %s%s", e.role,
					e.number and math.tointeger(e.number) or "",
					e.text or e.alt or e.placeholder or e.name or "",
					e.href and "  -> " .. e.href or "")
			end
			editor:set_text(table.concat(out, "\n"))
		end
	end
	fill()
	if kind == "console" then
		w:field { x = 8, y = -39, w = -8, hint = "Script to run in the page",
			on_enter = function(field, text)
				local value, message = v:evaluate(text)
				fill()
				local old = editor:get_text()
				editor:set_text(old .. (old ~= "" and "\n" or "") .. ">  " ..
					text .. "\n=  " .. (value or tostring(message)))
				field.text = ""
			end }
	end
end

local function show_list(title, list, open)
	local w = ui.window { title = title, width = 640, height = 460,
		resizable = true, icon = "list" }
	local items = {}
	for i, e in ipairs(list) do
		items[i] = (e.title and e.title ~= "" and e.title .. "   " or "") ..
			(e.url or e)
	end
	w:list { x = 0, y = 0, w = 0, h = 0, items = items,
		on_open = function(_, i)
			open(list[i])
			w:close()
		end }
end

local function show_history()
	show_list("History", history, function(e) add_tab(e.url) end)
end

local function show_downloads()
	local w = ui.window { title = "Downloads", width = 640, height = 360,
		resizable = true, icon = "save" }
	local rows = {}
	local grid = w:table { x = 0, y = 0, w = 0, h = -48, rows = rows, columns = {
		{ field = "name", title = "File" },
		{ field = "size", title = "Size", width = 150, align = "right" },
		{ field = "status", title = "Status", width = 110 } } }
	local stop = w:button { x = 10, y = -39, text = "Cancel", disabled = true }
	w:label { x = 110, y = -33, w = -10, text = downloads_dir,
		color = colors.dim }
	local function fill()
		for i = #rows, 1, -1 do rows[i] = nil end
		for _, session in pairs(sessions) do
			for _, d in pairs(session.downloads) do
				local size = string.format("%.1f MB", d.size / 1048576)
				if d.total > 0 then
					size = size .. string.format(" of %.1f MB",
						d.total / 1048576)
				end
				rows[#rows + 1] = { name = d.name, size = size,
					status = d.status, id = d.id, session = session }
			end
		end
		table.sort(rows, function(a, b) return a.id > b.id end)
		local row = rows[grid.selected or 0]
		stop.disabled = not row or row.status ~= "running"
	end
	stop.on_click = function()
		local row = rows[grid.selected or 0]
		if row then row.session:cancel_download(row.id) end
	end
	fill()
	local timer = ui.timer(0.5, fill)
	function w.on_close() timer:stop() end
end

-- The picture comes from the sources of NetSurf
local function show_about()
	local w = ui.window { title = "About Browser", width = 440, height = 330,
		icon = "info" }
	local logo = ui.image("/usr/share/websrv/netsurf.png")
	local picture = w:canvas { x = 66, y = 24, w = 308, h = 86 }
	function picture:draw(g)
		if logo then g:image(logo, 0, 0) end
	end
	w:label { x = 24, y = 128, w = -24, text = "Browser", size = 20,
		align = "center" }
	w:label { x = 24, y = 160, w = -24, align = "center",
		text = "The web browser of HelenOS" }
	w:label { x = 24, y = 196, w = -24, align = "center", color = colors.dim,
		text = "Pages are shown by NetSurf 3.13" }
	w:label { x = 24, y = 218, w = -24, align = "center", color = colors.dim,
		text = "with changes for HelenOS, scripts by QuickJS-ng 0.19.0" }
	w:button { x = 24, y = -46, w = 120, text = "Credits",
		on_click = function() w:close() add_tab("about:credits") end }
	w:button { x = 160, y = -46, w = 120, text = "Licence",
		on_click = function() w:close() add_tab("about:licence") end }
	w:button { x = 296, y = -46, w = 120, text = "Details",
		on_click = function() w:close() add_tab("about:welcome") end }
end

local function open_file()
	local path = ui.open_file("Open File", { "html", "htm", "txt", "png",
		"jpg", "jpeg", "gif", "css", "js", "json" })
	if path then add_tab(resolve(path)) end
end

local function reopen()
	local url = table.remove(closed)
	if url then add_tab(url) end
end

local function next_tab(step)
	for i, t in ipairs(tabs) do
		if t == current then
			show_tab(tabs[(i - 1 + step) % #tabs + 1])
			return
		end
	end
end

-- Engines have to be started again to use other options
local function set_option(name)
	options[name] = not options[name]
	ui.save("options", options)
	for _, tab in ipairs(tabs) do tab.view:remove() end
	for _, session in pairs(sessions) do session:close() end
	sessions = {}
	for _, tab in ipairs(tabs) do
		tab.crashed = false
		if make_view(tab) then
			if tab.internal then
				tab.view:load_html(start_page(tab.kind == "private"))
			else
				tab.view:load(tab.url)
			end
		end
	end
	if current then show_tab(current) end
end

local function menus()
	local list = {
		{ text = bookmark_index(current and current.url or "") and
			"Remove Bookmark" or "Add Bookmark", shortcut = "Ctrl-D",
			on_click = toggle_bookmark },
		false }
	for i, b in ipairs(bookmarks) do
		if i > 25 then break end
		list[#list + 1] = { text = b.title:sub(1, 60),
			on_click = function() navigate(b.url) end }
	end
	win:set_menus {
		{ title = "File",
			{ text = "New Tab", icon = "new", shortcut = "Ctrl-T",
				on_click = function() add_tab() end },
			{ text = "New Private Tab", icon = "lock",
				shortcut = "Ctrl-Shift-N",
				on_click = function() add_tab(nil, { kind = "private" }) end },
			{ text = "Open File...", icon = "open", shortcut = "Ctrl-O",
				on_click = open_file },
			false,
			{ text = "Save as PDF...", icon = "save", on_click = save_pdf },
			{ text = "Print...", icon = "print", shortcut = "Ctrl-P",
				on_click = print_page },
			false,
			{ text = "Reopen Closed Tab", shortcut = "Ctrl-Shift-T",
				off = #closed == 0, on_click = reopen },
			{ text = "Close Tab", icon = "close", shortcut = "Ctrl-W",
				on_click = function() close_tab(current) end } },
		{ title = "Edit",
			{ text = "Cut", icon = "cut",
				on_click = function() win:edit("cut") end },
			{ text = "Copy", icon = "copy",
				on_click = function() win:edit("copy") end },
			{ text = "Paste", icon = "paste",
				on_click = function() win:edit("paste") end },
			{ text = "Select All",
				on_click = function() win:edit("select_all") end },
			false,
			{ text = "Find in Page...", shortcut = "Ctrl-F",
				on_click = function() show_find(true) end } },
		{ title = "View",
			{ text = "Reload", icon = "refresh", shortcut = "Ctrl-R",
				on_click = function() navigate("reload") end },
			false,
			{ text = "Zoom In", shortcut = "Ctrl-+",
				on_click = function() zoom(1) end },
			{ text = "Zoom Out", shortcut = "Ctrl--",
				on_click = function() zoom(-1) end },
			{ text = "Actual Size", shortcut = "Ctrl-0",
				on_click = function() zoom(0) end },
			false,
			{ text = "Run Scripts", checked = options.scripts,
				on_click = function() set_option("scripts") end },
			{ text = "Block Trackers", checked = options.block_trackers,
				on_click = function() set_option("block_trackers") end },
			false,
			{ text = "Next Tab", on_click = function() next_tab(1) end },
			{ text = "Previous Tab", on_click = function() next_tab(-1) end } },
		{ title = "History",
			{ text = "Show History", shortcut = "Ctrl-H",
				on_click = show_history },
			{ text = "Downloads", shortcut = "Ctrl-J",
				on_click = show_downloads },
			false,
			{ text = "Clear History...", on_click = function()
				if ui.ask("Clear History", "Remove all visited pages from " ..
				    "the history?") then
					history = {}
					ui.save("history", history)
				end
			end } },
		{ title = "Bookmarks", table.unpack(list) },
		{ title = "Develop",
			{ text = "Page Source", shortcut = "Ctrl-U",
				on_click = function() show_text("source") end },
			{ text = "Document Now", on_click = function()
				show_text("dom") end },
			{ text = "Elements", on_click = function()
				show_text("elements") end },
			{ text = "Console", on_click = function()
				show_text("console") end },
			false,
			{ text = "Network", icon = "list", shortcut = "Ctrl-Shift-E",
				on_click = function() show_tools("network") end },
			{ text = "Performance", icon = "chart",
				shortcut = "Ctrl-Shift-P",
				on_click = function() show_tools("performance") end },
			false,
			{ text = "Test This Page", icon = "chart",
				on_click = function() run_tests("page") end },
			{ text = "Test My Sites",
				on_click = function() run_tests("sites") end },
			{ text = "Add This Page to My Sites", on_click = add_test_site },
			{ text = "Edit My Sites...", on_click = edit_test_sites },
			false,
			{ text = "Public Tests: Acid3, HTML5test, CSS3 Test",
				on_click = function() run_tests("public") end },
			{ text = "Web Platform Tests",
				on_click = function() run_tests("wpt") end },
			{ text = "Engine Checks",
				on_click = function() run_tests("engine") end } },
		{ title = "Help",
			{ text = "Supported Standards", icon = "list",
				on_click = function() add_tab("about:support") end },
			false,
			{ text = "About Browser", icon = "info", on_click = show_about } }
	}
end

more.on_click = function()
	win:popup({
		{ text = "New Tab", icon = "new", on_click = function() add_tab() end },
		{ text = "New Private Tab", icon = "lock", on_click = function()
			add_tab(nil, { kind = "private" }) end },
		false,
		{ text = "History", icon = "list", on_click = show_history },
		{ text = "Downloads", icon = "save", on_click = show_downloads },
		{ text = "Find in Page", on_click = function() show_find(true) end },
		{ text = "Developer Tools", icon = "chart", on_click = function()
			show_tools("network") end },
		false,
		{ text = "Save as PDF...", icon = "save", on_click = save_pdf },
		{ text = "Print...", icon = "print", on_click = print_page },
		false,
		{ text = "About Browser", icon = "info", on_click = show_about }
	}, win:size() - 220, TABS + BAR)
end

local menu_key

function update()
	local tab = current
	if not tab then return end
	local s = tab.view.state
	back.disabled = not s.back or tab.crashed
	forward.disabled = not s.forward or tab.crashed
	reload.icon = s.loading and not tab.crashed and "stop" or "refresh"
	if not address.edited or win.focus ~= address then
		address.text = not tab.internal and (s.url ~= "" and s.url or
			tab.url) or ""
		address.edited = false
	end
	star.disabled = tab.internal
	star.text_color = bookmark_index(tab.url or "") and colors.accent or nil
	find_label.text = finding and find_field.text ~= "" and s.find == 0 and
		"Not found" or ""
	win:set_title(tab:title() .. " - Browser")
	local key = #bookmarks .. "/" .. #closed .. "/" ..
		tostring(bookmark_index(tab.url or "")) .. tostring(options.scripts) ..
		tostring(options.block_trackers)
	if key ~= menu_key then
		menu_key = key
		menus()
	end
end

function win.on_key(e)
	if e.key == "escape" then
		if finding then
			show_find(false)
		elseif current and current.view.state.loading then
			current.view.view.handle:post("stop")
		end
	elseif e.ctrl and e.key == "l" then
		win:set_focus(address)
		address:select_all()
	elseif e.ctrl and e.key == "tab" then
		next_tab(e.shift and -1 or 1)
	elseif e.alt and e.key == "left" then
		current.view.view.handle:post("back")
	elseif e.alt and e.key == "right" then
		current.view.view.handle:post("forward")
	elseif e.key == "f5" then
		navigate("reload")
	end
end

-- What agents and other programs can do
ui.command { name = "open_page", text = "Open a web page in a new tab",
	args = { "address" }, run = function(args)
		add_tab(resolve(args.address))
		return "It is loading"
	end }
ui.command { name = "read_page", read = true,
	text = "Get address, title and text of the page that is open",
	run = function()
		local s = current.view.state
		return { address = s.url, title = s.title, loading = s.loading,
			text = (current.view.view:get_text() or ""):sub(1, 20000) }
	end }

local first = arg and arg[1] and arg[1] ~= "" and resolve(arg[1]) or nil
add_tab(first)
ui.run()
for _, session in pairs(sessions) do session:close() end
