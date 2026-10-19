-- g8-rivers.lua - gaps G8 river beds holding water, and the generated
-- streams: map pixel 199,210 (wilderness west of Daggerfall), whose river
-- channel runs about 70 m south of the pixel's middle, at 11:00, sunny
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The options are set
-- before the first exterior is made (they apply to new overworlds).  One
-- PNG per step:
--   01-river-south      looking south (yaw 0) over the bed and its water
--   02-river-south-low  on the bank 12 m short of the channel, looking down
--   03-river-east       south-east, along the bed
--   04-river-west       south-west, along the bed
--   05-river-dusk       at 18:00, the water lit by the low sun

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("video.landforms", true)
lf.config_set("video.river-beds", 8)
lf.config_set("travel.streams", true)
lf.config_set("video.water", "shader")

local steps = {
	{ name = "01-river-south", wait = 240, act = function()
		lf.world.advance_to_hour(11)
		lf.world.teleport(199, 210)
		lf.weather.set("sunny")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		lf.player.look(0, -8)
		return true
	end },
	{ name = "02-river-south-low", wait = 90, act = function()
		-- to the bank, 12 m short of the channel's middle (engine Z grows south)
		lf.player.teleport(lf.player.x(), lf.player.y() + 12, lf.player.z() + 60)
		lf.player.look(0, -20)
	end },
	{ name = "03-river-east", wait = 40, act = function()
		lf.player.look(300, -6)
	end },
	{ name = "04-river-west", wait = 40, act = function()
		lf.player.look(60, -6)
	end },
	{ name = "05-river-dusk", wait = 60, act = function()
		lf.world.advance_to_hour(18)
		lf.player.look(0, -8)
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
