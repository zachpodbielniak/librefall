-- m14-world.lua - the world look (M14, U14.3): water, windows, heat
-- haze, the horizon ring, landforms, grass and low-poly trees
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s video.landforms=true -s video.trees=low-poly
--
-- Run by `make test-window` (tests/window/README.org).  Landforms and the
-- low-poly trees are part of the land as it streams, so they are on from
-- the start; the rest is switched step by step.  The first step moves
-- the calendar on to summer (the quick start is in winter: snow, no
-- grass) and every step asks for sunny weather.  God mode, noclip for
-- the elevated views, the clock still.  One PNG per step:
--   01-arrive            Daggerfall at noon in summer, classic
--   02-coast-classic     two map pixels east and three south of the city,
--                        on the bay; 02b hovering over it looking north
--                        to the coast: the classic water tiles
--   03-coast-shader      the same, video.water shader: waves, the sky
--                        and the shore reflected, foam along the coast
--   04-water-low         lower over the shore, looking out to sea
--   05-windows-day       above the city at noon, video.windows real: the
--                        sky and the sun in the glass
--   06-windows-night     the same at 22:00: rooms lit behind the windows,
--                        some dark
--   07-horizon-off       high above the land at noon: the fog's edge
--   08-horizon-ring      video.horizon-ring: the land beyond, hazed
--   09-wild-trees        wilderness east of the city: the landforms and
--                        the low-poly trees
--   10-wild-grass        the same with video.grass
--   11-desert-haze       Sentinel at 14:00 with video.heat-haze
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1200

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

-- hover @height above where the player stands, looking at @yaw, @pitch;
-- the place is held every frame until the next teleport_to (the motor
-- would settle the player on the ground again)
local held = nil

local function hover(height, yaw, pitch, once)
	lf.config_set("debug.noclip", true)
	held = { x = lf.player.x(), y = lf.player.y() + height, z = lf.player.z(), yaw = yaw, pitch = pitch }
	lf.player.teleport(held.x, held.y, held.z)
	lf.player.look(yaw, pitch)
	-- high up the floating origin moves: teleport once and let it
	if once then
		held = nil
	end
end

local function land()
	held = nil
	lf.config_set("debug.noclip", false)
end

local function outside()
	return lf.world.space() == "exterior"
end

-- outside with the town's doors streamed (the arrival has placed the
-- player: a hover before it would be undone)
local function streamed()
	return outside() and lf.world.building_door(0) ~= nil
end

local function sunny()
	lf.weather.set("sunny")
end

local steps = {
	{ name = "01-arrive", wait = 300, act = function()
		-- on to summer: a day at a time (the clock only goes forward)
		-- (11 then 12: a call already at the hour passes nothing)
		for _ = 1, 150 do
			lf.world.advance_to_hour(11)
			lf.world.advance_to_hour(12)
		end
		sunny()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = streamed, check = function()
		lf.test.assert_eq(lf.config_get("video.water"), "classic", "classic water")
	end },

	{ name = "02-coast-classic", wait = 300, act = function()
		-- out over the bay south-east of the city
		sunny()
		local x, y = lf.world.map_x(), lf.world.map_y()
		lf.world.teleport(x + 2, y + 3)
	end, ready = outside, check = function()
		lf.log("coast climate", lf.weather.climate())
	end },

	{ name = "02b-coast-classic", wait = 60, act = function()
		hover(45, 180, -14)
	end },

	{ name = "03-coast-shader", wait = 60, act = function()
		lf.config_set("video.water", "shader")
	end, check = function()
		lf.test.assert_eq(lf.config_get("video.water"), "shader", "the water shader")
	end },

	{ name = "04-water-low", wait = 90, act = function()
		held.y = held.y - 40
		held.pitch = -4
	end },

	{ name = "05-windows-day", wait = 120, act = function()
		lf.config_set("video.windows", "real")
		land()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = streamed, check = function()
		lf.test.assert_eq(lf.config_get("video.windows"), "real", "real windows")
	end },

	{ name = "05b-windows-day", wait = 60, act = function()
		hover(16, 300, -14)
	end },

	{ name = "06-windows-night", wait = 120, act = function()
		lf.world.advance_to_hour(22)
	end },

	{ name = "07-horizon-off", wait = 120, act = function()
		lf.world.advance_to_hour(12)
		sunny()
		hover(140, 90, -8)
	end },

	{ name = "08-horizon-ring", wait = 120, act = function()
		lf.config_set("video.horizon-ring", true)
	end, check = function()
		lf.test.assert_eq(lf.config_get("video.horizon-ring"), "true", "the horizon ring")
	end },

	{ name = "09-wild-trees", wait = 300, act = function()
		lf.config_set("video.horizon-ring", false)
		land()
		local x, y = lf.world.map_x(), lf.world.map_y()
		lf.world.teleport(x + 2, y)
		sunny()
		lf.player.look(90, -4)
	end, ready = outside },

	{ name = "10-wild-grass", wait = 60, act = function()
		lf.config_set("video.grass", true)
		lf.player.look(90, -12)
	end },

	{ name = "11-desert-haze", wait = 300, act = function()
		lf.config_set("video.grass", false)
		lf.config_set("video.heat-haze", true)
		land()
		lf.world.advance_to_hour(14)
		lf.world.teleport_to("Sentinel", "Sentinel")
		sunny()
		lf.player.look(0, 0)
	end, ready = outside }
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
		if held ~= nil then
			lf.player.teleport(held.x, held.y, held.z)
			lf.player.look(held.yaw, held.pitch)
		end
		if lf.ui.is_open("message-box") then
			lf.ui.close("message-box")
		end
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
