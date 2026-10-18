-- m14-gaps.lua - the M14 gaps closed (U14.10): snow and cloud shadows on
-- buildings, blood decals from the impact sprays, the heat haze from the
-- felt temperature
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still.  One PNG per step:
--   01-roofs-bare       Daggerfall's street at noon, clear: the reference
--   02-roofs-snow       the same under lying snow: the roofs and the
--                       ledges white as the ground is
--   03-cloud-shadows    13:00, cloudy: the clouds' shadows crossing the
--                       houses as well as the ground
--   04-decals           a spray of blood on the street's floor: decals
--                       from combat.impact-sprays' blood
--   05-decals-dust      the same of bone dust (pale marks)
--   06-felt-haze        Sentinel at 14:00, survival on: the heat haze from
--                       the felt temperature
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("video.sky-bodies", true)
lf.config_set("video.sky-procedural", true)
lf.config_set("video.sky-clouds", true)
lf.config_set("video.sky-cloud-shadows", true)
lf.config_set("weather.snow-cover", true)
lf.config_set("video.blood-decals", true)
lf.config_set("combat.impact-sprays", true)

local held = 0
local function hold_sky(moisture, weather)
	for dx = -8, 8, 8 do
		for dy = -8, 8, 8 do
			lf.weather.set_front(lf.world.map_x() + dx, lf.world.map_y() + dy, moisture, 0)
		end
	end
	if lf.weather.current() ~= weather then
		lf.weather.set(weather)
	end
	held = held + 1
	if held < 60 then
		return false
	end
	held = 0
	return true
end

local function outside()
	return lf.world.space() == "exterior"
end

-- the quick start's letters keep coming: close them while walking
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{ name = "01-roofs-bare", wait = 120, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if not outside() then
			return false
		end
		lf.player.look(45, 12)
		return hold_sky(0.1, "sunny")
	end },

	{ name = "02-roofs-snow", wait = 60, act = function()
		lf.weather.set("snow")
		lf.weather.set_snow_level(1.0)
	end, ready = function()
		lf.weather.set("snow")
		return true
	end, check = function()
		lf.test.assert(lf.weather.snow_level() > 0.5, "snow lying")
	end },

	{ name = "03-cloud-shadows", wait = 240, act = function()
		lf.weather.set_snow_level(0.0)
		lf.world.advance_to_hour(13)
	end, ready = function()
		return hold_sky(0.45, "cloudy")
	end },

	{ name = "04-decals", wait = 30, act = function()
		lf.weather.set("sunny")
		lf.player.look(90, -25)
		lf.fx.clear_decals()
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		lf.combat.spray("blood", lf.player.x() + 1.0, lf.player.y() - 0.6, lf.player.z() + 1.0)
		return true
	end, check = function()
		lf.test.assert(lf.fx.decals() > 0, "the spray left decals")
	end },

	{ name = "05-decals-dust", wait = 30, act = function()
		lf.combat.spray("dust", lf.player.x() + 1.4, lf.player.y() - 0.6, lf.player.z() + 1.6)
	end, check = function()
		lf.test.assert(lf.fx.decals() > 4, "the second spray added more")
	end },

	{ name = "06-felt-haze", wait = 300, act = function()
		lf.fx.clear_decals()
		lf.config_set("video.heat-haze", true)
		lf.survival.enabled(true)
		lf.world.advance_to_hour(14)
		lf.world.teleport_to("Sentinel", "Sentinel")
		lf.player.look(0, 0)
	end, ready = function()
		if not outside() then
			return false
		end
		return hold_sky(0.0, "sunny")
	end, check = function()
		lf.log("felt temperature", lf.survival.get("temperature"))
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
	-- the quick start's letters keep coming: none over a shot
	if phase ~= "shot" then
		close_boxes()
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
