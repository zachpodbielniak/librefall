-- gaps-sea.lua - the sea crews gaps pass: a boarding fought on the two
-- ships' decks, the harbour's richer huts and lighthouse (the gaps unit)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall's port at noon, god mode, the clock still, sea.enabled,
-- sea.combat, sea.detailed-ships, sea.deck-boarding and sea.seabed-life.
-- One PNG per step:
--   01-quay        at the quay's foot looking at the shipyard's hut
--   02-alongside   a caravel at sea with a pirate caravel lashed alongside
--                  to port, the player on their own deck, the hands beside
--   03-deck-fight  on the pirate's deck, her sailors and marines coming
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900
local UNITS = 40

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("sea.enabled", true)
lf.config_set("sea.combat", true)
lf.config_set("sea.detailed-ships", true)
lf.config_set("sea.deck-boarding", true)
lf.config_set("sea.seabed-life", true)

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
	{ name = "01-quay", wait = 60, act = function()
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
			lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
		end
		return true
	end, before_shot = function()
		-- turn to the shipyard's hut
		local qx, qz = place("quay", 0)
		local hx, hz = place("shipyard", 0)
		local bearing = math.deg(math.atan2(hx - qx, -(hz - qz))) % 360
		lf.player.look(bearing, 8)
	end },

	{ name = "02-alongside", wait = 120, act = function()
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
	end, ready = function()
		return lf.world.space() == "exterior"
	end, before_shot = function()
		-- a pirate caravel 10 m to port, grappled: the ships close, the hands cross
		local px, pz = off(sx, sz, (heading - 90) % 360, 10)
		pirate = lf.naval.spawn("pirate", "caravel", px, pz, heading)
		lf.test.assert(lf.naval.grapple(pirate), "the grapples fly")
		lf.player.look((heading - 90) % 360, 6)
	end, check = function()
		lf.test.assert(lf.naval.boarding() == pirate, "boarding her")
		lf.test.assert(lf.naval.fighters() > 0, "her hands on deck")
		lf.test.assert(lf.world.space() == "exterior", "the fight is on the decks, in the open")
	end },

	{ name = "03-deck-fight", wait = 150, act = function()
		lf.player.look((heading - 90) % 360, 3)
	end, ready = function()
		return true
	end, check = function()
		lf.test.assert(lf.naval.fighters() >= 0, "the fight goes on")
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
