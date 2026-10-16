-- cert-daedra.lua - certification: a Daedra quest and its artifact
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- quick-start character pays the Glenmoril Witches' summoning service
-- (the coven's faction 419 always calls Hircine, DFU
-- DaggerfallWitchesCovenPopupWindow / DaedraSummoningService) until the
-- prince appears and offers his quest, accepts it as the Daedra
-- summoned window's Y does (lf_daedra_summoning_answer(): the quest
-- starts with the coven as its giver), plays X0C00Y00 to its end
-- through the harness's actions (go to its places, meet its people,
-- kill its foes, take its items) and checks the reward: the quest
-- succeeded and the prince's artifact (Hircine's Ring) is in the
-- inventory.  Fights use debug.god-mode.
--
-- Headless runs have no windows, so the service and the window's answer
-- are reached through lf.special.summon() and lf.special.answer(), the
-- same LfDaedraSummoning calls the coven's window and the Daedra
-- summoned window make (the window itself is certified by
-- /arena2/special/daedra-window and tests/test-society.c).

local cert = require("lib.cert")

-- the Glenmoril Witches (FACTION.TXT 419): a witches coven (faction
-- type 8, guild group 22)
local GLENMORIL = 419
local COVEN_TYPE = 8
local COVEN_GROUP = 22
local QUEST = "X0C00Y00"
local ARTIFACT = "Hircine's Ring"

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

local index = nil
local g = { quest = QUEST }

cert.run({
	{ "summon-hircine", function()
		-- each try is paid (the classic price at reputation 0); a failed
		-- try calls the coven's daedric foes, which god mode outlasts
		if lf.items.gold() < 200000 then
			lf.test.give_gold(200000)
		end
		local result = lf.special.summon(GLENMORIL, COVEN_TYPE, COVEN_GROUP, 0)
		local what, which = string.match(result, "^([^,]+),(-?%d+)$")
		lf.log("summon", result)
		lf.test.assert(what ~= "not-today" and what ~= "not-enough-gold",
		               "the coven summons today: " .. result)
		lf.test.assert(what ~= "summoned-before", "Hircine offers his quest once")
		if what ~= "offered" then
			return false
		end
		index = tonumber(which)
		local daedra = lf.special.daedra(index)
		lf.log("offered by", daedra)
		lf.test.assert(string.find(daedra, "," .. QUEST .. ",", 1, true) ~= nil,
		               "the prince who came offers " .. QUEST)
		return true
	end, 600 },
	{ "accept-the-offer", function()
		lf.test.assert_eq(lf.special.answer(index, GLENMORIL, true), 0, "Y brings no foes")
		g.uid = cert.uid(QUEST)
		lf.test.assert(g.uid ~= nil, QUEST .. " started")
		return true
	end },
	{ "the-quest-runs", function()
		if lf.quest.status(g.uid) ~= "active" then
			return false
		end
		lf.log("journal:", lf.quest.log())
		cert.describe(QUEST)
		return true
	end, 120 },
	{ "play-the-quest", cert.solve_until_end(g), 60000 },
	{ "rewarded", function()
		cert.describe(QUEST)
		lf.test.assert(lf.quest.success(g.uid), QUEST .. " succeeded")
		lf.test.assert_eq(lf.test.quest_ended(QUEST), true, "quest-ended with success")
		lf.test.assert(lf.special.has_artifact(ARTIFACT), "the reward: " .. ARTIFACT)
		lf.log("reward:", ARTIFACT, "carried")
		return true
	end },
})
