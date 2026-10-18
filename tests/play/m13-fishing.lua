-- m13-fishing.lua - a macro loop fishes in a flooded dungeon (M13, U13.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With professions and fishing on:
--
-- 1. into Maorn's Guard (Alik'r Desert), whose dungeon is flooded (the
--    movement window script's spot: water at y 6.2 over x 2.5, z -29.7);
--    the player hangs a metre under the surface (god mode: no breath
--    lost), so the dungeon's water is within reach (lf.fish.water());
-- 2. fishing is learned and a macro is written and run:
--      /run while not lf.cancelled() do lf.fish.cast() lf.wait(1) end
--    it casts, the bites resolve on the skill (nothing reels), and the
--    loop casts again; it lands N catches (fish-caught), each of the
--    dungeon's water (blind cavefish, a boot), into the materials bag;
-- 3. /stop ends the loop cleanly at its next round; the bag holds the
--    catches and the fishing skill rose.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

local N = 5
local X, Z, SURFACE = 2.5, -29.7, 6.2

lf.config_set("professions.enabled", true)
lf.config_set("fishing.enabled", true)
lf.config_set("debug.god-mode", true)

-- the catches, as fish-caught reports them
caught = 0
waters = {}
function on_caught(event)
	caught = caught + 1
	waters[event:get("water")] = true
	lf.log("caught " .. event:get("material") .. " (" .. event:get("tier") .. ")")
end
lf.on("fish-caught", "on_caught")

local macro_id, started, skill_before = nil, nil, nil

-- the units of the bag's fish (every catch is a fish or a boot)
local function bag_catches()
	local total = 0
	for _, material in ipairs({ "blind-cavefish", "glowfin", "old-boot" }) do
		total = total + lf.professions.bag(material)
	end
	return total
end

cert.run({
	-- 1. the flooded halls
	{ "maorns-guard", function()
		lf.world.enter_dungeon("Maorn's Guard", "Alik'r Desert")
		lf.test.assert_eq(lf.world.space(), "dungeon", "inside Maorn's Guard")
		lf.player.teleport(X, SURFACE - 1.0, Z)
		return true
	end, 10 },

	{ "water", function()
		lf.test.assert_eq(lf.fish.water(), "dungeon", "the dungeon's water is within reach")
		lf.test.assert(not pcall(lf.fish.cast), "no cast before fishing is learned")
		lf.test.assert(lf.professions.learn("fishing"), "fishing learned")
		skill_before = lf.professions.skill("fishing")
		return true
	end, 10 },

	-- 2. the macro loop
	{ "macro", function()
		macro_id = lf.macro.create("Fish",
			"/run while not lf.cancelled() do\n" ..
			"  lf.fish.cast()\n" ..
			"  lf.wait(1)\n" ..
			"end\n")
		lf.macro.run(macro_id)
		started = lf.test.ticks()
		return true
	end, 10 },

	{ "fishing", function()
		if caught < N then
			-- the loop keeps the line out: never idle for long
			return false
		end
		lf.test.assert(lf.macro.running(macro_id), "the loop still runs")
		lf.test.assert_eq(lf.fish.catches(), caught, "every catch was reported")
		lf.test.assert(waters["dungeon"] and not waters["river"], "the catches came from the dungeon's water")
		lf.log("fishing: " .. caught .. " catches in " .. (lf.test.ticks() - started) .. " ticks")
		return true
	end, 60 * 60 * 4 },

	-- 3. /stop ends it
	{ "stop", function()
		lf.test.assert(lf.macro.stop(macro_id) > 0, "/stop cancels the loop")
		return true
	end, 10 },

	{ "stopped", function()
		if lf.macro.running(macro_id) then
			return false
		end
		lf.test.assert(bag_catches() >= N, "the catches are in the materials bag")
		lf.test.assert(lf.professions.skill("fishing") > skill_before, "fishing taught fishing")
		lf.log("bag: " .. lf.professions.bag_list())
		return true
	end, 600 },
})
