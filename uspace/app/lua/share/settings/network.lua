-- Settings: addresses, routes and names in the network

local ui = require "ui"
local settings = require "helenos.settings"
local try = require("settings.view").try

local function default_name(list, base)
	local used = {}
	for _, item in ipairs(list) do used[item.name] = true end
	local i = 1
	while used[base .. i] do i = i + 1 end
	return base .. i
end

local function link_page(id, name)
	return { name = name, unlisted = true, live = true, build = function(p)
		local net = settings.network() or { links = {}, addresses = {} }
		for _, link in ipairs(net.links) do
			if link.id == id then
				p:group()
				p:info { title = "Hardware address", value = link.mac }
				p:info { title = "Largest packet", value = link.mtu .. " bytes" }
			end
		end
		p:group("Addresses", "Addresses added here stay after a restart if the " ..
			"system is installed on a disk.")
		for _, a in ipairs(net.addresses) do
			if a.link == id then
				p:menu { title = a.address, text = a.name, items = {
					{ text = "Remove", icon = "close", on_click = function()
						if ui.ask("Network", "Remove the address " ..
						    a.address .. "?", "Remove", "Cancel") then
							try(settings.remove_address(a.id))
						end
					end } } }
			end
		end
		p:button { title = "Add an address", button = "Add...",
			text = "With the size of the network, like 192.168.1.20/24",
			on_click = function()
				local text = ui.prompt("Add Address", "Address/size:", "")
				if text and text ~= "" then
					try(settings.add_address(id, text,
						default_name(net.addresses, "static")))
				end
			end }
	end }
end

return { name = "Network", icon = "network", live = true,
	keywords = "ip address router gateway internet ethernet dhcp",
	build = function(p)
		local net, message = settings.network()
		p:group("Connections")
		if not net then
			p:info { title = "The network does not work", text = message }
			return
		end
		for _, link in ipairs(net.links) do
			local value = "No address"
			for _, a in ipairs(net.addresses) do
				if a.link == link.id and (value == "No address" or
				    not a.address:find(":", 1, true)) then
					value = a.address
				end
			end
			local name = link.name:match("[^/]*$")
			p:link { title = name, value = value, icon = "network",
				page = link_page(link.id, name) }
		end
		if #net.links == 0 then
			p:info { title = "There is no network card" }
		end

		p:group("Names")
		p:setting("network.dns", { question = "Address of the server:" })

		p:group("Routes")
		for _, r in ipairs(net.routes) do
			p:menu { title = (r.dest == "0.0.0.0/0" or r.dest == "::/0") and
				"Everywhere" or r.dest, text = r.name, value = r.router,
				items = { { text = "Remove", icon = "close",
					on_click = function()
						if ui.ask("Network", "Remove the route to " .. r.dest ..
						    "? Computers behind it will not be reachable.",
						    "Remove", "Cancel") then
							try(settings.remove_route(r.id))
						end
					end } } }
		end
		p:button { title = "Add a router", button = "Add...",
			text = "It connects this network with others",
			on_click = function()
				local router = ui.prompt("Add Router", "Address of the router:")
				if not router or router == "" then return end
				local dest = ui.prompt("Add Router", "Network behind it:",
					router:find(":", 1, true) and "::/0" or "0.0.0.0/0")
				if dest and dest ~= "" then
					try(settings.add_route(dest, router,
						default_name(net.routes, "route")))
				end
			end }
	end }
