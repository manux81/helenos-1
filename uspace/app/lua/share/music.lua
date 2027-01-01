-- Music: plays sounds and tracker modules, shows what is heard
--
-- Arguments: path of a file

local ui = require "ui"
local audio = require "helenos.audio"

local C = ui.colors
local KINDS = { "mp3", "wav", "xm", "mod" }
local PLACES = { "/usr/share/music", ui.documents_dir() }
local BARS = 48
local LIST, FOOT = 260, 86

local win = ui.window { title = "Music", width = 820, height = 500,
	resizable = true, icon = "music" }

local songs = {}	-- { path, name }
local current		-- number of the song
local player
local state = {}
local peaks, peaks_all = {}, 0
local bars, tops = {}, {}
local message
local list, button
local timer

for i = 1, BARS do bars[i], tops[i] = 0, 0 end

local function is_song(name)
	local kind = name:lower():match("%.(%w+)$")
	for _, k in ipairs(KINDS) do
		if k == kind then return true end
	end
end

local function add(path)
	for i, s in ipairs(songs) do
		if s.path == path then return i end
	end
	songs[#songs + 1] = { path = path, name = path:match("[^/]*$") }
	return #songs
end

local function look(dir, deep)
	for _, f in ipairs(ui.list_dir(dir) or {}) do
		local path = dir .. "/" .. f.name
		if f.dir then
			if deep > 0 then look(path, deep - 1) end
		elseif is_song(f.name) and #songs < 500 then
			add(path)
		end
	end
end

local function show_list()
	local items = {}
	for i, s in ipairs(songs) do
		items[i] = { text = s.name, icon = i == current and state.playing and
			"play" or "music" }
	end
	list.items = items
	list.selected = current
end

local function time_text(seconds)
	return string.format("%d:%02d", seconds // 60, seconds // 1 % 60)
end

local play_song

-- What changes while the sound plays
local function tick()
	if not player then return end
	local was = state.playing
	state = player:state()
	if state.error then message = state.error end
	if #peaks < peaks_all or peaks_all == 0 then
		peaks, peaks_all = player:peaks()
	end
	local moving = false
	for i, v in ipairs(player:spectrum(BARS)) do
		-- Bars jump up and fall slowly
		bars[i] = math.max(v, bars[i] - 0.06)
		tops[i] = math.max(bars[i], tops[i] - 0.012)
		moving = moving or tops[i] > 0
	end
	button.icon = state.playing and "pause" or "play"
	if was ~= state.playing then show_list() end
	if state.ended and current < #songs then
		return play_song(current + 1)
	end
	if not state.playing and not moving and #peaks >= peaks_all then
		timer:stop()
		timer = nil
	end
end

local function wake()
	if not timer then timer = ui.timer(0.05, tick) end
end

function play_song(number, silent)
	if player then player:close() end
	current, message, peaks, peaks_all = number, nil, {}, 0
	player, message = audio.open(songs[number].path)
	state = player and player:state() or {}
	if player then
		message = nil
		if not silent then player:play() end
		wake()
	end
	show_list()
end

local function toggle()
	if not player then
		if #songs > 0 and not current then play_song(1) end
		return
	end
	if state.playing then player:pause() else player:play() end
	wake()
end

local function open()
	local path = ui.open_file("Open a Sound", KINDS)
	if path then play_song(add(path)) end
end

local function step(by)
	if current and songs[current + by] then play_song(current + by) end
end

list = win:list { x = 0, y = 0, w = LIST, h = -FOOT, items = {},
	on_select = function(_, i) if i ~= current then play_song(i) end end,
	-- The first click has started it already, only what has ended starts again
	on_open = function(_, i)
		if i ~= current or not state.playing then play_song(i) end
	end }

-- Tones from low to high
win:canvas { x = LIST, y = 0, h = -FOOT, on_draw = function(g, w, h)
	g:rect(0, 0, w, h, C.paper)
	if not current then
		local text = "Open music: MP3, WAV, XM or MOD"
		g:icon("music", w / 2 - 24, h / 2 - 50, 48, C.dim)
		g:text((w - ui.text_width(text, 14)) / 2, h / 2 + 12, text, C.dim)
		return
	end
	g:text(24, 20, state.title or songs[current].name, C.text, 20, nil, w - 150)
	local about = message or state.module and string.format(
		"Tracker module, %d channels", state.channels) or state.rate and
		string.format("%d Hz, %s", state.rate, state.channels == 1 and
		"mono" or state.channels == 2 and "stereo" or
		state.channels .. " channels") or ""
	g:text(24, 48, about, message and C.bad or C.dim, 12)

	local step_x = (w - 48) / BARS
	local bottom, high = h - 24, h - 120
	for i = 1, BARS do
		local x = 24 + (i - 1) * step_x
		local size = math.max(bars[i] * high, 2)
		g:box(x, bottom - size, step_x - 3, size, 2, C.accent)
		if tops[i] * high > 4 then
			g:rect(x, bottom - tops[i] * high - 3, step_x - 3, 2, C.text)
		end
	end
end, on_mouse = function(e)
	if e.kind == "down" and not current then open() end
	return e.kind == "down"
end }

win:button { x = -112, y = 18, w = 92, h = 32, text = "Open", icon = "open",
	on_click = open }

win:button { x = 16, y = -58, w = 34, h = 32, icon = "back",
	on_click = function() step(-1) end }
button = win:button { x = 56, y = -60, w = 44, h = 36, icon = "play",
	on_click = toggle }
win:button { x = 106, y = -58, w = 34, h = 32, icon = "forward",
	on_click = function() step(1) end }

-- The whole song, a click goes there
win:canvas { x = 156, y = -FOOT, w = -16, h = -1, on_draw = function(g, w, h)
	local left, right = 46, state.length and w - 46 or w
	local middle = h / 2
	g:text(0, middle - 7, time_text(state.position or 0), C.dim, 12)
	if state.length then
		g:text(w - 36, middle - 7, time_text(state.length), C.dim, 12)
	end
	local count = (right - left) // 3
	local done = (state.done or 0) * count
	for i = 0, count - 1 do
		local v = peaks_all > 0 and peaks[i * peaks_all // count + 1] or 0
		local size = math.max(v * (h - 30), 3)
		g:rect(left + i * 3, middle - size / 2, 2, size,
			i < done and C.accent or C.button)
	end
end, on_mouse = function(e)
	if not (player and e.left and (e.kind == "down" or e.kind == "drag")) then
		return false
	end
	local w = win:size() - 172
	local place = math.max(0, math.min(1, (e.x - 46) / (w - 92)))
	if state.length then
		player:seek(place * state.length)
	elseif e.kind == "down" and place < 0.05 then
		player:seek(0)
	end
	wake()
	tick()
end }

win.on_key = function(e)
	if e.key == "space" then toggle()
	elseif player and state.length and e.key == "left" then
		player:seek(math.max(state.position - 5, 0))
		wake()
	elseif player and state.length and e.key == "right" then
		player:seek(math.min(state.position + 5, state.length))
		wake()
	else
		return false
	end
end

win:set_menus {
	{ title = "File",
		{ text = "Open...", icon = "open", shortcut = "Ctrl-O",
			on_click = open } },
	{ title = "Playback",
		{ text = "Play or Pause", icon = "play", on_click = toggle },
		{ text = "Next", icon = "forward", shortcut = "Ctrl-N",
			on_click = function() step(1) end },
		{ text = "Previous", icon = "back", shortcut = "Ctrl-P",
			on_click = function() step(-1) end },
		false,
		{ text = "Sound Settings...", icon = "sound", on_click = function()
			ui.run_program("/app/lua -g /usr/share/lua/settings.lua sound")
		end } } }

for _, dir in ipairs(PLACES) do look(dir, 2) end
for _, f in ipairs(ui.list_dir("/vol") or {}) do
	if f.dir then look("/vol/" .. f.name, 2) end
end
table.sort(songs, function(a, b) return a.name:lower() < b.name:lower() end)
if arg[1] then
	play_song(add(arg[1]))
else
	show_list()
end

ui.run()
