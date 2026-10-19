-- m21-death.lua - a WoW style death: release, the ghost and the run back (M21, U21.6)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With death.mode spirit:
--
-- 1. in the opening dungeon (entered before the mode was switched on: its
--    entrance stone is lit at its door then) the player walks on, a stone
--    is lit, walks on again and dies; it releases the spirit (a ghost at
--    the closest stone by walking path, the corpse marked and seen), runs
--    back to the corpse as a ghost (faster, foes ignore it, it touches
--    nothing) and rises there at half health;
-- 2. outside, the player dies again, releases and stands at the closest
--    spirit healer (a temple, graveyard, town or wayside healer of the
--    map; the healer figure stands before the ghost), runs back to the
--    corpse as a ghost (half again as fast) by the direction indicator and
--    rises there (no offer, no fallback); a third death is answered by
--    speaking to the spirit healer (lf.player.activate(): its question,
--    then the answer) with the resurrection sickness.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("death.mode", "spirit")
lf.config_set("death.spirit-corpse-radius", 30)

local released, resurrected = 0, 0
function on_release(event) released = released + 1 end
function on_resurrect(event) resurrected = resurrected + 1 end
lf.on("spirit-release", "on_release")
lf.on("spirit-resurrect", "on_resurrect")

local walked = 0
local run_ticks = 0
local ghost_speed = nil

-- the tab separated fields of a lf.spirit answer
local function split(line)
	local parts = {}
	for field in string.gmatch(line .. "\t", "([^\t]*)\t") do
		parts[#parts + 1] = field
	end
	return parts
end

-- one tick of the run back: the dungeon by the path steering, outside by
-- the direction indicator (the corpse's coordinates are world ones there),
-- running, around walls by the bug algorithm
local best, stuck_ticks, follow, follow_len, side = nil, 0, 0, 120, 1
local function run_back()
	if lf.spirit.can_corpse() then
		lf.player.stop()
		return true
	end
	run_ticks = run_ticks + 1
	if lf.world.space() == "dungeon" then
		-- space, map x, map y, x, y, z, killer: the dungeon's are engine coordinates
		local parts = split(lf.spirit.corpse())
		if run_ticks == 1 or not lf.player.walking() then
			lf.player.walk_to(tonumber(parts[4]), tonumber(parts[6]), 2.0)
		end
		return false
	end
	local parts = split(lf.spirit.direction())
	local bearing, left = tonumber(parts[1]), tonumber(parts[2])
	-- the bearing is a compass one (0 north, clockwise); the look's yaw is 180 - it
	local yaw = 180 - bearing
	if run_ticks % 600 == 0 then
		lf.log(string.format("run back: %.0f m left, bearing %.0f, at %.1f %.1f %.1f", left, bearing,
			lf.player.x(), lf.player.y(), lf.player.z()))
	end
	-- the bug algorithm: straight at the corpse; blocked (no metre won in a
	-- second), along the obstacle to one side for a while, the other side
	-- and longer the next time
	if follow > 0 then
		follow = follow - 1
		lf.player.look(yaw + side * 80, 0)
		lf.player.move(1, 0, true)
		if follow == 0 then
			best = left
			stuck_ticks = 0
		end
		return false
	end
	if best == nil or left < best - 1.0 then
		best = left
		stuck_ticks = 0
	else
		stuck_ticks = stuck_ticks + 1
	end
	if stuck_ticks > 60 then
		side = -side
		follow = follow_len
		follow_len = math.min(follow_len * 2, 4800)
		lf.player.jump()
	end
	lf.player.look(yaw, 0)
	lf.player.move(1, 0, true)
	return false
end

-- the sights of the active space by kind: { x, y, z, name, home }
local function sights()
	local found = {}
	local text = lf.spirit.sights()
	if text == nil or text == "" then
		return found
	end
	for line in string.gmatch(text .. "\n", "([^\n]*)\n") do
		local p = split(line)
		found[p[1]] = { x = tonumber(p[2]), y = tonumber(p[3]), z = tonumber(p[4]), name = p[5], home = p[6] == "true" }
	end
	return found
end

-- the player looks at a point (its eye 1.6 m over its feet)
local atan2 = math.atan2 or math.atan
local function look_at(x, y, z)
	local dx, dz = x - lf.player.x(), z - lf.player.z()
	local dy = y - (lf.player.y() + 1.6)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz))))
