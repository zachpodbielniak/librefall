-- brain-mainquest.lua - the brain plays: the main quest to the game's completion
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- plays the story from a new game (the opening, the chapters as the
-- story opens them, the Totem, the Mantellan Crux, the Mantella given);
-- the checks are those of tests/certify/cert-mainquest.lua's end: the
-- game completed with an ending.

local brain = require("lib.brain")

brain.run("mainquest", {
	limit = 80000000,
	start = "story-start",
	check = function()
		lf.test.assert(lf.mainquest.completed(), "the game is completed")
		lf.test.assert(lf.mainquest.ending() ~= "none", "with an ending: " .. tostring(lf.mainquest.ending()))
		lf.test.assert(string.find(lf.test.quest_log(), "completed:", 1, true) ~= nil, "the recorder saw it")
	end,
})
