-- m19-content.lua - M19 (U19.4) big content offline, headless, on real
-- data: a super dungeon's three wings grown from Daggerfall's own blocks
-- and their keepers, the Firmament's first star, an Elite Gate, and the
-- sea serpent under a sloop off Daggerfall's harbour
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- With bigcontent.enabled (and bigcontent.anywhere so the run starts
-- from Daggerfall's street, not the Reliquary's own), god mode and a
-- level-12 character (lf.test.set_level):
--
--   1. enters the Drowned Reliquary's first wing: a dungeon of real
--      blocks with its keeper standing in it; the keeper falls (the
--      script's blow through the damage hook), the wing counts as cleared
--      and the next opens; the three wings make the full clear: the
--      clear counted, the lockout set, Firmament points earned;
--   2. lights the Firmament's first star with them (its effect counts);
--   3. opens an Elite Gate by hand (gates.enabled) and checks its grade;
--   4. buys a sloop at Daggerfall's harbour, sails her out into deep
--      water, anchors, raises the Tide Wyrm beside her (unless the
--      serpents' own windows raised one on the way out) and harpoons it
--      (the crew helps) until it is slain; the ship is never sunk and
--      the serpent's clear is counted.
--
-- Every step asserts what the content did; the run quits 0 after the
-- serpent.

local WAIT = 40000        -- ticks a step may take
local UNITS = 40          -- Daggerfall units a metre
local SUPER = "drowned-reliquary"
local WINGS = 3

lf.config_set("debug.god-mode", true)
lf.config_set("bigcontent.enabled", true)
lf.config_set("bigcontent.anywhere", true)
lf.config_set("gates.enabled", true)
lf.config_set("sea.enabled", true)

local state = "start"
local since = lf.test.ticks()
local wing = 0
local keeper = nil
local harbour = nil
local heading = nil
local start_x, start_z = nil, nil
local next_harpoon = 0
local serpent = nil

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
	         speed = tonumber(f[10]) }
end

local function delta(a, b)
	local d = (b - a) % 360
	if d > 180 then d = d - 360 end
	return d
end

local function steer(s, yaw)
	local d = delta(s.heading, yaw)
	local helm = 0
	if d > 3 then helm = -1 elseif d < -3 then helm = 1 end
	lf.player.move(0, helm, false)
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT, "step " .. state .. " in time")
	if state == "start" then
		lf.test.assert(lf.test.set_level(12) == 12, "a level-12 character")
		lf.test.assert(lf.bigcontent.enabled(), "the big content is on")
		lf.test.assert(lf.bigcontent.documents() == 1, "the built-in catalogue (no mods)")
		-- the quick start stands in Privateer's Hold: out to the street first
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("street")
	elseif state == "street" then
		if lf.world.space() == "exterior" then
			enter("wing")
		end
	elseif state == "wing" then
		-- the wing: from the street (bigcontent.anywhere), later from the wing before
		local ok, entered = pcall(lf.bigcontent.enter_super, SUPER, wing)
		lf.test.assert(ok and entered, "entered wing " .. wing .. ": " .. tostring(entered))
		enter("inside")
	elseif state == "inside" then
		if lf.world.space() ~= "dungeon" then
			return
		end
		keeper = lf.bigcontent.keeper()
		if keeper == nil then
			return
		end
		lf.test.assert(lf.bigcontent.super_run() == SUPER, "the run is the Reliquary's")
		lf.test.assert(lf.entity.count() > 1, "the wing has foes")
		lf.log(string.format("wing %d: %d entities, the keeper %s (%s, %d health) at %.1f %.1f %.1f", wing,
		       lf.entity.count(), keeper, lf.entity.name(keeper), lf.entity.health(keeper),
		       lf.entity.x(keeper), lf.entity.y(keeper), lf.entity.z(keeper)))
		-- the keeper is stronger than a plain foe of the wing
		local plain = 0
		for i = 0, lf.entity.count() - 1 do
			local id = lf.entity.id(i)
			if id ~= keeper and lf.entity.kind(id) ~= "player" and not lf.entity.is_dead(id) then
				plain = math.max(plain, lf.entity.max_health(id))
			end
		end
		lf.test.assert(lf.entity.max_health(keeper) > plain, "the keeper outlasts its wing's foes")
		lf.entity.damage(keeper, lf.entity.health(keeper) + 1)
		enter("keeper")
	elseif state == "keeper" then
		if lf.bigcontent.super_cleared() < wing + 1 then
			return
		end
		lf.test.assert(lf.entity.is_dead(keeper), "the keeper fell")
		wing = wing + 1
		if wing < WINGS then
			enter("wing")
		else
			enter("cleared")
		end
	elseif state == "cleared" then
		local key = "super:" .. SUPER
		lf.test.assert(lf.bigcontent.clears(key) == 1, "the full clear is counted")
		lf.test.assert(lf.bigcontent.lockout(key) > 0, "the lockout is set")
		lf.test.assert(lf.bigcontent.points_earned() >= WINGS, "a point a wing at least")
		lf.log("cleared: points " .. lf.bigcontent.points() .. ", sigils " .. lf.bigcontent.sigils() ..
		       ", announcement: " .. tostring(lf.bigcontent.announcement()))
		-- the Firmament's first star
		lf.test.assert(lf.bigcontent.unlock("blade-edge"), "the first star lit")
		lf.test.assert(lf.bigcontent.effect("attack-damage") >= 2, "its effect counts")
		lf.test.assert(lf.bigcontent.super_cleared() == WINGS, "every wing cleared")
		lf.test.assert(string.find(tostring(lf.bigcontent.announcement()), "is cleared") ~= nil,
		               "the herald's news of the last keeper")
		enter("elite")
	elseif state == "elite" then
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("elite-open")
	elseif state == "elite-open" then
		if lf.world.space() ~= "exterior" then
			return
		end
		lf.test.assert(lf.bigcontent.open_elite("ember-gate"), "an Elite Gate opened by hand")
		lf.test.assert(lf.bigcontent.elite_grade() == "ember-gate", "its grade")
		lf.log("the Elite Gate: " .. tostring(lf.bigcontent.announcement()))
		enter("harbour")
	elseif state == "harbour" then
		harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
		lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
		heading = tonumber(split(lf.sea.harbour_info(harbour), "\t")[6])
		lf.test.give_gold(10000)
		lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
		lf.test.assert(lf.sea.take("shipyard", 1), "bought a sloop")
		lf.test.assert(lf.sea.go_to(harbour, "crew-hall"), "at the crew hall")
		lf.test.assert(lf.sea.take("crew-hall", 1), "hired hands")
		lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
		lf.test.assert(lf.sea.board(), "took the helm")
		lf.sea.set_wind((heading + 90) % 360, 8)
		lf.test.assert(lf.sea.sail(1) == 1, "all sail set")
		start_x, start_z = ship().x, ship().z
		enter("out")
	elseif state == "out" then
		local s = ship()
		steer(s, heading)
		local out = math.sqrt((s.x - start_x) ^ 2 + (s.z - start_z) ^ 2) / UNITS
		if out > 120 and lf.sea.depth(s.x, s.z) > 6 then
			lf.player.move(0, 0)
			lf.sea.sail(0)
			lf.test.assert(lf.sea.anchor(true), "the anchor is down")
			enter("anchor")
		end
	elseif state == "anchor" then
		if ship().speed ~= 0 then
			return
		end
		-- the serpents' own windows may raise one while she sails out: fight that one
		if lf.bigcontent.serpent() == nil then
			lf.test.assert(lf.bigcontent.summon_serpent("tide-wyrm"), "the Tide Wyrm rises")
		end
		serpent = lf.bigcontent.serpent()
		lf.test.assert(serpent ~= nil, "a serpent's fight")
		lf.log(string.format("the serpent %s: %d health, %s; the sloop's hull %d", serpent,
		       lf.bigcontent.serpent_health(), lf.bigcontent.serpent_phase(), ship().hull))
		enter("serpent")
	elseif state == "serpent" then
		local s = ship()
		lf.test.assert(s.hull >= 1, "the serpent never sinks the ship")
		if lf.bigcontent.serpent() == nil or lf.bigcontent.serpent_phase() == "slain" then
			lf.log(string.format("the serpent slain at tick %d; the sloop's hull %d", lf.test.ticks(), s.hull))
			lf.test.assert(lf.bigcontent.clears("serpent:" .. serpent) == 1, "the serpent's clear is counted")
			lf.test.quit(0)
			return
		end
		if lf.test.ticks() >= next_harpoon and lf.bigcontent.serpent_phase() ~= "rising" then
			local ok, dealt = pcall(lf.bigcontent.harpoon)
			if (lf.test.ticks() - since) % 600 < 15 then
				lf.log(string.format("serpent: %d health, %s; harpoon %s %s", lf.bigcontent.serpent_health(),
				       tostring(lf.bigcontent.serpent_phase()), tostring(ok), tostring(dealt)))
			end
			if ok and dealt > 0 then
				next_harpoon = lf.test.ticks() + 75
			else
				next_harpoon = lf.test.ticks() + 15
			end
		end
	end
end

lf.on("post-update", "tick")
