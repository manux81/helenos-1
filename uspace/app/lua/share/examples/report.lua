-- A report with everything that a document can have

local print = require "helenos.print"

local MONTHS = { "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" }
local income = { 18200, 19750, 21300, 20900, 24100, 27850 }
local costs = { 14100, 14900, 15200, 16800, 17050, 18300 }

local doc = print.document {
	title = "Half-year report",
	header = { "Example Company", nil, "{date}" },
	footer = { "{title}", nil, "Page {page} of {pages}" }
}

local total, spent = 0, 0
for i in ipairs(MONTHS) do
	total, spent = total + income[i], spent + costs[i]
end

doc:heading("Half-year report")
doc:paragraph({ "Income in the second half of the year was ",
	{ string.format("%d EUR", total), bold = true }, " and costs were ",
	{ string.format("%d EUR", spent), bold = true },
	". All numbers in this example are made up." }, { align = "justify" })
doc:list {
	"Income has grown in five of six months.",
	"The best month was December.",
	"Costs have grown more slowly than income."
}
doc:chart { kind = "bar", title = "Income and costs (EUR)", labels = MONTHS,
	series = { { name = "Income", values = income },
		{ name = "Costs", values = costs } } }

doc:heading("Months", 2)
local rows = {}
for i, month in ipairs(MONTHS) do
	rows[i] = { month = month, income = income[i], costs = costs[i],
		profit = income[i] - costs[i] }
end
rows[#rows + 1] = { month = "Total", income = total, costs = spent,
	profit = total - spent }
doc:table { columns = { { title = "Month", field = "month" },
	{ title = "Income", field = "income" }, { title = "Costs", field = "costs" },
	{ title = "Profit", field = "profit" } }, rows = rows }

doc:heading("Where the money went", 2)
doc:chart { kind = "pie", labels = { "People", "Offices", "Travel", "Other" },
	values = { 61, 22, 9, 8 }, height = 140 }

doc:heading("Own drawing", 2)
doc:drawing(480, 90, function(g)
	for i, name in ipairs { "Order", "Work", "Check", "Delivery" } do
		local x = (i - 1) * 125
		g:box(x, 20, 100, 44, 8, i == 4 and "#3a8f5c" or "#1f5f99")
		g:text(x, 35, name, 12, "#ffffff", "bold", "center", 100)
		if i < 4 then
			g:line(x + 104, 42, x + 117, 42, "#6a727c", 1.5)
			g:polygon({ x + 116, 37, x + 123, 42, x + 116, 47 }, "#6a727c")
		end
	end
end)

local ok, message = doc:preview()
if ok == nil then error(message, 0) end
