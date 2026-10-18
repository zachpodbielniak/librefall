-- m13-living.lua - a raid plunders a town: wrecked doors, lost people, repairs (M13, U13.6 + gaps)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With the living world on, in
-- Daggerfall's streets:
--
-- 1. a raid is sent at the town down M10's roads (announced, a band
--    on a road from a town some pixels away); a handler of raid-defend
--    leaves the town no defenders, and the raid plunders it;
-- 2. the plunder is real: buildings of the town are wrecked (their doors
--    locked, by the real door rule) and townspeople lost, saved with the
--    game; grabbing a wrecked door tells the price and a second grab pays
--    it: the building is whole again, the gold gone;
-- 3. the town mends itself, a building every living.repair-days game days,
--    until nothing is wrecked.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("living.raids", true)
lf.config_set("living.raid-damage", true)
lf.config_set("living.repair-days", 2)
lf.config_set("living.schedules", true)
lf.config_set("debug.god-mode", true)

announced, ended = 0, 0
local outcome = nil

-- no defenders: the band wins
function on_defend(event)
	lf.event_set("defenders", 0)
end
function on_announced(event) announced = announced + 1 end
function on_ended(event)
	ended = ended + 1
	outcome = event:get("outcome")
end
lf.on("raid-defend", "on_defend")
lf.on("raid-announced", "on_announced")
lf.on("raid-ended", "on_ended")

local TOWN = "Daggerfall"
local raid, wrecked, key = nil, nil, nil

local function keys_of(text)
	local out = {}
	for k in string.gmatch(text, "[^,]+") do
		out[#out + 1] = tonumber(k)
	end
	return out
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
		lf.world.teleport_to(TOWN, TOWN)
		lf.test.give_gold(5000)
		return true
	end, 10 },

	-- 1. the raid
	{ "raid", function()
		if lf.living.towns() < 100 then
			return false
		end
		raid = lf.living.raid(TOWN)
		lf.test.assert(type(raid) == "number", "a raid is sent: " .. tostring(raid))
		lf.test.assert_eq(announced, 1, "raid-announced was emitted")
		local info = lf.living.group(raid)
		lf.log("raid " .. raid .. ": " .. info)
		lf.test.assert(string.find(info, "^raiders"), "a raiding party")
		lf.test.assert(lf.living.length(raid) > 0, "on a route along the roads")
		lf.test.assert_eq(lf.living.outcome(raid), "pending", "on its way")
		return true
	end, 1800 },

	{ "march", function()
		-- raiders march night and day: an hour at a time until raid-ended
		if ended < 1 then
			lf.living.advance(1)
			return false
		end
		lf.test.assert_eq(outcome, "plundered", "no defenders: the town is plundered")
		lf.test.assert(lf.living.plundered(TOWN), "and marked plundered")
		return true
	end, 60 * 30 },

	-- 2. the damage
	{ "damage", function()
		wrecked = keys_of(lf.living.wrecked(TOWN))
		lf.test.assert(#wrecked >= 1, "buildings are wrecked")
		lf.test.assert(lf.living.casualties(TOWN) > 0, "townspeople were lost")
		lf.test.assert_eq(lf.living.repair_cost(TOWN), 150 * #wrecked, "the repairs cost 150 gold each")
		key = wrecked[1]
		lf.test.assert(lf.society.building_locked(key), "a wrecked building's door is locked")
		lf.log("wrecked " .. #wrecked .. " buildings of " .. TOWN .. ", " .. lf.living.casualties(TOWN) .. " lost")
		return true
	end, 10 },

	{ "saved", function()
		lf.test.assert(lf.save.save("m13-living", "plundered"), "saved")
		lf.test.assert_eq(lf.living.wrecked(TOWN), lf.living.wrecked(TOWN), "the same twice")
		return true
	end, 10 },

	{ "grab-the-door", function()
		-- the real door of the wrecked building, the real ray: the first grab tells the price
		local bx = math.floor(key / 65536)
		local by = math.floor(key / 256) % 256
		local record = key % 256
		local door = lf.world.find_door(bx, by, record)
		if door == nil then
			return false         -- its block is not streamed in yet: walk to it
		end
		lf.player.approach(door)
		local gold = lf.items.gold()
		lf.player.activate()
		lf.test.assert_eq(lf.items.gold(), gold, "the first grab only names the price")
		lf.test.assert(lf.society.building_locked(key), "the door is still shut")
		lf.player.activate()
		lf.test.assert_eq(lf.items.gold(), gold - 150, "the second grab pays 150 gold")
		lf.test.assert(not string.find("," .. lf.living.wrecked(TOWN) .. ",", "," .. key .. ",", 1, true), "the building stands again")
		return true
	end, 60 * 60 },

	-- 3. the town mends: game days pass on the world clock (a building and a place for the dead every two days: ten buildings, twenty dead)
	{ "days", cert.skip_hours(24 * 50), 1000 },

	{ "mends", function()
		-- the living world follows the clock one tick later
		return lf.living.wrecked(TOWN) == "" and lf.living.casualties(TOWN) == 0
	end, 600 },

	{ "whole", function()
		lf.test.assert_eq(lf.living.wrecked(TOWN), "", "nothing wrecked")
		lf.test.assert_eq(lf.living.casualties(TOWN), 0, "nobody missing")
		return true
	end, 10 },
})
