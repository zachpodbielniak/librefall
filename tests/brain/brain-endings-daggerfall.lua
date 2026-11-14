-- brain-endings-daggerfall.lua - the brain plays: the main quest to the daggerfall ending
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- plays the story to its final choice and gives the Mantella to the
-- side the goal names (the model answers the final prompt for it); the
-- checks are those of tests/certify/cert-endings-daggerfall.lua: the ending
-- played and the game completed.

local brain = require("lib.brain")

brain.run("ending:daggerfall", {
	limit = 80000000,
	start = "story-start",
	check = function()
		lf.test.assert(lf.mainquest.completed(), "the game is completed")
		lf.test.assert_eq(lf.mainquest.ending(), "daggerfall", "the ending is daggerfall")
		lf.test.assert(string.find(lf.test.quest_log(), "completed:daggerfall", 1, true) ~= nil, "the recorder saw it")
	end,
})
