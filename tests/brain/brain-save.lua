-- brain-save.lua - the brain plays: the main quest, saved at every stage
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): as
-- brain-mainquest.lua; the brain saves to the slot "brain" at every new
-- stage of its play (and loads it after a death), so the checks of
-- tests/certify/cert-save.lua are its own: the game completed, and the
-- slot the brain kept saving loads.

local brain = require("lib.brain")

brain.run("mainquest", {
	limit = 20000000,
	start = "story-start",
	check = function()
		lf.test.assert(lf.mainquest.completed(), "the game is completed")
		lf.test.assert(lf.save.exists("brain"), "the brain's save slot exists")
		lf.test.assert(lf.save.load("brain"), "the brain's last save loads")
	end,
})
