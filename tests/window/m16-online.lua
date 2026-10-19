-- m16-online.lua - the online feature in the game window, offline (M16)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start --set features.online=true --set online.server=localhost:7710
--
-- Run by `make test-window` (tests/window/README.org).  The online feature
-- switched on with a realm named but no realm running: the client exists
-- and stays offline (the HUD's indicator stays hidden while offline), and
-- its window opens over the game with the server and the account.  The realm's own
-- behaviour (log-in, presence, groups, multiboxing, server mods) is
-- covered by the hermetic realm tests (test-online-*, test-multibox*,
-- test-server-mods); this script checks what is drawn.  One PNG per step:
--   01-online-hud       the dungeon with the online feature on, offline:
--                       the plain HUD, no indicator
--   02-online-window    the online window: the server, the account, the
--                       log-in buttons
-- Advances from draw-hud (once per drawn frame), as sandbox.lua.

local WAIT = 90
local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{
		name = "01-online-hud",
		act = function()
			lf.test.assert(lf.online.state() == "offline",
				"the online feature is on and offline: " .. tostring(lf.online.state()))
			lf.test.assert(lf.online.realm() == "", "no realm while offline")
			lf.test.assert(lf.online.near() == 0, "nothing replicated while offline")
		end,
	},
	{
		name = "02-online-window",
		act = function()
			lf.test.assert(lf.online.open_window(), "the online window opens")
			lf.test.assert(lf.ui.is_open("online"), "the online window is open")
			lf.test.assert(lf.online.status() ~= "", "the window has a status line")
		end,
	},
}

local index = 1
local phase = "act"
local frames = 0

function frame()
	frames = frames + 1
	local step = steps[index]
	if step == nil then
		return
	end
	if phase == "act" then
		dismiss_messages()
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if step.name ~= "02-online-window" then
			dismiss_messages()
		end
		if frames >= WAIT then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			index = index + 1
			phase = "act"
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
