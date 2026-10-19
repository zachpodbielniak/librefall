-- gaps-living.lua - the G10 gaps pass's living-world rules on real data:
-- the parkour climbing gate, meat from a beast roasted and eaten, and a
-- tavern hand kept across a save and a load
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  The quick-start character, god mode:
--
-- 1. the climbing gate (enhancements.parkour-climb-gate 60, parkour on):
--    with Climbing 20 the player holds Forward against Daggerfall's city
--    wall and the free climb never takes hold; trained to 100 the same
--    push climbs;
-- 2. meat (professions on, stations anywhere): small beasts skinned give
--    raw meat, the cooking starter recipe roasts it, and the roast is
--    eaten with survival on (hunger falls);
-- 3. a tavern hand (activities.tavern-games): Twenty-One is dealt in the
--    Mole and Mug, the game saved and loaded again mid-hand (activities
--    section 3, games): the same cards, the purse as it was, and the hand
--    is played to its end.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("enhancements.parkour-climb-gate", 60)
lf.config_set("professions.enabled", true)
lf.config_set("professions.stations-anywhere", true)
lf.config_set("professions.timing-acts", false)
lf.config_set("survival.enabled", true)
lf.config_set("survival.damage", false)
lf.config_set("survival.auto-consume", false)
lf.config_set("activities.tavern-games", true)

local wall = nil
local pushed = 0
local climbed = false
local hand = nil
local total = nil
local gold = nil

-- the city wall's outer face from where the player stands: { x, z, yaw }
local function find_wall()
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	local best = nil
	for a = 0, 355, 5 do
		local r = math.rad(a)
		local dx, dz = math.sin(r), math.cos(r)
		local d1 = lf.parkour.ray(x, y + 0.5, z, dx, 0, dz, 60)
		local d6 = lf.parkour.ray(x, y + 6, z, dx, 0, dz, 60)
		if d1 > 0 and d6 > 0 and math.abs(d1 - d6) < 0.05 and (best == nil or d1 < best.d) then
			best = { d = d1, dx = dx, dz = dz, yaw = a }
		end
	end
	if best == nil then
		return nil
	end
	return { x = x + best.dx * (best.d - 1.5), z = z + best.dz * (best.d - 1.5), yaw = best.yaw, y = y }
end

