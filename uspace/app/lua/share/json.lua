-- Reading of data in the format JSON
--
-- local json = require "json"
-- local value, message = json.decode(text)

local json = {}

-- It stands for null in arrays, where nil would end them
json.null = setmetatable({}, { __tostring = function() return "null" end })

local escapes = { b = "\b", f = "\f", n = "\n", r = "\r", t = "\t",
	['"'] = '"', ["\\"] = "\\", ["/"] = "/" }

local function fail(pos, message)
	error({ json = message .. " at position " .. pos })
end

local function skip(text, pos)
	return text:find("[^ \t\r\n]", pos) or #text + 1
end

local function read_string(text, pos)
	local parts = {}
	pos = pos + 1
	while true do
		local stop = text:find('["\\]', pos)
		if not stop then fail(pos, "string without an end") end
		parts[#parts + 1] = text:sub(pos, stop - 1)
		if text:sub(stop, stop) == '"' then
			return table.concat(parts), stop + 1
		end
		local c = text:sub(stop + 1, stop + 1)
		pos = stop + 2
		if c == "u" then
			local code = tonumber(text:match("^%x%x%x%x", pos) or
				fail(pos, "bad character"), 16)
			pos = pos + 4
			-- Characters above 0xffff are written as two numbers
			local low = code >= 0xd800 and code < 0xdc00 and
				text:match("^\\u([dD][c-fC-F]%x%x)", pos)
			if low then
				code = 0x10000 + ((code - 0xd800) << 10) +
					(tonumber(low, 16) - 0xdc00)
				pos = pos + 6
			elseif code >= 0xd800 and code < 0xe000 then
				code = 0xfffd
			end
			parts[#parts + 1] = utf8.char(code)
		else
			parts[#parts + 1] = escapes[c] or fail(stop, "bad character")
		end
	end
end

local read_value

local function read_items(text, pos, close, depth)
	local result = {}
	pos = skip(text, pos + 1)
	if text:sub(pos, pos) == close then return result, pos + 1 end
	while true do
		local key, value
		if close == "}" then
			if text:sub(pos, pos) ~= '"' then fail(pos, "name expected") end
			key, pos = read_string(text, pos)
			pos = skip(text, pos)
			if text:sub(pos, pos) ~= ":" then fail(pos, ": expected") end
			pos = pos + 1
		else
			key = #result + 1
		end
		value, pos = read_value(text, pos, depth + 1)
		if close == "}" and value == json.null then value = nil end
		result[key] = value
		pos = skip(text, pos)
		local c = text:sub(pos, pos)
		if c == close then return result, pos + 1 end
		if c ~= "," then fail(pos, ", or " .. close .. " expected") end
		pos = skip(text, pos + 1)
	end
end

function read_value(text, pos, depth)
	if depth > 100 then fail(pos, "too many levels") end
	pos = skip(text, pos)
	local c = text:sub(pos, pos)
	if c == "{" then return read_items(text, pos, "}", depth) end
	if c == "[" then return read_items(text, pos, "]", depth) end
	if c == '"' then return read_string(text, pos) end
	local word = text:match("^%a+", pos)
	if word == "true" then return true, pos + 4 end
	if word == "false" then return false, pos + 5 end
	if word == "null" then return json.null, pos + 4 end
	local number = text:match("^-?%d+%.?%d*[eE]?[+-]?%d*", pos)
	if number and tonumber(number) then
		return tonumber(number), pos + #number
	end
	fail(pos, "value expected")
end

-- Returns the value, or nil and a message
function json.decode(text)
	local ok, value, pos = pcall(read_value, text, 1, 0)
	if not ok then
		return nil, type(value) == "table" and value.json or tostring(value)
	end
	if skip(text, pos) <= #text then
		return nil, "text after the end at position " .. pos
	end
	return value
end

return json
