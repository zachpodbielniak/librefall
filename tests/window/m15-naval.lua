-- m15-naval.lua - naval combat: a broadside in flight and a deck fight
-- (M15, U15.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall's port at noon, god mode, the clock still, sea.enabled
-- and sea.combat.  One PNG per step:
--   01-broadside   at a caravel's helm out at sea, looking to starboard:
--                  her starboard broadside's bolts in flight towards a
--                  pirate cog (black canvas) 110 m off
--   02-deck-fight  a pirate caravel grappled alongside: on her deck, her
--                  hands standing against the player
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900
local UNITS = 40

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("sea.enabled", true)
lf.config_set("sea.combat", true)

local harbour = nil
local caravel = nil
local pirate = nil
local sx, sz, heading = nil, nil, nil

local function split(text, sep)
	local out = {}
	for part in string.gmatch(text, "([^" .. sep .. "]+)") do
		out[#out + 1] = tonumber(part) or part
	end
	return out
end

local function place(name, index)
	local p = split(lf.sea.place_of(harbour, name, index or 0), ",")
	return p[1], p[2], p[3]
end

-- the world point @metres off (x, z) at @bearing (the camera convention)
local function off(x, z, bearing, metres)
	local r = math.rad(bearing)
	return x + math.sin(r) * metres * UNITS, z - math.cos(r) * metres * UNITS
end

local steps = {
	{ name = "01-broadside", wait = 40, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if harbour == nil then
			harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
			lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
			lf.test.give_gold(17000)
			lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
			lf.test.assert(lf.sea.take("shipyard", 3), "a caravel bought")
			caravel = 1
			lf.sea.set_crew(caravel, 12)
			lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
			lf.test.assert(lf.sea.board(caravel), "the caravel's helm")
			-- 150 m out past the berths, across the quay's line
			local hx, hz, yaw = place("berth", 0)
			sx, sz = off(hx, hz, yaw, 150)
			heading = (yaw + 90) % 360
			lf.test.assert(lf.sea.place(caravel, sx, sz, heading), "the caravel at sea")
			lf.sea.anchor(true)
			lf.sea.set_wind((heading + 90) % 360, 7)
			-- a pirate cog 110 m to starboard
			local px, pz = off(sx, sz, (heading - 90) % 360, 110)
			pirate = lf.naval.spawn("pirate", "cog", px, pz, heading)
		end
		return true
	end, before_shot = function()
		lf.test.assert(lf.naval.fire("starboard") == 3, "the starboard broadside fired")
		lf.player.look((heading - 90) % 360, 4)
	end, check = function()
		lf.test.assert(lf.naval.reload("starboard") > 0, "the starboard side reloads")
		lf.test.assert(lf.naval.describe() ~= nil, "the combat line")
	end },

	{ name = "02-deck-fight", wait = 90, act = function()
		lf.naval.remove(pirate)
		-- one hand aboard: her crew outnumbers ours, so they fight on deck
		lf.sea.set_crew(caravel, 1)
		-- a pirate caravel alongside to port, grappled
		local px, pz = off(sx, sz, (heading + 90) % 360, 10)
		pirate = lf.naval.spawn("pirate", "caravel", px, pz, heading)
		lf.test.assert(lf.naval.grapple(pirate), "the grapples fly")
	end, ready = function()
		return lf.world.space() == "interior"
	end, check = function()
		lf.test.assert(lf.naval.boarding() == pirate, "boarding her")
		lf.test.assert(lf.naval.fighters() > 0, "her hands on deck")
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
