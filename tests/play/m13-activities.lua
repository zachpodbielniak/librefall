-- m13-activities.lua - things to do: notices, world items, a card game, the arena (M13, U13.9)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With every activity on, in Daggerfall:
--
-- 1. the streets speak (ambient text) and an item is put on the ground and
--    picked up again (world items; the pick-up reports through the
--    inventory);
-- 2. the town's boards hold notices: one is taken (bounties carried) and
--    abandoned;
-- 3. in the Mole and Mug a hand of Twenty-One is dealt for a wager and
--    played to its end (the purse follows the outcome), a game of the
--    mill board is started and forfeited;
-- 4. the arena's champion is named and the family line is read.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

for _, option in ipairs({ "bounty-boards", "searchables", "world-items", "ambient-text", "gravestones",
                          "family-line", "tavern-games", "arena" }) do
	lf.config_set("activities." .. option, true)
end
lf.config_set("debug.god-mode", true)

local gold = nil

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
		lf.test.give_gold(500)
		return true
	end, 10 },

	-- 1. the streets and the ground
	{ "ambient", function()
		if lf.world.building_door(0) == nil then
			return false
		end
		for _, name in ipairs({ "bounty-boards", "searchables", "world-items", "ambient-text", "gravestones",
		                        "family-line", "tavern-games", "arena" }) do
			lf.test.assert(lf.activities.enabled(name), name .. " is on")
		end
		local line = lf.activities.ambient()
		lf.test.assert(line ~= nil and line ~= "", "the streets speak: " .. tostring(line))
		lf.log("ambient: " .. line)
		return true
	end, 1800 },

	{ "world-item", function()
		local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
		local id = lf.activities.place_item(18, 0, x + 1.0, y, z)       -- a gem
		lf.test.assert(id > 0, "an item lies on the ground")
		lf.test.assert(string.find(lf.activities.items(), tostring(id)), "and is listed")
		lf.test.assert(lf.activities.pick_up(id), "it is picked up")
		lf.test.assert(not string.find(lf.activities.items(), "^" .. tostring(id) .. "|", 1), "and gone from the ground")
		return true
	end, 10 },

	-- 2. the notices
	{ "notices", function()
		local postings = lf.activities.postings()
		lf.log("postings: " .. string.gsub(postings, "\n", " ; "))
		if postings == "" then
			-- no board in reach of this street: the carried list is still readable
			lf.test.assert_eq(lf.activities.bounties(), "", "no bounties carried")
			return true
		end
		lf.test.assert(lf.activities.take(0), "a notice is taken")
		lf.test.assert(lf.activities.bounties() ~= "", "and carried")
		lf.test.assert(lf.activities.abandon(0), "and abandoned")
		return true
	end, 10 },

	-- 3. the tavern's tables
	{ "tavern", cert.enter_building("The Mole and Mug"), 60 * 60 },

	{ "cards", function()
		gold = lf.items.gold()
		lf.test.assert(lf.activities.deal(20), "a hand is dealt for 20 gold")
		lf.test.assert(lf.activities.total() > 0, "the player holds a hand")
		lf.log("hand: " .. string.gsub(lf.activities.hand(), "\n", ", ") .. " = " .. lf.activities.total())
		local guard = 0
		while lf.activities.outcome() == "none" and guard < 12 do
			if lf.activities.total() < 17 then
				lf.activities.hit()
			else
				lf.activities.stand()
			end
			guard = guard + 1
		end
		lf.test.assert(lf.activities.outcome() ~= "none", "the hand ended: " .. lf.activities.outcome())
		local after = lf.items.gold()
		if lf.activities.outcome() == "win" or lf.activities.outcome() == "natural" then
			lf.test.assert(after > gold, "a win pays")
		elseif lf.activities.outcome() == "lose" then
			lf.test.assert(after < gold, "a loss costs")
		else
			lf.test.assert_eq(after, gold, "a push returns the wager")
		end
		return true
	end, 10 },

	{ "board", function()
		lf.test.assert(lf.activities.board_start(10), "the mill board is started")
		lf.test.assert(lf.activities.board_forfeit(), "and forfeited")
		-- the game is over: a new one can be started
		lf.test.assert(lf.activities.board_start(10), "a second game starts")
		lf.test.assert(lf.activities.board_forfeit(), "and is forfeited too")
		return true
	end, 10 },

	-- 4. the arena and the family
	{ "arena", function()
		local rank = lf.activities.arena_rank()
		lf.test.assert(rank >= 1, "the player has a place in the league")
		local champion = lf.activities.arena_opponent()
		lf.test.assert(champion ~= nil, "the next champion is named")
		lf.log("arena rank " .. rank .. ", next champion: " .. champion)
		local family = lf.activities.family()
		lf.test.assert(family ~= nil and family ~= "", "the family line has its first member")
		lf.log("family: " .. string.gsub(family, "\n", " ; "))
		return true
	end, 10 },
})
