-- m4-lighting.lua - milestone 4 lighting as the player sees it: Privateer's
-- Hold lit by its torches and the player's torch, Daggerfall at noon and at
-- midnight, and a building interior
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start \
--             --saves-dir DIR --script tests/window/m4-lighting.lua
--
-- Each step acts, waits, writes a PNG (lf.test.screenshot) and checks the
-- lighting state lf.lighting reports.  What to look for in the PNGs
-- (docs/world/lighting.org): the dungeon dark between its torches with a
-- warm pool of light around the player, lit flats bright, nothing black
-- or inside-out; the same view unlit for comparison; Daggerfall at noon
-- shaded by the sun (faces turned away darker, never black); the
-- interior lit by its candles and lamps; Daggerfall at midnight dark blue
-- with the city lights and the torch.  The clock is moved forward to
-- 12:00 and 00:00 with lf.world.advance_to_hour() and stopped
-- (world.time-scale 0) so each shot shows that hour.
--
-- The quick start's message boxes (the tutorial's question) are closed
-- as they open: they cover the view and hold the game.
--
-- Advances from draw-hud (once per drawn frame), as m3-windows.lua.

-- drawn frames a step may wait for its screenshot or condition
local SHOT_LIMIT = 600
local WAIT_LIMIT = 6000

-- drawn frames the midnight lighting must hold before its shot
local NIGHT_FRAMES = 30
night_frames = 0

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.config_set("debug.god-mode", true)
-- the clock stands still: every shot is at the hour the script set
lf.config_set("world.time-scale", 0)

-- LuaJIT (Lua 5.1): math.atan takes one argument; see m3-fight-loot-save.lua
local atan2 = math.atan2 or math.atan

-- the index of the light nearest the player, or nil
local function nearest_light()
	local best, best_d = nil, nil
	for i = 0, lf.lighting.lights() - 1 do
		local dx = lf.lighting.light_x(i) - lf.player.x()
		local dy = lf.lighting.light_y(i) - lf.player.y()
		local dz = lf.lighting.light_z(i) - lf.player.z()
		local d = dx * dx + dy * dy + dz * dz
		if best_d == nil or d < best_d then
			best, best_d = i, d
		end
	end
	return best
end

