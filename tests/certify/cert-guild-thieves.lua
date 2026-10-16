-- cert-guild-thieves.lua - certification: joining The Thieves Guild and its first quest
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).
-- The Thieves Guild is not joined by asking: in classic and Daggerfall
-- Unity 10 crimes (pickpocketing) make the guild send a letter three
-- days later, the initiation quest O0A0AL00; winning it makes the
-- player a member (LfGuildManager, the initiation quests).  The
-- quick-start character leaves Privateer's Hold, goes to Daggerfall,
-- commits the crimes, waits outside for the letter, reads it, plays the
-- initiation through the harness's actions and must end a member, then
-- asks a member for work and plays that quest too.  Gaps of the engine
-- are reported as blockers (the run then fails with status 2 after
-- going as far as it can).  Fights use debug.god-mode.

local cert = require("lib.cert")

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

cert.run(cert.initiation_steps({
	town = "Daggerfall", region = "Daggerfall",
	faction = "The Thieves Guild",
	crime = "pickpocketing", count = 10,
	initiation = "O0A0AL00",
}))
