-- m13-survival.lua - survival on screen: the HUD indicators and a campfire (M13, U13.7)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- (Privateer's Hold), god mode, the clock still, survival on.  One PNG
-- per step:
--   01-hud-needs      bottom left, above the vitals: the five bars (F
--                     hungry orange, D parched orange, R tired yellow, W
--                     soaked orange, T the dungeon's chill in blue); a
--                     campfire a pace ahead, its flame flickering
--   02-by-the-fire    after an hour by the fire: drier (W lower), warmer
--                     (T toward comfort), the fire still burning
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("survival.enabled", true)
lf.config_set("survival.damage", false)
lf.config_set("survival.auto-consume", false)

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local wet_before = 0

local steps = {
	{ name = "01-hud-needs", wait = 20,
	  act = function()
		lf.test.assert(lf.survival.enabled(), "survival is on")
		lf.survival.set("hunger", 900)
		lf.survival.set("thirst", 85)
		lf.survival.set("sleep", 5)
		lf.survival.set("wetness", 150)
		lf.test.assert_eq(lf.survival.stage("hunger"), "hungry", "hungry")
		lf.test.assert_eq(lf.survival.stage("thirst"), "parched", "parched")
		lf.test.assert_eq(lf.survival.stage("wetness"), "soaked", "soaked")
		-- the dungeon's air: below comfort
		lf.test.assert(lf.survival.natural() < -10, "the dungeon is cold")
		lf.survival.advance(1)
		lf.test.assert(lf.survival.level("temperature") < 0, "the felt temperature is cold")
		-- a campfire a pace ahead, looking a little down at it
		lf.survival.add("firewood", 2)
		lf.survival.add("tinder", 1)
		lf.player.look(0, -20)
		lf.test.assert(lf.survival.campfire(), "a campfire is lit")
		lf.test.assert_eq(lf.survival.fires(), 1, "one fire burns")
		lf.log("fire", lf.survival.fire(0))
		wet_before = lf.survival.get("wetness")
	  end },
	{ name = "02-by-the-fire", wait = 20,
	  act = function()
		local cold = lf.survival.temperature()
		lf.survival.advance(60)
		lf.test.assert(lf.survival.get("wetness") < wet_before, "drier by the fire")
		lf.test.assert(lf.survival.temperature() >= cold, "no colder by the fire")
		lf.test.assert_eq(lf.survival.fires(), 1, "the fire still burns")
		lf.log("status", lf.survival.status())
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
		step.act()
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if lf.ui.is_open("message-box") then
			dismiss_messages()
		end
		if frames >= step.wait then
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
