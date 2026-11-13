-- brain-daedra.lua - the brain plays: Hircine summoned and his quest played to the artifact
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- travels to a coven of the Glenmoril Witches (they always summon
-- Hircine), has a witch summon him, takes his quest and plays it; the
-- checks are those of tests/certify/cert-daedra.lua.  The summoning's
-- price is given first, as the certification gives it.

local brain = require("lib.brain")

local QUEST = "X0C00Y00"
local ARTIFACT = "Hircine's Ring"

-- each try at the summoning is paid, and a failed try calls the coven's
-- foes: the purse is kept at the price, as cert-daedra.lua keeps it.
-- The price is 200000 less 1000 per point of the coven's standing
-- (lf_daedra_summoning_cost()): a coven fought (its witches turned on
-- the player) asks up to 300000.  The purse is filled to that price
-- and 5000 more for the trips, and once Hircine's quest has come it is
-- left alone: gold weighs (400 pieces a kilogram), and a purse kept at
-- 300000 (750 kg) left no room for the silver weapon a wereboar needs
-- (r195: 1520 swings of an iron blade), and the summoning's change of a
-- 300000 purse (260 kg on 102) held the walk to the questor's contact
-- stuck in Holtale until the quest's clock ran out.  The gold given is
-- the shortfall only (lf.test.give_gold adds to the purse).
-- the Glenmoril Witches (FACTION.TXT 419)
local WITCHES = 419

function brain_daedra_purse()
	if lf.brain.quest() ~= nil then
		return
	end
	local price = 200000 - 1000 * lf.society.reputation(WITCHES) + 5000
	local gold = lf.items.gold()
	if gold < price then
		lf.test.give_gold(price - gold)
	end
end

brain.run("daedra:Hircine", {
	before = function()
		brain_daedra_purse()
		lf.on("post-update", "brain_daedra_purse")
	end,
	check = function()
		local uid = lf.brain.quest()
		lf.test.assert(uid ~= nil, "Hircine's quest came")
		lf.test.assert(lf.quest.success(uid), QUEST .. " succeeded")
		lf.test.assert_eq(lf.test.quest_ended(QUEST), true, "quest-ended with success")
		lf.test.assert(lf.special.has_artifact(ARTIFACT), "the reward: " .. ARTIFACT)
	end,
})
