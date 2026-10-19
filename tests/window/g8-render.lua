-- g8-render.lua - gaps G8 rendering as the player sees it: billboards
-- (trees, flats) in the sun's shadow maps, with video.billboard-shadows
-- on and off, and the lit shader's material slots staying quiet without
-- maps (the classic look must not change)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  Daggerfall's gate
-- at 10:00, sunny, the clock still.  One PNG per step:
--   01-sun-no-shadows         video.shadows off
--   02 .. 06                  shadows high, in four directions, billboard
--                             shadows off (flat-) and on (billboard-): the
--                             trees and flats throw (and take) the sun's shadow
--   07-dusk-billboard-shadows 17:00, the shadows long
--   08-scale-plain            render scale 0.5, no sharpening
--   09-scale-sharpen          the same with video.sharpen 0.8

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local function clear_foes()
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
end

local steps = {
	{ name = "01-sun-no-shadows", wait = 240, act = function()
		clear_foes()
		lf.config_set("video.shadows", "off")
		lf.world.advance_to_hour(10)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.weather.set("sunny")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		lf.player.look(270, -10)
		return true
	end },

	{ name = "02-flat-shadows-0", wait = 40, act = function()
		lf.config_set("video.billboard-shadows", false)
		lf.config_set("video.shadows", "high")
		lf.player.look(0, -8)
	end, check = function()
		lf.test.assert(lf.lighting.shadow_ready(), "the passes rendered")
	end },
	{ name = "03-billboard-shadows-0", wait = 40, act = function()
		lf.config_set("video.billboard-shadows", true)
	end },
	{ name = "04-flat-shadows-90", wait = 40, act = function()
		lf.config_set("video.billboard-shadows", false)
		lf.player.look(90, -8)
	end },
	{ name = "05-billboard-shadows-90", wait = 40, act = function()
		lf.config_set("video.billboard-shadows", true)
	end },
	{ name = "06-billboard-shadows-180", wait = 40, act = function()
		lf.player.look(180, -8)
	end },
	{ name = "07-dusk-billboard-shadows", wait = 60, act = function()
		lf.world.advance_to_hour(17)
		lf.player.look(0, -8)
	end },
	{ name = "08-scale-plain", wait = 40, act = function()
		lf.config_set("video.render-scale", 0.5)
	end },
	{ name = "09-scale-sharpen", wait = 40, act = function()
		lf.config_set("video.sharpen", 0.8)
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
