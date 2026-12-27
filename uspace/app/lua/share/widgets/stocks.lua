--[[ App: Stock Market, Icon: chart ]] local ui = require "ui"
-- Prices of stocks from Finnhub (finnhub.io), which needs a free key of the
-- user, and exchange rates of the European Central Bank from Frankfurter
-- (frankfurter.dev), which need nothing. Nothing is ever made up: what is not
-- known has no price.

local json = require "json"

local C = ui.colors
local ROW = 34
local settings = ui.load("stocks-widget", {
	symbols = "AAPL MSFT NVDA EUR/USD EUR/CHF", key = "" })
local quotes = {} -- by symbol: { price, change, at } or { problem }
local symbols = {}

local win = ui.window { title = "Stock Market", mode = "widget",
	width = 300, height = 250, icon = "chart", resizable = true,
	refresh = 300 }

local function read_symbols()
	symbols = {}
	for symbol in settings.symbols:upper():gmatch("[%w%.%-%^/:]+") do
		if #symbols < 12 then symbols[#symbols + 1] = symbol end
	end
end

local function set_problem(symbol, text)
	local old = quotes[symbol]
	-- The last price stays, with its time
	quotes[symbol] = { price = old and old.price, change = old and old.change,
		at = old and old.at, problem = text }
end

local function fetch_stock(symbol)
	if settings.key == "" then
		return set_problem(symbol, "needs a key")
	end
	ui.fetch("https://finnhub.io/api/v1/quote?symbol=" .. symbol ..
		"&token=" .. settings.key, function(text)
			local q = text and json.decode(text)
			if type(q) == "table" and type(q.c) == "number" and q.c > 0 then
				quotes[symbol] = { price = q.c, at = q.t,
					change = type(q.dp) == "number" and q.dp or nil }
			else
				set_problem(symbol, text and "unknown" or "no data")
			end
		end)
end

local function fetch_rate(symbol, from, to)
	-- The bank does not publish rates on weekends and holidays
	local since = os.date("%Y-%m-%d", os.time() - 10 * 86400)
	ui.fetch("https://api.frankfurter.dev/v1/" .. since .. "..?base=" ..
		from .. "&symbols=" .. to, function(text)
			local answer = text and json.decode(text)
			local days = {}
			for day in pairs(type(answer) == "table" and
			    type(answer.rates) == "table" and answer.rates or {}) do
				days[#days + 1] = day
			end
			table.sort(days)
			local last = days[#days] and answer.rates[days[#days]][to]
			local before = days[#days - 1] and
				answer.rates[days[#days - 1]][to]
			if type(last) ~= "number" then
				return set_problem(symbol, text and "unknown" or "no data")
			end
			local y, m, d = days[#days]:match("(%d+)-(%d+)-(%d+)")
			quotes[symbol] = { price = last, rate = true,
				at = os.time { year = y, month = m, day = d, hour = 16 },
				change = type(before) == "number" and before > 0 and
					(last / before - 1) * 100 or nil }
		end)
end

function win.on_refresh()
	for _, symbol in ipairs(symbols) do
		local from, to = symbol:match("^(%a%a%a)/(%a%a%a)$")
		if from then fetch_rate(symbol, from, to) else fetch_stock(symbol) end
	end
end

function win.on_settings()
	local w = ui.window { title = "Stock Market", width = 460, height = 250,
		icon = "chart" }
	w:label { x = 20, y = 18, w = -20,
		text = "Symbols, for example AAPL or EUR/USD:" }
	local names = w:field { x = 20, y = 42, w = -20, text = settings.symbols }
	w:label { x = 20, y = 92, w = -20, text = "Key from finnhub.io:" }
	local key = w:field { x = 20, y = 116, w = -20, text = settings.key,
		password = true }
	w:label { x = 20, y = 158, w = -20, size = 12, color = C.dim,
		text = "It is free and only stocks need it. It stays on this computer." }
	w:button { x = -204, y = -44, w = 90, text = "Cancel",
		on_click = function() w:close() end }
	w:button { x = -104, y = -44, w = 90, text = "OK", primary = true,
		on_click = function()
			settings.symbols = names.text
			settings.key = key.text:gsub("[^%w_%-]", "")
			ui.save("stocks-widget", settings)
			read_symbols()
			w:close()
			win:refresh_now()
		end }
end

local function right(g, x, y, text, color, size)
	g:text(x - ui.text_width(text, size), y, text, color, size)
end

function win.on_draw(g, w, h)
	g:text(18, 14, "Stock Market", C.text, 15)
	g:rect(18, 38, w - 36, 1, C.line)
	if #symbols == 0 then
		g:text(18, 52, "Right click, Settings... adds symbols.", C.dim, 13)
	end
	local latest
	for i, symbol in ipairs(symbols) do
		local y = 44 + (i - 1) * ROW
		if y + ROW > h - 22 then break end
		local q = quotes[symbol]
		g:text(18, y + 8, symbol, C.text, 14, "sans", w - 190)
		if not q then
			right(g, w - 18, y + 9, "...", C.dim, 13)
		elseif not q.price then
			right(g, w - 18, y + 9, q.problem, C.dim, 13)
		else
			right(g, w - 90, y + 8, string.format(q.rate and "%.4f" or
				"%.2f", q.price), q.problem and C.dim or C.text, 14)
			if q.change then
				local up = q.change >= 0
				local color = q.problem and C.dim or up and C.good or C.bad
				right(g, w - 18, y + 8, string.format("%+.2f%%", q.change),
					color, 14)
			end
			if q.at and not q.problem then
				latest = math.max(latest or 0, q.at)
			end
		end
	end
	g:text(18, h - 21, latest and "Last price " ..
		os.date("%d %b %H:%M", latest) .. ", may be delayed" or
		"There are no prices yet", C.off, 11, "sans", w - 36)
end

read_symbols()
ui.run()
