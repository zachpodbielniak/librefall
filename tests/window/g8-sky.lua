-- g8-sky.lua - gaps G8 the clouds as a raymarched volume
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window`.  Daggerfall at noon, overcast, looking up at
-- the deck.  One PNG per step:
--   01-slices, 02-volume                 a sunny sky, stacked slices and raymarched
--   03-slices-overcast, 04-volume-overcast   overcast, looking toward the horizon

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("video.sky-clouds", true)

local steps = {
	{ name = "01-slices", wait = 240, act = function()
		lf.config_set("video.sky-cloud-volume", false)
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.weather.set("sunny")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		lf.player.look(0, 28)
		return true
	end },
	{ name = "02-volume", wait = 40, act = function()
		lf.config_set("video.sky-cloud-volume", true)
	end },
	{ name = "03-slices-overcast", wait = 60, act = function()
		lf.config_set("video.sky-cloud-volume", false)
		lf.weather.set("overcast")
		lf.player.look(0, 14)
	end },
	{ name = "04-volume-overcast", wait = 40, act = function()
		lf.config_set("video.sky-cloud-volume", true)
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
