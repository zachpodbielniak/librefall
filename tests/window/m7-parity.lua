-- m7-parity.lua - the M7 parity windows and HUD parts in the game window
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start \
--             --saves-dir DIR --script tests/window/m7-parity.lua
--
-- U7.3 (m7-parity): the large HUD (MAIN00I0.IMG with the portrait, the
-- vitals, the mode and the heading) and back, the interaction mode icon
-- beside the small vitals, the transport window (MOVE00I0.IMG with the
-- missing horse, cart and ship greyed by MOVE01I0.IMG), the player
-- history (LGBK00I0.IMG), the book reader (BOOK00I0.IMG with the first
-- book of the user's BOOKS), and
-- outside the third-person body: the race's townsperson seen from
-- behind, standing and walking (in the entrance's trench the squeezed
-- spring arm puts the eye in the head; every third-person shot asserts
-- the camera has room around it).  The windows hold the simulation, so the
-- script advances from draw-hud.

local SHOT_LIMIT = 600

-- closes the quest message boxes the quick start's quests open
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{ name = "00-settle", wait = 90,
	  act = function()
		dismiss_messages()
	  end },
	{ name = "01-large-hud", wait = 30,
	  act = function()
		dismiss_messages()
		lf.config_set("ui.large-hud", true)
	  end,
	  check = function()
		lf.test.assert(not lf.ui.any_open(), "no window over the large HUD")
	  end },
	{ name = "02-small-hud-mode-icon", wait = 30,
	  act = function()
		lf.config_set("ui.large-hud", false)
	  end },
	{ name = "03-transport", wait = 20,
	  act = function()
		dismiss_messages()
		lf.ui.open("transport")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("transport"), "the transport window opens")
		lf.ui.close("transport")
	  end },
	{ name = "04-player-history", wait = 20,
	  act = function()
		lf.ui.open("player-history")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("player-history"), "the history window opens")
		lf.ui.close("player-history")
	  end },
	{ name = "05-book", wait = 20,
	  act = function()
		lf.ui.open("book-reader")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("book-reader"), "the book reader opens")
		lf.ui.close("book-reader")
		lf.test.assert(not lf.ui.any_open(), "every window closed")
	  end },
	{ name = "06-outside", wait = 120,
	  act = function()
		lf.world.exit()
	  end },
	{ name = "07-body-in-entrance", wait = 30,
	  act = function()
		dismiss_messages()
		lf.set_camera_mode("third-person")
	  end,
	  check = function()
		-- M7 acceptance: the player stands in the entrance's trench, too
		-- narrow for the spring arm: the eye moves into the head (no
		-- half body, no wall across the view) and keeps room around it
		-- (0.3, LF_CAMERA_RIG_CLEARANCE)
		local room = lf.test.camera_clearance()
		lf.test.assert(room >= 0.29, "07: the camera has room around it (" .. room .. ")")
	  end },
	{ name = "08-body-walking", wait = 90,
	  act = function()
		-- out of the trench: the arm has room, the body walks ahead
		lf.player.move(1, 0)
	  end,
	  check = function()
		local room = lf.test.camera_clearance()
		lf.test.assert(room >= 0.29, "08: the camera has room around it (" .. room .. ")")
		lf.player.stop()
	  end },
	{ name = "09-body-standing", wait = 30,
	  check = function()
		local room = lf.test.camera_clearance()
		lf.test.assert(room >= 0.29, "09: the camera has room around it (" .. room .. ")")
		lf.set_camera_mode("first-person")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		-- the quick start's quests keep opening boxes (the tutorial's
		-- question, letters): none may cover a shot
		if lf.ui.is_open("message-box") then
			dismiss_messages()
			frames = 0
		elseif frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
