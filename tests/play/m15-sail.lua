-- m15-sail.lua - M15 (U15.1) exit: buy a sloop at Daggerfall's harbour,
-- crew her and sail her along the coast, headless, on real data
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- With sea.enabled, the quick-start character goes to Daggerfall, whose
-- harbour the sea lays out from the player's own MAPS.BSA and WOODS.WLD
-- (docs/sea/harbours.org: the city stands inland, a port town whose port
-- is on the nearest coast), and:
--
--   1. walks to the shipyard's post and buys a sloop through the trade
--      (a purse from lf.test.give_gold pays for her: the price is paid),
--      then signs two hands on at the crew hall;
--   2. takes her helm at the quay's foot, sets all sail in a fixed beam
--      wind and sails out along the quay into deep water (the seabed is
--      lowered under her with sea.deep-water);
--   3. turns along the coast and holds it for DISTANCE metres, steering
--      seaward whenever the water ahead shoals (the seabed's depth), so
--      she never runs aground;
--   4. drops the anchor, checks she stopped, leaves the helm (over her
--      side into deep water: the player swims) and checks the region.
--
-- Every step asserts what the sea did; the run quits 0 at anchor.

local WAIT = 40000        -- ticks a step may take
local DISTANCE = 1000     -- metres along the coast
local UNITS = 40          -- Daggerfall units a metre

lf.config_set("sea.enabled", true)
lf.config_set("debug.god-mode", true)

local state = "start"
local since = lf.test.ticks()
local harbour = nil
local heading = nil       -- the quay's way out to sea
local along = nil         -- the coast's way
local start_x, start_z = nil, nil
local leg_x, leg_z = nil, nil
local turns = 0

local function enter(next_state)
	lf.log(string.format("step %s -> %s at tick %d", state, next_state, lf.test.ticks()))
	state = next_state
	since = lf.test.ticks()
end

local function split(text, sep)
	local out = {}
	for part in string.gmatch(text, "([^" .. sep .. "]+)") do
		out[#out + 1] = part
	end
	return out
end

local function ship()
	local f = split(lf.sea.ship(1), "\t")
	return { type = f[1], state = f[3], hull = tonumber(f[4]), crew = tonumber(f[5]),
	         x = tonumber(f[7]), z = tonumber(f[8]), heading = tonumber(f[9]),
	         speed = tonumber(f[10]), sail = tonumber(f[11]) }
end

-- the depth @metres ahead of her on @yaw
local function depth_ahead(s, yaw, metres)
	local r = math.rad(yaw)
	return lf.sea.depth(s.x + math.sin(r) * metres * UNITS, s.z - math.cos(r) * metres * UNITS)
end

-- the signed turn from @a to @b, degrees
local function delta(a, b)
	local d = (b - a) % 360
	if d > 180 then d = d - 360 end
	return d
end

-- the helm towards @yaw (the helm to starboard lowers the yaw)
local function steer(s, yaw, run)
	local d = delta(s.heading, yaw)
	local helm = 0
	if d > 3 then helm = -1 elseif d < -3 then helm = 1 end
	lf.player.move(0, helm, run)
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT, "step " .. state .. " in time")
	if state == "start" then
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("ashore")
	elseif state == "ashore" then
		harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
		lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
		local info = split(lf.sea.harbour_info(harbour), "\t")
		heading = tonumber(info[6])
		lf.log("harbour " .. harbour .. ": " .. lf.sea.harbour_info(harbour))
		-- the city stands inland; its port is on the nearest coast
		local qx, qz = lf.sea.place_of(harbour, "quay"):match("^([^,]+),([^,]+)")
		local bx, bz = lf.sea.place_of(harbour, "berth", 0):match("^([^,]+),([^,]+)")
		lf.test.assert(lf.sea.depth(tonumber(qx), tonumber(qz)) < 1, "the quay's foot is on the shore")
		lf.test.assert(lf.sea.region(tonumber(bx), tonumber(bz)) ~= "land", "the berths are at sea")
		lf.test.assert(tonumber(info[5]) >= 4.6, "the berths take the deepest keel")
		-- the shipyard: a sloop, paid for
		lf.test.give_gold(10000)
		lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
		lf.test.assert(lf.sea.harbour() == harbour, "the shipyard is the harbour's")
		local gold = lf.items.gold()
		lf.test.assert(lf.sea.take("shipyard", 1), "bought a sloop")
		lf.test.assert(gold - lf.items.gold() == 4200, "paid the sloop's price")
		lf.test.assert(ship().type == "sloop" and ship().state == "berthed", "she lies at a berth")
		-- the crew hall: two hands
		lf.test.assert(lf.sea.go_to(harbour, "crew-hall"), "at the crew hall")
		lf.test.assert(lf.sea.take("crew-hall", 1), "hired hands")
		lf.test.assert(ship().crew >= 2, "her hands signed on")
		-- the helm at the quay's foot, a fixed beam wind
		lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
		lf.test.assert(lf.sea.board(), "took the helm")
		lf.test.assert(lf.sea.helm() == 1, "at her helm")
		lf.sea.set_wind((heading + 90) % 360, 8)
		lf.test.assert(lf.sea.sail(1) == 1, "all sail set")
		start_x, start_z = ship().x, ship().z
		enter("out")
	elseif state == "out" then
		-- out along the quay into deep water
		local s = ship()
		lf.test.assert(s.state == "sailing", "under way")
		steer(s, heading, false)
		local out = math.sqrt((s.x - start_x) ^ 2 + (s.z - start_z) ^ 2) / UNITS
		if out > 120 and lf.sea.depth(s.x, s.z) > 6 then
			lf.log(string.format("out: %.0f m from the berth, %.1f m of water, %.2f m/s, %s", out,
			       lf.sea.depth(s.x, s.z), s.speed, lf.sea.describe()))
			lf.test.assert(s.speed > 2, "she makes way under sail")
			-- the coast runs across the quay: take the side with more water
			local left = (heading + 90) % 360
			local right = (heading + 270) % 360
			along = depth_ahead(s, left, 300) >= depth_ahead(s, right, 300) and left or right
			-- the wind on her quarter for the coast
			lf.sea.set_wind((along + 45) % 360, 8)
			leg_x, leg_z = s.x, s.z
			enter("coast")
		end
	elseif state == "coast" then
		local s = ship()
		lf.test.assert(s.state == "sailing", "still under way: " .. s.state)
		lf.test.assert(s.hull >= 119, "never ran aground hard (hull " .. s.hull .. ")")
		-- hold the coast; shoaling ahead: bear away to sea
		local want = along
		if depth_ahead(s, s.heading, 60) < 5 then
			want = heading
			turns = turns + 1
		end
		steer(s, want, false)
		local run = math.sqrt((s.x - leg_x) ^ 2 + (s.z - leg_z) ^ 2) / UNITS
		if run >= DISTANCE then
			lf.log(string.format("coast: %.0f m along it in %d ticks, %.2f m/s, %d bear-aways, %s", run,
			       lf.test.ticks() - since, s.speed, turns, lf.sea.describe()))
			lf.test.assert(lf.sea.region() ~= "land", "at sea")
			lf.player.move(0, 0)
			lf.test.assert(lf.sea.anchor(true), "the anchor is down")
			enter("anchor")
		end
	elseif state == "anchor" then
		local s = ship()
		if s.speed == 0 then
			lf.test.assert(s.state == "anchored", "anchored")
			lf.test.assert(lf.sea.leave(), "left the helm")
			lf.test.assert(lf.sea.helm() == 0, "not at a helm")
			lf.test.assert(ship().state == "anchored", "she waits at anchor")
			lf.log("left the helm in " .. lf.sea.region() .. " water, " ..
			       string.format("%.1f m deep", lf.sea.depth()))
			lf.test.quit(0)
		end
	end
end

lf.on("post-update", "tick")
