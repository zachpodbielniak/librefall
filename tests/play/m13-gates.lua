-- m13-gates.lua - an Oblivion gate to its sigil, and a world boss on its leash (M13, U13.4 + gaps)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With gates and world bosses on:
--
-- 1. a gate opens beside a town of the player's region (the herald, the
--    hook); the player walks to its portal in the street and enters the
--    Oblivion plane (a custom dungeon), the keep warden stands, the
--    sigil is taken and the gate closes (gate-closed, the count);
-- 2. the region's world boss stirs and is met at its site: it stands
--    (world-boss-spawned), is hurt into its second phase and tagged, and
--    the leash resets it: whole again, first phase, tag forgotten, back at
--    its site.  It is then killed (world-boss-defeated).  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("gates.enabled", true)
lf.config_set("world-bosses.enabled", true)
lf.config_set("debug.god-mode", true)

opened, closed, spawned, defeated = 0, 0, 0, 0
function on_opened(event) opened = opened + 1 end
function on_closed(event) closed = closed + 1 end
function on_spawned(event) spawned = spawned + 1 end
function on_defeated(event) defeated = defeated + 1 end
lf.on("gate-opened", "on_opened")
lf.on("gate-closed", "on_closed")
lf.on("world-boss-spawned", "on_spawned")
lf.on("world-boss-defeated", "on_defeated")

local boss, region = nil, nil

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	-- 1. the gate
	{ "to-a-town", function()
		-- the Daggerfall region's capital: its street is the gate's
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		return true
	end, 10 },

	{ "open", function()
		local id = lf.gates.open()
		lf.test.assert(id ~= nil and id > 0, "a gate opens")
		lf.test.assert_eq(lf.gates.id(), id, "it is the open gate")
		lf.test.assert_eq(opened, 1, "gate-opened was emitted")
		lf.test.assert(lf.gates.town() ~= nil, "beside a town")
		lf.log("gate " .. id .. " at " .. lf.gates.town() .. ": " .. tostring(lf.gates.announcement()))
		lf.world.teleport(lf.gates.map_x(), lf.gates.map_y())
		return true
	end, 10 },

	{ "portal", function()
		local x, y, z = lf.gates.x(), lf.gates.y(), lf.gates.z()
		if x == nil then
			return false        -- the town is still streaming in
		end
		lf.player.teleport(x, y, z + 3.0)
		return true
	end, 1800 },

	{ "enter", function()
		lf.test.assert(lf.gates.enter(), "the player steps through")
		return true
	end, 10 },

	{ "plane", function()
		if not lf.gates.in_plane() then
			return false
		end
		lf.test.assert_eq(lf.world.space(), "dungeon", "an Oblivion plane is a custom dungeon")
		return true
	end, 600 },

	{ "sigil", function()
		local sx = lf.gates.sigil_x()
		if sx == nil then
			return false
		end
		lf.test.assert(lf.gates.take_sigil(), "the sigil is taken")
		return true
	end, 600 },

	{ "closed", function()
		if closed < 1 then
			return false
		end
		lf.test.assert_eq(lf.gates.closed(), 1, "the character closed a gate")
		lf.test.assert(not lf.gates.in_plane(), "back in the street")
		lf.test.assert_eq(lf.world.space(), "exterior", "outside again")
		return true
	end, 600 },

	-- 2. the world boss and its leash
	{ "boss-stirs", function()
		region = lf.bosses.region()
		lf.test.assert(region >= 0, "the player's region")
		lf.log("boss: " .. lf.bosses.stir(region))
		lf.test.assert_eq(lf.bosses.state(region), "stirring", "it stirs")
		lf.world.teleport(lf.bosses.site_x(region), lf.bosses.site_y(region))
		return true
	end, 10 },

	{ "boss-stands", function()
		if lf.bosses.state(region) ~= "standing" then
			return false
		end
		boss = lf.bosses.load_id(region)
		lf.test.assert(boss ~= nil, "it has an entity")
		lf.test.assert_eq(spawned, 1, "world-boss-spawned was emitted")
		lf.test.assert_eq(lf.bosses.phase(region), 1, "the first phase")
		return true
	end, 1800 },

	{ "hurt", function()
		-- its shield and armour soak some of every blow: strike until it is under two thirds
		if lf.entity.health(boss) * 3 >= lf.entity.max_health(boss) * 2 then
			lf.entity.damage(boss, math.floor(lf.entity.max_health(boss) * 0.5))
			return false
		end
		lf.log("boss health " .. lf.entity.health(boss) .. " of " .. lf.entity.max_health(boss))
		return true
	end, 10 },

	{ "second-phase", function()
		if lf.bosses.phase(region) < 2 then
			return false
		end
		-- a script's blow has no attacker: the party is named by the script (the player's own first blow tags "solo")
		lf.test.assert(lf.bosses.tag(region, "solo"), "the first party tags it")
		lf.test.assert(not lf.bosses.tag(region, "raiders"), "the second does not")
		lf.test.assert_eq(lf.bosses.tagged_by(region), "solo", "tagged")
		lf.test.assert(lf.entity.health(boss) < lf.entity.max_health(boss), "hurt")
		return true
	end, 600 },

	{ "leash", function()
		lf.test.assert(lf.bosses.leash(region), "the leash resets the standing boss")
		lf.test.assert_eq(lf.entity.health(boss), lf.entity.max_health(boss), "whole again")
		lf.test.assert_eq(lf.bosses.phase(region), 1, "the first phase again")
		lf.test.assert(lf.bosses.tagged_by(region) == nil, "the tag is forgotten")
		return true
	end, 10 },

	{ "defeat", function()
		lf.entity.kill(boss)
		return true
	end, 10 },

	{ "defeated", function()
		if defeated < 1 then
			return false
		end
		lf.test.assert_eq(lf.bosses.state(region), "waiting", "the next one waits")
		lf.test.assert_eq(lf.bosses.defeats(region), 1, "one kill")
		return true
	end, 600 },
})
