-- Shopping list: an application with a table and saved data

local ui = require "ui"
local print = require "helenos.print"

local win = ui.window { title = "Shopping list", width = 620, height = 460,
	resizable = true, icon = "cart" }
local data = ui.load("shopping", { items = {
	{ name = "Bread", count = 1, price = 1.80 },
	{ name = "Milk", count = 1, price = 1.50 },
	{ name = "Pasta", count = 1, price = 2.00 }
} })

local function money(value)
	return string.format("%.2f €", value or 0)
end

win:label { x = 20, y = 14, w = 300, text = "Shopping list", size = 24 }
local count = win:label { x = 20, y = 48, w = 300, size = 12,
	color = ui.colors.dim }
win:label { x = -160, y = 14, w = -20, text = "Total", size = 12,
	align = "right", color = ui.colors.dim }
local total = win:label { x = -220, y = 30, w = -20, size = 24, align = "right",
	color = ui.colors.good }

local items = win:table { x = 20, y = 74, w = -20, h = -112, rows = data.items,
	editable = true, deletable = true, hint = "Add something to buy",
	columns = {
		{ field = "done", type = "check", width = 44 },
		{ field = "name", title = "Product" },
		{ field = "count", title = "Quantity", type = "number", width = 100 },
		{ field = "price", title = "Price", type = "number", width = 110,
			format = money }
	} }

local status = win:label { x = 20, y = -38, w = 280, size = 12,
	color = ui.colors.dim }

local function update(text)
	local sum = 0
	for _, item in ipairs(data.items) do
		sum = sum + (item.count or 0) * (item.price or 0)
	end
	total.text = money(sum)
	count.text = #data.items .. " items"
	status.text = text or "Click a selected row to edit it, Delete removes it"
end

local function save()
	local disk = ui.save("shopping", data)
	update(disk and "Saved" or "Saved only until the system restarts")
end

items.on_change = save

local name = win:field { x = 20, y = -100, w = -346, hint = "Product" }
local quantity = win:field { x = -336, y = -100, w = 90, hint = "Quantity" }
local price = win:field { x = -236, y = -100, w = 90, hint = "Price" }

local function number(text)
	return tonumber(((text or ""):gsub(",", ".")))
end

local function add_item(what, many, cost)
	data.items[#data.items + 1] = { name = what, count = number(many) or 1,
		price = number(cost) or 0 }
end

local function add()
	if name.text == "" then return end
	add_item(name.text, quantity.text, price.text)
	name.text, quantity.text, price.text = "", "", ""
	win:set_focus(name)
	save()
end
win:button { x = -136, y = -99, w = -20, text = "Add", primary = true,
	on_click = add }

-- The preview can also save it as PDF
local function print_list()
	local rows, sum = {}, 0
	for i, item in ipairs(data.items) do
		local price = (item.count or 0) * (item.price or 0)
		sum = sum + price
		rows[i] = { item.done and "x" or "", item.name, item.count or 0,
			money(item.price), money(price) }
	end
	local doc = print.document { title = "Shopping list",
		header = { nil, nil, "{date}" }, footer = "Page {page} of {pages}" }
	doc:heading("Shopping list")
	doc:table { rows = rows, columns = {
		{ title = "", width = 1 }, { title = "Product", width = 8 },
		{ title = "Quantity", width = 3, align = "right" },
		{ title = "Price", width = 3, align = "right" },
		{ title = "Total", width = 3, align = "right" } } }
	doc:paragraph({ "Total ", { money(sum), bold = true } },
		{ size = 14, align = "right", before = 8 })
	local ok, message = doc:preview()
	if ok == nil then ui.message("Print", message) end
end
win:button { x = -262, y = -44, w = 116, text = "Print...", icon = "print",
	on_click = print_list }

win:button { x = -136, y = -44, w = -20, text = "Export CSV",
	on_click = function()
		local path = ui.prompt("Export", "Path of the file:",
			(ui.documents_dir() or "/tmp") .. "/shopping.csv")
		if not path then return end
		local file, message = io.open(path, "w")
		if not file then return ui.message("Export", message) end
		file:write("Product;Quantity;Price\n")
		for _, item in ipairs(data.items) do
			file:write(string.format("%s;%g;%.2f\n", item.name,
				item.count or 0, item.price or 0))
		end
		file:close()
		update("Exported to " .. path)
	end }

-- What agents and other programs can do
ui.command { name = "get_items", text = "Get everything in the list",
	read = true, run = function() return data.items end }
ui.command { name = "add_item", text = "Add a product, quantity and price " ..
	"are numbers", args = { "name", "quantity", "price" }, optional = true,
	run = function(args)
		if (args.name or "") == "" then error("Name is missing.", 0) end
		add_item(args.name, args.quantity, args.price)
		save()
		return count.text .. ", total " .. total.text
	end }

win:set_focus(name)
update()
ui.run()
