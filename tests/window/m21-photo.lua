-- m21-photo.lua - photo mode: the panel over a frozen world, the orbit
-- camera with depth of field and a grade, a different hour and weather, a
-- supersampled photo saved with its metadata, and the way out (M21, U21.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall at noon with the clock still, god mode.  One PNG per
-- step, and the sample photo itself under photos/ beside them:
--   01-enter     photo mode just entered: the world frozen, the HUD gone,
--                the player's body seen from behind, the panel at the right
--                and the rule of thirds grid over the view
--   02-orbit     the camera orbiting the player, the depth of field on and
--                focused on him at f/1.4, a warm grade, a vignette, a
--                polaroid frame
--   03-dusk      the same view at 18:30 in rain with the dramatic grade
--   04-photo     the shutter: the photo rendered at twice the window's size
--                (photos/librefall-photo_*.png, its metadata asserted); the
--                screen shows what was taken
--   05-left      photo mode left: the HUD back, the world running, the hour
--                and the weather as they were
-- Photo mode freezes the simulation, so the script advances from
-- draw-hud, which fires once per drawn frame (photo mode included).

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("photo.directory", "photos")
lf.config_set("photo.capture-scale", 2)

local original_hour = nil
local original_weather = nil
local photo_path = nil

local function row_value(row)
	return lf.photo.value(row)
end

local steps = {
	{ name = "01-enter", wait = 90, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		return true
	end, before_shot = function()
		original_hour = lf.world.hour()
		original_weather = lf.weather.current()
		lf.test.assert(not lf.photo.active(), "photo mode starts off")
		lf.test.assert(lf.photo.enter(), "photo mode entered")
		lf.test.assert(lf.photo.active(), "photo mode is active")
		lf.test.assert(lf.photo.frozen(), "the world is frozen")
		lf.test.assert(lf.photo.hud_hidden(), "the HUD is hidden")
		lf.test.assert(string.find(lf.photo.rows(), "shoot\tTake the photo", 1, true) ~= nil, "the panel lists the shutter")
	end },

	{ name = "02-orbit", wait = 60, act = function()
		lf.test.assert(lf.photo.step("camera", 1), "orbit the player")
		lf.test.assert(row_value("camera") == "Orbit the player", "the camera orbits")
		lf.test.assert(lf.photo.step("dof", 1), "depth of field on")
		lf.test.assert(lf.photo.activate("focus"), "focus on the player")
		-- f/1.4: three stops down from f/4 (4, 2.8, 2, 1.4)
		lf.photo.step("aperture", -1)
		lf.photo.step("aperture", -1)
		lf.photo.step("aperture", -1)
		lf.test.assert(row_value("aperture") == "f/1.4", "aperture f/1.4")
		-- the warm preset, a vignette, a polaroid frame
		for _ = 1, 5 do
			lf.photo.step("preset", 1)
		end
		lf.test.assert(row_value("preset") == "Warm", "the warm grade")
		lf.photo.step("vignette", 1, true)
		for _ = 1, 3 do
			lf.photo.step("frame", 1)
		end
		lf.test.assert(row_value("frame") == "Polaroid", "the polaroid frame")
	end },

	{ name = "03-dusk", wait = 60, act = function()
		lf.test.assert(lf.photo.set_time(18.5), "the hour set")
		lf.test.assert(lf.photo.set_weather("rain"), "rain set")
		lf.test.assert(lf.weather.current() == "rain", "it rains")
		for _ = 1, 2 do
			lf.photo.step("preset", 1)
		end
		lf.test.assert(row_value("preset") == "Dramatic", "the dramatic grade")
		lf.test.assert(string.find(row_value("time"), "18:30", 1, true) ~= nil, "the panel says 18:30")
	end },

	{ name = "04-photo", wait = 90, act = function()
		lf.test.assert(lf.photo.shoot(), "the shutter")
		lf.test.assert(lf.photo.pending(), "the photo is requested")
	end, ready = function()
		-- the next drawn frame renders the photo
		photo_path = lf.photo.last_path()
		return photo_path ~= nil
	end, check = function()
		lf.test.assert(not lf.photo.pending(), "the photo is done")
		local meta = lf.photo.metadata(photo_path)
		lf.test.assert(string.find(meta, "Look.Preset\tdramatic", 1, true) ~= nil, "the preset is in the metadata")
		lf.test.assert(string.find(meta, "World.Weather\train", 1, true) ~= nil, "the weather is in the metadata")
		lf.test.assert(string.find(meta, "Camera.Mode\torbit", 1, true) ~= nil, "the camera is in the metadata")
		lf.test.assert(string.find(meta, "Photo.Aperture\tf/1.4", 1, true) ~= nil, "the lens is in the metadata")
		lf.test.assert(string.find(meta, "Photo.CaptureScale\t2", 1, true) ~= nil, "twice the window")
		lf.log("photo", photo_path)
	end },

	{ name = "05-left", wait = 60, act = function()
		lf.test.assert(lf.photo.exit(), "photo mode left")
		lf.test.assert(not lf.photo.active(), "photo mode is over")
		lf.test.assert(not lf.photo.frozen(), "the world runs again")
		lf.test.assert(not lf.photo.hud_hidden(), "the HUD is back")
		lf.test.assert(lf.weather.current() == original_weather, "the weather is as it was")
		lf.test.assert(math.floor(lf.world.hour()) == math.floor(original_hour), "the hour is as it was")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes hide the view: close them until none
-- came for a second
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
			if step.before_shot then
				step.before_shot()
				step.before_shot = nil
				frames = step.wait - 30
				return
			end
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
