-- SPDX-FileCopyrightText: 2026 Manuele Conti
-- SPDX-License-Identifier: BSD-3-Clause
--
-- Window "About" of applications which do not have their own. The name of the
-- application is in arguments.

local ui = require "ui"
local settings = require "helenos.settings"

local name = table.concat(arg, " ")
local system = settings.about()
if name == "" then name = "HelenOS" end

local win = ui.window { title = "About " .. name, width = 360, height = 200,
	icon = "info" }
win:label { x = 20, y = 36, w = -20, text = name, size = 22,
	align = "center" }
win:label { x = 20, y = 78, w = -20, align = "center",
	text = "Running on HelenOS " .. system.release }
win:label { x = 20, y = 100, w = -20, align = "center",
	color = ui.colors.dim, text = system.codename }
win:button { x = 120, y = -46, w = 120, text = "Close",
	on_click = function() win:close() end }

ui.run()
