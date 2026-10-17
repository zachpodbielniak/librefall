-- m10-travel.lua - the roads in the land, the travel view, the journey's strip (M10, U10.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still, travel.roads on before the player leaves
-- the Hold so every pixel streamed after carries the roads.  One PNG
-- per step:
--   01-road          on the road a pixel out of Daggerfall, looking
--                    along it: the two tiles of record 46 down the middle
--   02-travel-view   the travel view over the same spot: the land from
--                    220 m up, the far places marked with their distance
--   03-journey       riding towards Wayrest at x100: the journey's strip
--                    over the view (the rate, on the road, the distance)
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("travel.roads", true)
lf.config_set("travel.stop-at-places", false)

local road_x, road_y = nil, nil

-- the world position of a map pixel's centre (Daggerfall units)
local function centre(x, y)
	return x * 32768 + 16384, (499 - y) * 32768 + 16384
end

local steps = {
	{ name = "01-road", wait = 120, act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if road_x == nil then
			lf.test.assert(lf.roads.build(), "the network")
			lf.test.assert(lf.roads.painted(), "the roads are painted")
			-- the pixel the town's first road leads to (the compass bits:
			-- N 128 clockwise to NW 1)
			local x, y = lf.travel.x(), lf.travel.y()
			local mask = lf.roads.mask(x, y)
			local dirs = { { 128, 0, -1 }, { 64, 1, -1 }, { 32, 1, 0 }, { 16, 1, 1 },
			               { 8, 0, 1 }, { 4, -1, 1 }, { 2, -1, 0 }, { 1, -1, -1 } }
			for _, d in ipairs(dirs) do
				if math.floor(mask / d[1]) % 2 == 1 then
					road_x, road_y = x + d[2], y + d[3]
					break
				end
			end
			lf.test.assert(road_x ~= nil, "a road out of Daggerfall")
			local wx, wz = centre(road_x, road_y)
			local ok = lf.travel.realtime_point(wx, wz, "ride")
			lf.test.assert(ok == true, "ride to the road: " .. tostring(ok))
			return false
		end
		return lf.travel.journey() ~= "travelling"
	end, check = function()
		lf.test.assert_eq(lf.travel.stopped_by(), "arrived", "on the road")
	end },

	{ name = "02-travel-view", wait = 120, act = function()
		lf.test.assert(lf.travel.view(true), "the travel view opens")
	end, check = function()
		lf.test.assert(lf.travel.view(), "the travel view stays open")
	end },

	{ name = "03-journey", wait = 30, act = function()
		local ok = lf.travel.realtime_to("Wayrest", "ride")
		lf.test.assert(ok == true, "set out for Wayrest: " .. tostring(ok))
	end, check = function()
		lf.test.assert(lf.travel.journey() == "travelling", "on the way")
		lf.travel.cancel()
		lf.travel.view(false)
	end },
}

local index = 1
local phase = "act"
local frames = 0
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
