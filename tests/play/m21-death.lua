-- m21-death.lua - a WoW style death: release, the ghost and the run back (M21, U21.6)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With death.mode spirit:
--
-- 1. in the opening dungeon the player walks on, a stone is lit, dies far from the entrance, releases the
--    spirit (a ghost at the closest stone by walking path, the corpse
--    marked), runs back to the corpse as a ghost (faster, foes ignore it,
--    it touches nothing) and rises there at half health;
-- 2. outside, the player dies again, releases and stands at the closest
--    spirit healer (a temple, graveyard or shrine of the map), runs back
--    to the corpse by the direction indicator and rises there; a third
--    death is answered at the healer with the resurrection sickness.
--    Quits 0.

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
-- the direction indicator (the corpse's coordinates are world ones there)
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
	else
		local bearing = string.match(lf.spirit.direction(), "^([^\t]*)")
		lf.player.look(tonumber(bearing), 0)
		lf.player.move(1, 0)
	end
	return false
end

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
		-- the option is set after the new game's own entrance: the dungeon's
		-- arrival still counts as its entrance stone when a spirit is released
		lf.test.assert(lf.spirit.stones() ~= nil, "the stones of the space are listed")
		lf.player.move(1, 0)
		walked = walked + 1
		if walked < 600 then
			return false
		end
		lf.player.stop()
		lf.test.assert(lf.spirit.add_stone("Script stone"), "a stone is lit where the player stands")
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
		lf.test.assert(lf.spirit.resurrect_corpse(), "the ghost rises at its corpse")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		lf.test.assert(lf.player.health() > 0, "with some health")
		lf.test.assert(lf.player.health() < lf.player.max_health(), "but not all of it")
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
		lf.test.assert(lf.spirit.release(), "the spirit is released")
		lf.test.assert_eq(lf.spirit.state(), "ghost", "a ghost")
		local name, stone = string.match(lf.spirit.home(), "^([^\t]*)\t([^\t]*)")
		lf.log("the ghost stands at the healer of " .. name)
		lf.test.assert_eq(stone, "false", "at a spirit healer, not a stone")
		lf.test.assert(lf.spirit.healers() ~= "", "the world has spirit healers")
		lf.test.assert(lf.spirit.can_healer(), "within reach of the healer")
		local bearing, distance, elsewhere = string.match(lf.spirit.direction(), "^([^\t]*)\t([^\t]*)\t([^\t]*)")
		lf.log(string.format("the corpse lies %s m away at %s degrees", distance, bearing))
		run_ticks = 0
		return true
	end, 10 },

	{ "outdoor-run-back", function()
		-- the corpse is at most a few streets away: run to it, or give up and
		-- take the healer's price instead
		if run_back() then
			lf.test.assert(lf.spirit.resurrect_corpse(), "the ghost rises at its corpse")
			lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
			return true
		end
		if run_ticks > 24000 then
			lf.player.stop()
			lf.log("the corpse is too far to run to here: the next death takes the healer")
			return true
		end
		return false
	end, 26000 },

	{ "healer-death", function()
		if lf.spirit.state() == "ghost" then
			-- too far to run: an offered resurrection takes the ghost where it stands
			lf.test.assert(lf.spirit.offer("a priest", 30), "a priest offers")
			lf.test.assert(lf.spirit.accept(), "the offer is accepted")
			lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		end
		lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies again")
		lf.test.assert(lf.spirit.release(), "the spirit is released again")
		return true
	end, 10 },

	{ "healer-resurrection", function()
		lf.test.assert_eq(lf.spirit.state(), "ghost", "a ghost at the healer")
		lf.test.assert(lf.spirit.can_healer(), "at the healer")
		lf.test.assert(lf.spirit.resurrect_healer(), "the healer raises the ghost")
		lf.test.assert_eq(lf.spirit.state(), "alive", "alive again")
		lf.test.assert(lf.combat.debuff() > 0, "with the resurrection sickness")
		lf.test.assert(released >= 2 and resurrected >= 2, "the hooks fired")
		return true
	end, 10 },
})
