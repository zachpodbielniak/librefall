-- cert-guild-temple.lua - certification: the first quest of The Temple of Kynareth
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- character, created as a Archer through the whole character creation
-- (the guild's rank 0 asks for its skills), leaves Privateer's Hold, travels to the city of
-- Daggerfall, opens the door of The Temple of Kynareth at noon, joins
-- through the guild's service, asks a member for work, accepts the
-- quest offered and plays it to its end through the harness's actions
-- (go to its places, meet its people, kill its foes, take its items),
-- then checks the pay: the quest succeeded and the reputation rose.
-- Fights use debug.god-mode.

local cert = require("lib.cert")

cert.chargen({ class = "Archer", race = "breton", gender = "male" })
lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

cert.run(cert.guild_steps({
	town = "Daggerfall", region = "Daggerfall",
	hall = "The Temple of Kynareth",
	faction = "The Temple of Kynareth",
	join = true,
	-- C0C00Y10 (classic QBN) has a "questtime" clock of type 5 with
	-- flags 0x301 and no durations, and no Place resource for the
	-- travel time Clock.GetTravelTimeInSeconds would give it: the clock
	-- is 0 seconds and the run ends the moment it starts, whatever the
	-- player does (docs/testing/certification.org, known issues).  The
	-- next member's offer is taken.
	avoid = { C0C00Y10 = "its questtime clock starts at 0 s and ends the run at once" },
}))
