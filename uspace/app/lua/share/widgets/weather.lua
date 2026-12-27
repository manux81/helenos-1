--[[ App: Weather, Icon: sun ]] local ui = require "ui"
-- Weather from Open-Meteo (open-meteo.com), it needs no account

local json = require "json"

local C = ui.colors
local state = ui.load("weather-widget", {}) -- place, data, at
local problem -- why there are no new data
local busy

local win = ui.window { title = "Weather", mode = "widget", width = 300,
	height = 190, icon = "sun", refresh = 1200 }

-- Codes of the World Meteorological Organization: text, icon
local function describe(code, night)
	if code == 0 then return "Clear sky", night and "moon" or "sun" end
	if code == 1 then return "Mainly clear", night and "moon" or "sun" end
	if code == 2 then return "Partly cloudy", "cloud" end
	if code == 3 then return "Overcast", "cloud" end
	if code == 45 or code == 48 then return "Fog", "fog" end
	if code >= 51 and code <= 57 then return "Drizzle", "rain" end
	if code >= 61 and code <= 67 then return "Rain", "rain" end
	if code >= 71 and code <= 77 then return "Snow", "snow" end
	if code >= 80 and code <= 82 then return "Showers", "rain" end
	if code == 85 or code == 86 then return "Snow showers", "snow" end
	if code >= 95 then return "Thunderstorm", "storm" end
	return "", "cloud"
end

local function degrees(value)
	return type(value) == "number" and string.format("%.0f°", value) or "-"
end

local function day_name(date, i)
	if i == 1 then return "Today" end
	local y, m, d = date:match("^(%d+)-(%d+)-(%d+)$")
	return y and os.date("%a", os.time { year = y, month = m, day = d,
		hour = 12 }) or ""
end

-- Keep only answers which have everything that is shown
local function check(data)
	local now, daily = data and data.current, data and data.daily
	if type(now) ~= "table" or type(now.temperature_2m) ~= "number" or
	    type(now.weather_code) ~= "number" or type(daily) ~= "table" or
	    type(daily.time) ~= "table" or type(daily.weather_code) ~= "table" or
	    type(daily.temperature_2m_max) ~= "table" or
	    type(daily.temperature_2m_min) ~= "table" then
		return nil
	end
	return { now = now, daily = daily }
end

function win.on_refresh()
	local place = state.place
	if not place or busy then return end
	busy = ui.fetch(string.format("https://api.open-meteo.com/v1/forecast?" ..
		"latitude=%.4f&longitude=%.4f&current=temperature_2m," ..
		"apparent_temperature,relative_humidity_2m,wind_speed_10m,is_day," ..
		"weather_code&daily=weather_code,temperature_2m_max," ..
		"temperature_2m_min&timezone=auto&forecast_days=4",
		place.latitude, place.longitude), function(text, message)
			busy = nil
			local data = text and check(json.decode(text))
			if data then
				state.data, state.at, problem = data, os.time(), nil
				ui.save("weather-widget", state)
			else
				problem = message or "The answer was not understood"
			end
		end)
end

local function find_place(name)
	local query = name:gsub("[^%w]", function(c)
		return string.format("%%%02X", c:byte())
	end)
	problem = "Looking for " .. name .. "..."
	ui.fetch("https://geocoding-api.open-meteo.com/v1/search?count=1&" ..
		"language=en&name=" .. query, function(text, message)
			local answer = text and json.decode(text)
			local found = answer and answer.results and answer.results[1]
			if not answer then
				problem = message or "The answer was not understood"
			elseif not found or type(found.latitude) ~= "number" or
			    type(found.longitude) ~= "number" then
				problem = "There is no place " .. name
			else
				if busy then busy:stop() end
				busy, problem = nil, nil
				state = { place = { name = found.name,
					country = found.country_code,
					latitude = found.latitude,
					longitude = found.longitude } }
				ui.save("weather-widget", state)
				win:refresh_now()
			end
		end)
end

function win.on_settings()
	local name = ui.prompt("Weather", "City:", state.place and
		state.place.name or "")
	if name and name:find("%S") then
		find_place(name:match("^%s*(.-)%s*$"))
	end
end

function win.on_draw(g, w, h)
	if not state.place then
		g:icon("sun", 18, 18, 40)
		g:text(18, 72, "Weather", C.text, 18)
		g:text(18, 100, problem or "Choose a city: right click, Settings...",
			problem and C.bad or C.dim, 13, "sans", w - 36)
		return
	end

	g:text(18, 14, state.place.name .. (state.place.country and
		", " .. state.place.country or ""), C.text, 15, "sans", w - 36)
	local data = state.data
	if data then
		local now, daily = data.now, data.daily
		local text, icon = describe(now.weather_code, now.is_day == 0)
		g:icon(icon, 16, 40, 48)
		g:text(76, 38, degrees(now.temperature_2m), C.text, 38)
		g:text(166, 44, text, C.text, 14, "sans", w - 176)
		if now.wind_speed_10m and now.relative_humidity_2m then
			g:text(166, 64, string.format("%.0f km/h, %.0f%%",
				now.wind_speed_10m, now.relative_humidity_2m), C.dim, 12)
		end
		g:rect(18, 98, w - 36, 1, C.line)
		local count = math.min(#daily.time, 4)
		for i = 1, count do
			local x = 18 + (i - 1) * (w - 36) / count
			local _, small = describe(daily.weather_code[i] or -1)
			g:text(x, 106, day_name(daily.time[i], i), C.dim, 12)
			g:icon(small, x, 122, 22)
			g:text(x, 146, degrees(daily.temperature_2m_max[i]), C.text, 13)
			g:text(x + 28, 146, degrees(daily.temperature_2m_min[i]), C.dim,
				13)
		end
	end

	-- Old data are shown with their time
	local note = problem and (problem .. (state.at and ", data from " ..
		os.date("%d %b %H:%M", state.at) or "")) or state.at and
		"Open-Meteo, " .. os.date("%H:%M", state.at) or "Loading..."
	g:text(18, h - 21, note, problem and C.bad or C.off, 11, "sans", w - 36)
end

win.menu = { { text = "Change City...", icon = "home",
	on_click = win.on_settings } }

ui.run()
