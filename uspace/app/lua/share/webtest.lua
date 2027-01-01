-- Tests of pages and of the web engine: sites of the user, public tests with a
-- score, a sample of web-platform-tests and checks which are a part of Browser

local ui = require "ui"
local web = require "web"
local json = require "json"
local colors = ui.colors

local webtest = {}

local BAR, ROW, LEFT = 44, 46, 392

-- Sites which everybody can have in the list at the beginning
local SITES = {
	"https://example.com/",
	"https://www.helenos.org/",
	"https://news.ycombinator.com/",
	"https://en.wikipedia.org/wiki/HelenOS",
	"https://github.com/HelenOS/helenos",
	"https://developer.mozilla.org/en-US/",
	"https://www.bbc.com/"
}

-- Public tests which show a score in the page. The script returns points and
-- the greatest number of them, or an empty text while the test is running.
local PUBLIC = {
	{ name = "Acid3", url = "https://wpt.live/acid/acid3/test.html",
		about = "100 checks of scripts, documents and styles",
		script = "(document.getElementById('result') || {}).textContent" ..
			".match(/(\\d+)\\s*\\/\\s*(\\d+)/)" },
	{ name = "HTML5test", url = "https://html5test.co/",
		about = "Which parts of HTML are there",
		script = "document.body.textContent.match(" ..
			"/scores\\s*(\\d+)\\s*out of\\s*(\\d+)/)" },
	{ name = "CSS3 Test", url = "https://css3test.com/",
		about = "Which properties and values of styles are there",
		script = "document.body.textContent.match(" ..
			"/passing\\s*(\\d+)\\s*tests out of\\s*(\\d+)/)" }
}

