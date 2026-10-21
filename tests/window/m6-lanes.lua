-- m6-lanes.lua - the merged lanes in the game window: the automap, the
-- travel map, the town map and the M6 contract's quest journal root
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start \
--             --saves-dir DIR --script tests/window/m6-lanes.lua
--
-- Added by the M6 contract, which made the lanes' windows window kinds:
-- the automap opens inside Privateer's Hold (M), the travel map outside
-- Daggerfall (V), the town map outside (M), the quest journal (L) on its
-- LGBK00I0 page (laid out by U6.7).  The windows hold the
-- simulation, so the script advances from draw-hud.  The PNGs are the
-- record of what was drawn: the maps centred on the 320x200 canvas, the
-- rain or snow of the weather view outside when it rains.

local SHOT_LIMIT = 600

-- closes the quest message boxes (the tutorial's question, letters) that
-- the quick start's quests open over the world, one queued box at a time
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{ name = "01-automap", wait = 60,
	  act = function()
		lf.test.assert(lf.automap.open(), "the automap opens inside")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("automap"), "the automap is a window kind")
		lf.test.assert(lf.ui.any_open(), "the automap holds the game")
		lf.automap.close()
		lf.test.assert(not lf.ui.any_open(), "the automap closed")
	  end },
	{ name = "02-outside", wait = 120,
	  act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	  end },
	{ name = "03-travel-map", wait = 60,
	  act = function()
		dismiss_messages()
		lf.ui.open("travel-map")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("travel-map"), "the travel map opens outside")
		lf.ui.close("travel-map")
		lf.test.assert(not lf.ui.any_open(), "the travel map closed")
	  end },
	{ name = "04-town-map", wait = 60,
	  act = function()
		dismiss_messages()
		lf.automap.open()
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("exterior-automap"), "the town map opens outside")
		lf.automap.close()
	  end },
	{ name = "05-quest-journal", wait = 30,
	  act = function()
		dismiss_messages()
		lf.ui.open("quest-journal")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("quest-journal"), "the quest journal opens")
		lf.ui.close("quest-journal")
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
		if frames >= step.wait then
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
