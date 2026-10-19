-- m12-watch.lua - the town watch answering a monster in town: the HUD's
-- line and the guards on screen (M12, U12.4; G9's message and call)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still at noon, the town watch on (ai.town-watch).
-- The player is taken to Daggerfall's streets.  One PNG per step:
--   01-watch-called   a rat 6 m ahead in the street; the watch is called
--                     (lf.watch.call): "The watch answers: N guards come
--                     for the Rat." among the HUD messages, guards about
--   02-watch-fight    a few seconds on: the guards at the rat
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1200

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ai.town-watch", true)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

-- stands @distance from (@x, @y, @z) on the player's side, looking at
-- its point @lift above the floor
local function stand_before(x, y, z, distance, lift)
	local dx, dz = lf.player.x() - x, lf.player.z() - z
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, -1, 1
	end
	lf.player.stop()
	lf.player.teleport(x + dx / length * distance, y, z + dz / length * distance)
	local eye = 1.6
	local pitch = math.deg(atan2(lift - eye, distance))
	lf.player.look(math.deg(atan2(x - lf.player.x(), z - lf.player.z())), pitch)
end

local rat = nil
local called = 0

local steps = {
	{ name = "01-watch-called", wait = 30, act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if rat == nil then
			local yaw = math.rad(lf.player.yaw())
			local x = lf.player.x() + math.sin(yaw) * 6.0
			local z = lf.player.z() + math.cos(yaw) * 6.0
			rat = lf.entity.spawn(0, x, lf.player.y() + 0.5, z)
			return false
		end
		if not lf.watch.is_threat(rat) then
			return false
		end
		called = lf.watch.call(rat)
		stand_before(lf.entity.x(rat), lf.entity.y(rat), lf.entity.z(rat), 6.0, 0.3)
		return called > 0
	end, check = function()
		lf.log("watch: called", called, "defenders", lf.watch.defenders())
		lf.test.assert(called >= 1, "guards answered")
		lf.test.assert(lf.watch.defenders() >= 1, "defenders stand")
	end },

	{ name = "02-watch-fight", wait = 120, act = function()
		if not lf.entity.is_dead(rat) then
			stand_before(lf.entity.x(rat), lf.entity.y(rat), lf.entity.z(rat), 7.0, 0.3)
		end
	end, check = function()
		lf.log("watch: rat dead", tostring(lf.entity.is_dead(rat)), "defenders", lf.watch.defenders())
		lf.test.assert_eq(lf.watch.calls(), 1, "one call answered")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the view: close them until none came for a second
local quiet = 0

local function settle()
	if lf.ui.is_open("message-box") then
		local guard = 0
		while lf.ui.is_open("message-box") and guard < 16 do
			lf.ui.close("message-box")
			guard = guard + 1
		end
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local settled = false

local function advance()
	if not settled then
		settled = settle()
		return
	end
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
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready and not step.ready() then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			return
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

-- a script error fails the run at once instead of timing out
function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
