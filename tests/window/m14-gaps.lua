-- m14-gaps.lua - the M14 gaps closed (U14.10): snow and cloud shadows on
-- buildings, blood decals from the impact sprays, the heat haze from the
-- felt temperature
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still.  One PNG per step:
--   01b-roofs-bare      Daggerfall's roofs from above at noon in summer, clear
--   02-roofs-snow       the same under snow lying in summer: the roofs and the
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

-- outside with the town's doors streamed (the arrival has placed the player)
local function streamed()
	return outside() and lf.world.building_door(0) ~= nil
end

-- hover @height above where the player stands, held every frame until land()
local pos = nil

local function hover(height, yaw, pitch)
	lf.config_set("debug.noclip", true)
	pos = { x = lf.player.x(), y = lf.player.y() + height, z = lf.player.z(), yaw = yaw, pitch = pitch }
	lf.player.teleport(pos.x, pos.y, pos.z)
	lf.player.look(yaw, pitch)
end

local function land()
	pos = nil
	lf.config_set("debug.noclip", false)
end

-- the quick start's letters keep coming: close them while walking
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local worked_out = false
local decals_before = 0
local survival_on = false
local last_y = nil
local still_frames = 0

local steps = {
	{ name = "01-roofs-bare", wait = 120, act = function()
		-- on to summer (a day at a time: the clock only goes forward)
		for _ = 1, 150 do
			lf.world.advance_to_hour(11)
			lf.world.advance_to_hour(12)
		end
		lf.weather.set("sunny")
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		return streamed() and hold_sky(0.1, "sunny")
	end },

	{ name = "01b-roofs-bare", wait = 60, act = function()
		hover(16, 300, -14)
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
		lf.config_set("video.sky-cloud-shadows", true)
		lf.world.advance_to_hour(13)
		hover(16, 300, -14)
	end, ready = function()
		return hold_sky(0.45, "cloudy")
	end },

	{ name = "03b-no-cloud-shadows", wait = 30, act = function()
		lf.config_set("video.sky-cloud-shadows", false)
	end },

	{ name = "04-decals", wait = 30, act = function()
		land()
		lf.config_set("video.sky-cloud-shadows", true)
		lf.weather.set("sunny")
		lf.player.look(90, -30)
		lf.fx.clear_decals()
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		-- let the player fall back to the street first
		local y = lf.player.y()
		local still = last_y ~= nil and math.abs(y - last_y) < 0.001
		last_y = y
		if not still then
			still_frames = 0
			return false
		end
		still_frames = still_frames + 1
		if still_frames < 30 then
			return false
		end
		lf.combat.spray("blood", lf.player.x() + 2.6, lf.player.y() + 1.1, lf.player.z())
		return true
	end, check = function()
		lf.test.assert(lf.fx.decals() > 0, "the spray left decals")
	end },

	{ name = "05-decals-dust", wait = 30, act = function()
		decals_before = lf.fx.decals()
		lf.combat.spray("dust", lf.player.x() + 3.0, lf.player.y() + 1.1, lf.player.z() + 0.9)
	end, check = function()
		lf.test.assert(lf.fx.decals() > decals_before, "the second spray added more")
	end },

	{ name = "06-felt-haze", wait = 300, act = function()
		lf.fx.clear_decals()
		lf.config_set("video.heat-haze", true)
		lf.world.advance_to_hour(14)
		lf.world.teleport_to("Sentinel", "Sentinel")
		lf.player.look(0, 0)
		survival_on = true
	end, ready = function()
		if not outside() then
			return false
		end
		-- the clock is still: have survival work the felt temperature out here
		if not worked_out then
			lf.survival.advance(1)
			worked_out = true
		end
		return hold_sky(0.0, "sunny")
	end, check = function()
		lf.test.assert(lf.survival.get("temperature") > 10, "warm or hotter in the desert at 14:00")
		lf.log("felt temperature", lf.survival.get("temperature"), "hour", lf.world.hour())
		lf.test.assert(lf.world.hour() >= 13 and lf.world.hour() < 16, "still the afternoon")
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
	-- survival on for the haze: its needs held so no collapse moves the clock
	if survival_on then
		lf.survival.enabled(true)
		lf.survival.set("sleep", 0)
		lf.survival.set("thirst", 0)
		lf.survival.set("hunger", 0)
	end
	if pos ~= nil and phase == "wait" then
		lf.player.teleport(pos.x, pos.y, pos.z)
		lf.player.look(pos.yaw, pos.pitch)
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