-- squares the player up to the face before him (the nearest point's yaw)
local function square_up()
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	local near = nil
	for a = wall.yaw - 40, wall.yaw + 40, 1 do
		local r = math.rad(a)
		local d = lf.parkour.ray(x, y + 0.5, z, math.sin(r), 0, math.cos(r), 10)
		if d > 0 and (near == nil or d < near.d) then
			near = { d = d, yaw = a % 360 }
		end
	end
	if near ~= nil then
		wall.yaw = near.yaw
	end
	lf.player.look(wall.yaw, 0)
end

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "to-the-town", function()
		lf.world.advance_to_hour(11)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		pushed = 0
		return true
	end, 10 },

	-- 1. the climbing gate
	{ "the-wall", function()
		pushed = pushed + 1
		if pushed < 300 then
			return false
		end
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "beside Daggerfall")
		lf.test.assert_eq(lf.test.set_skill("climbing", 20), 20, "Climbing 20")
		lf.test.assert(lf.parkour.set_enabled(true) and lf.parkour.enabled(), "parkour on")
		wall = find_wall()
		lf.test.assert(wall ~= nil, "the city wall in sight")
		lf.player.teleport(wall.x, wall.y + 0.5, wall.z)
		lf.player.look(wall.yaw, 0)
		pushed = 0
		return true
	end, 400 },

	{ "gate-holds", function()
		pushed = pushed + 1
		if pushed == 30 then
			square_up()
			lf.player.move(1, 0)
		end
		if pushed > 30 then
			lf.test.assert(lf.parkour.state() ~= "climb", "too little Climbing: the wall stays a wall")
		end
		if pushed < 600 then
			return false
		end
		lf.player.stop()
		lf.log("Climbing 20 against a gate of 60: held Forward for ten seconds, no climb")
		return true
	end, 700 },

	{ "gate-opens", function()
		if not climbed and lf.test.set_skill("climbing", 100) == 100 and pushed >= 600 then
			pushed = 0
			lf.player.move(1, 0)
		end
		pushed = pushed + 1
		if lf.parkour.state() == "climb" then
			climbed = true
			lf.player.stop()
			lf.log("Climbing 100: the free climb took hold after " .. pushed .. " ticks")
			return true
		end
		return false
	end, 1500 },

	-- 2. meat: skinned, roasted, eaten
	{ "meat", function()
		lf.test.assert(lf.professions.learn("skinning"), "skinning learned")
		-- a small beast (a rat: Skinning 1) gives meat half the time
		local skinned = 0
		while lf.professions.bag("raw-meat") < 1 and skinned < 20 do
			lf.professions.skin(0)
			skinned = skinned + 1
		end
		lf.log(skinned .. " rats skinned for " .. lf.professions.bag("raw-meat") .. " raw meat")
		lf.test.assert(lf.professions.bag("raw-meat") >= 1, "raw meat from the beasts")
		lf.test.assert(lf.professions.learn("cooking"), "cooking learned")
		lf.test.assert(lf.professions.knows_recipe("roast-meat"), "the roast is a starter recipe")
		lf.test.assert(lf.professions.can_craft("roast-meat"), "the roast can be made (stations anywhere)")
		lf.professions.craft("roast-meat")
		lf.test.assert(lf.professions.bag("roast-meat") >= 1, "a roast made")
		lf.survival.set("hunger", 600)
		local before = lf.survival.get("hunger")
		lf.test.assert(lf.professions.eat("roast-meat"), "the roast eaten")
		local after = lf.survival.get("hunger")
		lf.log("hunger " .. before .. " -> " .. after)
		lf.test.assert(after < before, "the roast fills")
		return true
	end, 10 },

	-- 3. a hand kept across a save
	{ "tavern", cert.enter_building("The Mole and Mug"), 60 * 60 },

	{ "deal", function()
		lf.test.give_gold(500)
		-- a natural on either side ends a hand at the deal: deal again until one stays open
		local deals = 0
		repeat
			gold = lf.items.gold()
			lf.test.assert(lf.activities.deal(25), "a hand is dealt for 25 gold")
			deals = deals + 1
		until lf.activities.outcome() == "none" or deals >= 10
		lf.test.assert_eq(lf.activities.outcome(), "none", "the hand is open")
		hand = lf.activities.hand()
		total = lf.activities.total()
		lf.log("hand before the save: " .. string.gsub(hand, "\n", ", ") .. " = " .. total)
		cert.save("gaps-hand")
		return true
	end, 10 },

	{ "reload", function()
		-- something else between: the hand is ended and the purse moved, so the load must restore both
		lf.activities.stand()
		lf.test.give_gold(1)
		cert.load("gaps-hand")
		return true
	end, 10 },

	{ "same-hand", function()
		if lf.world.space() ~= "interior" then
			return false
		end
		lf.test.assert_eq(lf.activities.outcome(), "none", "the hand is open again after the load")
		lf.test.assert_eq(lf.activities.hand(), hand, "the same cards")
		lf.test.assert_eq(lf.activities.total(), total, "the same total")
		-- the wager is settled when the hand ends: the purse is as it was at the deal
		lf.test.assert_eq(lf.items.gold(), gold, "the purse as it was at the save")
		local guard = 0
		while lf.activities.outcome() == "none" and guard < 12 do
			if lf.activities.total() < 17 then
				lf.activities.hit()
			else
				lf.activities.stand()
			end
			guard = guard + 1
		end
		lf.test.assert(lf.activities.outcome() ~= "none", "the hand ends: " .. lf.activities.outcome())
		return true
	end, 600 },
})