-- Tests from https://github.com/web-platform-tests/wpt, which are used by all
-- big browsers. They were not chosen by hand: in every directory there are
-- four, in the same distance from each other, of those which need neither a
-- driver nor a program on the server.
local WPT = {
	{ "DOM",
		"dom/nodes/Document-createComment.html",
		"dom/nodes/Node-compareDocumentPosition.html",
		"dom/nodes/append-on-Document.html",
		"dom/nodes/moveBefore/moveBefore-shadow-boundary-id-change.html" },
	{ "Events",
		"dom/events/Event-dispatch-detached-input-and-change.html",
		"dom/events/Event-subclasses-constructors.html",
		"dom/events/event-global-replaceable.html",
		"dom/events/scrolling/scrollend-event-fired-after-layout-clamping.html" },
	{ "Ranges",
		"dom/ranges/Range-cloneContents.html",
		"dom/ranges/Range-deleteContents.html",
		"dom/ranges/Range-isPointInRange.html",
		"dom/ranges/Range-mutations-splitText.html" },
	{ "HTML parsing",
		"html/syntax/parsing/adoption-agency-reparenting-cycle.html",
		"html/syntax/parsing/foster-parenting-into-document-with-element-child.html",
		"html/syntax/parsing/template/additions-to-foster-parenting/template-is-a-foster-parent-element.html",
		"html/syntax/parsing/template/appending-to-a-template/template-child-nodes.html" },
	{ "Forms",
		"html/semantics/forms/form-submission-0/constructing-form-data-set.html",
		"html/semantics/forms/the-form-element/form-elements-nameditem-01.html",
		"html/semantics/forms/the-input-element/search_input.html",
		"html/semantics/forms/the-select-element/customizable-select/selectedcontent-parser-removal-script-runs-once.html" },
	{ "Parsing and writing",
		"domparsing/DOMParser-parseFromString-xml-CDATA.html",
		"domparsing/innerhtml-08.html",
		"domparsing/stream-html-live-document.html",
		"domparsing/stream-html.html" },
	{ "Custom elements",
		"custom-elements/custom-element-reaction-queue.html",
		"custom-elements/pseudo-class-defined-customized-builtins.html",
		"custom-elements/reactions/customized-builtins/HTMLMapElement.html",
		"custom-elements/registries/scoped-registry-define-upgrade-criteria.html" },
	{ "Storage",
		"webstorage/event_local_newvalue.html",
		"webstorage/event_local_url.html",
		"webstorage/event_session_oldvalue.html",
		"webstorage/event_session_window_open_scope.html" },
	{ "Selectors",
		"css/selectors/focus-within-display-none-001.html",
		"css/selectors/i18n/css3-selectors-lang-056.html",
		"css/selectors/invalidation/is.html",
		"css/selectors/parsing/parse-focus-visible.html" },
	{ "Flexbox",
		"css/css-flexbox/align-content-wrap-002.html",
		"css/css-flexbox/flex-flow-013.html",
		"css/css-flexbox/getcomputedstyle/flexbox_computedstyle_flex-shrink-invalid.html",
		"css/css-flexbox/parsing/flex-invalid.html" },
	{ "Grid",
		"css/css-grid/alignment/grid-align-justify-margin-border-padding-vertical-lr.html",
		"css/css-grid/alignment/grid-self-alignment-positioned-items-with-margin-border-padding-008.html",
		"css/css-grid/grid-lanes/animation/grid-template-rows-interpolation.html",
		"css/css-grid/parsing/grid-auto-flow-valid.html" },
	{ "Values and units",
		"css/css-values/calc-angle-values.html",
		"css/css-values/calc-z-index-fractions-001.html",
		"css/css-values/minmax-number-computed.html",
		"css/css-values/tree-counting/tree-scoped-sibling-function.html" },
	{ "Variables",
		"css/css-variables/revert-rule-to-var.html",
		"css/css-variables/variable-animation-to-only.html",
		"css/css-variables/variable-presentation-attribute.html",
		"css/css-variables/variable-substitution-replaced-size.html" },
	{ "Colors",
		"css/css-color/color-mix-missing-components.html",
		"css/css-color/parsing/color-computed-hex-color.html",
		"css/css-color/parsing/color-invalid-rgb.html",
		"css/css-color/parsing/opacity-valid.html" },
	{ "Positions",
		"css/css-position/overlay/animation/overlay-interpolation.html",
		"css/css-position/position-absolute-chrome-bug-002.html",
		"css/css-position/position-absolute-table-001.html",
		"css/css-position/sticky/position-sticky-overflow-hidden.html" },
	{ "Sizes",
		"css/css-sizing/aspect-ratio/aspect-ratio-minimum-size-single-axis-scroll-container.html",
		"css/css-sizing/contain-intrinsic-size/contain-intrinsic-size-031.html",
		"css/css-sizing/parsing/min-width-invalid.html",
		"css/css-sizing/stretch/parsing.html" },
	{ "Transitions",
		"css/css-transitions/animations/vertical-align-interpolation.html",
		"css/css-transitions/inheritance.html",
		"css/css-transitions/retargetted-transition-with-box-sizing.html",
		"css/css-transitions/transition-important.html" },
	{ "Animations",
		"css/css-animations/animation-composition-keyframes.html",
		"css/css-animations/display-contents-animates.html",
		"css/css-animations/parsing/animation-invalid.html",
		"css/css-animations/position-relative-to-static-z-index.html" },
	{ "XMLHttpRequest",
		"xhr/formdata/constructor-formelement.html",
		"xhr/formdata/set-formelement.html",
		"xhr/responseXML-unavailable-in-worker.html",
		"xhr/xmlhttprequest-sync-block-defer-scripts.html" }
}

local WPT_SERVER = "https://wpt.live/"

-- How long a page can load and how long its tests can run, in seconds
local LOAD_LIMIT, TEST_LIMIT, SCORE_LIMIT, ANSWER_LIMIT = 60, 15, 120, 25

-- Results of testharness.js from the table which it writes to the page
local WPT_SCRIPT = [[(function () {
	var rows = document.querySelectorAll('#results > tbody > tr');
	if (!document.querySelector('#results')) return '';
	var out = { total: rows.length, passed: 0, failed: [] };
	for (var i = 0; i < rows.length; i++) {
		var c = rows[i].children;
		if (/overall-pass/.test(rows[i].className)) { out.passed++; continue; }
		if (out.failed.length >= 40) continue;
		var last = c[c.length - 1].firstChild;
		out.failed.push([String(c[1].textContent).slice(0, 160),
			last && last.nodeType === 3 ? String(last.data).slice(0, 240) :
			String(c[0].textContent)]);
	}
	var problem = document.querySelector('#summary pre');
	if (!rows.length && problem) {
		out.failed.push(['The test did not start',
			String(problem.textContent).slice(0, 240)]);
	}
	return JSON.stringify(out);
})()]]

