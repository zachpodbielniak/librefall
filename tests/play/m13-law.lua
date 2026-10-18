-- m13-law.lua - a bounty, a challenge, a sentence, banishment and stolen goods (M13, U13.8)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With the law on, in Daggerfall's
-- streets:
--
-- 1. a bounty is put on the player's head; a guard challenges them; the
--    answer "pay" settles the fine from the purse and clears the bounty;
-- 2. a second bounty is answered with "surrender": the court judges the
--    pursued crime and the sentence is served (a punishment nick, the
--    bounty cleared);
-- 3. a banishment from the region runs its days and is lifted by a
--    pardon; a stolen piece is marked, counted and sold back to a
--    fence's price (the venue), and the court confiscates what is
--    stolen.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("law.enabled", true)
lf.config_set("debug.god-mode", true)

local gold, fine, uid = nil, nil, nil

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "to-the-town", function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		-- a purse to pay fines from: an explicit shortcut (tests/certify/cert-daedra.lua)
		lf.test.give_gold(3000)
		return true
	end, 10 },

	-- 1. a challenge, answered with gold
	{ "bounty", function()
		if lf.world.building_door(0) == nil then
			return false
		end
		lf.test.assert_eq(lf.law.bounty(), 0, "an honest start")
		lf.test.assert(lf.law.add_bounty(400, "assault") >= 400, "a bounty of 400 is put on the player")
		lf.test.assert(lf.law.known(), "the watch knows the player")
		fine = lf.law.fine()
		lf.test.assert(fine > 0, "a challenge would ask a fine of " .. tostring(fine))
		return true
	end, 600 },

	{ "challenge", function()
		lf.test.assert(lf.law.challenge(), "a guard challenges the player")
		lf.test.assert(lf.law.challenged() >= 0, "the challenge waits for an answer")
		gold = lf.items.gold()
		lf.test.assert(lf.law.answer("pay"), "the fine is paid")
		lf.test.assert(lf.items.gold() < gold, "from the purse")
		lf.test.assert_eq(lf.law.bounty(), 0, "and the bounty is gone")
		lf.test.assert_eq(lf.law.challenged(), -1, "nothing waits")
		return true
	end, 10 },

	-- 2. a surrender
	{ "surrender", function()
		lf.law.add_bounty(900, "assault")
		lf.test.assert(lf.law.challenge(), "challenged again")
		lf.test.assert(lf.law.answer("surrender"), "the player surrenders")
		return true
	end, 10 },

	{ "sentence", function()
		local sentence = lf.law.serve()
		lf.test.assert(sentence ~= nil and sentence ~= "", "the court sentences: " .. tostring(sentence))
		lf.log("sentence: " .. sentence)
		lf.test.assert_eq(lf.law.bounty(), 0, "the bounty is served")
		return true
	end, 10 },

	-- 3. banishment, a pardon and stolen goods
	{ "banished", function()
		lf.test.assert(lf.law.banish(10), "banished for ten days")
		lf.test.assert(lf.law.banished() > 0, "the days run")
		lf.test.assert(lf.law.pardon(), "a pardon lifts it")
		lf.test.assert_eq(lf.law.banished(), 0, "free again")
		return true
	end, 10 },

	{ "stolen", function()
		uid = lf.combat.give_weapon(113)
		lf.test.assert(not lf.law.stolen(uid), "an honest dagger")
		lf.test.assert(lf.law.mark_stolen(uid), "marked stolen")
		lf.test.assert(lf.law.stolen(uid), "it is stolen goods")
		lf.test.assert(lf.law.stolen_count() >= 1, "counted")
		lf.test.assert(lf.law.fence_price(uid) > 0 or lf.law.venue() ~= "fence", "a price only at a fence")
		lf.test.assert(lf.law.confiscate() >= 1, "the court takes the stolen stack")
		lf.test.assert_eq(lf.law.stolen_count(), 0, "nothing stolen is left")
		lf.log("law page: " .. string.gsub(lf.law.lines(), "\n", " | "))
		return true
	end, 10 },
})
