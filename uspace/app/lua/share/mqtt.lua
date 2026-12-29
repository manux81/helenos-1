-- MQTT 3.1.1 client
--
-- Everything is done in the background, a window works meanwhile. It is
-- described in /usr/share/lua/network.txt.

local core = require "helenos.core"
local tcp = require "helenos.tcp"

local mqtt = {}
local Client = {}
Client.__index = Client

local CONNECT, CONNACK, PUBLISH, PUBACK = 1, 2, 3, 4
local SUBSCRIBE, SUBACK, UNSUBSCRIBE, UNSUBACK = 8, 9, 10, 11
local PINGREQ, PINGRESP, DISCONNECT = 12, 13, 14
local MAX_PACKET = 1024 * 1024

local REFUSED = {
	"the broker does not support this version of the protocol",
	"the broker has refused the name of the client",
	"the broker is not available",
	"the broker has refused the user name or the password",
	"the broker has refused the user name or the password"
}

local function length(n)
	local out = {}
	repeat
		local byte = n % 128
		n = n // 128
		out[#out + 1] = string.char(n > 0 and byte + 128 or byte)
	until n == 0
	return table.concat(out)
end

local function packet(kind, flags, body)
	return string.char(kind << 4 | flags) .. length(#body) .. body
end

-- Does a topic belong to a filter with + and #?
function mqtt.matches(filter, topic)
	-- Topics of the broker itself are only for those who ask for them
	if topic:sub(1, 1) == "$" and filter:sub(1, 1) ~= "$" then return false end
	local parts = {}
	for part in (topic .. "/"):gmatch("([^/]*)/") do parts[#parts + 1] = part end
	local i = 0
	for part in (filter .. "/"):gmatch("([^/]*)/") do
		if part == "#" then return true end
		i = i + 1
		if not parts[i] or part ~= "+" and part ~= parts[i] then return false end
	end
	return i == #parts
end

local function check_topic(topic, filter)
	assert(type(topic) == "string" and #topic > 0 and #topic < 65536,
		"topic expected")
	assert(filter or not topic:find("[+#]"),
		"a topic for publishing cannot contain + or #")
end

-- Start to connect. Options are host, port, user, password, id, keep_alive,
-- will = { topic, message, retain }, reconnect, and functions on_connect(client),
-- on_message(topic, message, retained) and on_close(reason).
function mqtt.connect(options)
	assert(type(options) == "table" and type(options.host) == "string",
		"table with host expected")
	local self = setmetatable({ options = options, subscriptions = {},
		next_id = 0, waiting = {} }, Client)
	self.keep_alive = options.keep_alive or 60
	self.id = options.id or string.format("helenos-%d-%d", core.task_id(),
		math.random(0, 0xffffff))
	self:open()
	if package.loaded.ui and options.timer ~= false then
		self.timer = package.loaded.ui.timer(0.1, function()
			self.changed = false
			self:step()
			return self.changed
		end)
		self.timer.quiet = true
	end
	return self
end

function Client:open()
	self.connected = false
	self.greeted = false
	self.input = ""
	self.started = core.time()
	local message
	self.socket, message = tcp.connect(self.options.host,
		self.options.port or 1883)
	if not self.socket then self:lost(message) end
end

-- The connection does not work any more
function Client:lost(reason)
	local socket = self.socket
	self.socket, self.connected = nil, false
	self.error = reason
	self.changed = true
	if socket then socket:close() end
	if self.options.on_close then self.options.on_close(reason) end
	if self.options.reconnect and not self.closed and not self.refused then
		self.retry = core.time() + (self.delay or 1)
		self.delay = math.min((self.delay or 1) * 2, 60)
	end
end

function Client:write(data)
	local ok, message = self.socket:send(data)
	if not ok then
		self:lost(message)
		return nil, message
	end
	self.sent = core.time()
	return true
end

function Client:greet()
	local o = self.options
	local flags = 2
	local body = { string.pack(">s2", self.id) }
	if o.will then
		flags = flags | 4 | (o.will.retain and 32 or 0)
		body[#body + 1] = string.pack(">s2s2", o.will.topic,
			o.will.message or "")
	end
	if o.user and o.user ~= "" then
		flags = flags | 128
		body[#body + 1] = string.pack(">s2", o.user)
		if o.password and o.password ~= "" then
			flags = flags | 64
			body[#body + 1] = string.pack(">s2", o.password)
		end
	end
	self.greeted = true
	self:write(packet(CONNECT, 0, string.pack(">s2BBI2", "MQTT", 4, flags,
		self.keep_alive) .. table.concat(body)))
end

function Client:packet_id()
	self.next_id = self.next_id % 65535 + 1
	return self.next_id
end

function Client:send_subscribe(filter, qos)
	return self:write(packet(SUBSCRIBE, 2, string.pack(">I2s2B",
		self:packet_id(), filter, qos)))
end

function Client:handle(kind, flags, body)
	if kind == CONNACK then
		local code = body:byte(2)
		if code ~= 0 then
			self.refused = true
			self:lost(REFUSED[code] or "the broker has refused us")
			return
		end
		self.connected, self.error, self.delay = true, nil, nil
		self.changed = true
		for filter, qos in pairs(self.subscriptions) do
			if self.socket then self:send_subscribe(filter, qos) end
		end
		-- Those which were not confirmed before the connection was lost
		for id, p in pairs(self.waiting) do
			if self.socket then
				self:write(packet(PUBLISH, p.flags | 8, string.pack(">s2I2",
					p.topic, id) .. p.message))
			end
		end
		if self.options.on_connect then self.options.on_connect(self) end
	elseif kind == PUBLISH then
		local topic, pos = string.unpack(">s2", body)
		local qos = flags >> 1 & 3
		if qos > 0 then
			local id
			id, pos = string.unpack(">I2", body, pos)
			self:write(packet(PUBACK, 0, string.pack(">I2", id)))
		end
		self.changed = true
		if self.options.on_message then
			self.options.on_message(topic, body:sub(pos), flags & 1 == 1)
		end
	elseif kind == PUBACK then
		self.waiting[string.unpack(">I2", body)] = nil
	elseif kind == SUBACK and body:byte(3) == 128 then
		self.error = "the broker has refused a subscription"
	elseif kind == PINGRESP then
		self.ping = nil
	end
end

-- Take the first whole packet from the input
function Client:next_packet()
	local size, shift, pos = 0, 0, 2
	while true do
		local byte = self.input:byte(pos)
		if not byte then return nil end
		size = size | (byte & 127) << shift
		pos = pos + 1
		if byte < 128 then break end
		shift = shift + 7
		if shift > 21 then return nil, "the broker does not speak MQTT" end
	end
	if size > MAX_PACKET then return nil, "a message is too long" end
	if #self.input < pos + size - 1 then return nil end
	local first = self.input:byte()
	local body = self.input:sub(pos, pos + size - 1)
	self.input = self.input:sub(pos + size)
	return first >> 4, first & 15, body
end

-- Process what has come. Programs without a window have to call it, it can wait
-- for some seconds.
function Client:step(seconds)
	if self.closed then return nil, "closed" end
	if not self.socket then
		if self.retry and core.time() >= self.retry then
			self.retry = nil
			self:open()
		elseif not self.retry then
			return nil, self.error
		elseif seconds then
			core.sleep(math.min(seconds, 0.2))
		end
		return true
	end
	if not self.greeted then
		local ready, message = self.socket:ready(seconds)
		if ready == nil then
			self:lost(message)
			return nil, message
		end
		if ready then self:greet() end
		return true
	end

	local data, message = self.socket:receive(seconds)
	if data and #data > 0 then
		self.input = self.input .. data
		self.last = core.time()
		while self.socket do
			local kind, flags, body = self:next_packet()
			if not kind then
				if flags then self:lost(flags) end
				break
			end
			local ok, problem = pcall(self.handle, self, kind, flags, body)
			if not ok then
				if self.options.on_error then
					self.options.on_error(problem)
				else
					error(problem, 0)
				end
			end
		end
	elseif not data then
		self:lost(message)
		return nil, message
	end

	local now = core.time()
	if self.socket and not self.connected and now - self.started > 20 then
		self:lost("the broker does not answer")
	elseif self.connected and self.keep_alive > 0 then
		if self.ping and now - self.ping > 20 then
			self:lost("the broker does not answer")
		elseif not self.ping and now - self.sent > self.keep_alive * 0.7 then
			self.ping = now
			self:write(packet(PINGREQ, 0, ""))
		end
	end
	return self.socket and true or nil, self.error
end

-- Send a message. With qos = 1 it is sent again if the connection is lost.
function Client:publish(topic, message, options)
	check_topic(topic)
	options = options or {}
	message = tostring(message or "")
	local qos = options.qos or 0
	assert(qos == 0 or qos == 1, "qos can be 0 or 1")
	local flags = qos << 1 | (options.retain and 1 or 0)
	local head = string.pack(">s2", topic)
	if qos == 1 then
		local id = self:packet_id()
		self.waiting[id] = { topic = topic, message = message, flags = flags }
		head = head .. string.pack(">I2", id)
	end
	if not self.connected then
		if qos == 1 then return true end
		return nil, self.error or "not connected"
	end
	return self:write(packet(PUBLISH, flags, head .. message))
end

-- Get messages of a topic, the filter can contain + and #
function Client:subscribe(filter, qos)
	check_topic(filter, true)
	self.subscriptions[filter] = qos or 0
	-- It is sent after the connection is made
	if not self.connected then return true end
	return self:send_subscribe(filter, qos or 0)
end

function Client:unsubscribe(filter)
	check_topic(filter, true)
	self.subscriptions[filter] = nil
	if not self.connected then return true end
	return self:write(packet(UNSUBSCRIBE, 2, string.pack(">I2s2",
		self:packet_id(), filter)))
end

function Client:close()
	if self.closed then return end
	self.closed = true
	if self.timer then self.timer:stop() end
	if self.socket then
		if self.connected then self.socket:send(packet(DISCONNECT, 0, "")) end
		self.socket:close()
	end
	self.socket, self.connected = nil, false
end

return mqtt