local ENGINE_SCRIPT = [[(window.engineChecks && window.engineChecks.done) ?
	JSON.stringify(window.engineChecks) : '']]

-- What can be seen from the document of a usual page
local PAGE_SCRIPT = [[(function () {
	function count(s) { return document.querySelectorAll(s).length; }
	var body = document.body, root = document.documentElement;
	var text = '', walk = document.createTreeWalker(body, 4), n, parts = 0;
	while ((n = walk.nextNode()) && parts < 3000) {
		if (!/^(SCRIPT|STYLE|NOSCRIPT|TEMPLATE)$/.test(n.parentNode.nodeName)) {
			text += n.data.trim();
			parts++;
		}
	}
	return JSON.stringify({
		text: text.length, elements: count('*'),
		pictures: count('img') + count('svg'),
		wide: Math.round(Math.max(root.scrollWidth, body.scrollWidth) -
			window.innerWidth),
		canvas: count('canvas'), video: count('video'), audio: count('audio'),
		frames: count('iframe')
	});
})()]]

-- Formats of pictures which the engine can show
local PICTURES = { png = true, ["x-png"] = true, jpeg = true, jpg = true,
	pjpeg = true, gif = true, bmp = true, ["x-bmp"] = true, tiff = true,
	["x-ms-bmp"] = true, ["svg+xml"] = true }

local function seconds(us)
	return string.format(us < 9950000 and "%.1f s" or "%.0f s", us / 1000000)
end

local function short(url)
	local host, path = url:match("^%w+://([^/]+)(.*)$")
	if not host then return url end
	return host:gsub("^www%.", "") .. (path ~= "/" and path or "")
end

-- Judging of a usual page -----------------------------------------------------

