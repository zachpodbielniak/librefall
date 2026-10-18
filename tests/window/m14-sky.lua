-- m14-sky.lua - the enhanced sky and weather in the game window (M14, U14.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still, every video.sky-* and weather.* option on.
-- One PNG per step:
--   01-day-sun           Daggerfall at 9, sunny, the procedural sky: the
--                        sun's disc in the east, a blue gradient
--   02-day-painted       the same with the painted sky (the bodies over it)
--   03-night-moons       a night with Masser high: the moons with their
--                        phases and the stars
--   04-clouds            13:00, cloudy: the layered cloud deck and its
--                        shadows on the ground
--   05-storm-lightning   a storm front two cells east: its cloud mass and
--                        rain curtain on the horizon, a bolt in it
--   06-snow-tracks       snowing in the wilderness, the snow lying, the
--                        player's footprints behind
--   07-weather-map       the map window's world tab with the fronts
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
lf.config_set("video.sky-time-lapse", true)
lf.config_set("weather.fronts", true)
lf.config_set("weather.distant-storms", true)
lf.config_set("weather.thunder-delay", true)
lf.config_set("weather.rain-curtains", true)
lf.config_set("weather.wind", true)
lf.config_set("weather.snow-cover", true)
lf.config_set("weather.seasonal-flats", true)
lf.config_set("ui.map-window", "unified")

-- advances to the night hour at which Masser is near the top of its arc
-- (only gibbous to full moons are up at night); returns the hour
local function masser_night()
	for _ = 1, 40 do
		local p = lf.weather.sky_moon(true)
		if p > 0.32 and p < 0.68 then
			local hour = math.floor(12 + 24 * p) % 24
			lf.world.advance_to_hour(hour)
			return hour
		end
		-- a day on
		local h = math.floor(lf.world.hour())
		lf.world.advance_to_hour((h + 1) % 24)
		lf.world.advance_to_hour(h)
	end
	return nil
end

-- the fronts over the player: a dry cell (clear sky) or a damp one
-- (fair-weather clouds), and the weather set to match each frame, since
-- the fronts would otherwise bring the winter's grey back
local function sky_here(moisture, weather)
	for dx = -8, 8, 8 do
		for dy = -8, 8, 8 do
			lf.weather.set_front(lf.world.map_x() + dx, lf.world.map_y() + dy, moisture, 0)
		end
	end
	if lf.weather.current() ~= weather then
		lf.weather.set(weather)
	end
end

-- keeps the sky for a second (the fronts apply their weather a tick
-- after a clock jump) before the step waits for its shot
local held = 0
local function hold_sky(moisture, weather)
	sky_here(moisture, weather)
	held = held + 1
	if held < 60 then
		return false
	end
	held = 0
	return true
end

-- the quick start's letters keep coming: close them while walking
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local storm_x = nil
local walked = 0
local storm_y = nil

local steps = {
	{ name = "01-day-sun", wait = 120, act = function()
		lf.world.advance_to_hour(9)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		lf.player.look(90, 40)
		return hold_sky(0.1, "sunny")
	end, check = function()
		lf.test.assert_eq(lf.weather.current(), "sunny", "a sunny morning")
	end },

	{ name = "02-day-painted", wait = 30, act = function()
		lf.config_set("video.sky-procedural", false)
	end },

	{ name = "03-night-moons", wait = 90, act = function()
		lf.config_set("video.sky-procedural", true)
		local hour = masser_night()
		lf.test.assert(hour ~= nil, "a night with Masser up")
		lf.player.look(0, 70)
	end, ready = function()
		return hold_sky(0.1, "sunny")
	end, check = function()
		lf.test.assert(lf.weather.sky_stars() > 0, "stars over the night")
		lf.log("masser", lf.weather.sky_moon(true), "secunda", lf.weather.sky_moon(false),
		       "stars", lf.weather.sky_stars())
	end },

	{ name = "04-clouds", wait = 240, act = function()
		lf.world.advance_to_hour(13)
		lf.player.look(90, 30)
	end, ready = function()
		return hold_sky(0.45, "cloudy")
	end },

	{ name = "05-storm-lightning", wait = 2, act = function()
		storm_x = lf.world.map_x() + 16
		storm_y = lf.world.map_y()
		lf.weather.set_front(storm_x, storm_y, 0.97, 0.95)
		lf.weather.set_front(storm_x, storm_y - 16, 0.85, 0.0)
		lf.world.advance_to_hour(15)
		lf.player.look(90, 4)
	end, ready = function()
		sky_here(0.45, "cloudy")
		-- the front may have drifted a little: keep it stormy
		lf.weather.set_front(storm_x, storm_y, 0.97, 0.95)
		if lf.weather.sky_sightings() == 0 then
			return false
		end
		return lf.weather.sky_strike()
	end, check = function()
		lf.test.assert(lf.weather.sky_sightings() > 0, "weather on the horizon")
	end },

	{ name = "06-snow-tracks", wait = 30, act = function()
		lf.weather.set("snow")
		lf.weather.set_snow_level(1.0)
		lf.player.look(0, 0)
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		-- walk south a few seconds, then stop and look back down
		close_boxes()
		lf.weather.set("snow")
		walked = walked + 1
		if walked < 150 then
			lf.player.move(1, 0)
			return false
		end
		lf.player.move(0, 0)
		lf.player.look(180, -22)
		return true
	end, check = function()
		lf.test.assert(lf.weather.snow_level() > 0.5, "snow lying")
		lf.test.assert(lf.weather.tracks() > 0, "footprints in the snow")
		lf.log("snow", lf.weather.snow_level(), "tracks", lf.weather.tracks(), "wind",
		       lf.weather.wind())
	end },

	{ name = "07-weather-map", wait = 30, act = function()
		lf.weather.set_front(lf.world.map_x() + 40, lf.world.map_y(), 0.95, 0.0)
		for dx = -8, 8, 8 do
			for dy = -8, 8, 8 do
				lf.weather.set_front(lf.world.map_x() + 40 + dx, lf.world.map_y() + 32 + dy, 0.95, 0.9)
			end
		end
		lf.test.assert(lf.map.open(), "the map window opens outside")
		lf.test.assert(lf.map.click("World"), "the world tab")
	end, check = function()
		lf.test.assert_eq(lf.weather.fronts_at(lf.world.map_x() + 40, lf.world.map_y()), "snow",
		                  "the winter front snows")
		lf.test.assert_eq(lf.weather.fronts_at(lf.world.map_x() + 40, lf.world.map_y() + 32),
		                  "thunder", "the winter storm thunders")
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
