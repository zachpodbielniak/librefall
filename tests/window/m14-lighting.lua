-- m14-lighting.lua - M14 (U14.1) lighting as the player sees it: shadow
-- maps, spell shadows, the volumetric air, clustered lights, the
-- time-of-day colour lookup tables
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the foes removed.  One
-- PNG per step (review them for shadow acne and peter-panning):
--   01-dungeon-classic     video.shadows off: today's look exactly
--   02-dungeon-torch       shadows high: the torch's cube shadow, walls and
--                          pillars throw shadows away from the eye's light
--   03-spell-shadow        the torch out, the Light spell shines: its shadows
--   04-dungeon-air         the volumetric air: the dust the light shines in
--   05-dungeon-clusters    clustered lights (32 a cell, stacked layers)
--   06-dungeon-lut         the time-of-day grade's dungeon table
--   07-sun-classic         Daggerfall's gate at 08:00, sunny, shadows off
--   08-sun-shadows         the same, shadows high: the gatehouse's shadow
--                          darkens the road under the arch
--   09-dusk-shafts         17:00, the air on: a low warm haze and shafts
--   10-dusk-lut            the same with the dusk lookup table
-- Advances from draw-hud, once the quick start's message boxes are
-- closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("debug.unlimited-magicka", true)
lf.config_set("world.time-scale", 0)
lf.test.assert(lf.magic.learn(5) >= 0, "Light is learnt")

local function clear_foes()
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
end

local function classic()
	lf.config_set("video.shadows", "off")
	lf.config_set("video.volumetric-air", false)
	lf.config_set("video.clustered-lights", false)
	lf.config_set("video.lut-time-of-day", false)
end

local steps = {
	{ name = "01-dungeon-classic", wait = 30, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		clear_foes()
		classic()
		lf.player.look(lf.player.yaw(), -8)
	end, check = function()
		lf.test.assert_eq(lf.lighting.shadow_passes(), 0, "no shadows by default")
		lf.test.assert(not lf.lighting.air(), "no air by default")
		lf.test.assert_eq(lf.lighting.cluster_slots(), 16, "the classic grid")
	end },

	{ name = "02-dungeon-torch", wait = 20, act = function()
		lf.config_set("video.shadows", "high")
	end, check = function()
		lf.test.assert(lf.lighting.torch(), "the torch burns")
		lf.test.assert(lf.lighting.shadow_lights() >= 1, "the torch has a cube")
		lf.test.assert(lf.lighting.shadow_ready(), "the passes rendered")
		lf.test.assert_eq(lf.lighting.shadow_cascades(), 0, "no sun underground")
	end },

	{ name = "03-spell-shadow", wait = 30, act = function()
		lf.config_set("enhancements.player-torch-light-scale", 0)
		lf.test.assert(lf.magic.cast("Light"), "Light is cast")
	end, check = function()
		lf.test.assert(not lf.lighting.torch(), "the torch is out")
		lf.test.assert(lf.lighting.shadow_lights() >= 1, "the spell light has a cube")
		lf.test.assert(lf.lighting.shadow_ready(), "the passes rendered")
	end },

	{ name = "04-dungeon-air", wait = 20, act = function()
		lf.config_set("enhancements.player-torch-light-scale", 1)
		lf.config_set("video.volumetric-air", true)
	end, check = function()
		lf.test.assert(lf.lighting.air(), "the air is on")
	end },

	{ name = "05-dungeon-clusters", wait = 20, act = function()
		lf.config_set("video.volumetric-air", false)
		lf.config_set("video.clustered-lights", true)
	end, check = function()
		lf.test.assert_eq(lf.lighting.cluster_slots(), 32, "32 lights a cluster")
	end },

	{ name = "06-dungeon-lut", wait = 20, act = function()
		lf.config_set("video.lut-time-of-day", true)
	end },

	{ name = "07-sun-classic", wait = 240, act = function()
		classic()
		lf.world.advance_to_hour(8)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.weather.set("sunny")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		-- the gate: the gatehouse's shadow on the road through it
		lf.player.look(270, -12)
		return true
	end },

	{ name = "08-sun-shadows", wait = 30, act = function()
		lf.config_set("video.shadows", "high")
	end, check = function()
		lf.test.assert(lf.lighting.sun(), "the sun shines")
		lf.test.assert_eq(lf.lighting.shadow_cascades(), 3, "three cascades")
		lf.test.assert(lf.lighting.shadow_ready(), "the passes rendered")
	end },

	{ name = "09-dusk-shafts", wait = 60, act = function()
		lf.world.advance_to_hour(17)
		lf.config_set("video.volumetric-air", true)
	end, check = function()
		lf.test.assert(lf.lighting.air(), "the dusk haze")
	end },

	{ name = "10-dusk-lut", wait = 30, act = function()
		lf.config_set("video.lut-time-of-day", true)
	end }
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0

-- the quick start's message boxes hide the view: close them until none
-- came for a second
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
