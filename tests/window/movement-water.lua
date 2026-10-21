-- movement-water.lua - dungeon water as the player sees it: the surface
-- from above, the view under it, and the surface from below
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start \
--             --saves-dir DIR --script tests/window/movement-water.lua
--
-- Maorn's Guard (Alik'r Desert) floods part of its dungeon: the arena2
-- movement test found a floor at y 1.62 under water at y 6.2 there
-- (x 2.5, z -29.7).  What to look for in the PNGs (docs/physics/water.org):
-- 01 a translucent, teal-tinted water plane wearing the desert water
-- tile, the walls and floor visible through it; 02 the view from the
-- flooded floor tinted dark green (UnderwaterFog's colour); 03 looking up
-- from just under the surface, the plane seen from below.  The movement
-- feature draws both (until LfGame does, lane request).
--
-- The quick start's message boxes (the tutorial's question) are closed
-- before every shot, which asserts no window covers the view.
--
-- Advances from draw-hud (once per drawn frame), as m3-windows.lua.

local SHOT_LIMIT = 600

-- closes the quest message boxes the quick start's quests open (the
-- tutorial's question, letters): none may cover a shot
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local X, Z = 2.5, -29.7
local FLOOR, SURFACE = 1.62, 6.2

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local steps = {
	{ name = "01-water-surface", wait = 2,
	  act = function()
		lf.world.enter_dungeon("Maorn's Guard", "Alik'r Desert")
		lf.test.assert_eq(lf.world.space(), "dungeon", "inside Maorn's Guard")
		-- above the water (falling into it: the shot is taken at once),
		-- looking down at the surface
		lf.player.teleport(X, SURFACE + 1.2, Z)
		lf.player.look(0, -60)
	  end },
	{ name = "02-under-water", wait = 60,
	  act = function()
		lf.player.teleport(X, FLOOR + 0.05, Z)
		lf.player.look(90, 0)
	  end,
	  check = function()
		-- no gravity and no buoyancy: the swimmer stays on the floor
		lf.test.assert(math.abs(lf.player.y() - FLOOR) < 0.3, "the swimmer stays down")
	  end },
	{ name = "03-surface-from-below", wait = 60,
	  act = function()
		lf.player.teleport(X, SURFACE - 2.2, Z)
		lf.player.look(0, 60)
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
		dismiss_messages()
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if lf.ui.is_open("message-box") then
			dismiss_messages()
		end
		if frames >= step.wait then
			lf.test.assert(not lf.ui.any_open(), step.name .. ": no window covers the water")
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
