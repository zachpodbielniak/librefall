-- brain-opening.lua - the brain plays: the opening (character, the Hold, Daggerfall, Brisienna)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- plays the goal from a new game; the checks are those of
-- tests/certify/cert-opening.lua.

local brain = require("lib.brain")

brain.run("opening", {
	check = function()
		lf.test.assert(lf.test.quest_task_seen("_BRISIEN", "S.03"), "Brisienna was met (S.03)")
		lf.test.assert(lf.test.quest_message_seen("_BRISIEN", 1015), "she speaks")
		lf.test.assert(lf.quest.global(31), "the global variable of having met her")
		lf.test.assert(not lf.player.dead(), "the player is alive")
	end,
})
