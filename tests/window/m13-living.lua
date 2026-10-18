-- m13-living.lua - a caravan on the road out of Daggerfall (M13, U13.6)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still at noon, travel.roads on so the road is
-- painted, living.near-distance 2.  A caravan sets out from Daggerfall
-- for Wayrest and is advanced half an hour along the road; the player
-- stands beside it.  One PNG per step:
--   01-caravan        the caravan on the painted road from its left: the
--                     wagon horse ahead, its guards (the city guard's
--                     billboards) and its merchant in file
--   02-caravan-file   from behind the last of the file, looking along it
--   03-caravan-trade  lf.living.trade(): the merchant's services over
--                     the caravan (the windowed game's trade-requested)
--   04-caravan-goods  lf.living.trade(id, true): the trade window buying
--                     the wagon's goods
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1200

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("travel.roads", true)
lf.config_set("living.near-distance", 2)

local caravan = nil
local settle_frames = 0

-- the engine position of a body of the caravan
local function body(i)
	local text = lf.living.body(caravan, i)
	if text == nil then
		return nil
	end
	local x, y, z = string.match(text, "^([^,]+),([^,]+),([^,]+)$")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- stands the player @back metres from body @i, @side to its right, looking at it
local function stand_by(i, back, side)
	local x, y, z = body(i)
	lf.test.assert(x ~= nil, "the caravan has body " .. i)
	local hx, hy, hz = body(math.max(i - 1, 0))
	local dx, dz = hx - x, hz - z
	local len = math.sqrt(dx * dx + dz * dz)
	if len < 0.01 then
		dx, dz, len = 0, 1, 1
	end
	dx, dz = dx / len, dz / len
	-- behind along the file, then to the right hand (engine +X is east)
	local px = x - dx * back + dz * side
	local pz = z - dz * back - dx * side
	lf.player.teleport(px, y + 0.2, pz)
	lf.player.look(math.deg(math.atan2(x - px, z - pz)), -5)
end

local steps = {
	{ name = "01-caravan", wait = 180, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		-- the arrival settles first (it places the player when it is done)
		settle_frames = settle_frames + 1
		if settle_frames < 120 then
			return false
		end
		if caravan == nil then
			lf.test.assert(lf.roads.build(), "the network")
			local id = lf.living.spawn("caravan", "Daggerfall", "Wayrest")
			lf.test.assert(type(id) == "number", "a caravan sets out: " .. tostring(id))
			caravan = id
			-- out of the city onto the road
			lf.living.advance(0.5)
			lf.test.assert(lf.living.update() >= 1, "the caravan is near")
			lf.test.assert(lf.living.bodies(caravan) >= 4, "the caravan stands in the world")
		end
		-- stand by it twice: once now, once after the ground streamed in
		-- around the new place (teleporting every frame holds the view)
		if settle_frames == 120 or settle_frames == 200 then
			stand_by(1, 3, -6)
		end
		return settle_frames > 240
	end, check = function()
		lf.test.assert(string.match(lf.living.group(caravan), "^caravan,travelling,Daggerfall,Wayrest,") ~= nil,
		               "travelling to Wayrest: " .. tostring(lf.living.group(caravan)))
	end },

	{ name = "02-caravan-file", wait = 60, act = function()
		stand_by(lf.living.bodies(caravan) - 2, 5, 0.5)
	end },

	{ name = "03-caravan-trade", wait = 60, act = function()
		local ok = lf.living.trade(caravan)
		lf.test.assert(ok == true, "the caravan trades: " .. tostring(ok))
	end, check = function()
		lf.test.assert(lf.ui.is_open("merchant-services"), "the services are open")
		lf.ui.close("merchant-services")
	end },

	{ name = "04-caravan-goods", wait = 60, act = function()
		local ok = lf.living.trade(caravan, true)
		lf.test.assert(ok == true, "the wagon's goods: " .. tostring(ok))
	end, check = function()
		lf.test.assert(lf.ui.is_open("trade"), "the trade window is open")
		lf.ui.close("trade")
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