-- Every finding has a cause: the browser, the site or the network. Only what
-- the browser has caused takes points.
local function judge(data)
	local found, score = {}, 100

	local function add(points, cause, text, more)
		score = score - points
		found[#found + 1] = { points = points, cause = cause, text = text,
			more = more }
	end

	local requests = data.network and data.network.requests or {}
	local work = data.performance or {}
	local page = data.value

	-- The document itself
	local main = requests[1]
	if main and (main.error or main.status >= 400) then
		add(0, main.error and "Network" or "Site", "The page was not opened",
			main.error or "The server has answered " .. main.status)
		return nil, found
	end
	if data.stuck then
		add(25, "Browser", "The page did not finish loading in " ..
			LOAD_LIMIT .. " seconds")
	end
	if not page then
		add(20, "Browser", "The document does not answer questions",
			"Scripts are turned off or the page has stopped them")
	elseif page.text < 20 and page.pictures == 0 then
		add(50, "Browser", "The page is empty",
			page.elements .. " elements, but nothing to read")
	end

	-- Scripts
	local seen, errors, lost_files = {}, 0, false
	for i, r in ipairs(requests) do
		lost_files = lost_files or i > 1 and r.error ~= nil
	end
	for _, m in ipairs(data.console or {}) do
		local text = tostring(m.text):match("^[^\n]*"):sub(1, 300)
		if m.level == "e" and not seen[text] then
			seen[text] = true
			local unknown = text:find("is not defined")
			if text:find("refused the connection") or
			    text:find("NetworkError") or text:find("Failed to fetch") then
				add(0, "Network", "A script was not connected", text)
				goto next
			elseif unknown and lost_files then
				add(0, "Network", "A script needs something from a file " ..
					"that was not received", text)
				goto next
			end
			errors = errors + 1
			-- These are usually things that the engine does not have
			local missing = unknown or
				text:find("not a function") or text:find("not supported") or
				text:find("not a constructor")
			add(errors == 1 and 10 or errors <= 6 and 4 or 0, "Browser",
				missing and "A script needs something that is missing" or
				"Error in a script, it can be a fault of the site too", text)
		end
		::next::
	end

	-- Files
	local lost, refused, formats, slow = {}, {}, {}, nil
	for i, r in ipairs(requests) do
		if i > 1 and r.error then
			lost[#lost + 1] = short(r.url) .. ": " .. r.error
		elseif i > 1 and r.status >= 400 then
			refused[#refused + 1] = r.status .. " " .. short(r.url)
		end
		local format = r.type:lower():match("^image/([%w.+-]+)")
		if format and not PICTURES[format] then
			formats[format] = (formats[format] or 0) + 1
		end
		if r["end"] and r.headers and (not slow or r.headers - r.start >
		    slow.headers - slow.start) then
			slow = r
		end
	end
	if #lost > 0 then
		add(0, "Network", #lost .. " files were not received",
			table.concat(lost, "\n", 1, math.min(#lost, 5)))
	end
	if #refused > 0 then
		add(0, "Site", #refused .. " files were refused by servers",
			table.concat(refused, "\n", 1, math.min(#refused, 5)))
	end
	for format, n in pairs(formats) do
		add(math.min(5 + n, 15), "Browser", n .. " pictures in the format " ..
			format .. " cannot be shown")
	end

	-- Contents and layout
	if page then
		if page.canvas > 0 then
			add(5, "Browser", "Canvas is not drawn", page.canvas ..
				" elements, for example charts and maps")
		end
		if page.video + page.audio > 0 then
			add(5, "Browser", "Video and sound are not played",
				page.video + page.audio .. " elements")
		end
		if page.wide > 20 then
			add(10, "Browser", "The page is wider than the window",
				page.wide .. " pixels are out of it, something is at a " ..
				"wrong place or the site is not made for this width")
		end
	end

	-- Speed
	local busy = 0
	for _, s in ipairs(work.sums or {}) do busy = busy + s.time end
	if work.loaded then
		local cost = busy > 15000000 and 20 or busy > 8000000 and 10 or
			busy > 4000000 and 5 or 0
		local most = { time = 0 }
		for _, s in ipairs(work.sums) do
			if s.time > most.time then most = s end
		end
		add(cost, cost > 0 and "Browser" or "", "Loaded in " ..
			seconds(work.loaded) .. ", the engine has worked for " ..
			seconds(busy), most.work and "Most of it: " .. most.work .. ", " ..
			seconds(most.time))
	end
	if slow and slow.headers - slow.start > 2000000 then
		add(0, "Network", "A server has answered after " ..
			seconds(slow.headers - slow.start), short(slow.url))
	end
	table.sort(found, function(a, b) return a.points > b.points end)
	return math.max(score, 0), found
end

-- Lists of tests ----------------------------------------------------------------

local function site(url)
	return { kind = "site", name = short(url), url = url, key = url,
		about = "Page" }
end

-- Names of lists: page, sites, public, wpt and engine
local function make_list(what, options)
	local list = {}
	if what == "page" then
		list[1] = site(options.url)
		list[1].session = options.session
	elseif what == "sites" then
		for _, url in ipairs(options.sites) do list[#list + 1] = site(url) end
	elseif what == "public" then
		for _, t in ipairs(PUBLIC) do
			list[#list + 1] = { kind = "score", name = t.name, url = t.url,
				key = t.name, about = t.about,
				script = "(function () { var m = " .. t.script ..
				"; return m ? m[1] + '/' + m[2] : ''; })()" }
		end
	elseif what == "wpt" then
		for _, area in ipairs(WPT) do
			for i = 2, #area do
				list[#list + 1] = { kind = "wpt", url = WPT_SERVER .. area[i],
					name = area[i]:match("([^/]+)%.html$"), key = area[i],
					area = area[1], about = area[1], script = WPT_SCRIPT }
			end
		end
	else
		list[1] = { kind = "engine", name = "Engine Checks", key = "engine",
			about = "A part of Browser, without the network",
			script = ENGINE_SCRIPT }
	end
	return list
end

local TITLES = { page = "Test of This Page", sites = "Test of My Sites",
	public = "Public Tests", wpt = "Web Platform Tests",
	engine = "Engine Checks" }

-- Sites of the user, the list is made when it is needed for the first time
function webtest.sites(bookmarks)
	local saved = ui.load("test-sites")
	if saved then return saved end
	local list, known = {}, {}
	local function add(url)
		if url:find("^https?://") and not known[url] then
			known[url] = true
			list[#list + 1] = url
		end
	end
	for _, b in ipairs(bookmarks or {}) do add(b.url) end
	for _, url in ipairs(SITES) do add(url) end
	return list
end

function webtest.save_sites(list)
	ui.save("test-sites", list)
end

-- Window --------------------------------------------------------------------------

local function score_color(score)
	if not score then return colors.dim end
	return score >= 90 and "#45b07c" or score >= 60 and "#dcae34" or "#e0566c"
end

-- Open the window and run tests. Options: what is the name of a list, sites,
-- url and session of the page, settings of the engine, open(url) opens a page
-- in Browser.
function webtest.open(options)
	local what = options.what
	local win = ui.window { title = TITLES[what], width = 1120, height = 740,
		resizable = true, icon = "chart" }
	local list = make_list(what, options)
	local before = ui.load("test-results", {})
	local test = {}
	-- The test which runs and the row which is shown
	local running, selected, top, scroll = nil, 1, 0, 0
	local view, session
	local started, again, stop

	local function finished()
		local n = 0
		for _, t in ipairs(list) do
			if t.done then n = n + 1 end
		end
		return n
	end

	-- Result of all tests. Every file of web-platform-tests has the same
	-- weight, no matter how many checks are in it.
	local function total()
		local sum, n, checks, passed = 0, 0, 0, 0
		for _, t in ipairs(list) do
			if t.score then
				sum, n = sum + t.score, n + 1
				checks = checks + (t.total or 0)
				passed = passed + (t.passed or 0)
			end
		end
		return n > 0 and math.floor(sum / n + 0.5) or nil, checks, passed
	end

	local function close_session()
		if view then
			view:remove()
			view = nil
		end
		if session and not session.borrowed then session:close() end
		session = nil
	end

	local function get_session(t)
		if t.session and not t.session:failed() then
			return t.session, true
		end
		if session and not session:failed() then return session end
		if session then session:close() end
		-- It has no profile, so that results do not depend on the past
		session = web.session { network = true, popups = false,
			scripts = options.scripts, evaluate = true,
			block_trackers = options.block_trackers }
		return session
	end

	local function finish(t, score, found)
		t.done, t.score, t.found = true, score, found or {}
		t.time = ui.time() - t.began
		local old = before[t.key]
		t.old = old and old.score
		t.running = false
		running = nil
		win.dirty = true
	end

	local function save_results()
		for _, t in ipairs(list) do
			if t.score then
				before[t.key] = { score = t.score, time = os.time() }
			end
		end
		ui.save("test-results", before)
	end

	local function start(t)
		t.began = ui.time()
		t.phase, t.running = "loading", true
		t.data, t.done, t.found = {}, false, nil
		running = t
		if view then view:remove() end
		view = nil
		local engine, borrowed = get_session(t)
		if not engine then
			finish(t, nil, { { points = 0, cause = "Browser",
				text = "The web engine cannot start" } })
			return
		end
		view = win:webview { x = LEFT, y = BAR, w = 0, h = -250,
			session = engine }
		local mine = view
		function view.on_fail()
			if running == t and view == mine then
				finish(t, not borrowed and 0 or nil, { { points = 100,
					cause = "Browser", text = "The web engine has stopped",
					more = "It is an error in the engine, this address " ..
					"helps to find it: " .. tostring(t.url or t.name) } })
			end
		end
		if view.failed then
			view.on_fail()
			return
		end
		-- Pages have the usual width of a big screen
		view.view.handle:post("zoom", 67)
		if t.kind == "engine" then
			local f = io.open("/usr/share/lua/webtest.html")
			view:load_html(f and f:read("a") or "")
			if f then f:close() end
		else
			view:load(t.url)
		end
	end

	-- Questions for a page are answered in the background
	local function ask(t, name, script)
		t.asked, t.asked_at = name, ui.time()
		view.view.handle:ask(name, script)
	end

	local function score_result(t, text)
		if t.kind == "score" then
			local points, most = text:match("^(%d+)/(%d+)$")
			if not points then return false end
			-- The number grows while the test is running
			if text ~= t.text then
				t.text, t.text_at = text, ui.time()
				return false
			end
			if ui.time() - t.text_at < 6 then return false end
			t.passed, t.total = tonumber(points), tonumber(most)
			finish(t, t.passed * 100 // math.max(t.total, 1), { {
				points = 0, cause = "", text = points .. " of " .. most ..
				" points", more = "The page shows which ones are missing, " ..
				"open it in a tab to read all of them" } })
			return true
		end
		local result = json.decode(text)
		if type(result) ~= "table" or type(result.failed) ~= "table" then
			return false
		end
		local found = {}
		t.passed = math.tointeger(result.passed) or 0
		t.total = math.tointeger(result.total) or 0
		for _, f in ipairs(result.failed) do
			if type(f) == "table" then
				found[#found + 1] = { points = 0, cause = "Browser",
					text = (t.kind == "engine" and tostring(f[1]) .. ": " ..
					tostring(f[2]) or tostring(f[1])),
					more = tostring(f[3] or f[2] or ""):match("^[^\n]*") }
			end
		end
		if t.total == 0 and #found == 0 then
			found[1] = { points = 0, cause = "Browser",
				text = "No checks were made" }
		elseif #found == 0 then
			found[1] = { points = 0, cause = "", text = "Everything has passed" }
		end
		finish(t, t.passed * 100 // math.max(t.total, 1), found)
		return true
	end

	-- What else the page has to say when a test did not end
	local function no_result(t)
		local found = { { points = 100, cause = "Browser",
			text = "The test did not end" } }
		for _, m in ipairs(t.data.console or {}) do
			if m.level == "e" and #found < 12 then
				found[#found + 1] = { points = 0, cause = "Browser",
					text = "Error in a script",
					more = tostring(m.text):match("^[^\n]*"):sub(1, 300) }
			end
		end
		local main = t.data.network and t.data.network.requests[1]
		if main and (main.error or main.status >= 400) then
			finish(t, nil, { { points = 0, cause = main.error and "Network" or
				"Site", text = "The test was not loaded", more = main.error or
				"The server has answered " .. main.status } })
			return
		end
		finish(t, 0, found)
	end

	local questions = { "network", "performance", "console", "value" }

	local function step()
		local t = running
		if not t then
			for _, n in ipairs(list) do
				if not n.done and started then
					start(n)
					if not test.moved then
						for i, x in ipairs(list) do
							if x == n then selected, scroll = i, 0 end
						end
						-- The running test is in the middle
						top = (selected - 7) * ROW
					end
					win.dirty = true
					return
				end
			end
			if started then
				started = false
				save_results()
				if what ~= "page" then
					-- The last page stays there to be seen
					win.dirty = true
				end
			end
			return
		end
		win.dirty = true
		if not view or not view.view or view.failed then return end
		local now = ui.time()
		local age = now - t.began
		if t.phase == "loading" then
			local loaded = age > 1.5 and view.state.loading == false
			if loaded or age > LOAD_LIMIT then
				t.data.stuck = not loaded
				t.phase, t.phase_at, t.question = "asking", now, 1
				-- Scripts usually work for a while after that
				t.wait = now + (t.kind == "site" and 3 or 0.5)
			end
			return
		end
		if t.asked then
			local name, text = view.view.handle:answer()
			if name == t.asked then
				t.asked = nil
				if t.kind ~= "site" and name == "value" then
					if text ~= "" and score_result(t, text) then return end
					t.wait = now + 1
				else
					local ok, value = pcall(json.decode, text)
					t.data[name] = ok and type(value) == "table" and value or nil
					t.question = t.question + 1
				end
			elseif now - t.asked_at > (t.kind == "site" and ANSWER_LIMIT or 5) then
				-- There is no answer if the script has failed
				t.asked = nil
				t.question = t.question + 1
			end
			if t.asked then return end
		end
		if now < t.wait then return end
		if t.kind == "site" then
			local question = questions[t.question]
			if question then
				ask(t, question, question == "value" and PAGE_SCRIPT or nil)
			else
				finish(t, judge(t.data))
			end
			return
		end
		if now - t.phase_at < (t.kind == "score" and SCORE_LIMIT or
		    TEST_LIMIT) then
			ask(t, "value", t.script)
		elseif not t.last then
			t.last, t.question = true, 1
			ask(t, "network")
		elseif t.last == true then
			t.last = 2
			ask(t, "console")
		else
			no_result(t)
		end
	end

	-- Drawing ------------------------------------------------------------------

	local rows = win:canvas { x = 0, y = BAR, w = LEFT - 1, h = 0,
		own_colors = true }

	function rows.on_draw(g, w, h)
		g:rect(0, 0, w, h, colors.paper)
		top = math.max(math.min(top, #list * ROW - h), 0)
		for i = top // ROW + 1, math.min((top + h) // ROW + 1, #list) do
			local t = list[i]
			local y = (i - 1) * ROW - top
			if i == selected then g:rect(0, y, w, ROW, colors.stripe) end
			if t.running then
				g:circle(30, y + 23, 5, colors.accent)
			elseif t.done then
				g:box(10, y + 11, 42, 24, 12, score_color(t.score))
				local text = t.score and tostring(t.score) or "-"
				g:text(31 - ui.text_width(text, 13) // 2, y + 15, text,
					"#ffffff", 13)
			else
				g:circle(30, y + 23, 3, colors.line)
			end
			g:text(64, y + 6, t.name, colors.text, 13, nil, w - 76)
			local more = t.about
			if t.running then
				more = t.phase == "loading" and "Loading" or "Testing"
			elseif t.done and t.total then
				more = t.about .. ": " .. t.passed .. " of " .. t.total
			elseif t.done then
				local n = 0
				for _, f in ipairs(t.found) do
					if f.points > 0 then n = n + 1 end
				end
				more = not t.score and "Not tested" or n == 0 and
					"No problems" or n == 1 and "1 problem" or
					n .. " problems"
			end
			local change = t.done and t.old and t.score and t.score - t.old or 0
			local width = 0
			if change ~= 0 then
				local text = string.format("%+d", change)
				width = ui.text_width(text, 12) + 12
				g:text(w - width, y + 25, text, change > 0 and "#45b07c" or
					"#e0566c", 12)
			end
			g:text(64, y + 25, more, colors.dim, 12, nil, w - 76 - width)
			g:line(0, y + ROW - 0.5, w, y + ROW - 0.5, colors.line, 1)
		end
	end

	function rows.on_mouse(e)
		if e.scroll then
			top = top + (e.scroll > 0 and ROW or -ROW)
			return
		end
		if e.kind ~= "down" then return false end
		local i = (e.y + top) // ROW + 1
		if list[i] then
			selected, scroll = i, 0
			test.moved = true
		end
	end

	local details = win:canvas { x = LEFT, y = -250, w = 0, h = 0,
		own_colors = true }

	function details.on_draw(g, w, h)
		local t = list[selected]
		g:rect(0, 0, w, h, colors.paper)
		g:line(0, 0.5, w, 0.5, colors.line, 1)
		if not t then return end
		local y = 10
		g:text(14, y, t.name, colors.text, 16, nil, w - 220)
		if t.done then
			local text = t.score and t.score .. " of 100" or "Not tested"
			g:text(w - 14 - ui.text_width(text, 16), y, text,
				score_color(t.score), 16)
		end
		y = y + 30
		if not t.done then
			g:text(14, y, t.running and "The test is running" or
				"Waiting for other tests", colors.dim, 13)
			return
		end
		local body = g:part(0, y, w, math.max(h - y, 1))
		local at = -scroll
		for _, f in ipairs(t.found) do
			local color = f.cause == "Browser" and "#e0566c" or
				f.cause == "" and "#45b07c" or "#dcae34"
			body:circle(20, at + 9, 4, color)
			body:text(34, at, f.text, colors.text, 13, nil, w - 190)
			local right = f.cause .. (f.points > 0 and "   -" .. f.points or "")
			body:text(w - 14 - ui.text_width(right, 12), at + 1, right,
				colors.dim, 12)
			at = at + 19
			for line in (f.more or ""):gmatch("[^\n]+") do
				body:text(34, at, line, colors.dim, 12, nil, w - 50)
				at = at + 17
			end
			at = at + 7
		end
		test.height = math.max(at + scroll - (h - y), 0)
	end

	function details.on_mouse(e)
		if not e.scroll then return false end
		scroll = math.max(math.min(scroll + (e.scroll > 0 and 40 or -40),
			test.height or 0), 0)
	end

	local bar = win:canvas { x = 356, y = 0, w = 0, h = BAR }
	function bar.on_draw(g, w, h)
		local score, checks, passed = total()
		local text
		if running then
			text = "Test " .. finished() + 1 .. " of " .. #list
		elseif score then
			text = "Result: " .. score .. " of 100" .. (#list > 1 and
				checks == 0 and " on average" or "") .. (checks > 0 and ", " ..
				passed .. " of " .. checks .. " checks passed" or "")
		else
			text = finished() > 0 and "Nothing was tested" or ""
		end
		g:text(w - 14 - ui.text_width(text, 14), 13, text, colors.text, 14)
	end

	-- Actions -------------------------------------------------------------------

	local function report()
		local score, checks, passed = total()
		local out = { "TEST OF HELENOS BROWSER: " .. TITLES[what],
			os.date("%Y-%m-%d %H:%M"), "" }
		local function put(...) out[#out + 1] = string.format(...) end
		put("Result: %s of 100", score or "-")
		if checks > 0 then put("Checks: %d of %d", passed, checks) end
		if what == "wpt" then
			put("Every file has the same weight. Source: %s", WPT_SERVER)
			put("")
			for _, area in ipairs(WPT) do
				local sum, n = 0, 0
				for _, t in ipairs(list) do
					if t.area == area[1] and t.score then
						sum, n = sum + t.score, n + 1
					end
				end
				put("  %-22s %s", area[1], n > 0 and sum // n or "-")
			end
		end
		for _, t in ipairs(list) do
			put("")
			put("[%s] %s%s", t.score or "-", t.url or t.name, t.total and
				string.format("  %d of %d", t.passed, t.total) or "")
			for _, f in ipairs(t.found or {}) do
				put("    %s%s%s", f.text, f.cause ~= "" and " (" .. f.cause ..
					")" or "", f.points > 0 and " -" .. f.points or "")
				for line in (f.more or ""):gmatch("[^\n]+") do
					put("        %s", line)
				end
			end
		end
		return table.concat(out, "\n") .. "\n"
	end
	test.report = report

	again = win:button { x = 8, y = 7, w = 122, text = "Run Again",
		icon = "refresh", on_click = function()
			if running then return end
			for _, t in ipairs(list) do
				t.done, t.last, t.asked, t.text = false, nil, nil, nil
				t.passed, t.total, t.score = nil, nil, nil
			end
			test.moved = false
			selected, scroll, started = 1, 0, true
		end }
	stop = win:button { x = 136, y = 7, w = 66, text = "Stop",
		on_click = function()
			started = false
			if running then
				running.running = false
				running = nil
			end
			if view then view.view.handle:post("stop") end
		end }
	win:button { x = 208, y = 7, w = 72, text = "Report", on_click = function()
		local path = ui.save_file("Save Report", (ui.documents_dir() or
			"/tmp") .. "/Browser test.txt", { "txt" })
		if not path or path == "" then return end
		local f, message = io.open(path, "w")
		if f then
			f:write(report())
			f:close()
		end
		ui.message("Report", f and "Saved to " .. path or
			"It cannot be saved: " .. tostring(message))
	end }
	win:button { x = 286, y = 7, w = 64, text = "Open", on_click = function()
		local t = list[selected]
		if t and t.url then options.open(t.url) end
	end }

	started = #list > 0
	local timer = ui.timer(0.25, function()
		stop.disabled = not running
		again.disabled = running ~= nil
		step()
	end)
	function win.on_close()
		timer:stop()
		close_session()
		test.closed = true
	end
	return test
end

return webtest