end

local run_start = nil

cert.run({
	{ "start", function()
		lf.test.assert(lf.spirit.enabled(), "death.mode spirit is on")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive at the start")
		lf.test.assert(lf.spirit.describe() == nil, "no ghost banner for the living")
		return true
	end, 600 },

	-- 1. the dungeon: stones, a death far from the entrance, the run back
	{ "stones", function()
		if lf.world.space() ~= "dungeon" then
			lf.log("the new game does not start in a dungeon: the dungeon part is skipped")
			return true
		end
		-- the option was set after the new game had entered the dungeon: the
		-- entrance stone was lit at its door the moment the mode changed
		if walked == 0 then
			lf.test.assert(string.find(lf.spirit.stones(), "Entrance stone\ttrue", 1, true) ~= nil,
				"the dungeon entered before the mode has its entrance stone")
			-- a short corpse radius: the ghost has to run in here
			lf.config_set("death.spirit-corpse-radius", 4)
		end
		lf.player.move(1, 0)
		walked = walked + 1
		if walked == 600 then
			-- a stone here, then back the way the player came (an open way)
			lf.test.assert(lf.spirit.add_stone("Script stone"), "a stone is lit where the player stands")
			lf.player.look(lf.player.yaw() + 180, 0)
		end
		if walked < 900 then
			return false
		end
		lf.player.stop()
		return true
	end, 1200 },

	{ "dungeon-death", function()
		if lf.world.space() ~= "dungeon" then
			return true
		end
		lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies")
		lf.test.assert_eq(lf.spirit.state(), "dead", "at the release prompt")
		lf.test.assert(lf.player.dead(), "the player is dead until the spirit is released")
		lf.test.assert(lf.spirit.corpse() ~= nil, "the corpse lies where the player fell")
		return true
	end, 10 },

	{ "dungeon-release", function()
		if lf.world.space() ~= "dungeon" then
			return true
		end
		lf.test.assert(lf.spirit.release(), "the spirit is released")
		lf.test.assert_eq(lf.spirit.state(), "ghost", "a ghost")
		lf.test.assert(not lf.player.dead(), "the ghost lives")
		local name, stone = string.match(lf.spirit.home(), "^([^\t]*)\t([^\t]*)")
		lf.log("the ghost stands at " .. name)
		lf.test.assert_eq(stone, "true", "at a resurrection stone")
		lf.test.assert(lf.spirit.describe() ~= nil, "the banner points to the corpse")
		local seen = sights()
		lf.test.assert(seen.stone ~= nil, "the ghost sees the resurrection stones")
		lf.test.assert(seen.corpse ~= nil or lf.spirit.direction() ~= nil, "the corpse is seen or pointed to")
		lf.test.assert(seen.healer == nil, "no spirit healer in a dungeon")
		-- a ghost touches nothing
		lf.test.assert(not lf.player.weapon_ready(), "no weapon in a ghost's hand")
		run_ticks = 0
		return true
	end, 10 },

	{ "dungeon-run-back", function()
		if lf.world.space() ~= "dungeon" then
			return true
		end
		if not run_back() then
			return false
		end
		lf.log(string.format("the ghost ran back to its corpse in the dungeon in %.1f s", run_ticks * 0.0166))
		lf.test.assert(lf.spirit.resurrect_corpse(), "the ghost rises at its corpse")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		lf.test.assert(lf.player.health() > 0, "with some health")
		lf.test.assert(lf.player.health() < lf.player.max_health(), "but not all of it")
		lf.config_set("death.spirit-corpse-radius", 30)
		walked = 0
		return true
	end, 5400 },

	-- 2. outside: the spirit healer, the direction indicator, the sickness
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "walk-out", function()
		lf.player.move(1, 0)
		walked = walked + 1
		if walked % 600 ~= 0 then
			return false
		end
		lf.player.stop()
		return true
	end, 1500 },

	{ "outdoor-death", function()
		lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies outside")
		lf.test.assert_eq(lf.spirit.state(), "dead", "at the release prompt")
		lf.test.assert(sights().corpse ~= nil, "the body lies where the player fell")
		lf.test.assert(lf.spirit.release(), "the spirit is released")
		lf.test.assert_eq(lf.spirit.state(), "ghost", "a ghost")
		local name, stone = string.match(lf.spirit.home(), "^([^\t]*)\t([^\t]*)")
		lf.log("the ghost stands at the healer of " .. name)
		lf.test.assert_eq(stone, "false", "at a spirit healer, not a stone")
		lf.test.assert(lf.spirit.healers() ~= "", "the world has spirit healers")
		lf.test.assert(lf.spirit.can_healer(), "within reach of the healer")
		local healer = sights().healer
		lf.test.assert(healer ~= nil, "the spirit healer stands before the ghost")
		lf.log(string.format("the spirit healer stands %.1f m away",
			math.sqrt((healer.x - lf.player.x()) ^ 2 + (healer.z - lf.player.z()) ^ 2)))
		local bearing, distance, elsewhere = string.match(lf.spirit.direction(), "^([^\t]*)\t([^\t]*)\t([^\t]*)")
		lf.log(string.format("the corpse lies %s m away at %s degrees", distance, bearing))
		lf.test.assert(tonumber(distance) < 3000, "the healer is within 3 km of the corpse")
		run_ticks = 0
		run_start = tonumber(distance)
		return true
	end, 10 },

	{ "outdoor-run-back", function()
		-- the ghost runs back to its body and rises there: no offer, no fallback
		if not run_back() then
			return false
		end
		-- the straight line's metres over the time: a floor of the ghost's speed
		local metres = run_start - tonumber(split(lf.spirit.direction())[2])
		lf.log(string.format("the ghost ran %.0f m (straight line) in %.1f s: at least %.1f m/s", metres,
			run_ticks * 0.0166, metres / math.max(run_ticks * 0.0166, 0.01)))
		lf.test.assert(lf.spirit.resurrect_corpse(), "the ghost rises at its corpse")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		lf.test.assert(sights().healer == nil, "the living see no spirit healer")
		return true
	end, 40000 },

	{ "healer-death", function()
		lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies again")
		lf.test.assert(lf.spirit.release(), "the spirit is released again")
		lf.test.assert_eq(lf.spirit.state(), "ghost", "a ghost at the healer")
		return true
	end, 10 },

	{ "healer-question", function()
		-- the ghost speaks to the spirit healer: first its question
		local healer = sights().healer
		lf.test.assert(healer ~= nil, "the spirit healer is there")
		look_at(healer.x, healer.y + 1.2, healer.z)
		local outcome = lf.player.activate()
		lf.log("speaking to the healer: " .. tostring(outcome))
		lf.test.assert_eq(outcome, "consumed", "the healer answers the ghost")
		lf.test.assert(lf.spirit.asking(), "the healer asks")
		lf.test.assert_eq(lf.spirit.state(), "ghost", "still a ghost")
		return true
	end, 10 },

	{ "healer-resurrection", function()
		local healer = sights().healer
		look_at(healer.x, healer.y + 1.2, healer.z)
		lf.test.assert_eq(lf.player.activate(), "consumed", "the answer")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		lf.test.assert(lf.combat.debuff() > 0, "with the resurrection sickness")
		lf.test.assert(released >= 2 and resurrected >= 2, "the hooks fired")
		return true
	end, 10 },
})