-- moves @fraction of the way to light @i (keeping the player's height)
-- and looks at it
local function approach_light(i, fraction)
	local lx, lz = lf.lighting.light_x(i), lf.lighting.light_z(i)
	local px, py, pz = lf.player.x(), lf.player.y(), lf.player.z()
	lf.player.stop()
	lf.player.teleport(px + (lx - px) * fraction, py, pz + (lz - pz) * fraction)
	lf.player.look(math.deg(atan2(lx - lf.player.x(), lz - lf.player.z())), -10)
end

local steps = {
	{ name = "01-dungeon-lit", wait = 90,
	  check = function()
		lf.test.assert(lf.lighting.enabled(), "lighting is on")
		lf.test.assert(lf.lighting.lights() > 0, "Privateer's Hold has lights")
		lf.test.assert(lf.lighting.torch(), "the torch burns in the dungeon")
		lf.test.assert(lf.lighting.torch_radius() > 0, "the torch reaches")
		lf.test.assert(lf.lighting.ambient() < 0.2, "dungeon ambient is dim")
		lf.test.assert(not lf.lighting.sun(), "no sun underground")
		lf.log("dungeon lights", lf.lighting.lights(), "ambient", lf.lighting.ambient())
	  end },
	{ name = "02-dungeon-turned", wait = 10,
	  act = function()
		lf.player.look((lf.player.yaw() + 180) % 360, 0)
	  end },
	{ name = "03-dungeon-light-pool", wait = 30,
	  act = function()
		local i = nearest_light()
		lf.test.assert(i ~= nil, "a light to walk to")
		lf.log("walking to light", i, "radius", lf.lighting.light_radius(i))
		approach_light(i, 0.6)
	  end },
	{ name = "04-dungeon-unlit", wait = 5,
	  act = function()
		lf.lighting.set_enabled(false)
	  end,
	  check = function()
		lf.test.assert(not lf.lighting.enabled(), "the debug switch turned lighting off")
		lf.lighting.set_enabled(true)
	  end },
	{ name = "05-daggerfall-day", wait = 240,
	  act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.player.look(0, 5)
	  end,
	  check = function()
		lf.test.assert_eq(lf.world.space(), "exterior", "outside in Daggerfall")
		lf.test.assert(lf.lighting.sun(), "the sun shines by day")
		lf.test.assert(not lf.lighting.torch(), "no torch by day")
		lf.test.assert(math.abs(lf.world.hour() - 12) < 0.01, "the shot is at noon")
		lf.log("noon: hour", lf.world.hour(), "ambient", lf.lighting.ambient(),
		       "sun", lf.lighting.sun(0))
	  end },
	{ name = "06-interior", wait = 90,
	  before = function()
		return lf.world.building_door(0) ~= nil
	  end,
	  act = function()
		-- the first building whose door opens at noon (homes are locked)
		local outcome = nil
		local i = 0
		while lf.world.building_door(i) ~= nil and outcome ~= "entered-building" and i < 200 do
			lf.player.approach(lf.world.building_door(i))
			outcome = lf.player.activate()
			i = i + 1
		end
		lf.test.assert_eq(outcome, "entered-building", "a building opens")
	  end,
	  check = function()
		lf.test.assert_eq(lf.world.space(), "interior", "inside the building")
		lf.test.assert(lf.lighting.ambient() > 0.1, "the interior is not black")
		lf.log("interior lights", lf.lighting.lights(), "ambient", lf.lighting.ambient())
	  end },
	{ name = "07-interior-turned", wait = 10,
	  act = function()
		lf.player.look((lf.player.yaw() + 180) % 360, 0)
	  end },
	{ name = "08-daggerfall-night", wait = 30,
	  act = function()
		lf.player.approach(lf.world.nearest("static-door"))
		lf.test.assert_eq(lf.player.activate(), "exited", "out of the building")
		-- forward to midnight; the session sees the hour at its next tick
		lf.world.advance_to_hour(0)
	  end,
	  after = function()
		-- full night: the ambient at its floor (exterior-night x exposure)
		-- for a few frames, so the sky has followed too
		if lf.world.space() == "exterior" and lf.lighting.torch() and lf.lighting.ambient() < 0.16 then
			night_frames = night_frames + 1
		end
		return night_frames > NIGHT_FRAMES
	  end,
	  ready = function()
		lf.config_set("world.time-scale", 0)
		-- from the doorstep, look towards the nearest city light
		local i = nearest_light()
		if i ~= nil then
			approach_light(i, 0.0)
		end
	  end,
	  check = function()
		lf.test.assert(lf.lighting.torch(), "the torch burns at night")
		lf.test.assert(lf.lighting.lights() > 0, "the city lights are on")
		lf.test.assert(lf.world.hour() < 0.01, "the shot is at midnight")
		lf.log("midnight: hour", lf.world.hour(), "lights", lf.lighting.lights(),
		       "ambient", lf.lighting.ambient())
	  end },
	{ name = "09-daggerfall-night-turned", wait = 10,
	  act = function()
		lf.player.look((lf.player.yaw() + 180) % 360, -5)
	  end },
}

-- closes the quest message boxes the quick start's quests open (the
-- tutorial's question, letters): none may cover a shot, and while one is
-- open the game (its clock, its lighting) holds
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if lf.ui.is_open("message-box") then
		dismiss_messages()
		if phase == "wait" then
			frames = 0
		end
	end
	if phase == "act" then
		-- a step may wait for a condition before acting (streaming) ...
		if step.before and not step.before() then
			lf.test.assert(frames < WAIT_LIMIT, step.name .. ": ready to act")
			return
		end
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "after"
		frames = 0
	elseif phase == "after" then
		-- ... and after acting (the clock reaching the night)
		if step.after and not step.after() then
			lf.test.assert(frames < WAIT_LIMIT, step.name .. ": its condition is met")
			return
		end
		if step.ready then
			step.ready()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames >= step.wait then
			lf.test.assert(not lf.ui.any_open(), step.name .. ": no window covers the view")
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
