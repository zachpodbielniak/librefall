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
-- foes: the purse is kept at the price, as cert-daedra.lua keeps it
function brain_daedra_purse()
	if lf.items.gold() < 200000 then
		lf.test.give_gold(200000)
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
