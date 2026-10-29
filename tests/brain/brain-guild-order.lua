-- brain-guild-order.lua - the brain plays: The Knights of the Dragon's first quest
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-brain-certify` (docs/brain/scenarios.org): the brain
-- plays the goal from a new game; the checks are those of
-- tests/certify/cert-guild-order.lua.

local brain = require("lib.brain")

local faction_name = "The Knights of the Dragon"
local before = 0

brain.run("guild:" .. faction_name, {
	faction = faction_name,
	before = function()
		before = lf.society.reputation(lf.society.faction(faction_name))
	end,
	check = brain.guild_check(faction_name, function() return before end),
})
