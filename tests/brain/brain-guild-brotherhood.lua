-- brain-guild-brotherhood.lua - the brain plays: joining The Dark Brotherhood by its initiation
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- plays the goal from a new game; the checks are those of
-- tests/certify/cert-guild-brotherhood.lua.

local brain = require("lib.brain")

local faction_name = "The Dark Brotherhood"

brain.run("guild:" .. faction_name, {
	check = function()
		local uid = lf.brain.quest()
		lf.test.assert(uid ~= nil, "the initiation came")
		lf.test.assert(lf.quest.success(uid), "the initiation succeeded")
		lf.test.assert(lf.society.is_member(lf.society.faction(faction_name)), "a member of " .. faction_name)
	end,
})
